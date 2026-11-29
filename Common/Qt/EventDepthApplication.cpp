/*  Event Depth Application
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include "EventDepthApplication.h"

namespace PokemonAutomation{



namespace{

thread_local size_t t_event_depth = 0;

//  Counts one event for as long as it is handled, even if handling throws.
struct EventDepthScope{
    EventDepthScope(){
        t_event_depth++;
    }
    ~EventDepthScope(){
        t_event_depth--;
    }
};

}


bool EventDepthApplication::notify(QObject* receiver, QEvent* event){
    EventDepthScope scope;
    return QApplication::notify(receiver, event);
}

size_t EventDepthApplication::event_depth(){
    return t_event_depth;
}



}
