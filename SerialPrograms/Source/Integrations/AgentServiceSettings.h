/*  Agent Service Settings
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The "Agent API" group in Global Settings: whether the agent service runs,
 *  where it listens, its access token, which Host names it accepts, and its
 *  status line (agent connected, last action). AgentServiceManager reads these
 *  settings and writes the status line; this class only holds them.
 */

#ifndef PokemonAutomation_AgentServiceSettings_H
#define PokemonAutomation_AgentServiceSettings_H

#include <string>
#include <vector>
#include "Common/Cpp/Json/JsonValue.h"
#include "Common/Cpp/Options/GroupOption.h"
#include "Common/Cpp/Options/ButtonOption.h"
#include "Common/Cpp/Options/SimpleIntegerOption.h"
#include "Common/Cpp/Options/StaticTextOption.h"
#include "Common/Cpp/Options/StringOption.h"

namespace PokemonAutomation{
namespace Integration{


class AgentServiceSettingsOption : public GroupOption, private ButtonListener{
public:
    ~AgentServiceSettingsOption();
    AgentServiceSettingsOption();

    //  Add/remove `listener` on every setting that affects the running service
    //  (the group's checkbox and all fields, not the status line).
    void add_settings_listener(ConfigOption::Listener& listener);
    void remove_settings_listener(ConfigOption::Listener& listener);

    //  `allowed_hosts` split at commas and whitespace, without empty entries.
    std::vector<std::string> allowed_host_list() const;

    //  The console that open_program fills into a program whose devices are not
    //  chosen: ConsoleSetup JSON holding only "Controller" and "Video". Null
    //  when the user has not chosen one.
    JsonValue default_console() const;


private:
    virtual void load_json(const JsonValue& json) override;
    virtual void restore_defaults() override;
    virtual void on_press(ButtonCell& button) override;

    void choose_default_console();
    void refresh_default_console_text();


public:
    StaticTextOption status;
    StringOption bind_address;
    SimpleIntegerOption<uint16_t> port;
    StringOption token;
    ButtonOption generate_token;
    StringOption allowed_hosts;
    StaticTextOption default_console_text;
    ButtonOption set_default_console;
    ButtonOption clear_default_console;
    //  Hidden: `default_console()` parses it.
    StringOption default_console_json;
};



}
}
#endif
