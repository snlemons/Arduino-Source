/*  Event Depth Application
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include "Common/Cpp/ScopeExit.h"
#include "EventDepthApplication.h"

namespace PokemonAutomation{



namespace{
    thread_local size_t t_event_depth = 0;
}


bool EventDepthApplication::notify(QObject* receiver, QEvent* event){
    t_event_depth++;
    ScopeExit decrement([]{
        t_event_depth--;
    });
    return QApplication::notify(receiver, event);
}

size_t EventDepthApplication::event_depth(){
    return t_event_depth;
}



}
