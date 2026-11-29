/*  Agent Server: State Change Signal
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include "AgentServer_StateChangeSignal.h"

namespace PokemonAutomation{
namespace AgentServer{



void StateChangeSignal::notify(){
    {
        std::lock_guard<Mutex> lg(m_lock);
        m_changes++;
    }
    m_cv.notify_all();
}

void StateChangeSignal::set_cancelled(bool cancelled){
    {
        std::lock_guard<Mutex> lg(m_lock);
        m_cancelled = cancelled;
    }
    m_cv.notify_all();
}

uint64_t StateChangeSignal::changes() const{
    std::lock_guard<Mutex> lg(m_lock);
    return m_changes;
}

StateChangeSignal::WaitResult StateChangeSignal::wait_since(uint64_t since, std::chrono::milliseconds timeout){
    std::unique_lock<Mutex> lg(m_lock);
    m_cv.wait_for(lg, timeout, [&]{
        return m_changes != since || m_cancelled;
    });
    if (m_cancelled){
        return WaitResult::CANCELLED;
    }
    return m_changes != since ? WaitResult::CHANGED : WaitResult::TIMED_OUT;
}



}
}
