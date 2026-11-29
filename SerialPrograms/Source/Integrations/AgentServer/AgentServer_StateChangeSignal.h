/*  Agent Server: State Change Signal
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  What wait_for_program waits on: each backend owns one and notifies it
 *  whenever the open program's state changes. The agent service cancels it
 *  when it stops, so stopping doesn't wait for the waits in flight.
 */

#ifndef PokemonAutomation_AgentServer_StateChangeSignal_H
#define PokemonAutomation_AgentServer_StateChangeSignal_H

#include <stdint.h>
#include <chrono>
#include "Common/Cpp/Concurrency/ConditionVariable.h"
#include "Common/Cpp/Concurrency/Mutex.h"

namespace PokemonAutomation{
namespace AgentServer{


class StateChangeSignal{
public:
    enum class WaitResult{
        CHANGED,
        TIMED_OUT,
        CANCELLED,
    };

    //  Any thread: the state changed. Wakes the waits.
    void notify();

    //  True ends the waits in flight and makes new ones end at once, with
    //  CANCELLED, until it is called with false.
    void set_cancelled(bool cancelled);

    //  How many changes there have been, to pass to wait_since().
    uint64_t changes() const;

    //  Waits until there have been changes after the first "since", at most
    //  "timeout".
    WaitResult wait_since(uint64_t since, std::chrono::milliseconds timeout);

private:
    mutable Mutex m_lock;
    ConditionVariable m_cv;
    uint64_t m_changes = 0;
    bool m_cancelled = false;
};



}
}
#endif
