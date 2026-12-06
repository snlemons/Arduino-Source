/*  Agent Service Settings
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <version>
#if defined(__cpp_lib_stacktrace)
#include <stacktrace>
#if defined(_MSC_VER)
//  MSVC resolves the frames through DbgHelp; link its import library explicitly so the
//  build does not depend on something else already asking for it.
#pragma comment(lib, "dbghelp.lib")
#endif
#endif
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFocusEvent>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include "Common/Cpp/Json/JsonObject.h"
#include "Common/Cpp/Options/ConfigOption.h"
#include "GameConsole/Framework/ConsoleSystemOption.h"
#include "GameConsole/Framework/ConsoleSystemSession.h"
#include "GameConsole/UI/ConsoleSystemWidget.h"
#include "Integrations/AgentServer/AgentServer_DefaultConsole.h"
#include "Integrations/AgentServer/AgentServer_Defaults.h"
#include "Integrations/AgentServer/AgentServer_RandomHex.h"
#include "AgentServiceSettings.h"

namespace PokemonAutomation{
namespace Integration{


namespace{


//  ===== Debug probes for #41 (the default-console dialog freeze), round 4. =====
//  Throwaway: not for merge. Every line is tagged [DEBUG-dlgD]; delete with the tag.


int64_t monotonic_us(){
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
}

bool on_gui_thread(){
    return QThread::currentThread() == qApp->thread();
}

std::string current_stacktrace(){
#if defined(__cpp_lib_stacktrace)
    return std::to_string(std::stacktrace::current());
#else
    return "stacktrace unavailable";
#endif
}


//  Debug probe for #41, not for merge. The GUI thread pings `last_gui_tick_us` from a
//  250 ms QTimer; the watcher thread in start_gui_watchdog() reads it. `watch_until_us`
//  is 0 while the dialog is open and a deadline afterwards: the freeze arrives after the
//  dialog itself is gone, so the watcher has to outlive it.
struct GuiWatchdogState{
    std::atomic<int64_t> last_gui_tick_us{0};
    std::atomic<int64_t> watch_until_us{0};
};

GuiWatchdogState& gui_watchdog_state(){
    static GuiWatchdogState ret;
    return ret;
}

//  Created on the GUI thread, so the timer belongs to it, and leaked on purpose: the
//  watcher outlives the dialog.
QTimer* gui_watchdog_timer(){
    static QTimer* ret = []{
        QTimer* timer = new QTimer();
        timer->setInterval(250);
        QObject::connect(timer, &QTimer::timeout, [timer]{
            GuiWatchdogState& state = gui_watchdog_state();
            int64_t now = monotonic_us();
            state.last_gui_tick_us.store(now);
            int64_t until = state.watch_until_us.load();
            if (until != 0 && now > until){
                timer->stop();
            }
        });
        return timer;
    }();
    return ret;
}

void start_gui_watchdog(){
    GuiWatchdogState& state = gui_watchdog_state();
    state.watch_until_us.store(0);
    state.last_gui_tick_us.store(monotonic_us());
    gui_watchdog_timer()->start();

    static std::atomic<bool> watcher_running{false};
    if (watcher_running.exchange(true)){
        return;
    }

    //  Detached on purpose and never joined: on Qt 6.9+ Windows a join can hang when a
    //  thread ends, and this probe must not be able to cause the hang it watches for.
    //  `watcher_running` is a static: the thread reaches it without capturing it.
    std::thread watcher([&state]{
        bool stalled = false;
        int64_t stalled_since_us = 0;
        while (true){
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            int64_t now = monotonic_us();
            int64_t last_tick = state.last_gui_tick_us.load();
            int64_t gap = now - last_tick;
            if (!stalled && gap > 2000000){
                stalled = true;
                stalled_since_us = last_tick;
                std::cout << "[DEBUG-dlgD] GUI stalled " << (gap / 1000) << " ms" << std::endl;
            }else if (stalled && gap < 1000000){
                stalled = false;
                std::cout << "[DEBUG-dlgD] GUI resumed, stalled "
                          << ((now - stalled_since_us) / 1000) << " ms" << std::endl;
            }
            int64_t until = state.watch_until_us.load();
            if (until != 0 && now > until){
                std::cout << "[DEBUG-dlgD] GUI watchdog done, stalled = "
                          << stalled << std::endl;
                watcher_running.store(false);
                return;
            }
        }
    });
    watcher.detach();
}

void extend_gui_watchdog(int seconds){
    GuiWatchdogState& state = gui_watchdog_state();
    state.watch_until_us.store(monotonic_us() + static_cast<int64_t>(seconds) * 1000000);
}


//  The "Set Default Console..." dialog. The console widget needs a live session,
//  so the dialog owns a console of its own for as long as it is open: the same
//  pickers the user sees in a program's own panel, over nothing that is running.
class DefaultConsoleDialog : public QDialog{
public:
    DefaultConsoleDialog(QWidget* parent, const JsonValue& current)
        : QDialog(parent)
        , m_system_option(1)
        , m_system(m_system_option, true, 0)
{
        setWindowTitle("Set Default Console");
        std::cout << "[DEBUG-dlgB] DefaultConsoleDialog constructed" << std::endl;
        //  Debug probe for #41, not for merge: watch the GUI thread from now on.
        start_gui_watchdog();

        m_system_option.load_json(current);

        QVBoxLayout* layout = new QVBoxLayout(this);
        m_widget = std::make_unique<GameConsole::ConsoleSystemWidget>(*this, m_system);
        layout->addWidget(m_widget.get());
        QLabel* note = new QLabel(
            "Only the controller, the capture card and the audio input chosen here are remembered. "
            "Overlay settings are per-program.",
            this
        );
        note->setWordWrap(true);
        layout->addWidget(note);

        QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, [this]{
            std::cout << "[DEBUG-dlgB] accepted signal" << std::endl;
            accept();
        });
        connect(buttons, &QDialogButtonBox::rejected, this, [this]{
            std::cout << "[DEBUG-dlgB] rejected signal" << std::endl;
            reject();
        });
    }

    ~DefaultConsoleDialog(){
        std::cout << "[DEBUG-dlgB] dtor: deleting the console widget" << std::endl;
        m_widget.reset();
        std::cout << "[DEBUG-dlgB] dtor: console widget deleted" << std::endl;
        std::cout << "[DEBUG-dlgB] dtor: widget gone, session and options now"
                  << std::endl;
    }

protected:
    void done(int result) override{
        std::cout << "[DEBUG-dlgC] done(" << result << ")" << std::endl;
        QDialog::done(result);
    }
    void closeEvent(QCloseEvent* event) override{
        std::cout << "[DEBUG-dlgC] closeEvent spontaneous = " << event->spontaneous() << std::endl;
        QDialog::closeEvent(event);
    }
    void hideEvent(QHideEvent* event) override{
        std::cout << "[DEBUG-dlgC] hideEvent" << std::endl;
        //  Debug probe for #41, not for merge: which thread hid the dialog, and who.
        std::cout << "[DEBUG-dlgD] hideEvent spontaneous = " << event->spontaneous()
                  << " thread = " << std::this_thread::get_id()
                  << " gui_thread = " << on_gui_thread() << std::endl;
        std::cout << "[DEBUG-dlgD] hideEvent stack:\n" << current_stacktrace() << std::endl;
        QDialog::hideEvent(event);
    }
    void keyPressEvent(QKeyEvent* event) override{
        std::cout << "[DEBUG-dlgC] keyPressEvent key = " << event->key() << std::endl;
        QDialog::keyPressEvent(event);
    }
    void focusOutEvent(QFocusEvent* event) override{
        std::cout << "[DEBUG-dlgC] focusOutEvent" << std::endl;
        QDialog::focusOutEvent(event);
    }

public:
    //  Debug probe for #41, not for merge: catches a direct hide()/setVisible(false)
    //  even if hideEvent's stack is unclear. Logged before the base call, which may
    //  never return.
    void setVisible(bool visible) override{
        if (!visible){
            std::cout << "[DEBUG-dlgD] setVisible(false) thread = "
                      << std::this_thread::get_id()
                      << " gui_thread = " << on_gui_thread() << std::endl;
            std::cout << "[DEBUG-dlgD] setVisible(false) stack:\n"
                      << current_stacktrace() << std::endl;
        }
        QDialog::setVisible(visible);
    }

    //  The controller, the capture card and the audio input that are chosen, and nothing else.
    JsonObject chosen_devices() const{
        return AgentServer::console_setup_devices(m_system_option.to_json());
    }


private:
    GameConsole::ConsoleSystemOption m_system_option;
    GameConsole::ConsoleSystemSession m_system;
    //  The widget reaches into m_system, so it must die first: a QObject child
    //  would be deleted by ~QObject, after the member is already gone. It is also
    //  parented to this dialog, which is fine — the unique_ptr deletes it first
    //  and detaches it from the parent's child list.
    std::unique_ptr<GameConsole::ConsoleSystemWidget> m_widget;
};


}


AgentServiceSettingsOption::~AgentServiceSettingsOption(){
    generate_token.remove_listener(static_cast<ButtonListener&>(*this));
    set_default_console.remove_listener(static_cast<ButtonListener&>(*this));
    clear_default_console.remove_listener(static_cast<ButtonListener&>(*this));
}
AgentServiceSettingsOption::AgentServiceSettingsOption()
    : GroupOption(
        "Agent API (MCP)",
        LockMode::UNLOCK_WHILE_RUNNING,
        GroupOption::EnableMode::DEFAULT_DISABLED,
        false,
        false
    )
    , status("<b>Status:</b> Off.")
    , bind_address(
        false,
        "<b>Bind Address:</b><br>The IPv4 address to listen on (or \"localhost\"). "
        "127.0.0.1 accepts only this computer. "
        "0.0.0.0 accepts every network, e.g. for an agent in a container: only use it with a firewall.",
        LockMode::UNLOCK_WHILE_RUNNING,
        AgentServer::DEFAULT_BIND_ADDRESS, AgentServer::DEFAULT_BIND_ADDRESS
    )
    , port(
        "<b>Port:</b>",
        LockMode::UNLOCK_WHILE_RUNNING,
        AgentServer::DEFAULT_PORT, 1, 65535
    )
    , token(
        false,
        "<b>Access Token:</b><br>Agents must send \"Authorization: Bearer &lt;token&gt;\". "
        "Anyone with this token can control your console, so keep it secret. Required.",
        LockMode::UNLOCK_WHILE_RUNNING,
        "", "Press \"Generate Token\" or enter a long random string."
    )
    , generate_token("", "Generate Token")
    , allowed_hosts(
        false,
        "<b>Allowed Host Names:</b><br>Comma-separated names the agent may use to reach this computer, "
        "besides localhost, 127.0.0.1 and [::1]. E.g. a container's name for the host. "
        "Requests for any other Host are refused (protection against DNS rebinding).",
        LockMode::UNLOCK_WHILE_RUNNING,
        "", "host.docker.internal"
    )
    , default_console_text("Default console: none")
    , set_default_console(
        "<b>Default Console:</b><br>The controller, the capture card and the audio input to fill into a program "
        "that has them unchosen. A program's own choices are never changed. "
        "Agents cannot see or change this.",
        "Set Default Console..."
    )
    , clear_default_console("", "Clear")
    , default_console_json(
        false,
        "",
        LockMode::UNLOCK_WHILE_RUNNING,
        "", ""
    )
{
    PA_ADD_STATIC(status);
    PA_ADD_OPTION(bind_address);
    PA_ADD_OPTION(port);
    PA_ADD_OPTION(token);
    PA_ADD_OPTION(generate_token);
    PA_ADD_OPTION(allowed_hosts);
    PA_ADD_STATIC(default_console_text);
    PA_ADD_OPTION(set_default_console);
    PA_ADD_OPTION(clear_default_console);
    PA_ADD_OPTION(default_console_json);

    default_console_json.set_visibility(ConfigOptionState::HIDDEN);

    generate_token.add_listener(static_cast<ButtonListener&>(*this));
    set_default_console.add_listener(static_cast<ButtonListener&>(*this));
    clear_default_console.add_listener(static_cast<ButtonListener&>(*this));
}

void AgentServiceSettingsOption::add_settings_listener(ConfigOption::Listener& listener){
    this->add_listener(listener);
    bind_address.add_listener(listener);
    port.add_listener(listener);
    token.add_listener(listener);
    allowed_hosts.add_listener(listener);
}
void AgentServiceSettingsOption::remove_settings_listener(ConfigOption::Listener& listener){
    allowed_hosts.remove_listener(listener);
    token.remove_listener(listener);
    port.remove_listener(listener);
    bind_address.remove_listener(listener);
    this->remove_listener(listener);
}

std::vector<std::string> AgentServiceSettingsOption::allowed_host_list() const{
    std::vector<std::string> ret;
    std::string current;
    for (char ch : (std::string)allowed_hosts){
        if (ch == ',' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'){
            if (!current.empty()){
                ret.emplace_back(std::move(current));
                current.clear();
            }
            continue;
        }
        current += ch;
    }
    if (!current.empty()){
        ret.emplace_back(std::move(current));
    }
    return ret;
}

JsonValue AgentServiceSettingsOption::default_console() const{
    std::string text = default_console_json;
    if (text.empty()){
        return JsonValue();
    }
    try{
        return parse_json(text);
    }catch (const JsonParseException&){
        //  A hand-edited settings file: behave as if there were no default.
        return JsonValue();
    }
}

void AgentServiceSettingsOption::load_json(const JsonValue& json){
    GroupOption::load_json(json);
    refresh_default_console_text();
}

void AgentServiceSettingsOption::restore_defaults(){
    GroupOption::restore_defaults();
    refresh_default_console_text();
}

void AgentServiceSettingsOption::refresh_default_console_text(){
    default_console_text.set_text(AgentServer::describe_default_console(default_console()));
}

void AgentServiceSettingsOption::choose_default_console(){
    std::cout << "[DEBUG-dlgC] choose_default_console: opening" << std::endl;
    DefaultConsoleDialog dialog(QApplication::activeWindow(), default_console());
    int result = dialog.exec();
    std::cout << "[DEBUG-dlgB] exec() returned " << result << " (1 = Accepted, 0 = Rejected)" << std::endl;
    if (result != QDialog::Accepted){
        std::cout << "[DEBUG-dlgC] exec rejected" << std::endl;
        return;
    }
    JsonObject devices = dialog.chosen_devices();
    if (devices.size() == 0){
        default_console_json.set("");
    }else{
        default_console_json.set(devices.dump(0));
    }
    std::cout << "[DEBUG-dlgC] choosing done" << std::endl;
    refresh_default_console_text();
}

void AgentServiceSettingsOption::on_press(ButtonCell& button){
    if (&button == &generate_token){
        token.set(AgentServer::random_hex(24));
        return;
    }
    if (&button == &set_default_console){
        std::cout << "[DEBUG-dlgC] on_press: before choose_default_console" << std::endl;
        choose_default_console();
        std::cout << "[DEBUG-dlgC] on_press: choose_default_console returned" << std::endl;
        //  Debug probe for #41, not for merge: keep watching the GUI thread for 30 s
        //  after the dialog is gone. The freeze shows up in here.
        extend_gui_watchdog(30);
        return;
    }
    if (&button == &clear_default_console){
        default_console_json.set("");
        refresh_default_console_text();
        return;
    }
}



}
}
