/*  Agent Server: Program Backend
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "Common/Cpp/Exceptions.h"
#include "Common/Cpp/Logging/GlobalLogger.h"
#include "Common/Cpp/Logging/LastLogTracker.h"
#include "CommonFramework/ImageTypes/ImageRGB32.h"
#include "CommonFramework/Logging/Logger.h"
#include "Common/Cpp/Filesystem/FileIO.h"
#include "Common/Cpp/Filesystem/Filesystem.h"
#include "CommonFramework/GlobalSettingsPanel.h"
#include "CommonFramework/Panels/OptionsPanel.h"
#include "CommonFramework/VideoPipeline/VideoFeed.h"
#include "CommonTools/OCR/OCR_Routines.h"
#include "ControllerInput/Keyboard/KeyboardInput_KeyMappings.h"
#include "ControllerInput/Keyboard/KeyboardInput_State.h"
#include "ControllerInput/Gamepad/GamepadInput_State.h"
#include "Controllers/Controller.h"
#include "Controllers/ControllerSession.h"
#include "Integrations/AgentServiceSettings.h"
#include "Integrations/ProgramTracker.h"
#include "NintendoSwitch/Controllers/NintendoSwitch_ControllerButtons.h"
#include "NintendoSwitch/Controllers/Procon/NintendoSwitch_ProController.h"
#include "AllPanelLists.h"
#include "AgentServer_ProgramBackend.h"

namespace PokemonAutomation{
namespace AgentServer{



namespace{

//  How long open_program waits for the GUI thread to open the panel. Opening
//  one takes well under a second; the GUI thread can be held up by a dialog
//  box the user has open.
const std::chrono::seconds OPEN_PROGRAM_TIMEOUT(30);

//  How long get_options and set_options wait for the GUI thread to read or
//  change the options, which takes milliseconds, for the same reason.
const std::chrono::seconds OPTIONS_TIMEOUT(30);

//  "---- Shiny Hunting ----" -> "Shiny Hunting"
std::string heading_text(const std::string& display_name){
    size_t start = display_name.find_first_not_of("- ");
    if (start == std::string::npos){
        return "";
    }
    size_t end = display_name.find_last_not_of("- ");
    return display_name.substr(start, end - start + 1);
}

//  The keys that only switch windows (Alt, Ctrl, Win), and never the
//  controller. After an Alt-Tab, the OS keeps these held while the user's
//  fingers rest, so they must not claim the controller.
bool is_window_switch_modifier(KeyboardKey key){
    switch (key){
        case KeyboardKey::KEY_LEFT_ALT:
        case KeyboardKey::KEY_RIGHT_ALT:
        case KeyboardKey::KEY_LEFT_CTRL:
        case KeyboardKey::KEY_RIGHT_CTRL:
        case KeyboardKey::KEY_LEFT_META:
        case KeyboardKey::KEY_RIGHT_META:
            return true;
        default:
            return false;
    }
}

//  True if the keyboard state has any key that maps to the controller (not
//  just a window-switch modifier).
bool keyboard_state_has_controller_key(const KeyboardInputState& state){
    for (KeyboardKey key : state.keys()){
        if (!is_window_switch_modifier(key)){
            return true;
        }
    }
    return false;
}

//  The held keyboard keys, as HID names joined with ", ". Empty if none.
std::string keyboard_held_names(const KeyboardInputState& state){
    std::string names;
    const std::map<KeyboardKey, std::string>& key_names = KEYBOARDKEY_TO_STRING();
    for (KeyboardKey key : state.keys()){
        auto iter = key_names.find(key);
        if (iter != key_names.end()){
            if (!names.empty()){
                names += ", ";
            }
            names += iter->second;
        }else{
            if (!names.empty()){
                names += ", ";
            }
            names += "key " + std::to_string(static_cast<int>(key));
        }
    }
    return names;
}

//  The held gamepad buttons, as button names. Empty if none.
std::string gamepad_held_names(const GamepadInputState& state){
    if (state.controller_state.buttons == NintendoSwitch::BUTTON_NONE){
        return "";
    }
    return button_to_string(state.controller_state.buttons);
}


std::vector<AgentProgramInfo> read_program_lists(){
    std::vector<AgentProgramInfo> ret;
    for (const std::unique_ptr<PanelListDescriptor>& list : make_all_panel_lists()){
        std::string section;
        for (const PanelEntry& entry : list->make_panels()){
            const PanelDescriptor* descriptor = entry.descriptor.get();
            if (descriptor == nullptr){
                section = heading_text(entry.display_name);
                continue;
            }
            //  Settings panels can't be started, so they are not programs.
            if (dynamic_cast<const OptionsPanelDescriptor*>(descriptor) != nullptr){
                continue;
            }
            AgentProgramInfo info;
            info.identifier = descriptor->identifier();
            info.display_name = descriptor->display_name();
            info.category = descriptor->category();
            info.section = section;
            ret.emplace_back(std::move(info));
        }
    }
    return ret;
}

//  The tracked program that is open, with its tracker id, or nothing.
std::optional<std::pair<uint64_t, ProgramTrackingState>> open_tracked_program(){
    return ProgramTracker::instance().open_program_state();
}

//  "control" (ProgramTracker::start_program() or stop_program() on
//  "program_id", with the program's answer in its argument), if it is still
//  the open program.
void control_program(
    uint64_t program_id,
    const std::function<std::string(std::string* program_error)>& control
){
    std::optional<std::pair<uint64_t, ProgramTrackingState>> program = open_tracked_program();
    if (!program || program->first != program_id){
        throw AgentToolError(PROGRAM_CHANGED_ERROR);
    }
    std::string program_error;
    std::string error = control(&program_error);
    if (!error.empty()){
        //  It is no longer tracked, or is being destroyed: its panel closed.
        throw AgentToolError(PROGRAM_CHANGED_ERROR);
    }
    if (!program_error.empty()){
        throw AgentToolError(program_error);
    }
}


//  The console of "program_id", if it is still the open program.
uint64_t open_program_console(uint64_t program_id){
    std::optional<std::pair<uint64_t, ProgramTrackingState>> program = open_tracked_program();
    if (!program || program->first != program_id){
        throw AgentToolError(PROGRAM_CHANGED_ERROR);
    }
    const std::vector<uint64_t>& consoles = program->second.console_ids;
    const std::string name = program_name(program->second.program_name);
    if (consoles.empty()){
        throw AgentToolError(name + " has no console; open a program that runs on a Switch");
    }
    if (consoles.size() > 1){
        throw AgentToolError(
            name + " uses " + std::to_string(consoles.size()) + " consoles; "
            "the agent API's console tools only work with single-console programs"
        );
    }
    return consoles[0];
}

//  Runs "function" on the console of the open program "program_id", on
//  this thread, through ProgramTracker::run_on_console(): without the
//  tracker's lock, while the console is kept. Its Cancellable is cancelled
//  if the console is being removed (e.g. its panel closes): pass it to
//  controller commands, so they don't hold that up.
void run_on_open_console(uint64_t program_id, const std::function<void(TrackableConsole&, Cancellable&)>& function){
    uint64_t console = open_program_console(program_id);
    std::string error = ProgramTracker::instance().run_on_console(console, function);
    if (!error.empty()){
        //  It is no longer tracked, or is being closed.
        throw AgentToolError(PROGRAM_CHANGED_ERROR);
    }
}

//  Runs "function" on the console's controller, through its session (as the
//  Discord bot's button commands do), so it must only queue commands.
void run_on_controller(TrackableConsole& console, const std::function<void(AbstractController&)>& function){
    if (console.controllers() == 0){
        throw AgentToolError("the program's console has no controller; ask the user to choose one in the program's panel or set the default console in Global Settings' Agent API group");
    }
    bool ran = false;
    std::string error = console.controller(0).try_run<AbstractController>([&](AbstractController& controller){
        ran = true;
        function(controller);
    });
    if (!error.empty()){
        throw AgentToolError(
            "the controller didn't take it: \"" + error + "\". "
            "switch_status shows the controller's state; if it isn't ready, ask the user to check it in the program's panel"
        );
    }
    if (!ran){
        throw AgentToolError("controller input is turned off in the program's panel; ask the user to turn it on");
    }
}

}



ProgramBackend::ProgramBackend(std::string output_folder)
    : m_programs(read_program_lists())
    , m_output_folder(std::move(output_folder))
{
    ProgramTracker::instance().add_state_listener(*this);
}
ProgramBackend::~ProgramBackend(){
    ProgramTracker::instance().remove_state_listener(*this);
}

std::vector<AgentProgramInfo> ProgramBackend::list_programs() const{
    return m_programs;
}

void ProgramBackend::open_program(const std::string& identifier){
    JsonValue default_console = GlobalSettings::instance().AGENT_SERVICE->default_console();
    std::string error = ProgramTracker::instance().open_program(identifier, OPEN_PROGRAM_TIMEOUT, default_console);
    if (!error.empty()){
        throw AgentToolError(error);
    }
}

std::optional<AgentProgramStatus> ProgramBackend::program_status() const{
    std::optional<std::pair<uint64_t, ProgramTrackingState>> tracked = open_tracked_program();
    if (!tracked){
        return std::nullopt;
    }
    const ProgramTrackingState& program = tracked->second;
    return AgentProgramStatus{
        program.program_name, program.state, program.stats, program.last_state_change, program.last_stop,
        tracked->first
    };
}

//  Not on the GUI thread: like the Discord bot's start and stop commands,
//  these call the program session, which is thread-safe and tells the panel
//  (on the GUI thread) about the state change. The program checks its state
//  again, under its own lock.
void ProgramBackend::start_program(uint64_t program_id, const PreStartCheck& check){
    control_program(program_id, [&](std::string* program_error){
        return ProgramTracker::instance().start_program(program_id, program_error, check);
    });
}
void ProgramBackend::stop_program(uint64_t program_id){
    control_program(program_id, [&](std::string* program_error){
        return ProgramTracker::instance().stop_program(program_id, program_error);
    });
}

StateChangeSignal& ProgramBackend::program_state_changes(){
    return m_state_changes;
}
//  On the thread that changed the state, with that program's lock held: for
//  a start, before its run begins (see AgentInputControl).
void ProgramBackend::on_program_state_changed(){
    m_input_control.on_program_state_changed();
    m_state_changes.notify();
}

AgentProgramOptions ProgramBackend::get_options() const{
    AgentProgramOptions ret;
    std::string error = ProgramTracker::instance().get_options(ret.identifier, ret.options, OPTIONS_TIMEOUT);
    if (!error.empty()){
        throw AgentToolError(error);
    }
    return ret;
}

AgentProgramOptions ProgramBackend::set_options(const std::string& identifier, const JsonObject& changes){
    AgentProgramOptions ret;
    std::vector<std::string> errors;
    std::string error = ProgramTracker::instance().set_options(
        identifier, changes, errors,
        ret.identifier, ret.options,
        OPTIONS_TIMEOUT
    );
    if (!error.empty()){
        throw AgentToolError(error);
    }
    if (!errors.empty()){
        throw rejected_options_error(errors);
    }
    return ret;
}

std::string ProgramBackend::program_output_folder(){
    return Filesystem::current_path().string_slash_normalized() + "/";
}

std::optional<std::string> ProgramBackend::read_output_file(const std::string& file_name) const{
    //  The tools check the name; a plain name is all this may ever read.
    if (file_name.empty() || Filesystem::Path(file_name).filename().string() != file_name){
        throw AgentToolError("\"" + file_name + "\" isn't a plain file name.");
    }
    const Filesystem::Path path(m_output_folder + file_name);
    if (!Filesystem::exists(path)){
        return std::nullopt;
    }
    const std::string where = "\"" + file_name + "\" in SerialPrograms' output folder";
    //  is_regular_file() follows symbolic links: a link here to a file
    //  elsewhere is read, but only someone who can write to the output
    //  folder can make one.
    if (!Filesystem::is_regular_file(path)){
        throw AgentToolError(where + " isn't a file; ask the user to check it, or use another name");
    }
    FileIO file(path, FileMode::READ | FileMode::BINARY);
    if (!file.is_open()){
        throw AgentToolError(where + " can't be opened; ask the user to check it");
    }

    //  Reads at most one byte past the limit, however large the file is.
    std::string text;
    char buffer[64 * 1024];
    while (text.size() <= MAX_OUTPUT_FILE_BYTES){
        size_t bytes = file.read(buffer, std::min(sizeof(buffer), MAX_OUTPUT_FILE_BYTES + 1 - text.size()));
        if (bytes == 0){
            break;
        }
        text.append(buffer, bytes);
    }
    if (text.size() > MAX_OUTPUT_FILE_BYTES){
        throw AgentToolError(
            where + " is larger than " + std::to_string(MAX_OUTPUT_FILE_BYTES / (1024 * 1024)) +
            " MB, which no catalogue is; ask the user to check it, or use another name"
        );
    }
    return text;
}


//  The video session's latest frame, as the Discord bot's screenshot command
//  takes it, on this thread (the video session is thread-safe).
std::shared_ptr<const ImageRGB32> ProgramBackend::console_frame(uint64_t program_id){
    std::shared_ptr<const ImageRGB32> frame;
    run_on_open_console(program_id, [&](TrackableConsole& console, Cancellable&){
        frame = console.video_feed().snapshot().frame;
    });
    if (!frame || frame->width() == 0 || frame->height() == 0){
        throw AgentToolError("there is no video; ask the user to select the capture card in the program's panel or set the default console in Global Settings' Agent API group");
    }
    return frame;
}

AgentControllerStatus ProgramBackend::controller_status(uint64_t program_id){
    AgentControllerStatus status;
    try{
        run_on_open_console(program_id, [&](TrackableConsole& console, Cancellable&){
            run_on_controller(console, [&](AbstractController& controller){
                status.ready = controller.is_ready();
                status.name = controller.name();
            });
        });
    }catch (const AgentToolError& e){
        status.error = e.what();
    }
    if (status.error.empty() && !status.ready){
        status.error = "the controller isn't ready (e.g. not connected); ask the user to check it in the program's panel";
    }
    return status;
}

//  The keyboard, the Discord bot and this queue commands on the controller
//  from their own threads; its issue lock orders them. Each press is one
//  queued command, so this holds that lock only to queue it, and the user's
//  keyboard input always gets through (it replaces what is queued).
bool ProgramBackend::press(uint64_t program_id, const InputStep& step, const ControllerGuard& guard){
    bool queued = false;
    run_on_open_console(program_id, [&](TrackableConsole& console, Cancellable& cancellable){
        queued = guard([&]{
            run_on_controller(console, [&](AbstractController& controller){
                controller.cast_with_exception<NintendoSwitch::ProController>().issue_full_controller_state(
                    &cancellable, true, Milliseconds(step.hold_ms),
                    step.pressed.buttons, step.pressed.dpad,
                    step.left_stick.value_or(JoystickPosition()),
                    step.right_stick.value_or(JoystickPosition())
                );
            });
        });
    });
    return queued;
}

bool ProgramBackend::release_controller(uint64_t program_id, const ControllerGuard& guard){
    bool released = false;
    run_on_open_console(program_id, [&](TrackableConsole& console, Cancellable&){
        released = guard([&]{
            run_on_controller(console, [](AbstractController& controller){
                controller.cancel_all_commands();
            });
        });
    });
    return released;
}

std::string ProgramBackend::read_text(const ImageViewRGB32& image, Language language, TextLayout layout){
    OCR::PageSegMode mode = OCR::PageSegMode::SINGLE_BLOCK;
    switch (layout){
    case TextLayout::BLOCK:
        break;
    case TextLayout::LINE:
        mode = OCR::PageSegMode::SINGLE_LINE;
        break;
    case TextLayout::WORD:
        mode = OCR::PageSegMode::SINGLE_WORD;
        break;
    }
    try{
        if (!OCR::ocr_language_available(language)){
            throw AgentToolError(
                "the OCR data for language '" + language_data(language).code + "' isn't installed; "
                "ask the user to download it in SerialPrograms' Settings (resource downloads)"
            );
        }
        return OCR::ocr_read(language, image, mode);
    }catch (const Exception& e){
        throw AgentToolError("OCR failed: " + e.message());
    }
}

//  The app's log, as its log window shows it: the log users attach to
//  error reports, so it isn't meant to hold secrets (the agent API never
//  logs its token).
std::vector<std::string> ProgramBackend::recent_log_lines(size_t count){
    std::vector<std::string> ret;
    for (LogLine& line : global_last_log_history().get_recent(count)){
        ret.emplace_back(std::move(line.text));
    }
    return ret;
}

AgentInputControl& ProgramBackend::input_control(){
    return m_input_control;
}

void ProgramBackend::UserInputObserver::run_controller_input(ControllerInputState& state){
    const KeyboardInputState* keyboard = dynamic_cast<const KeyboardInputState*>(&state);
    bool holding = false;
    AgentInputSource source = AgentInputSource::UNKNOWN;
    std::string held_names;
    if (keyboard != nullptr){
        source = AgentInputSource::KEYBOARD;
        held_names = keyboard_held_names(*keyboard);
        if (keyboard_state_has_controller_key(*keyboard)){
            //  A real controller key is held: the user is using the
            //  controller.
            holding = true;
            m_control.on_user_input(false);
        }else if (!keyboard->keys().empty()){
            //  Only window-switch modifiers (Alt, Ctrl, Win) are held: the
            //  user is switching windows, not using the controller. Clear
            //  the holding state without starting the USER_CONTROL_TIMEOUT
            //  window.
            holding = false;
            m_control.clear_user_holding();
        }else{
            //  All keys released: the user let go.
            holding = false;
            m_control.on_user_input(true);
        }
    }else{
        //  Not a keyboard state (gamepad, etc.): use the default logic.
        source = AgentInputSource::GAMEPAD;
        const GamepadInputState* gamepad = dynamic_cast<const GamepadInputState*>(&state);
        if (gamepad != nullptr){
            held_names = gamepad_held_names(*gamepad);
        }
        holding = !state.is_neutral();
        m_control.on_user_input(state.is_neutral());
    }

    //  Part E: log the holding transition (start/end) at DEBUG level, with
    //  the source and held key/button names. No secrets are included.
    if (holding != m_was_holding){
        std::string message = holding
            ? "User input holding started (source=" + agent_input_source_name(source) + ")"
            : "User input holding ended (source=" + agent_input_source_name(source) + ")";
        if (!held_names.empty()){
            message += ", held=" + held_names;
        }
        global_logger_tagged().log(message, LogLevel::Debug);
        m_was_holding = holding;
    }
}



}
}
