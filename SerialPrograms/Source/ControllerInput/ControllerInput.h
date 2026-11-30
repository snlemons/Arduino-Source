/*  Controller Input
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#ifndef PokemonAutomation_ControllerInput_ControllerInput_H
#define PokemonAutomation_ControllerInput_ControllerInput_H

#include "Common/Compiler.h"
#include "Common/Cpp/ListenerSet.h"

namespace PokemonAutomation{


enum class ControllerInputType{
    HID_Keyboard,
    StandardGamepad,
};



class ControllerInputState{
public:
    ControllerInputState(ControllerInputType type)
        : m_type(type)
    {}

    ControllerInputType type() const{
        return m_type;
    }

    virtual void clear() = 0;
    virtual bool is_neutral() const = 0;
    virtual bool operator==(const ControllerInputState& state) const = 0;
    bool operator!=(const ControllerInputState& state) const{
        return !operator==(state);
    }

private:
    const ControllerInputType m_type;
};



struct ControllerInputListener{
    virtual void run_controller_input(ControllerInputState& state) = 0;
};





class ControllerInputSource{
public:
    //  This called before program shutdown. Child classes should shutdown any
    //  threads they own to avoid static-deinit shenanigans.
    virtual void stop() noexcept = 0;

    //  User has switched away from the current console.
    //  Release all buttons and reset back to neutral state.
    virtual void clear_state() = 0;

    //  These are called when controller inputs are enabled/disabled.
    void add_listener(ControllerInputListener& listener){
        m_listeners.add(listener);
    }
    void remove_listener(ControllerInputListener& listener){
        m_listeners.remove(listener);
    }

    //  Observers are told about every input sent to the listeners, before
    //  them (so a listener that throws doesn't keep an observer from
    //  hearing it), but don't count as listeners: they don't enable inputs
    //  (see has_listeners()). Observers must return quickly and not throw.
    void add_observer(ControllerInputListener& observer){
        m_observers.add(observer);
    }
    void remove_observer(ControllerInputListener& observer){
        m_observers.remove(observer);
    }

    //  Whether a controller listens (a console has focus). Observers don't
    //  count.
    bool has_listeners() const{
        return !m_listeners.empty();
    }

protected:
    //  Sends "state" to the observers, then the listeners.
    void report_input(ControllerInputState& state){
        m_observers.run_method(&ControllerInputListener::run_controller_input, state);
        m_listeners.run_method(&ControllerInputListener::run_controller_input, state);
    }

private:
    ListenerSet<ControllerInputListener> m_listeners;
    ListenerSet<ControllerInputListener> m_observers;
};



//  This is called at the end of main() before program shutdown. This allows all
//  inputs to end their threads to avoid static-deinit shenanigans.
void global_input_stop();

//  This is called whenever the user switches away from the current console.
//  Release all buttons and reset back to neutral state.
void global_input_clear_state();

//  These are called when controller inputs are enabled/disabled as a result
//  of switching to/from a console or starting/stopping a program.
void global_input_add_listener(ControllerInputListener& listener);
void global_input_remove_listener(ControllerInputListener& listener);

//  Tell "observer" about every controller input sent to the listeners above,
//  without enabling inputs (see ControllerInputSource::add_observer()).
void global_input_add_observer(ControllerInputListener& observer);
void global_input_remove_observer(ControllerInputListener& observer);











}
#endif









