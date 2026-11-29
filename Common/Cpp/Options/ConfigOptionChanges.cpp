/*  Config Option Changes
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <exception>
#include <set>
#include "Common/Cpp/Exceptions.h"
#include "Common/Cpp/Json/JsonValue.h"
#include "Common/Cpp/Json/JsonArray.h"
#include "Common/Cpp/Json/JsonObject.h"
#include "ConfigOption.h"
#include "ConfigOptionChanges.h"

namespace PokemonAutomation{



namespace{

//  Values longer than this are cut short in error messages.
const size_t MAX_VALUE_TEXT = 200;


//  A value "changes" gives an option, and where.
struct RequestedValue{
    std::vector<std::string> path;
    const JsonValue* value;
};

std::string path_name(const std::vector<std::string>& path){
    std::string ret;
    for (const std::string& key : path){
        if (!ret.empty()){
            ret += ".";
        }
        ret += key;
    }
    return ret;
}

std::string value_text(const JsonValue& value){
    std::string text = value.dump(-1);
    if (text.size() > MAX_VALUE_TEXT){
        text = text.substr(0, MAX_VALUE_TEXT) + "...";
    }
    return text;
}

std::string type_name(const JsonValue& value){
    if (value.is_boolean()){
        return "true or false";
    }
    if (value.is_integer()){
        return "a whole number";
    }
    if (value.is_float()){
        return "a number";
    }
    if (value.is_string()){
        return "a string";
    }
    if (value.is_array()){
        return "an array";
    }
    if (value.is_object()){
        return "an object";
    }
    return "null";
}

//  Whether "requested" has the type of "current": a whole number is also a
//  number.
bool same_type(const JsonValue& current, const JsonValue& requested){
    if (current.is_float() && !current.is_integer()){
        return requested.is_float();
    }
    return type_name(current) == type_name(requested);
}

//  Like ==, but numbers compare by value: 1 is the same as 1.0.
bool same_value(const JsonValue& x, const JsonValue& y){
    if (x.is_float() && y.is_float() && !(x.is_integer() && y.is_integer())){
        return x.to_double_default() == y.to_double_default();
    }
    const JsonArray* x_array = x.to_array();
    const JsonArray* y_array = y.to_array();
    if (x_array != nullptr && y_array != nullptr){
        if (x_array->size() != y_array->size()){
            return false;
        }
        for (size_t c = 0; c < x_array->size(); c++){
            if (!same_value((*x_array)[c], (*y_array)[c])){
                return false;
            }
        }
        return true;
    }
    const JsonObject* x_object = x.to_object();
    const JsonObject* y_object = y.to_object();
    if (x_object != nullptr && y_object != nullptr){
        if (x_object->size() != y_object->size()){
            return false;
        }
        for (const auto& item : *x_object){
            const JsonValue* other = y_object->get_value(item.first);
            if (other == nullptr || !same_value(item.second, *other)){
                return false;
            }
        }
        return true;
    }
    return x == y;
}

const JsonValue* find_value(const JsonValue& root, const std::vector<std::string>& path){
    const JsonValue* value = &root;
    for (const std::string& key : path){
        const JsonObject* object = value->to_object();
        if (object == nullptr){
            return nullptr;
        }
        value = object->get_value(key);
        if (value == nullptr){
            return nullptr;
        }
    }
    return value;
}


//  Writes "current" with "changes" merged in to "merged" (which starts as
//  the part of "current" to keep). Adds an error for each key "current"
//  doesn't have, and each value to set to "requested".
void merge_changes(
    std::vector<std::string>& path,
    const JsonObject& current, const JsonObject& changes,
    JsonObject& merged,
    std::vector<std::string>& errors,
    std::vector<RequestedValue>& requested
){
    for (const auto& item : changes){
        path.emplace_back(item.first);
        const JsonValue* now = current.get_value(item.first);
        const JsonObject* now_object = now == nullptr ? nullptr : now->to_object();
        const JsonObject* change_object = item.second.to_object();
        if (now == nullptr){
            errors.emplace_back("unknown option '" + path_name(path) + "'");
        }else if (now_object != nullptr && change_object != nullptr){
            JsonObject child = now_object->clone();
            merge_changes(path, *now_object, *change_object, child, errors, requested);
            merged[item.first] = std::move(child);
        }else{
            merged[item.first] = item.second.clone();
            requested.emplace_back(RequestedValue{path, &item.second});
        }
        path.pop_back();
    }
}


//  Why option "name" doesn't hold the value it was given.
std::string rejection(
    const std::string& name,
    const JsonValue& requested,
    const JsonValue& before,
    const JsonValue* after
){
    if (!same_type(before, requested)){
        return "option '" + name + "' takes " + type_name(before) + ", not " + type_name(requested);
    }
    if (after == nullptr || same_value(*after, before)){
        return "option '" + name + "' doesn't allow " + value_text(requested) +
            " (out of range, or not one of its choices); it is " + value_text(before);
    }
    return "option '" + name + "' can't hold " + value_text(requested) + " (it would become " + value_text(*after) +
        "): out of range, or not in the form it takes";
}

std::string option_names(const std::vector<RequestedValue>& requested){
    std::string ret = requested.size() == 1 ? "option " : "options ";
    for (size_t c = 0; c < requested.size(); c++){
        if (c != 0){
            ret += ", ";
        }
        ret += "'" + path_name(requested[c].path) + "'";
    }
    return ret;
}

//  The options' validity error: "check_validity"'s if given, else their own.
std::string validity_error(const ConfigOption& options, const std::function<std::string()>& check_validity){
    return check_validity ? check_validity() : options.check_validity();
}

//  Puts "options" back as "before" was: the top-level options in "touched"
//  and any whose saved form differs now. If that doesn't do it (a listener
//  changed others meanwhile), loads all of "before". Returns whether the
//  options are as they were.
bool restore_options(ConfigOption& options, const JsonValue& before, const std::set<std::string>& touched){
    const JsonValue now = options.to_json();
    const JsonObject* now_object = now.to_object();
    JsonObject restore;
    for (const auto& item : *before.to_object()){
        const JsonValue* current = now_object == nullptr ? nullptr : now_object->get_value(item.first);
        if (touched.contains(item.first) || current == nullptr || *current != item.second){
            restore[item.first] = item.second.clone();
        }
    }
    options.load_json(JsonValue(std::move(restore)));
    if (options.to_json() == before){
        return true;
    }
    options.load_json(before);
    return options.to_json() == before;
}

std::string exception_text(){
    try{
        throw;
    }catch (const Exception& e){
        return e.message();
    }catch (const std::exception& e){
        return e.what();
    }catch (...){
        return "unknown exception";
    }
}

}



std::vector<std::string> apply_option_changes(
    ConfigOption& options,
    const JsonObject& changes,
    const std::function<std::string()>& check_validity
){
    const JsonValue before = options.to_json();
    const JsonObject* current = before.to_object();
    if (current == nullptr){
        return {"these options can't be changed by name"};
    }

    std::vector<std::string> errors;
    std::vector<RequestedValue> requested;
    std::vector<std::string> path;
    JsonObject update;
    merge_changes(path, *current, changes, update, errors, requested);
    if (requested.empty()){
        return errors;
    }
    std::set<std::string> touched;
    for (const auto& item : update){
        touched.insert(item.first);
    }

    try{
        //  Load even if some names are unknown, to report every rejected
        //  value. BatchOption::load_json() leaves the options "update"
        //  doesn't name as they are.
        const std::string invalid_before = validity_error(options, check_validity);
        options.load_json(JsonValue(std::move(update)));

        const JsonValue after = options.to_json();
        for (const RequestedValue& item : requested){
            const JsonValue* now = find_value(after, item.path);
            if (now == nullptr || !same_value(*now, *item.value)){
                errors.emplace_back(rejection(path_name(item.path), *item.value, *find_value(before, item.path), now));
            }
        }
        if (errors.empty()){
            std::string invalid_after = validity_error(options, check_validity);
            if (!invalid_after.empty() && invalid_after != invalid_before){
                errors.emplace_back("with " + option_names(requested) + " changed, the options are invalid: " + invalid_after);
            }
        }
    }catch (...){
        errors.emplace_back("changing the options failed: " + exception_text());
    }
    if (errors.empty()){
        return errors;
    }

    bool restored = false;
    try{
        restored = restore_options(options, before, touched);
    }catch (...){
        //  Reported below.
    }
    if (!restored){
        errors.emplace_back("some options could not be put back as they were; read them again before changing them");
    }
    return errors;
}



}
