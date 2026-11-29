/*  Event Depth Application
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The app's QApplication. It also counts how many events the calling thread
 *  is handling at once. Code on the GUI thread runs from events (input,
 *  timers, queued calls), so a queued call that sees a depth of 1 knows that
 *  nothing else of the app's is on the stack below it. A depth above 1 means
 *  it is running inside something else's event loop: a modal dialog box, a
 *  menu run with exec(), a native (OS) file dialog, or a processEvents() call.
 *
 *  This only holds once application.exec() runs: before that, code runs
 *  outside any event, and a queued call delivered from a nested loop started
 *  there also sees a depth of 1.
 *
 */

#ifndef PokemonAutomation_EventDepthApplication_H
#define PokemonAutomation_EventDepthApplication_H

#include <stddef.h>
#include <QApplication>

namespace PokemonAutomation{


class EventDepthApplication : public QApplication{
public:
    using QApplication::QApplication;

    virtual bool notify(QObject* receiver, QEvent* event) override;

    //  The number of events the calling thread is handling right now.
    static size_t event_depth();
};



}
#endif
