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
#include "Integrations/ProgramTrackerInterfaces.h"
#include "AgentServer_Backend.h"

namespace PokemonAutomation{
namespace AgentServer{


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
        m_open = AgentProgramStatus{identifier, ProgramState::STOPPED, "", current_time()};
    }

    virtual std::optional<AgentProgramStatus> program_status() const override{
        std::lock_guard<Mutex> lg(m_lock);
        return m_open;
    }

    //  What running the open program would do: change its state (e.g. the
    //  Start button, or the program finishing) or its stats.
    void set_program_state(ProgramState state){
        std::lock_guard<Mutex> lg(m_lock);
        open_program_or_throw().state = state;
        m_open->last_state_change = current_time();
    }
    void set_program_stats(std::string stats){
        std::lock_guard<Mutex> lg(m_lock);
        open_program_or_throw().stats = std::move(stats);
    }

private:
    AgentProgramStatus& open_program_or_throw(){
        if (!m_open){
            throw std::logic_error("The fake backend has no open program.");
        }
        return *m_open;
    }

public:
    mutable std::atomic<size_t> list_programs_calls{0};
    std::atomic<size_t> open_program_calls{0};

    //  How long each list_programs call takes, to let clients overlap calls.
    std::atomic<std::chrono::milliseconds> list_programs_delay{std::chrono::milliseconds(0)};

private:
    mutable Mutex m_lock;
    std::vector<AgentProgramInfo> m_programs;
    std::optional<AgentProgramStatus> m_open;
};



}
}
#endif
