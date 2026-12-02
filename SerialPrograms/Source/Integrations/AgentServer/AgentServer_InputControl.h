/*  Agent Server: Input Control
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The arbitration of the console's controller between the agent's direct
 *  inputs (press_buttons, move_stick, run_inputs), programs and the user:
 *
 *  - An input call claims the controller when it begins. The claim ends,
 *    and the call sends nothing more, as soon as any program's state
 *    changes (a program starts or stops, from the GUI, Discord or the agent,
 *    or a panel becomes ready or not) or the user uses the controls
 *    (keyboard or gamepad input in the app).
 *  - A program start changes its state on the thread that starts it,
 *    before its run begins (ProgramSession::start_program()), and
 *    on_program_state_changed() returns only once no press is being queued
 *    (see below), or after ISSUE_WAIT_TIMEOUT. Every console program's run
 *    starts by cancelling what is queued (ConsoleProgramSession and
 *    MultiConsoleProgramSession::internal_run_program(); this guarantee
 *    relies on it). So no agent input runs ahead of, or interleaved
 *    with, a program's commands, except in one case: a press whose queuing
 *    is still stuck in the controller after ISSUE_WAIT_TIMEOUT (a
 *    controller that doesn't answer) can land after the run's cancel. That
 *    is logged as a warning.
 *  - The user has control for USER_CONTROL_TIMEOUT after their latest input
 *    (and while they hold anything): input calls are refused meanwhile.
 *  - start_program and the agent's input calls exclude each other, so the
 *    agent gets a clear error instead of a start that ends its own inputs.
 *  - One input call at a time.
 *  - cancel() always works: it ends the input call in flight at once.
 *
 *  Queuing a press ("issuing") holds no lock here: it may block in the
 *  controller (e.g. a device that doesn't answer). It is counted instead:
 *  the issuer counts itself in, then checks its claim; on_program_state_changed()
 *  ends the claims, then waits until no issue is counted (sequentially
 *  consistent atomics: one of them sees the other). That wait is bounded by
 *  ISSUE_WAIT_TIMEOUT (1 s), so a dead controller can't freeze a program
 *  start for long: with the run's own cancel (at most 1 s more), a start
 *  takes at most about 2 s longer then. With a working controller, the
 *  agent has at most one short command queued, so queuing never blocks.
 *  on_user_input() never waits on the agent: it updates atomics, then
 *  wakes the input call with a short, non-blocking notify.
 *
 *  It never locks the controller: the user's keyboard control, which goes
 *  to the controller directly, is never held up by it.
 *
 *  Each backend owns one (AgentBackend::input_control()), built on the
 *  backend's StateChangeSignal, which wakes an input call's waits, and
 *  calls on_program_state_changed() and on_user_input().
 */

#ifndef PokemonAutomation_AgentServer_InputControl_H
#define PokemonAutomation_AgentServer_InputControl_H

#include <stdint.h>
#include <atomic>
#include <chrono>
#include <functional>
#include <string>
#include "Common/Cpp/Concurrency/ConditionVariable.h"
#include "Common/Cpp/Concurrency/Mutex.h"
#include "AgentServer_StateChangeSignal.h"

namespace PokemonAutomation{
namespace AgentServer{


//  How long after the user's latest input on the controls the agent's
//  inputs are refused.
inline constexpr std::chrono::seconds USER_CONTROL_TIMEOUT(10);

//  How long a *held* state stays "the user is holding" before the staleness
//  net treats it as stale and stops blocking the agent. A live user keeps
//  re-reporting, so this never cuts one off; it only breaks a stuck hold
//  (e.g. a key whose release was lost) that stopped producing fresh reports.
//  3x USER_CONTROL_TIMEOUT: comfortably above the 10 s "left it alone" window,
//  so an actively held key is never mistaken for stale.
inline constexpr std::chrono::seconds USER_HOLDING_STALE_AFTER(3 * USER_CONTROL_TIMEOUT);


//  Where a user input came from (keyboard or gamepad), for the DEBUG log.
enum class AgentInputSource{
    UNKNOWN,
    KEYBOARD,
    GAMEPAD,
};
inline std::string agent_input_source_name(AgentInputSource source){
    switch (source){
    case AgentInputSource::KEYBOARD: return "keyboard";
    case AgentInputSource::GAMEPAD:  return "gamepad";
    case AgentInputSource::UNKNOWN:
    default:                         return "unknown";
    }
}


//  Runs "issue" (which queues commands on the controller) if the
//  arbitration allows it, and returns whether it ran. Backends queue every
//  agent press and release through one (AgentBackend::press()).
using ControllerGuard = std::function<bool(const std::function<void()>& issue)>;


class AgentInputControl{
public:
    //  "wake" is signalled when the agent should re-check; "stale_after" is how
    //  long a held state stays "the user is holding" before it goes stale.
    explicit AgentInputControl(StateChangeSignal& wake, std::chrono::seconds stale_after = USER_HOLDING_STALE_AFTER);

    //  No program state change and no user input since the claim was made.
    struct Claim{
        uint64_t state_changes;
        uint64_t user_inputs;
    };
    Claim claim() const;

    //  Issues only while "claim" holds.
    ControllerGuard guard(const Claim& claim);


    //  Why the claim of an input call ended.
    enum class EndReason{
        NONE,
        CANCELLED,          //  cancel() was called.
        STATE_CHANGED,      //  A program's state changed.
        USER_INPUT,         //  The user used the controls.
    };

    //  One input call, for its lifetime. Throws AgentToolError, saying why,
    //  while another input call is in flight, while start_program is
    //  starting the program, and while the user has control.
    class InputCall{
    public:
        explicit InputCall(AgentInputControl& control);
        ~InputCall();
        InputCall(const InputCall&) = delete;
        void operator=(const InputCall&) = delete;

        const Claim& claim() const{ return m_claim; }
        EndReason ended() const;

        //  Issues only until the call ends.
        ControllerGuard guard();

        enum class WaitResult{
            DEADLINE,       //  "deadline" has passed.
            ENDED,          //  The call has ended: see ended().
            SHUTTING_DOWN,  //  The service is stopping.
        };
        WaitResult wait_until(std::chrono::steady_clock::time_point deadline);

    private:
        AgentInputControl& m_control;
        uint64_t m_cancels = 0;     //  cancel()s before this call
        Claim m_claim{0, 0};
    };

    //  start_program starting a program, for its lifetime. Throws
    //  AgentToolError, saying why, while an input call is in flight.
    class ProgramStart{
    public:
        explicit ProgramStart(AgentInputControl& control);
        ~ProgramStart();
        ProgramStart(const ProgramStart&) = delete;
        void operator=(const ProgramStart&) = delete;

    private:
        AgentInputControl& m_control;
    };

    bool input_call_running() const;

    //  Ends the input call in flight, if any: it sends nothing more. Waits
    //  at most "timeout" for the call to end. Returns whether one was in
    //  flight.
    bool cancel(std::chrono::milliseconds timeout);

    //  Why the user has control of the controller (direct inputs are
    //  refused), or "".
    std::string user_control_error() const;


    //  Any thread, possibly with a program's lock held: a program's state
    //  changed. Ends the claims, and returns once no press is being issued,
    //  or after ISSUE_WAIT_TIMEOUT with a warning in the log. Notify the
    //  StateChangeSignal after this, to wake the input call.
    void on_program_state_changed();

    //  Any thread; never waits on the agent (only a short, non-blocking
    //  notify): the user's controls (keyboard or gamepad) changed; they hold
    //  nothing if "neutral". Ends the claims.
    void on_user_input(bool neutral, AgentInputSource source = AgentInputSource::UNKNOWN);

    //  Any thread; never waits on the agent: the user's controls changed to
    //  holding only window-switch modifiers (Alt, Ctrl, Win), not a real
    //  controller input. Clears the user's holding state without starting or
    //  refreshing the USER_CONTROL_TIMEOUT window.
    void clear_user_holding();


private:
    EndReason end_reason(uint64_t cancels, const Claim& claim) const;
    bool claim_holds(const Claim& claim) const;

    //  Runs "issue" if "allowed()", counted in m_issuing (see the top of
    //  this file). Returns whether it ran.
    bool issue_if(const std::function<bool()>& allowed, const std::function<void()>& issue);

private:
    StateChangeSignal& m_wake;
    std::chrono::seconds m_holding_stale_after;

    //  Read and changed without m_lock.
    std::atomic<uint64_t> m_cancels{0};
    std::atomic<uint64_t> m_state_changes{0};
    std::atomic<uint64_t> m_user_inputs{0};
    std::atomic<bool> m_user_holding{false};    //  the user's latest input holds something
    std::atomic<int64_t> m_last_user_input{0};  //  steady_clock, in its ticks
    std::atomic<size_t> m_issuing{0};           //  presses being issued

    Mutex m_issue_lock;
    ConditionVariable m_issue_cv;   //  m_issuing went to 0

    mutable Mutex m_lock;
    ConditionVariable m_cv;         //  an input call ended
    bool m_input_call = false;
    size_t m_program_starts = 0;    //  start_program calls starting a program
};



}
}
#endif
