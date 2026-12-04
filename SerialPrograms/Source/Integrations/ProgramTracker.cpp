/*  Panel Tracker
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <exception>
#include <memory>
#include "Common/Cpp/CancellableScope.h"
#include "Common/Cpp/Exceptions.h"
#include "Common/Cpp/Json/JsonObject.h"
#include "Common/Cpp/Json/JsonValue.h"
#include "Common/Cpp/ScopeExit.h"
#include "CommonFramework/Logging/Logger.h"
#include "CommonFramework/ImageTypes/ImageRGB32.h"
#include "CommonFramework/VideoPipeline/VideoFeed.h"
#include "Controllers/ControllerSession.h"
#include "ProgramTracker.h"

//#include <iostream>
//using std::cout;
//using std::endl;

namespace PokemonAutomation{

using namespace std::chrono_literals;


ProgramTracker& ProgramTracker::instance(){
    static ProgramTracker obj;
    return obj;
}



struct ProgramTracker::ProgramData{
    size_t system_count;
    TrackableProgram& program;
    std::vector<uint64_t> console_ids;
    bool controllable = false;
    size_t users = 0;   //  start_program()/stop_program() calls using it without m_lock

    ProgramData(size_t p_system_count, TrackableProgram& p_program)
        : system_count(p_system_count)
        , program(p_program)
    {}
};


ProgramTrackingState ProgramTracker::tracking_state(const ProgramData& data){
    return ProgramTrackingState{
        data.program.identifier(),
        data.console_ids,
        data.program.last_state_change(),
        data.program.current_state(),
        data.program.current_stats(),
        data.program.last_stop(),
        data.controllable
    };
}
std::map<uint64_t, ProgramTrackingState> ProgramTracker::all_programs(){
    std::lock_guard<Mutex> lg(m_lock);
    std::map<uint64_t, ProgramTrackingState> info;
    for (const auto& item : m_programs){
        info[item.first] = tracking_state(*item.second);
    }
    return info;
}

std::pair<uint64_t, ProgramTracker::ProgramData*> ProgramTracker::find_open_program(){
    for (auto iter = m_programs.rbegin(); iter != m_programs.rend(); ++iter){
        if (iter->second->controllable){
            return {iter->first, iter->second.get()};
        }
    }
    return {0, nullptr};
}
std::optional<std::pair<uint64_t, ProgramTrackingState>> ProgramTracker::open_program_state(){
    std::lock_guard<Mutex> lg(m_lock);
    std::pair<uint64_t, ProgramData*> program = find_open_program();
    if (program.second == nullptr){
        return std::nullopt;
    }
    return std::make_pair(program.first, tracking_state(*program.second));
}

std::string ProgramTracker::make_header(const std::string& function_name, uint64_t id){
    if (id == (uint64_t)-1){
        return function_name + "()";
    }
    return function_name + "(ID = " + std::to_string(id) + ")";
}
ProgramTracker::ProgramData* ProgramTracker::get_program(
    std::string& error,
    const std::string& header,
    uint64_t program_id
){
    auto iter = m_programs.end();
    if (m_programs.empty()){
        error = header + ": No programs found.";
        global_logger_tagged().log("ProgramTracker::" + error, COLOR_RED);
        return nullptr;
    }else if (program_id != (uint64_t)-1){
        iter = m_programs.find(program_id);
    }else if (m_programs.size() == 1){
        iter = m_programs.begin();
    }else{
        error = header + ": Multiple programs found. Please specify an ID.";
        global_logger_tagged().log("ProgramTracker::" + error, COLOR_RED);
        return nullptr;
    }
    if (iter == m_programs.end()){
        error = header + ": ID not found.";
        global_logger_tagged().log("ProgramTracker::" + error, COLOR_RED);
        return nullptr;
    }

    return iter->second.get();
}
TrackableConsole* ProgramTracker::get_console(
    std::string& error,
    const std::string& header,
    uint64_t console_id
){
    auto iter = m_consoles.end();
    if (m_consoles.empty()){
        error = header + ": No consoles found.";
        global_logger_tagged().log("ProgramTracker::" + error, COLOR_RED);
        return nullptr;
    }else if (console_id != (uint64_t)-1){
        iter = m_consoles.find(console_id);
    }else if (m_consoles.size() == 1){
        iter = m_consoles.begin();
    }else{
        error = header + ": Multiple consoles found. Please specify an ID.";
        global_logger_tagged().log("ProgramTracker::" + error, COLOR_RED);
        return nullptr;
    }
    if (iter == m_consoles.end()){
        error = header + ": ID not found.";
        global_logger_tagged().log("ProgramTracker::" + error, COLOR_RED);
        return nullptr;
    }

    return iter->second.first;
}
ControllerSession* ProgramTracker::get_controller(
    std::string& error,
    const std::string& header,
    uint64_t console_id,
    uint64_t controller_index
){
    TrackableConsole* console = get_console(error, header, console_id);
    if (console == nullptr){
        return nullptr;
    }
    if (controller_index >= console->controllers()){
        error = "reset_serial(" + std::to_string(console_id) + ") - Index out of bounds.";
        global_logger_tagged().log("ProgramTracker::" + error, COLOR_RED);
        return nullptr;
    }
    return &console->controller(controller_index);
}

std::string ProgramTracker::grab_screenshot(uint64_t console_id, std::shared_ptr<const ImageRGB32>& image){
    std::string header = make_header("grab_screenshot", console_id);
    std::lock_guard<Mutex> lg(m_lock);
    std::string error;
    TrackableConsole* console = get_console(error, header, console_id);
    if (console == nullptr){
        return error;
    }
    VideoSnapshot snapshot = console->video_feed().snapshot();
    image = std::move(snapshot.frame);
    return "";
}
std::string ProgramTracker::reset_camera(uint64_t console_id){
    std::string header = make_header("reset_camera", console_id);
    std::lock_guard<Mutex> lg(m_lock);
    std::string error;
    TrackableConsole* console = get_console(error, header, console_id);
    if (console == nullptr){
        return error;
    }
    console->video_feed().reset();
    return "";
}
std::string ProgramTracker::reset_controller(uint64_t console_id, uint64_t controller_index){
    std::string header = make_header("reset_controller", console_id);
    std::lock_guard<Mutex> lg(m_lock);
    std::string error;
    ControllerSession* controller = get_controller(error, header, console_id, controller_index);
    if (controller == nullptr){
        return error;
    }
    error = controller->reset(false);
    return error.empty() ? "Controller was reset." : error;
}
std::string ProgramTracker::start_program(uint64_t program_id, std::string* program_error, const PreStartCheck& check){
    return run_on_program("start_program", program_id, program_error, [&](TrackableProgram& program){
        return program.async_start(check);
    });
}
std::string ProgramTracker::stop_program(uint64_t program_id, std::string* program_error){
    return run_on_program("stop_program", program_id, program_error, [](TrackableProgram& program){
        return program.async_stop();
    });
}
std::string ProgramTracker::run_on_program(
    const char* function_name, uint64_t program_id, std::string* program_error,
    const std::function<std::string(TrackableProgram&)>& action
){
    std::string header = make_header(function_name, program_id);
    ProgramData* data;
    {
        std::lock_guard<Mutex> lg(m_lock);
        std::string error;
        data = get_program(error, header, program_id);
        if (data == nullptr){
            return error;
        }
        if (!data->controllable){
            error = header + ": The program is being opened or closed. Try again.";
            global_logger_tagged().log("ProgramTracker::" + error, COLOR_RED);
            return error;
        }
        data->users++;
    }
    ScopeExit release([this, data]{
        {
            std::lock_guard<Mutex> lg(m_lock);
            data->users--;
        }
        m_users_cv.notify_all();
    });

    //  Without m_lock: stopping waits for the program's run to end, and the
    //  tracker must stay usable meanwhile (status reads, the GUI thread
    //  closing a panel, ...). "users" keeps the program tracked until then.
    std::string error = action(data->program);
    if (program_error != nullptr){
        *program_error = std::move(error);
    }
    return "";
}
std::string ProgramTracker::run_on_console(uint64_t console_id, const std::function<void(TrackableConsole&, Cancellable&)>& function){
    std::string header = make_header("run_on_console", console_id);
    CancellableHolder<CancellableScope> scope;
    TrackableConsole* console;
    std::multimap<uint64_t, Cancellable*>::iterator run;
    {
        std::lock_guard<Mutex> lg(m_lock);
        std::string error;
        console = get_console(error, header, console_id);
        if (console == nullptr){
            return error;
        }
        //  Until this entry is gone, remove_console() waits: the console
        //  stays alive.
        run = m_console_runs.emplace(console_id, &scope);
    }
    ScopeExit release([&]{
        {
            std::lock_guard<Mutex> lg(m_lock);
            m_console_runs.erase(run);
        }
        m_users_cv.notify_all();
    });

    //  Without m_lock: "function" may queue controller commands, and the
    //  tracker must stay usable meanwhile.
    function(*console, scope);
    return "";
}



//  One run_on_gui_thread() call. Guarded by m_lock.
struct ProgramTracker::GuiTask{
    bool started = false;       //  The GUI thread has begun running the task.
    bool abandoned = false;     //  The caller stopped waiting before it began.
    bool done = false;
    std::string error;
};

const std::string NESTED_EVENT_LOOP_ERROR =
    "a modal dialog box or other nested event loop is open in SerialPrograms; ask the user to close it, then try again";

const std::string NO_OPEN_PROGRAM_ERROR = "no program is open; open one with open_program";

const std::string OPEN_PROGRAM_CHANGED_ERROR =
    "the open program changed meanwhile (the user closed it or opened another); call program_status, then try again";

std::string program_busy_error(const std::string& identifier, ProgramState state){
    switch (state){
    case ProgramState::RUNNING:
        return "program '" + identifier + "' is running; stop it first";
    case ProgramState::STOPPING:
        return "program '" + identifier + "' is stopping; wait until it has stopped";
    default:
        return "";
    }
}


std::string ProgramTracker::first_program_busy_error(){
    for (const auto& item : m_programs){
        const TrackableProgram& program = item.second->program;
        std::string error = program_busy_error(program.identifier(), program.current_state());
        if (!error.empty()){
            return error;
        }
    }
    return "";
}

std::string ProgramTracker::open_program(
    const std::string& identifier,
    std::chrono::milliseconds timeout,
    const JsonValue& default_console
){
    std::string header = "open_program(" + identifier + ")";
    std::string error = wait_for_open_program(identifier, timeout, default_console);
    if (error.empty()){
        global_logger_tagged().log("ProgramTracker::" + header, COLOR_BLUE);
    }else{
        global_logger_tagged().log("ProgramTracker::" + header + ": " + error, COLOR_RED);
    }
    return error;
}
std::string ProgramTracker::wait_for_open_program(
    const std::string& identifier,
    std::chrono::milliseconds timeout,
    const JsonValue& default_console
){
    //  JsonValue can't be copied, and the GUI task may outlive this call.
    std::shared_ptr<const JsonValue> console = std::make_shared<const JsonValue>(default_console.clone());
    GuiTaskText text{
        .function = "open_program",
        .cant = "programs can't be opened",
        .not_done = "program '" + identifier + "' was not opened",
        .doing = "opening program '" + identifier + "'",
        .check = "check with program_status whether it opened",
    };
    return run_on_gui_thread(
        text,
        [this]{
            return first_program_busy_error();
        },
        [this, identifier, console](TrackableProgramList& program_list){
            {
                std::lock_guard<Mutex> lg(m_lock);
                std::string error = first_program_busy_error();
                if (!error.empty()){
                    return error;
                }
            }
            //  Without m_lock: opening and closing panels adds and removes
            //  programs.
            std::string error = program_list.open_program(identifier);
            if (error.empty()){
                fill_open_console(identifier, *console);
            }
            return error;
        },
        timeout
    );
}

void ProgramTracker::fill_open_console(const std::string& identifier, const JsonValue& default_console){
    TrackableProgram* program = nullptr;
    {
        std::lock_guard<Mutex> lg(m_lock);
        ProgramData* data = find_open_program().second;
        //  Only if it's the program that was just opened, not some other one.
        if (data != nullptr && data->program.identifier() == identifier){
            program = &data->program;
        }
    }
    if (program == nullptr){
        return;
    }
    //  Without m_lock, and on the GUI thread where the program's panel is only
    //  built and closed: filling in settings runs their listeners, which
    //  shouldn't run under the tracker's lock.
    program->fill_empty_console(default_console);
}

std::string ProgramTracker::run_on_gui_thread(
    const GuiTaskText& text,
    const std::function<std::string()>& precheck,
    std::function<std::string(TrackableProgramList& program_list)> task,
    std::chrono::milliseconds timeout
){
    std::shared_ptr<GuiTask> request = std::make_shared<GuiTask>();

    std::unique_lock<Mutex> lg(m_lock);
    if (m_program_list == nullptr){
        return text.cant + " now: the program list isn't shown (SerialPrograms is starting or closing)";
    }
    if (std::this_thread::get_id() == m_gui_thread){
        //  Waiting here would hold up the GUI thread, which runs the task.
        return text.function + "() can't be called on the GUI thread";
    }
    if (precheck){
        std::string error = precheck();
        if (!error.empty()){
            return error;
        }
    }

    //  m_lock keeps the program list alive while this posts to it:
    //  set_program_list() takes the lock.
    m_program_list->post_to_gui_thread([this, request, task = std::move(task), text_doing = text.doing]{
        TrackableProgramList* program_list;
        {
            std::lock_guard<Mutex> lg(m_lock);
            if (request->abandoned){
                return;
            }
            request->started = true;
            program_list = m_program_list;
        }
        std::string error;
        if (program_list == nullptr){
            error = "SerialPrograms is closing";
        }else{
            //  The program list can't go away while the task runs: it is
            //  only removed on this (the GUI) thread. Nothing may throw
            //  into Qt's event loop.
            try{
                error = task(*program_list);
            }catch (const Exception& e){
                error = "SerialPrograms failed while " + text_doing + ": " + e.message();
            }catch (const std::exception& e){
                error = "SerialPrograms failed while " + text_doing + ": " + e.what();
            }catch (...){
                error = "SerialPrograms failed while " + text_doing;
            }
        }
        {
            std::lock_guard<Mutex> lg(m_lock);
            request->done = true;
            request->error = std::move(error);
        }
        m_gui_task_cv.notify_all();
    });
    m_gui_task_cv.wait_for(lg, timeout, [&]{
        return request->done || m_program_list == nullptr;
    });

    if (request->done){
        return request->error;
    }
    std::string waited = std::to_string(std::chrono::duration_cast<std::chrono::seconds>(timeout).count()) + " s";
    if (request->started){
        return "SerialPrograms hasn't finished " + text.doing + " after " + waited + "; " + text.check;
    }
    request->abandoned = true;
    if (m_program_list == nullptr){
        return "SerialPrograms is closing; " + text.not_done;
    }
    //  The GUI thread didn't get to the request: it is held up, most likely
    //  by a nested event loop that doesn't run queued calls.
    return text.not_done + " within " + waited + ": " + NESTED_EVENT_LOOP_ERROR;
}

//  What an options task on the GUI thread gives back. Shared with the task,
//  which may outlive the call that posted it. Written before the task is
//  marked done, under the tracker's lock, so the caller can read it after.
struct ProgramTracker::OptionsResult{
    std::string identifier;
    JsonValue options;
    std::vector<std::string> errors;
};

std::string ProgramTracker::with_open_program_options(
    TrackableProgramList& program_list,
    const std::string& not_done,
    OptionsResult& result,
    const std::function<std::string(TrackableProgram& program)>& change
){
    //  Code on the stack may be using the options, or be about to change
    //  them (e.g. a "Restore Defaults" confirmation box, or an option's own
    //  dialog box).
    if (program_list.in_nested_event_loop()){
        return not_done + ": " + NESTED_EVENT_LOOP_ERROR;
    }
    TrackableProgram* program = nullptr;
    {
        std::lock_guard<Mutex> lg(m_lock);
        ProgramData* data = find_open_program().second;
        if (data != nullptr){
            program = &data->program;
        }
    }
    if (program == nullptr){
        return NO_OPEN_PROGRAM_ERROR;
    }
    //  Without m_lock: changing options runs their listeners, which
    //  shouldn't run under the tracker's lock. The program stays
    //  controllable meanwhile, so fully built: its panel is only built and
    //  closed on this (the GUI) thread.
    if (change){
        std::string error = change(*program);
        if (!error.empty() || !result.errors.empty()){
            return error;
        }
    }
    result.identifier = program->identifier();
    result.options = program->current_options();
    return "";
}


std::string ProgramTracker::get_options(std::string& identifier, JsonValue& options, std::chrono::milliseconds timeout){
    std::shared_ptr<OptionsResult> result = std::make_shared<OptionsResult>();
    std::string error = run_on_gui_thread(
        GuiTaskText{
            .function = "get_options",
            .cant = "options can't be read",
            .not_done = "the options were not read",
            .doing = "reading the options",
            .check = "try again",
        },
        nullptr,
        [this, result](TrackableProgramList& program_list){
            return with_open_program_options(program_list, "the options were not read", *result, nullptr);
        },
        timeout
    );
    if (error.empty()){
        identifier = std::move(result->identifier);
        options = std::move(result->options);
    }
    return error;
}

std::string ProgramTracker::set_options(
    const std::string& open_identifier,
    const JsonObject& changes,
    std::vector<std::string>& errors,
    std::string& identifier, JsonValue& options,
    std::chrono::milliseconds timeout
){
    std::string names;
    for (const auto& item : changes){
        names += names.empty() ? item.first : ", " + item.first;
    }
    std::string header = "set_options(" + names + ")";
    std::string error = wait_for_set_options(open_identifier, changes, errors, identifier, options, timeout);
    if (!error.empty()){
        global_logger_tagged().log("ProgramTracker::" + header + ": " + error, COLOR_RED);
    }else if (!errors.empty()){
        std::string rejected;
        for (const std::string& item : errors){
            rejected += "; " + item;
        }
        global_logger_tagged().log("ProgramTracker::" + header + ": nothing changed" + rejected, COLOR_RED);
    }else{
        global_logger_tagged().log("ProgramTracker::" + header, COLOR_BLUE);
    }
    return error;
}
std::string ProgramTracker::wait_for_set_options(
    const std::string& open_identifier,
    const JsonObject& changes,
    std::vector<std::string>& errors,
    std::string& identifier, JsonValue& options,
    std::chrono::milliseconds timeout
){
    std::shared_ptr<const JsonObject> task_changes = std::make_shared<const JsonObject>(changes.clone());
    std::shared_ptr<OptionsResult> result = std::make_shared<OptionsResult>();
    std::string error = run_on_gui_thread(
        GuiTaskText{
            .function = "set_options",
            .cant = "options can't be changed",
            .not_done = "the options were not changed",
            .doing = "changing the options",
            .check = "check with get_options whether they changed",
        },
        nullptr,
        [this, open_identifier, task_changes, result](TrackableProgramList& program_list){
            return with_open_program_options(
                program_list, "the options were not changed", *result,
                [&](TrackableProgram& program){
                    if (program.identifier() != open_identifier){
                        return OPEN_PROGRAM_CHANGED_ERROR;
                    }
                    return program.set_options(*task_changes, result->errors);
                }
            );
        },
        timeout
    );
    if (error.empty()){
        errors = std::move(result->errors);
        identifier = std::move(result->identifier);
        options = std::move(result->options);
    }
    return error;
}

void ProgramTracker::set_program_list(TrackableProgramList* program_list){
    {
        std::lock_guard<Mutex> lg(m_lock);
        m_program_list = program_list;
        m_gui_thread = program_list == nullptr ? std::thread::id() : std::this_thread::get_id();
    }
    m_gui_task_cv.notify_all();
}


void ProgramTracker::add_state_listener(StateListener& listener){
    m_state_listeners.add(listener);
}
void ProgramTracker::remove_state_listener(StateListener& listener){
    m_state_listeners.remove(listener);
}
void ProgramTracker::on_state_changed(){
    m_state_listeners.run_method(&StateListener::on_program_state_changed);
}


std::string ProgramTracker::run_controller_command(
    uint64_t console_id, uint64_t controller_index,
    Milliseconds duration,
    const char* command
){
    std::string header = make_header("controller_command", console_id);

    std::lock_guard<Mutex> lg(m_lock);

    std::string error;
    ControllerSession* controller = get_controller(error, header, console_id, controller_index);
    if (controller == nullptr){
        return error;
    }

    try{
        error = controller->try_run<AbstractController>(
            [=](AbstractController& controller){
                controller.run_string_command(duration, command);
            }
        );
    }catch (Exception& e){
        e.log(global_logger_tagged());
        error = e.to_str();
    }
    if (error.empty()){
        global_logger_tagged().log("ProgramTracker::" + header, COLOR_BLUE);
        return "";
    }else{
        global_logger_tagged().log("ProgramTracker::" + header + ": " + error, COLOR_RED);
        return error;
    }
}





uint64_t ProgramTracker::add_program(TrackableProgram& program){
    program.add_state_listener(*this);
    std::lock_guard<Mutex> lg(m_lock);
    m_program_instance_counter++;
    m_programs.emplace(
        m_program_instance_counter,
        std::unique_ptr<ProgramData>(new ProgramData(0, program))
    );
    return m_program_instance_counter;
}
bool ProgramTracker::set_controllable(uint64_t program_id, bool controllable){
    std::unique_lock<Mutex> lg(m_lock);
    auto iter = m_programs.find(program_id);
    if (iter == m_programs.end()){
        return false;
    }
    bool was_controllable = iter->second->controllable;
    iter->second->controllable = controllable;
    if (!controllable){
        m_users_cv.wait(lg, [&]{
            return iter->second->users == 0;
        });
    }
    return was_controllable;
}
void ProgramTracker::remove_program(uint64_t program_id){
    TrackableProgram* program;
    {
        std::unique_lock<Mutex> lg(m_lock);
        auto iter = m_programs.find(program_id);
        if (iter == m_programs.end()){
            return;
        }
        //  Wait for a start or stop that is using it (see run_on_program()).
        m_users_cv.wait(lg, [&]{
            return iter->second->users == 0;
        });
        program = &iter->second->program;
        m_programs.erase(iter);
    }
    program->remove_state_listener(*this);
}
uint64_t ProgramTracker::add_console(uint64_t program_id, TrackableConsole& console){
    std::lock_guard<Mutex> lg(m_lock);
    m_console_instance_counter++;
    m_consoles.emplace(
        std::piecewise_construct,
        std::forward_as_tuple(m_console_instance_counter),
        std::forward_as_tuple(&console, program_id)
    );
    auto iter = m_programs.find(program_id);
    if (iter != m_programs.end()){
        iter->second->console_ids.emplace_back(m_console_instance_counter);
    }
    return m_console_instance_counter;
}
void ProgramTracker::remove_console(uint64_t console_id){
    std::unique_lock<Mutex> lg(m_lock);
    auto iter0 = m_consoles.find(console_id);
    if (iter0 == m_consoles.end()){
        return;
    }
    uint64_t program_id = iter0->second.second;
    m_consoles.erase(iter0);    //  no new run_on_console() calls on it
    auto iter1 = m_programs.find(program_id);
    if (iter1 != m_programs.end()){
        std::vector<uint64_t>& consoles = iter1->second->console_ids;
        for (auto iter = consoles.begin(); iter != consoles.end(); ++iter){
            if (*iter == console_id){
                consoles.erase(iter);
                break;
            }
        }
    }

    //  Stop the run_on_console() calls on it, and wait for them: the
    //  console is destroyed after this returns.
    //
    //  cancel() runs the Cancellable's listeners with m_lock held: here, a
    //  controller command waiting in PABotBase2's CommandQueueManager, whose
    //  listener takes that queue's lock to wake it. That is safe: the order is
    //  always m_lock, then the Cancellable's spinlock, then the queue's lock,
    //  and nothing holding the queue's lock or the Cancellable's spinlock takes
    //  m_lock.
    auto runs = m_console_runs.equal_range(console_id);
    for (auto iter = runs.first; iter != runs.second; ++iter){
        iter->second->cancel(nullptr);
    }
    m_users_cv.wait(lg, [&]{
        return m_console_runs.count(console_id) == 0;
    });
}
std::optional<uint64_t> ProgramTracker::add_console(std::optional<uint64_t> program_id, TrackableConsole& console){
    if (!program_id.has_value()){
        return std::nullopt;
    }
    return add_console(program_id.value(), console);
}
void ProgramTracker::remove_console(std::optional<uint64_t> console_id){
    if (console_id.has_value()){
        remove_console(console_id.value());
    }
}







}
