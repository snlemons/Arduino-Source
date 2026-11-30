/*  Agent Server: Console Tools
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <algorithm>
#include <chrono>
#include <vector>
#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include "Common/Cpp/BitmapConversion.h"
#include "Common/Cpp/Strings/StringTools.h"
#include "CommonFramework/Globals.h"
#include "CommonFramework/ImageTools/ImageBoxes.h"
#include "CommonFramework/ImageTypes/ImageRGB32.h"
#include "AgentServer_Backend.h"
#include "AgentServer_ConsoleTools.h"

namespace PokemonAutomation{
namespace AgentServer{

using nlohmann::json;
using Clock = std::chrono::steady_clock;



namespace{


//  How long cancel_all_commands_blocking waits for the input call it
//  cancels to end. It ends within a few milliseconds: it only waits.
const std::chrono::milliseconds CANCEL_TIMEOUT(2000);


//  Why direct inputs are refused now, or "": the open program runs or
//  stops, or the user has control of the controller.
std::string inputs_refused_error(AgentBackend& backend, const AgentProgramStatus& status){
    switch (status.state){
    case ProgramState::RUNNING:
        return program_name(status.identifier) + " is running, so direct inputs are refused: the program is using the controller. "
            "Wait for it to end (wait_for_program) or stop it (stop_program), then send them again.";
    case ProgramState::STOPPING:
        return program_name(status.identifier) + " is stopping, so direct inputs are refused; "
            "call wait_for_program until it has stopped, then send them again.";
    case ProgramState::STOPPED:
    case ProgramState::NOT_READY:
        break;
    }
    return backend.input_control().user_control_error();
}

bool program_has_controller(const AgentProgramStatus& status){
    return status.state == ProgramState::RUNNING || status.state == ProgramState::STOPPING;
}


//  ---- Screenshots ----

//  "box" ([x, y, width, height] as fractions of the screen) of "frame", or
//  all of it for null.
ImageViewRGB32 crop(const ImageViewRGB32& frame, const json& box){
    if (box.is_null()){
        return frame;
    }
    double x = box[0].get<double>();
    double y = box[1].get<double>();
    double width = box[2].get<double>();
    double height = box[3].get<double>();
    const double SLACK = 1e-9;
    if (width <= 0 || height <= 0 || x + width > 1 + SLACK || y + height > 1 + SLACK){
        throw AgentToolError(
            "box " + box.dump() + " isn't inside the screen: it is [x, y, width, height] as fractions of the screen, "
            "with width and height above 0, x + width at most 1 and y + height at most 1"
        );
    }
    ImageViewRGB32 ret = extract_box_reference(frame, ImageFloatBox(x, y, width, height));
    if (ret.width() == 0 || ret.height() == 0){
        throw AgentToolError("box " + box.dump() + " is less than a pixel; make it larger");
    }
    return ret;
}

std::string png_base64(const ImageViewRGB32& image){
    //  The pixels are 0xAARRGGBB: B, G, R, A bytes, as OpenCV's BGRA.
    cv::Mat bgra(
        (int)image.height(), (int)image.width(), CV_8UC4,
        const_cast<uint32_t*>(image.data()), image.bytes_per_row()
    );
    cv::Mat bgr;
    cv::cvtColor(bgra, bgr, cv::COLOR_BGRA2BGR);
    std::vector<uint8_t> png;
    if (!cv::imencode(".png", bgr, png) || png.empty()){
        throw AgentToolError("the screenshot couldn't be encoded as a PNG; try again");
    }
    return base64_encode(std::string(png.begin(), png.end()));
}

//  A screenshot of the open program's console, cropped to "box" and scaled
//  down to at most "max_width", then further until its base64 PNG is at
//  most MAX_SCREENSHOT_BASE64. Adds its size to "fields".
McpImage take_screenshot(json& fields, AgentBackend& backend, uint64_t program_id, const json& box, size_t max_width){
    std::shared_ptr<const ImageRGB32> frame = backend.console_frame(program_id);
    ImageViewRGB32 view = crop(*frame, box);
    size_t width = std::min(view.width(), max_width);
    bool scaled_for_size = false;
    while (true){
        size_t height = std::max<size_t>(1, view.height() * width / view.width());
        std::string base64 = width == view.width() ? png_base64(view) : png_base64(view.scale_to(width, height));
        if (base64.size() <= MAX_SCREENSHOT_BASE64 || width <= MIN_SCREENSHOT_WIDTH){
            fields["screenshot"] = {
                {"width", width},
                {"height", height},
                {"frame_width", frame->width()},
                {"frame_height", frame->height()},
                {"box", box},
                {"scaled_for_size", scaled_for_size},
            };
            return McpImage{std::move(base64), "image/png"};
        }
        width = std::max(MIN_SCREENSHOT_WIDTH, width * 3 / 4);
        scaled_for_size = true;
    }
}

//  "fields", then a screenshot (see take_screenshot()).
McpToolResult screenshot_result(AgentBackend& backend, uint64_t program_id, const json& box, size_t max_width, json fields){
    McpImage image = take_screenshot(fields, backend, program_id, box, max_width);
    McpToolResult result = McpToolResult::json_object(std::move(fields));
    result.images.emplace_back(std::move(image));
    return result;
}


//  ---- Direct inputs ----

//  Releases the controller after the agent's inputs stopped early, unless
//  a program's state changed or the user used the controls since "claim".
//  Returns what to add to the error.
std::string release_after_stop(AgentBackend& backend, uint64_t program_id, const AgentInputControl::Claim& claim){
    try{
        bool released = backend.release_controller(program_id, backend.input_control().guard(claim));
        return released ? " The controller was released." : "";
    }catch (const AgentToolError& e){
        return std::string(" The controller couldn't be released: ") + e.what();
    }
}

//  Why an input call on "program" ended early ("reason"), releasing the
//  controller if that is still safe; for the call's error.
std::string stopped_because(AgentBackend& backend, const AgentProgramStatus& program, AgentInputControl::EndReason reason){
    switch (reason){
    case AgentInputControl::EndReason::CANCELLED:
        //  cancel_all_commands_blocking releases the controller itself.
        return "cancel_all_commands_blocking was called";
    case AgentInputControl::EndReason::USER_INPUT:
        //  The user's input replaced what was queued: leave it alone.
        return "the user took control of the controller (keyboard or gamepad input in SerialPrograms). "
            "Stop sending inputs, tell the user, and wait until they hand control back to you; don't resume on your own";
    case AgentInputControl::EndReason::STATE_CHANGED:
    case AgentInputControl::EndReason::NONE:
        break;
    }
    //  Before reading the state: a program start after this ends the claim.
    AgentInputControl::Claim claim = backend.input_control().claim();
    std::optional<AgentProgramStatus> now = backend.program_status();
    if (!now || now->program_id != program.program_id){
        return "the open program changed (the user closed it or opened another)";
    }
    if (program_has_controller(*now)){
        //  Its run began by cancelling whatever was queued.
        return program_name(now->identifier) + " started, so the program has the controller";
    }
    return "a program's state changed (call program_status)." + release_after_stop(backend, program.program_id, claim);
}

uint64_t saturating_add(uint64_t x, uint64_t y){
    return x > UINT64_MAX - y ? UINT64_MAX : x + y;
}

//  Sends "steps" to the open program's console, then (if "observe") takes a
//  screenshot "settle_ms" later.
McpToolResult run_direct_inputs(
    AgentBackend& backend, const std::vector<InputStep>& steps,
    const json& arguments, const std::string& description
){
    uint64_t total_ms = 0;
    uint64_t total_presses = 0;
    for (const InputStep& step : steps){
        total_ms = saturating_add(total_ms, step.duration_ms());
        if (!step.wait_only){
            total_presses += step.repeat;
        }
    }
    if (total_ms > MAX_INPUT_MS){
        throw AgentToolError(
            "these inputs last " + std::to_string(total_ms) + " ms, over the limit of " +
            std::to_string(MAX_INPUT_MS) + " ms per call, so nothing was sent. "
            "Split them into several calls, and check the screen in between."
        );
    }

    AgentInputControl::InputCall call(backend.input_control());
    const AgentProgramStatus program = open_program_status(backend);
    std::string refused = inputs_refused_error(backend, program);
    if (!refused.empty()){
        throw AgentToolError(refused);
    }
    ControllerGuard guard = call.guard();

    uint64_t sent = 0;
    auto stopped_early = [&]{
        return "your inputs were stopped after " + std::to_string(sent) + " of " +
            std::to_string(total_presses) + " presses (the rest were not sent)";
    };
    //  Waits until "deadline"; throws, starting the error with "what", if
    //  the call ends meanwhile.
    auto wait_until = [&](Clock::time_point deadline, const std::string& what){
        switch (call.wait_until(deadline)){
        case AgentInputControl::InputCall::WaitResult::DEADLINE:
            return;
        case AgentInputControl::InputCall::WaitResult::ENDED:
            throw AgentToolError(what + ", because " + stopped_because(backend, program, call.ended()));
        case AgentInputControl::InputCall::WaitResult::SHUTTING_DOWN:
            throw AgentToolError(
                what + ", because " + SHUTTING_DOWN_ERROR + "." +
                release_after_stop(backend, program.program_id, call.claim())
            );
        }
    };

    Clock::time_point deadline = Clock::now();
    for (const InputStep& step : steps){
        for (uint64_t c = 0; !step.wait_only && c < step.repeat; c++){
            bool queued = false;
            try{
                queued = backend.press(program.program_id, step, guard);
            }catch (const AgentToolError& e){
                throw AgentToolError(
                    std::string(e.what()) + " (" + std::to_string(sent) + " of " + std::to_string(total_presses) +
                    " presses were sent)." + release_after_stop(backend, program.program_id, call.claim())
                );
            }
            if (!queued){
                throw AgentToolError(stopped_early() + ", because " + stopped_because(backend, program, call.ended()));
            }
            sent++;
            deadline += std::chrono::milliseconds(step.hold_ms + step.release_ms);
            wait_until(deadline, stopped_early());
        }
        deadline += std::chrono::milliseconds(step.wait_ms);
        wait_until(deadline, stopped_early());
    }

    json fields = {
        {"done", description},
        {"presses", sent},
        {"input_ms", total_ms},
    };
    if (!arguments["observe"].get<bool>()){
        return McpToolResult::json_object(std::move(fields));
    }
    uint64_t settle_ms = arguments["settle_ms"].get<uint64_t>();
    wait_until(Clock::now() + std::chrono::milliseconds(settle_ms), "your inputs were all sent, but no screenshot was taken");
    fields["settle_ms"] = settle_ms;
    return screenshot_result(backend, program.program_id, json(), DEFAULT_SCREENSHOT_WIDTH, std::move(fields));
}

InputStep parse_input_step(const json& step){
    try{
        return parse_step(step);
    }catch (const InputError& e){
        throw AgentToolError(e.what());
    }
}


}



McpToolResult tool_switch_status(AgentBackend& backend, const json&){
    AgentProgramStatus program = open_program_status(backend);
    std::string refused = inputs_refused_error(backend, program);
    bool user_has_control = !backend.input_control().user_control_error().empty();
    AgentControllerStatus controller = backend.controller_status(program.program_id);

    json video;
    try{
        std::shared_ptr<const ImageRGB32> frame = backend.console_frame(program.program_id);
        video = {{"available", true}, {"width", frame->width()}, {"height", frame->height()}};
    }catch (const AgentToolError& e){
        video = {{"available", false}, {"error", e.what()}};
    }

    return McpToolResult::json_object({
        {"program", program.identifier},
        {"state", program_state_name(program.state)},
        {"inputs_allowed", refused.empty()},
        {"inputs_refused_because", refused.empty() ? json() : json(refused)},
        {"user_has_control", user_has_control},
        {"agent_inputs_running", backend.input_control().input_call_running()},
        {"controller", {
            {"ready", controller.ready},
            {"name", controller.name},
            {"error", controller.error},
        }},
        {"video", std::move(video)},
        {"limits", {
            {"max_input_ms", MAX_INPUT_MS},
            {"user_control_timeout_s", USER_CONTROL_TIMEOUT.count()},
        }},
        {"host", "SerialPrograms " + PROGRAM_VERSION},
    });
}

McpToolResult tool_screenshot(AgentBackend& backend, const json& arguments){
    AgentProgramStatus program = open_program_status(backend);
    size_t max_width = arguments.value("max_width", DEFAULT_SCREENSHOT_WIDTH);
    return screenshot_result(backend, program.program_id, arguments.value("box", json()), max_width, json::object());
}

McpToolResult tool_wait_and_observe(AgentBackend& backend, const json& arguments){
    uint64_t duration_ms = arguments["duration_ms"].get<uint64_t>();
    AgentProgramStatus program = open_program_status(backend);

    StateChangeSignal& changes = backend.program_state_changes();
    Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(duration_ms);
    while (true){
        Clock::duration left = deadline - Clock::now();
        if (left <= Clock::duration::zero()){
            break;
        }
        StateChangeSignal::WaitResult wait = changes.wait_since(
            changes.changes(), std::chrono::ceil<std::chrono::milliseconds>(left)
        );
        if (wait == StateChangeSignal::WaitResult::CANCELLED){
            throw AgentToolError(SHUTTING_DOWN_ERROR);
        }
    }
    return screenshot_result(
        backend, program.program_id, arguments.value("box", json()), DEFAULT_SCREENSHOT_WIDTH,
        {{"waited_ms", duration_ms}}
    );
}

McpToolResult tool_read_text(AgentBackend& backend, const json& arguments){
    AgentProgramStatus program = open_program_status(backend);
    std::string language = arguments["language"].get<std::string>();
    std::string mode = arguments["mode"].get<std::string>();
    TextLayout layout = TextLayout::BLOCK;
    if (mode == "line"){
        layout = TextLayout::LINE;
    }else if (mode == "word"){
        layout = TextLayout::WORD;
    }
    json box = arguments.value("box", json());

    std::shared_ptr<const ImageRGB32> frame = backend.console_frame(program.program_id);
    ImageViewRGB32 view = crop(*frame, box);
    //  The schema's enum lists only known codes, so this doesn't throw.
    std::string text = StringTools::strip(backend.read_text(view, language_code_to_enum(language), layout));

    return McpToolResult::json_object({
        {"text", text},
        {"language", language},
        {"mode", mode},
        {"box", box},
        {"width", view.width()},
        {"height", view.height()},
    });
}

McpToolResult tool_press_buttons(AgentBackend& backend, const json& arguments){
    json step = {
        {"buttons", arguments["buttons"]},
        {"hold_ms", arguments["hold_ms"]},
        {"release_ms", arguments["release_ms"]},
        {"repeat", arguments["repeat"]},
    };
    uint64_t repeat = arguments["repeat"].get<uint64_t>();
    std::string description = "press " + arguments["buttons"].get<std::string>() +
        (repeat > 1 ? " x" + std::to_string(repeat) : "");
    return run_direct_inputs(backend, {parse_input_step(step)}, arguments, description);
}

McpToolResult tool_move_stick(AgentBackend& backend, const json& arguments){
    std::string stick = arguments["stick"].get<std::string>();
    json step = {
        {stick + "_stick", arguments["direction"]},
        {"hold_ms", arguments["duration_ms"]},
        {"release_ms", 0},
    };
    if (arguments.contains("buttons")){
        step["buttons"] = arguments["buttons"];
    }
    std::string description = stick + " stick " + arguments["direction"].dump() + " for " +
        std::to_string(arguments["duration_ms"].get<uint64_t>()) + " ms" +
        (arguments.contains("buttons") ? " holding " + arguments["buttons"].get<std::string>() : "");
    return run_direct_inputs(backend, {parse_input_step(step)}, arguments, description);
}

McpToolResult tool_run_inputs(AgentBackend& backend, const json& arguments){
    std::vector<InputStep> steps;
    const json& list = arguments["steps"];
    for (size_t c = 0; c < list.size(); c++){
        try{
            steps.emplace_back(parse_step(list[c]));
        }catch (const InputError& e){
            throw AgentToolError("steps[" + std::to_string(c) + "]: " + e.what());
        }
    }
    return run_direct_inputs(backend, steps, arguments, std::to_string(steps.size()) + " step(s)");
}

McpToolResult tool_cancel_all_commands_blocking(AgentBackend& backend, const json&){
    AgentInputControl& control = backend.input_control();
    bool cancelled = control.cancel(CANCEL_TIMEOUT);

    json result = {
        {"cancelled_agent_inputs", cancelled},
        {"controller_released", false},
    };
    auto unreleased = [&](const std::string& note){
        result["note"] = note;
        return McpToolResult::json_object(std::move(result));
    };
    if (!control.user_control_error().empty()){
        return unreleased("the user has control of the controller, so it was left alone");
    }
    //  Before reading the state: a program start after this ends the claim,
    //  so the release can't cancel the program's first commands.
    AgentInputControl::Claim claim = control.claim();
    std::optional<AgentProgramStatus> program = backend.program_status();
    if (!program){
        return unreleased("no program is open, so there is no controller to release");
    }
    if (program_has_controller(*program)){
        return unreleased(
            program_name(program->identifier) + " is " + program_state_name(program->state) +
            ": its own inputs were left alone, since cancelling them would break its run. "
            "Stop it with stop_program if you need to."
        );
    }
    try{
        bool released = backend.release_controller(program->program_id, control.guard(claim));
        if (!released){
            return unreleased("a program's state changed, or the user took control, meanwhile, so the controller was left alone");
        }
    }catch (const AgentToolError& e){
        return unreleased(std::string("the controller wasn't released: ") + e.what());
    }
    result["controller_released"] = true;
    return McpToolResult::json_object(std::move(result));
}

McpToolResult tool_get_logs(AgentBackend& backend, const json& arguments){
    std::vector<std::string> lines = backend.recent_log_lines(arguments["count"].get<size_t>());
    size_t count = lines.size();
    return McpToolResult::json_object({
        {"lines", std::move(lines)},
        {"count", count},
    });
}



}
}
