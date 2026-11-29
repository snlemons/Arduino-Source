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
#include <stdexcept>
#include <thread>
#include <vector>
#include "Common/Cpp/Concurrency/Mutex.h"
#include "Common/Cpp/Options/BatchOption.h"
#include "Common/Cpp/Options/ConfigOptionChanges.h"
#include "Common/Cpp/Options/EnumDropdownOption.h"
#include "Common/Cpp/Options/FloatingPointOption.h"
#include "Common/Cpp/Options/GroupOption.h"
#include "Common/Cpp/Options/SimpleIntegerOption.h"
#include "Common/Cpp/Options/TimeDurationOption.h"
#include "Integrations/ProgramTrackerInterfaces.h"
#include "AgentServer_Backend.h"

namespace PokemonAutomation{
namespace AgentServer{


//  The fake programs' options: real options, like some of Bench Sit's, and
//  a program-level validity rule, so set_options goes through the real
//  apply_option_changes().
class FakeProgramOptions : public BatchOption{
public:
    FakeProgramOptions()
        : BatchOption(LockMode::UNLOCK_WHILE_RUNNING)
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
    std::string program_check_validity() const{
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


class FakeAgentBackend : public AgentBackend{
public:
    FakeAgentBackend()
        : m_programs{
            {"PokemonLZA:ShinyHunt-BenchSit", "Bench Sit", "Pok\xc3\xa9mon LZA", "Shiny Hunting"},
            {"PokemonLZA:BoxSorter", "Box Sorter", "Pok\xc3\xa9mon LZA", "General"},
            {"NintendoSwitch:PreventSleep", "Prevent Sleep", "Nintendo Switch", ""},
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
    }

    virtual std::optional<AgentProgramStatus> program_status() const override{
        std::lock_guard<Mutex> lg(m_lock);
        return m_open;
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

    //  The fake programs all share one set of options. Like the program
    //  tracker, changing them is refused while the program runs or stops.
    virtual AgentProgramOptions get_options() const override{
        std::lock_guard<Mutex> lg(m_lock);
        if (!m_open){
            throw AgentToolError(NO_OPEN_PROGRAM_ERROR);
        }
        return AgentProgramOptions{m_open->identifier, options.to_json()};
    }
    virtual AgentProgramOptions set_options(const JsonObject& changes) override{
        set_options_calls++;
        std::lock_guard<Mutex> lg(m_lock);
        if (!m_open){
            throw AgentToolError(NO_OPEN_PROGRAM_ERROR);
        }
        std::string error = program_busy_error(m_open->identifier, m_open->state);
        if (!error.empty()){
            throw AgentToolError(error);
        }
        std::vector<std::string> errors = apply_option_changes(options, changes, [this]{
            return options.program_check_validity();
        });
        if (!errors.empty()){
            throw rejected_options_error(errors);
        }
        return AgentProgramOptions{m_open->identifier, options.to_json()};
    }

private:
    AgentProgramStatus& open_program_or_throw(){
        if (!m_open){
            throw std::logic_error("The fake backend has no open program.");
        }
        return *m_open;
    }
    void change_state(AgentProgramStatus& program, ProgramState state){
        program.state = state;
        program.last_state_change = current_time();
        m_state_changes.notify();
    }


public:
    //  Like ProgramSession: a program starts only when stopped, and only if
    //  its options are valid (see set_start_error()), and stops only while
    //  running. Its latest run's end is cleared when it starts.
    virtual void start_program(uint64_t program_id) override{
        start_program_calls++;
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

private:
    void end_run(AgentProgramStatus& program, ProgramStopReason reason, std::string message){
        program.last_stop = ProgramStop(reason, std::move(message));
        program.last_stop->time = current_time();
        change_state(program, ProgramState::STOPPED);
    }

public:
    mutable std::atomic<size_t> list_programs_calls{0};
    std::atomic<size_t> open_program_calls{0};
    std::atomic<size_t> start_program_calls{0};
    std::atomic<size_t> stop_program_calls{0};
    std::atomic<size_t> set_options_calls{0};

    //  Read them in tests only while no tool call is in flight.
    FakeProgramOptions options;

    //  How long each list_programs call takes, to let clients overlap calls.
    std::atomic<std::chrono::milliseconds> list_programs_delay{std::chrono::milliseconds(0)};

private:
    mutable Mutex m_lock;
    std::vector<AgentProgramInfo> m_programs;
    std::optional<AgentProgramStatus> m_open;
    std::string m_start_error;
    uint64_t m_opened = 0;      //  programs opened so far: the program_id of the latest
    StateChangeSignal m_state_changes;
};



}
}
#endif
