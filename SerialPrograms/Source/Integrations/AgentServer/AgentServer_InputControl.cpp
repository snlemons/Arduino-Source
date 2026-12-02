/*  Agent Server: Input Control
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include "Common/Cpp/ScopeExit.h"
#include "CommonFramework/Logging/Logger.h"
#include "AgentServer_Backend.h"
#include "AgentServer_InputControl.h"

namespace PokemonAutomation{
namespace AgentServer{

using Clock = std::chrono::steady_clock;



namespace{

//  How long on_program_state_changed() waits for a press being issued.
//  Issuing one command takes well under a millisecond unless the controller
//  is stuck (its queue full, or a device that doesn't answer).
const std::chrono::milliseconds ISSUE_WAIT_TIMEOUT(1000);

}



AgentInputControl::AgentInputControl(StateChangeSignal& wake, std::chrono::seconds stale_after)
    : m_wake(wake),
    m_holding_stale_after(stale_after)
{}

AgentInputControl::Claim AgentInputControl::claim() const{
    return Claim{m_state_changes.load(), m_user_inputs.load()};
}
bool AgentInputControl::claim_holds(const Claim& claim) const{
    return claim.state_changes == m_state_changes.load() && claim.user_inputs == m_user_inputs.load();
}

AgentInputControl::EndReason AgentInputControl::end_reason(uint64_t cancels, const Claim& claim) const{
    if (m_cancels.load() != cancels){
        return EndReason::CANCELLED;
    }
    if (m_user_inputs.load() != claim.user_inputs){
        return EndReason::USER_INPUT;
    }
    if (m_state_changes.load() != claim.state_changes){
        return EndReason::STATE_CHANGED;
    }
    return EndReason::NONE;
}

bool AgentInputControl::issue_if(const std::function<bool()>& allowed, const std::function<void()>& issue){
    //  Counted in before checking: on_program_state_changed() ends the
    //  claims before it reads the count.
    m_issuing.fetch_add(1);
    ScopeExit done([this]{
        if (m_issuing.fetch_sub(1) == 1){
            std::lock_guard<Mutex> lg(m_issue_lock);
            m_issue_cv.notify_all();
        }
    });
    if (!allowed()){
        return false;
    }
    issue();
    return true;
}

ControllerGuard AgentInputControl::guard(const Claim& claim){
    return [this, claim](const std::function<void()>& issue){
        return issue_if([&]{ return claim_holds(claim); }, issue);
    };
}

bool AgentInputControl::input_call_running() const{
    std::lock_guard<Mutex> lg(m_lock);
    return m_input_call;
}

bool AgentInputControl::cancel(std::chrono::milliseconds timeout){
    std::unique_lock<Mutex> lg(m_lock);
    bool running = m_input_call;
    m_cancels.fetch_add(1);
    lg.unlock();

    //  Wakes the input call's wait (and, harmlessly, wait_for_program's,
    //  which waits on until the program changes).
    m_wake.notify();

    lg.lock();
    m_cv.wait_for(lg, timeout, [&]{
        return !m_input_call;
    });
    return running;
}

std::string AgentInputControl::user_control_error() const{
    if (m_user_inputs.load() == 0){
        return "";
    }
    const std::string stop = "stop sending inputs, tell the user, and wait until they hand control back to you; "
        "don't resume on your own";
    const Clock::duration since = Clock::now() - Clock::time_point(Clock::duration(m_last_user_input.load()));
    if (m_user_holding.load()){
        if (since < m_holding_stale_after){
            return "the user has taken control of the controller (they are using the keyboard or a gamepad in SerialPrograms), "
                "so direct inputs are refused: " + stop;
        }
        return "";
    }
    if (since >= USER_CONTROL_TIMEOUT){
        return "";
    }
    return "the user has taken control of the controller (keyboard or gamepad input in SerialPrograms), "
        "so direct inputs are refused until they have left the controls alone for " +
        std::to_string(USER_CONTROL_TIMEOUT.count()) + " s: " + stop;
}

void AgentInputControl::on_program_state_changed(){
    m_state_changes.fetch_add(1);
    bool idle;
    {
        std::unique_lock<Mutex> lg(m_issue_lock);
        idle = m_issue_cv.wait_for(lg, ISSUE_WAIT_TIMEOUT, [&]{
            return m_issuing.load() == 0;
        });
    }
    if (!idle){
        global_logger_tagged().log(
            "[AgentServer] A program's state changed while an agent input was still being sent to the controller after " +
            std::to_string(ISSUE_WAIT_TIMEOUT.count()) + " ms (the controller isn't answering). "
            "That input may reach the console after a program has started.",
            COLOR_RED
        );
    }
}

void AgentInputControl::on_user_input(bool neutral, AgentInputSource source){
    m_user_holding.store(!neutral);
    m_last_user_input.store(Clock::now().time_since_epoch().count());
    m_user_inputs.fetch_add(1);
    m_wake.notify();
}

void AgentInputControl::clear_user_holding(){
    m_user_holding.store(false);
    m_wake.notify();
}



AgentInputControl::InputCall::InputCall(AgentInputControl& control)
    : m_control(control)
{
    std::lock_guard<Mutex> lg(control.m_lock);
    if (control.m_input_call){
        throw AgentToolError(
            "another direct-input call is still running; wait for it to return, "
            "or call cancel_all_commands_blocking, then try again"
        );
    }
    if (control.m_program_starts > 0){
        throw AgentToolError(
            "start_program is starting the open program, so direct inputs are refused; "
            "call program_status, then try again once it has stopped"
        );
    }
    std::string user = control.user_control_error();
    if (!user.empty()){
        throw AgentToolError(user);
    }
    control.m_input_call = true;
    m_cancels = control.m_cancels.load();
    m_claim = control.claim();
}
AgentInputControl::InputCall::~InputCall(){
    {
        std::lock_guard<Mutex> lg(m_control.m_lock);
        m_control.m_input_call = false;
    }
    m_control.m_cv.notify_all();
}

AgentInputControl::EndReason AgentInputControl::InputCall::ended() const{
    return m_control.end_reason(m_cancels, m_claim);
}

ControllerGuard AgentInputControl::InputCall::guard(){
    return [this](const std::function<void()>& issue){
        return m_control.issue_if([&]{ return ended() == EndReason::NONE; }, issue);
    };
}

AgentInputControl::InputCall::WaitResult AgentInputControl::InputCall::wait_until(Clock::time_point deadline){
    StateChangeSignal& wake = m_control.m_wake;
    while (true){
        //  Count the wake-ups before checking, so none is missed.
        uint64_t since = wake.changes();
        if (ended() != EndReason::NONE){
            return WaitResult::ENDED;
        }
        Clock::duration left = deadline - Clock::now();
        if (left <= Clock::duration::zero()){
            return WaitResult::DEADLINE;
        }
        StateChangeSignal::WaitResult wait = wake.wait_since(since, std::chrono::ceil<std::chrono::milliseconds>(left));
        if (wait == StateChangeSignal::WaitResult::CANCELLED){
            return WaitResult::SHUTTING_DOWN;
        }
    }
}



AgentInputControl::ProgramStart::ProgramStart(AgentInputControl& control)
    : m_control(control)
{
    std::lock_guard<Mutex> lg(control.m_lock);
    if (control.m_input_call){
        throw AgentToolError(
            "your direct inputs (press_buttons, move_stick or run_inputs) are still being sent; "
            "wait for that call to return, or call cancel_all_commands_blocking, then start the program"
        );
    }
    control.m_program_starts++;
}
AgentInputControl::ProgramStart::~ProgramStart(){
    std::lock_guard<Mutex> lg(m_control.m_lock);
    m_control.m_program_starts--;
}



}
}
