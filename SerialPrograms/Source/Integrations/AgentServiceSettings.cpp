/*  Agent Service Settings
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <iostream>
#include <memory>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFocusEvent>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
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
