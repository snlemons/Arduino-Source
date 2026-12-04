/*  Agent Server: Default console
 *
 *  From: https://github.com/PokemonAutomation/
 */

#include <string>
#include "Common/Cpp/Json/JsonArray.h"
#include "Common/Cpp/Json/JsonObject.h"
#include "AgentServer_DefaultConsole.h"

namespace PokemonAutomation{
namespace AgentServer{


namespace{


//  A device entry is written as a string ("COM8") or as an object of strings.
bool device_entry_is_empty(const JsonValue& entry){
    if (entry.is_null()){
        return true;
    }
    const std::string* str = entry.to_string();
    if (str != nullptr){
        return str->empty();
    }
    const JsonObject* obj = entry.to_object();
    if (obj != nullptr){
        for (const auto& item : *obj){
            if (!device_entry_is_empty(item.second)){
                return false;
            }
        }
        return true;
    }
    const JsonArray* array = entry.to_array();
    if (array != nullptr){
        return array->empty();
    }
    return false;
}


//  The device an entry names, for the settings line: a string as written, or
//  the first non-empty string inside an object.
std::string device_entry_label(const JsonValue& entry){
    const std::string* str = entry.to_string();
    if (str != nullptr){
        return *str;
    }
    const JsonObject* obj = entry.to_object();
    if (obj != nullptr){
        for (const auto& item : *obj){
            std::string label = device_entry_label(item.second);
            if (!label.empty()){
                return label;
            }
        }
    }
    return std::string();
}


//  Controller {EnableInput, Interface, <interface>: <device>}.
bool read_controller(const JsonValue& console_setup, std::string& interface_name, std::string& device_name){
    const JsonObject* obj = console_setup.to_object();
    if (obj == nullptr){
        return false;
    }
    const JsonValue* controller = obj->get_value("Controller");
    if (controller == nullptr){
        return false;
    }
    const JsonObject* controller_obj = controller->to_object();
    if (controller_obj == nullptr){
        return false;
    }
    const std::string* interface = controller_obj->get_string("Interface");
    if (interface == nullptr || interface->empty()){
        return false;
    }
    const JsonValue* entry = controller_obj->get_value(*interface);
    if (entry == nullptr || device_entry_is_empty(*entry)){
        return false;
    }
    interface_name = *interface;
    device_name = device_entry_label(*entry);
    return true;
}


//  Video {SourceType, <source type>: <source>}.
bool read_video(const JsonValue& console_setup, std::string& source_type, std::string& source_name){
    const JsonObject* obj = console_setup.to_object();
    if (obj == nullptr){
        return false;
    }
    const JsonValue* video = obj->get_value("Video");
    if (video == nullptr){
        return false;
    }
    const JsonObject* video_obj = video->to_object();
    if (video_obj == nullptr){
        return false;
    }
    const std::string* type = video_obj->get_string("SourceType");
    if (type == nullptr || *type == "None"){
        return false;
    }
    const JsonValue* entry = video_obj->get_value(*type);
    if (entry == nullptr || device_entry_is_empty(*entry)){
        return false;
    }
    source_type = *type;
    source_name = device_entry_label(*entry);
    return true;
}


//  Audio {InputSourceType, <input source type>: <device or file>}.
bool read_audio(const JsonValue& console_setup, std::string& source_type, std::string& source_name){
    const JsonObject* obj = console_setup.to_object();
    if (obj == nullptr){
        return false;
    }
    const JsonValue* audio = obj->get_value("Audio");
    if (audio == nullptr){
        return false;
    }
    const JsonObject* audio_obj = audio->to_object();
    if (audio_obj == nullptr){
        return false;
    }
    const std::string* type = audio_obj->get_string("InputSourceType");
    if (type == nullptr || *type == "InputSource_None"){
        return false;
    }
    const JsonValue* entry = audio_obj->get_value(*type);
    if (entry == nullptr || device_entry_is_empty(*entry)){
        return false;
    }
    source_type = *type;
    source_name = device_entry_label(*entry);
    return true;
}


}


bool console_controller_is_set(const JsonValue& console_setup){
    std::string interface_name, device_name;
    return read_controller(console_setup, interface_name, device_name);
}
bool console_video_is_set(const JsonValue& console_setup){
    std::string source_type, source_name;
    return read_video(console_setup, source_type, source_name);
}
bool console_audio_is_set(const JsonValue& console_setup){
    std::string source_type, source_name;
    return read_audio(console_setup, source_type, source_name);
}


JsonObject console_setup_devices(const JsonValue& console_setup){
    JsonObject devices;

    const JsonObject* obj = console_setup.to_object();
    if (obj == nullptr){
        return devices;
    }
    if (console_controller_is_set(console_setup)){
        devices["Controller"] = obj->get_value("Controller")->clone();
    }
    if (console_video_is_set(console_setup)){
        devices["Video"] = obj->get_value("Video")->clone();
    }
    if (console_audio_is_set(console_setup)){
        devices["Audio"] = obj->get_value("Audio")->clone();
    }

    return devices;
}


JsonObject missing_console_devices(const JsonValue& current, const JsonValue& default_console){
    JsonObject devices;

    const JsonObject* defaults = default_console.to_object();
    if (defaults == nullptr){
        return devices;
    }
    if (!console_controller_is_set(current) && console_controller_is_set(default_console)){
        devices["Controller"] = defaults->get_value("Controller")->clone();
    }
    if (!console_video_is_set(current) && console_video_is_set(default_console)){
        devices["Video"] = defaults->get_value("Video")->clone();
    }
    if (!console_audio_is_set(current) && console_audio_is_set(default_console)){
        devices["Audio"] = defaults->get_value("Audio")->clone();
    }

    return devices;
}


//  The words the settings line uses for an audio source type; the raw enum names read poorly there.
std::string audio_source_label(const std::string& source_type){
    if (source_type == "InputSource_Device"){
        return "device";
    }
    if (source_type == "InputSource_File"){
        return "file";
    }
    return source_type;
}


std::string describe_default_console(const JsonValue& default_console){
    std::string controller_interface, controller_name;
    std::string video_type, video_name;
    std::string audio_type, audio_name;

    bool has_controller = read_controller(default_console, controller_interface, controller_name);
    bool has_video = read_video(default_console, video_type, video_name);
    bool has_audio = read_audio(default_console, audio_type, audio_name);
    if (!has_controller && !has_video && !has_audio){
        return "Default console: none";
    }

    std::string line = "Default console: ";
    if (has_controller){
        line += "controller " + controller_interface + " (" + controller_name + ")";
    }else{
        line += "no controller";
    }
    line += ", ";
    if (has_video){
        line += "capture card " + video_type + " (" + video_name + ")";
    }else{
        line += "no capture card";
    }
    line += ", ";
    if (has_audio){
        line += "audio " + audio_source_label(audio_type) + " (" + audio_name + ")";
    }else{
        line += "no audio";
    }
    return line;
}


}
}
