/*  Agent Server: Fake Backend
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The AgentBackend the tests run the agent service with (AgentServer_Tests.cpp):
 *  fake programs whose state the tests control, and counters of what the tools
 *  asked for. No GUI, console or capture card is involved.
 *
 *  Grow it alongside AgentBackend: each new backend method gets controllable
 *  fake state here, so the tests can assert on what the tools did.
 */

#ifndef PokemonAutomation_AgentServer_FakeBackend_H
#define PokemonAutomation_AgentServer_FakeBackend_H

#include <atomic>
#include <chrono>
#include <memory>
#include <functional>
#include <map>
#include <stdexcept>
#include <thread>
#include <vector>
#include "Common/Cpp/Concurrency/Mutex.h"
#include "Common/Cpp/Options/BatchOption.h"
#include "Common/Cpp/Options/BooleanCheckBoxOption.h"
#include "Common/Cpp/Options/ConfigOptionChanges.h"
#include "Common/Cpp/Options/EnumDropdownOption.h"
#include "Common/Cpp/Options/FloatingPointOption.h"
#include "Common/Cpp/Options/GroupOption.h"
#include "Common/Cpp/Options/SimpleIntegerOption.h"
#include "Common/Cpp/Options/StringOption.h"
#include "Common/Cpp/Options/TimeDurationOption.h"
#include "CommonFramework/ImageTypes/ImageRGB32.h"
#include "ControllerInput/ControllerInput.h"
#include "Integrations/ProgramTrackerInterfaces.h"
#include "VideoGames/PokemonLZA/Resources/PokemonLZA_TravelSpotNames.h"
#include "AgentServer_Backend.h"

namespace PokemonAutomation{
namespace AgentServer{


//  A fake program's options, and its whole validity check, as
//  ProgramInstance::check_validity() would make it.
class FakeOptions : public BatchOption{
public:
    using BatchOption::BatchOption;
    virtual std::string program_check_validity() const{
        return check_validity();
    }
};


//  The fake programs' options: real options, like some of Bench Sit's, and
//  a program-level validity rule, so set_options goes through the real
//  apply_option_changes().
class FakeProgramOptions : public FakeOptions{
public:
    FakeProgramOptions()
        : FakeOptions(LockMode::UNLOCK_WHILE_RUNNING)
        , WALK_DIRECTION(
            "Run Direction:",
            {
                {0, "forward", "Forward"},
                {1, "left", "Turn Left"},
                {2, "right", "Turn Right"},
            },
            LockMode::UNLOCK_WHILE_RUNNING,
            0
        )
        , WALK_FORWARD_DURATION("Run Forward Duration:", LockMode::UNLOCK_WHILE_RUNNING, "2000 ms")
        , PERIODIC_SAVE("Periodically Save:", LockMode::UNLOCK_WHILE_RUNNING, 100, 0, 1000)
        , SOUND_THRESHOLD("Shiny Sound Threshold:", LockMode::UNLOCK_WHILE_RUNNING, 0.9, 0.0, 1.0)
        , DAY_NIGHT_FILTER(
            "Run Forward Only During Day/Night:",
            LockMode::UNLOCK_WHILE_RUNNING,
            GroupOption::EnableMode::DEFAULT_DISABLED
        )
        , DAY_FILTER_MODE(
            "Time filter:",
            {
                {0, "day", "Day"},
                {1, "night", "Night"},
            },
            LockMode::UNLOCK_WHILE_RUNNING,
            0
        )
    {
        PA_ADD_OPTION(WALK_DIRECTION);
        PA_ADD_OPTION(WALK_FORWARD_DURATION);
        PA_ADD_OPTION(PERIODIC_SAVE);
        PA_ADD_OPTION(SOUND_THRESHOLD);
        PA_ADD_OPTION(DAY_NIGHT_FILTER);
        DAY_NIGHT_FILTER.add_option(DAY_FILTER_MODE, "FilterMode");
    }

    //  Like ProgramInstance::check_validity() in a program that adds a rule
    //  across options.
    virtual std::string program_check_validity() const override{
        std::string error = check_validity();
        if (!error.empty()){
            return error;
        }
        if (DAY_NIGHT_FILTER.enabled() && (Milliseconds)WALK_FORWARD_DURATION == Milliseconds::zero()){
            return "Run Forward Only During Day/Night needs a Run Forward Duration.";
        }
        return "";
    }

    IntegerEnumDropdownOption WALK_DIRECTION;
    MillisecondsOption WALK_FORWARD_DURATION;
    SimpleIntegerOption<uint32_t> PERIODIC_SAVE;
    FloatingPointOption SOUND_THRESHOLD;
    GroupOption DAY_NIGHT_FILTER;
    IntegerEnumDropdownOption DAY_FILTER_MODE;
};


//  The fake Fast Travel To program, and its options: a destination whose
//  choices are list_locations' slugs, like the real program's (which the
//  tests check), defaulting to the first.
inline const std::string FAKE_FAST_TRAVEL_TO = "PokemonLZA:FastTravelTo";

inline IntegerEnumDropdownDatabase make_fake_destination_database(){
    IntegerEnumDropdownDatabase database;
    size_t index = 0;
    for (const NintendoSwitch::PokemonLZA::TravelSpotName& spot : NintendoSwitch::PokemonLZA::travel_spot_names()){
        database.add(index++, spot.slug, spot.display_name);
    }
    return database;
}

class FakeFastTravelOptions : public FakeOptions{
public:
    FakeFastTravelOptions()
        : FakeOptions(LockMode::LOCK_WHILE_RUNNING)
        , DESTINATION("Destination:", make_fake_destination_database(), LockMode::LOCK_WHILE_RUNNING, 0)
    {
        PA_ADD_OPTION(DESTINATION);
    }

    IntegerEnumDropdownOption DESTINATION;
};


//  The fake Box Sorter program, and the options of the real one that its dry
//  run needs (which the tests check), with the real defaults.
inline const std::string FAKE_BOX_SORTER = "PokemonLZA:BoxSorter";

class FakeBoxSorterOptions : public FakeOptions{
public:
    FakeBoxSorterOptions()
        : FakeOptions(LockMode::LOCK_WHILE_RUNNING)
        , NUM_BOXES("Number of Boxes to Sort:", LockMode::LOCK_WHILE_RUNNING, 1, 1, 32)
        , OUTPUT_FILE(false, "Output File:", LockMode::LOCK_WHILE_RUNNING, "box_order", "box_order")
        , DRY_RUN("Dry Run:", LockMode::LOCK_WHILE_RUNNING, false)
    {
        PA_ADD_OPTION(NUM_BOXES);
        PA_ADD_OPTION(OUTPUT_FILE);
        PA_ADD_OPTION(DRY_RUN);
    }

    SimpleIntegerOption<uint16_t> NUM_BOXES;
    StringOption OUTPUT_FILE;
    BooleanCheckBoxOption DRY_RUN;
};


class FakeAgentBackend : public AgentBackend{
public:
    FakeAgentBackend()
        : m_programs{
            {"PokemonLZA:ShinyHunt-BenchSit", "Bench Sit", "Pok\xc3\xa9mon LZA", "Shiny Hunting"},
            {FAKE_BOX_SORTER, "Box Sorter", "Pok\xc3\xa9mon LZA", "General"},
            {"NintendoSwitch:PreventSleep", "Prevent Sleep", "Nintendo Switch", ""},
            {FAKE_FAST_TRAVEL_TO, "Fast Travel To", "Pok\xc3\xa9mon LZA", "General"},
        }
    {}

    void set_programs(std::vector<AgentProgramInfo> programs){
        std::lock_guard<Mutex> lg(m_lock);
        m_programs = std::move(programs);
    }

    virtual std::vector<AgentProgramInfo> list_programs() const override{
        list_programs_calls++;
        std::chrono::milliseconds delay = list_programs_delay;
        if (delay.count() > 0){
            std::this_thread::sleep_for(delay);
        }
        std::lock_guard<Mutex> lg(m_lock);
        return m_programs;
    }

    //  Like the program tracker: refused while the open program is running
    //  or stopping; a newly opened program starts out stopped.
    virtual void open_program(const std::string& identifier) override{
        open_program_calls++;
        std::lock_guard<Mutex> lg(m_lock);
        if (m_open){
            std::string error = program_busy_error(m_open->identifier, m_open->state);
            if (!error.empty()){
                throw AgentToolError(error);
            }
        }
        if (m_open && m_open->identifier == identifier){
            return;
        }
        m_open = AgentProgramStatus{identifier, ProgramState::STOPPED, "", current_time(), std::nullopt, ++m_opened};
        if (identifier == FAKE_FAST_TRAVEL_TO){
            m_open_options = &fast_travel_options;
        }else if (identifier == FAKE_BOX_SORTER){
            m_open_options = &box_sorter_options;
        }else{
            m_open_options = &options;
        }
    }

    virtual std::optional<AgentProgramStatus> program_status() const override{
        std::optional<AgentProgramStatus> status;
        {
            std::lock_guard<Mutex> lg(m_lock);
            status = m_open;
        }
        //  Counted once the status is read, so a change made when the count
        //  goes up comes after it.
        program_status_calls++;
        return status;
    }

    //  What running the open program would do: change its state (e.g. the
    //  Start button, or the program finishing) or its stats.
    void set_program_state(ProgramState state){
        std::lock_guard<Mutex> lg(m_lock);
        change_state(open_program_or_throw(), state);
    }
    void set_program_stats(std::string stats){
        std::lock_guard<Mutex> lg(m_lock);
        open_program_or_throw().stats = std::move(stats);
    }

    //  Fast Travel To and Box Sorter have their own options; the other fake
    //  programs all share one set. Like the program tracker, changing them is refused while the
    //  program runs or stops.
    virtual AgentProgramOptions get_options() const override{
        std::lock_guard<Mutex> lg(m_lock);
        if (!m_open){
            throw AgentToolError(NO_OPEN_PROGRAM_ERROR);
        }
        return AgentProgramOptions{m_open->identifier, m_open_options->to_json()};
    }
    virtual AgentProgramOptions set_options(const std::string& identifier, const JsonObject& changes) override{
        set_options_calls++;
        run_hook(before_set_options);
        std::lock_guard<Mutex> lg(m_lock);
        if (!m_open){
            throw AgentToolError(NO_OPEN_PROGRAM_ERROR);
        }
        if (m_open->identifier != identifier){
            throw AgentToolError(PROGRAM_CHANGED_ERROR);
        }
        std::string error = program_busy_error(m_open->identifier, m_open->state);
        if (!error.empty()){
            throw AgentToolError(error);
        }
        FakeOptions& open_options = *m_open_options;
        std::vector<std::string> errors = apply_option_changes(open_options, changes, [&]{
            return open_options.program_check_validity();
        });
        if (!errors.empty()){
            throw rejected_options_error(errors);
        }
        return AgentProgramOptions{m_open->identifier, open_options.to_json()};
    }

private:
    AgentProgramStatus& open_program_or_throw(){
        if (!m_open){
            throw std::logic_error("The fake backend has no open program.");
        }
        return *m_open;
    }
    //  As ProgramBackend is told: with the program's lock held.
    void change_state(AgentProgramStatus& program, ProgramState state){
        program.state = state;
        program.last_state_change = current_time();
        m_input_control.on_program_state_changed();
        m_state_changes.notify();
    }


public:
    //  Like ProgramSession: a program starts only when stopped, and only if
    //  its options are valid (see set_start_error()) and "check" lets it,
    //  under the lock set_options() takes, and stops only while running. Its
    //  latest run's end is cleared when it starts.
    virtual void start_program(uint64_t program_id, const PreStartCheck& check) override{
        start_program_calls++;
        run_hook(before_start_program);
        std::lock_guard<Mutex> lg(m_lock);
        if (!m_open || m_open->program_id != program_id){
            throw AgentToolError(PROGRAM_CHANGED_ERROR);
        }
        if (m_open->state != ProgramState::STOPPED){
            throw AgentToolError("Program is not stopped.");
        }
        if (!m_start_error.empty()){
            throw AgentToolError(m_start_error);
        }
        if (check){
            std::string error = check(m_open_options->to_json());
            if (!error.empty()){
                throw AgentToolError(error);
            }
        }
        m_open->last_stop.reset();
        change_state(*m_open, ProgramState::RUNNING);
    }
    virtual void stop_program(uint64_t program_id) override{
        stop_program_calls++;
        std::lock_guard<Mutex> lg(m_lock);
        if (!m_open || m_open->program_id != program_id){
            throw AgentToolError(PROGRAM_CHANGED_ERROR);
        }
        if (m_open->state != ProgramState::RUNNING){
            throw AgentToolError("Program is not running.");
        }
        end_run(*m_open, ProgramStopReason::STOPPED, "");
    }
    virtual StateChangeSignal& program_state_changes() override{
        return m_state_changes;
    }

    //  Why the open program's options don't let it start, as its panel would
    //  say, or "" to let it start.
    void set_start_error(std::string error){
        std::lock_guard<Mutex> lg(m_lock);
        m_start_error = std::move(error);
    }

    //  The open program's run ending by itself, e.g. on a shiny or an error.
    void end_program_run(ProgramStopReason reason, std::string message){
        std::lock_guard<Mutex> lg(m_lock);
        end_run(open_program_or_throw(), reason, std::move(message));
    }

    //  What a program writing an output file would do, e.g. Box Sorter's
    //  catalogue: read_output_file() returns "text" for "file_name".
    void set_output_file(const std::string& file_name, std::string text){
        std::lock_guard<Mutex> lg(m_lock);
        m_output_files[file_name] = std::move(text);
    }
    virtual std::optional<std::string> read_output_file(const std::string& file_name) const override{
        read_output_file_calls++;
        std::lock_guard<Mutex> lg(m_lock);
        auto iter = m_output_files.find(file_name);
        if (iter == m_output_files.end()){
            return std::nullopt;
        }
        return iter->second;
    }

private:
    static void run_hook(const std::function<void()>& hook){
        if (hook){
            hook();
        }
    }
    void end_run(AgentProgramStatus& program, ProgramStopReason reason, std::string message){
        program.last_stop = ProgramStop(reason, std::move(message));
        program.last_stop->time = current_time();
        change_state(program, ProgramState::STOPPED);
    }

public:
    mutable std::atomic<size_t> list_programs_calls{0};
    mutable std::atomic<size_t> program_status_calls{0};
    std::atomic<size_t> open_program_calls{0};
    std::atomic<size_t> start_program_calls{0};
    std::atomic<size_t> stop_program_calls{0};
    std::atomic<size_t> set_options_calls{0};
    mutable std::atomic<size_t> read_output_file_calls{0};

    //  Read them in tests only while no tool call is in flight.
    FakeProgramOptions options;
    FakeFastTravelOptions fast_travel_options;
    FakeBoxSorterOptions box_sorter_options;

    //  Run at the start of set_options() and start_program(), without the
    //  lock: what another tool call or the user would do just before the
    //  call takes effect. Set them only while no tool call is in flight.
    std::function<void()> before_set_options;
    std::function<void()> before_start_program;

    //  How long each list_programs call takes, to let clients overlap calls.
    std::atomic<std::chrono::milliseconds> list_programs_delay{std::chrono::milliseconds(0)};

private:
    mutable Mutex m_lock;
    std::vector<AgentProgramInfo> m_programs;
    std::optional<AgentProgramStatus> m_open;
    FakeOptions* m_open_options = nullptr;     //  the open program's options
    std::string m_start_error;
    uint64_t m_opened = 0;      //  programs opened so far: the program_id of the latest
    StateChangeSignal m_state_changes;


    //  ---- The open program's console: a canned frame, recorded presses ----
public:
    //  The frame console_frame() returns: FAKE_FRAME_WIDTH x FAKE_FRAME_HEIGHT,
    //  one color, unless set_frame() changes it.
    static constexpr size_t FAKE_FRAME_WIDTH = 400;
    static constexpr size_t FAKE_FRAME_HEIGHT = 200;

    //  A press the tools sent, and when.
    struct FakePress{
        WallClock time;
        InputStep step;
    };
    //  An OCR the tools asked for: the size of the image and how to read it.
    struct FakeTextRead{
        size_t width;
        size_t height;
        Language language;
        TextLayout layout;
    };

    virtual std::shared_ptr<const ImageRGB32> console_frame(uint64_t program_id) override{
        check_open(program_id);
        std::lock_guard<Mutex> lg(m_lock);
        if (!m_frame){
            throw AgentToolError("there is no video; ask the user to select the capture card in the program's panel");
        }
        return m_frame;
    }
    virtual AgentControllerStatus controller_status(uint64_t program_id) override{
        check_open(program_id);
        return AgentControllerStatus{true, "Fake Controller", ""};
    }
    //  Like ProgramBackend: the guard runs without m_lock, which
    //  change_state() holds while it tells the input control.
    virtual bool press(uint64_t program_id, const InputStep& step, const ControllerGuard& guard) override{
        check_open(program_id);
        throw_if_set(m_press_error);
        return guard([&]{
            presses_started++;
            std::chrono::milliseconds delay = press_delay;
            if (delay.count() > 0){
                std::this_thread::sleep_for(delay);
            }
            std::lock_guard<Mutex> lg(m_presses_lock);
            m_presses.push_back(FakePress{current_time(), step});
        });
    }
    virtual bool release_controller(uint64_t program_id, const ControllerGuard& guard) override{
        check_open(program_id);
        throw_if_set(m_release_error);
        return guard([&]{
            release_controller_calls++;
        });
    }
    virtual std::string read_text(const ImageViewRGB32& image, Language language, TextLayout layout) override{
        std::lock_guard<Mutex> lg(m_lock);
        m_text_reads.push_back(FakeTextRead{image.width(), image.height(), language, layout});
        return m_text;
    }
    virtual std::vector<std::string> recent_log_lines(size_t count) override{
        std::lock_guard<Mutex> lg(m_lock);
        size_t start = m_log_lines.size() > count ? m_log_lines.size() - count : 0;
        return std::vector<std::string>(m_log_lines.begin() + start, m_log_lines.end());
    }
    virtual AgentInputControl& input_control() override{
        return m_input_control;
    }

    //  nullptr: no video.
    void set_frame(std::shared_ptr<const ImageRGB32> frame){
        std::lock_guard<Mutex> lg(m_lock);
        m_frame = std::move(frame);
    }
    //  What press() and release_controller() throw (as AgentToolError), or
    //  "" for nothing, e.g. a controller that isn't connected.
    void set_controller_errors(std::string press_error, std::string release_error){
        std::lock_guard<Mutex> lg(m_lock);
        m_press_error = std::move(press_error);
        m_release_error = std::move(release_error);
    }
    //  What read_text() reads.
    void set_text(std::string text){
        std::lock_guard<Mutex> lg(m_lock);
        m_text = std::move(text);
    }
    void set_log_lines(std::vector<std::string> lines){
        std::lock_guard<Mutex> lg(m_lock);
        m_log_lines = std::move(lines);
    }
    std::vector<FakePress> presses() const{
        std::lock_guard<Mutex> lg(m_presses_lock);
        return m_presses;
    }

    //  The user's keyboard or gamepad input, as ProgramBackend hears it
    //  (its user_input_observer()). Tests can also route a ControllerInputSource
    //  through this observer without starting a UI or OS input tracker.
    ControllerInputListener& user_input_observer() noexcept{
        return m_user_input_observer;
    }
    void user_input(bool neutral){
        m_input_control.on_user_input(neutral);
    }
    std::vector<FakeTextRead> text_reads() const{
        std::lock_guard<Mutex> lg(m_lock);
        return m_text_reads;
    }

    std::atomic<size_t> release_controller_calls{0};

    //  Presses that began to be queued (press_delay is then running).
    std::atomic<size_t> presses_started{0};

    //  How long queuing each press takes, e.g. a controller that is slow to
    //  answer.
    std::atomic<std::chrono::milliseconds> press_delay{std::chrono::milliseconds(0)};

private:
    //  Like the program tracker: only the open program's console.
    void check_open(uint64_t program_id) const{
        std::lock_guard<Mutex> lg(m_lock);
        if (!m_open || m_open->program_id != program_id){
            throw AgentToolError(PROGRAM_CHANGED_ERROR);
        }
    }
    void throw_if_set(const std::string& error) const{
        std::lock_guard<Mutex> lg(m_lock);
        if (!error.empty()){
            throw AgentToolError(error);
        }
    }
    static std::shared_ptr<const ImageRGB32> make_fake_frame(){
        std::shared_ptr<ImageRGB32> frame = std::make_shared<ImageRGB32>(FAKE_FRAME_WIDTH, FAKE_FRAME_HEIGHT);
        frame->fill(0xff2080c0);
        return frame;
    }

    std::shared_ptr<const ImageRGB32> m_frame = make_fake_frame();
    std::string m_text;
    std::string m_press_error;
    std::string m_release_error;
    std::vector<std::string> m_log_lines;
    mutable Mutex m_presses_lock;
    std::vector<FakePress> m_presses;
    std::vector<FakeTextRead> m_text_reads;
    AgentInputControl m_input_control{m_state_changes};
    class UserInputObserver : public ControllerInputListener{
    public:
        explicit UserInputObserver(AgentInputControl& control)
            : m_control(control)
        {}
        virtual void run_controller_input(ControllerInputState& state) override{
            m_control.on_user_input(state.is_neutral());
        }
    private:
        AgentInputControl& m_control;
    } m_user_input_observer{m_input_control};
    std::map<std::string, std::string> m_output_files;    //  read_output_file()'s files, by name
};



}
}
#endif
