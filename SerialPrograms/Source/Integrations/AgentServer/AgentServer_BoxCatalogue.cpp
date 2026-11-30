/*  Agent Server: Box Catalogue
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <algorithm>
#include <array>
#include <cstdint>
#include "Pokemon/Pokemon_BoxCursor.h"
#include "Pokemon/Resources/Pokemon_PokemonNames.h"
#include "AgentServer_Backend.h"
#include "AgentServer_BoxCatalogue.h"

namespace PokemonAutomation{
namespace AgentServer{

using nlohmann::json;



namespace{

//  What an agent should do when the catalogue it asked for can't be used.
const std::string RUN_DRY_RUN_AGAIN =
    "run Box Sorter again with dry run (see read_box_catalogue's description), then call read_box_catalogue";

bool is_basename_character(char c){
    return ('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') || ('0' <= c && c <= '9') || c == '_' || c == '-';
}

//  Windows opens a device instead of a file for these names, even with an
//  extension.
bool is_windows_device_name(const std::string& basename){
    std::string upper = basename;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](char c){
        return 'a' <= c && c <= 'z' ? (char)(c - 'a' + 'A') : c;
    });
    static const std::array<const char*, 4> NAMES{"CON", "PRN", "AUX", "NUL"};
    for (const char* name : NAMES){
        if (upper == name){
            return true;
        }
    }
    return upper.size() == 4
        && (upper.starts_with("COM") || upper.starts_with("LPT"))
        && '0' <= upper[3] && upper[3] <= '9';
}

[[noreturn]] void not_a_catalogue(const std::string& file_name, const std::string& why){
    throw AgentToolError("\"" + file_name + "\" isn't a Box Sorter catalogue (" + why + "); " + RUN_DRY_RUN_AGAIN);
}

//  The non-negative integer "key" of "entry", which must be below "limit".
size_t entry_index(const std::string& file_name, const json& entry, const char* key, size_t limit){
    auto iter = entry.find(key);
    if (iter == entry.end() || !iter->is_number_unsigned() || iter->get<size_t>() >= limit){
        not_a_catalogue(file_name, "a slot has no valid \"" + std::string(key) + "\": " + entry.dump());
    }
    return iter->get<size_t>();
}

bool entry_flag(const std::string& file_name, const json& entry, const char* key){
    auto iter = entry.find(key);
    if (iter == entry.end() || !iter->is_boolean()){
        not_a_catalogue(file_name, "a Pokemon has no true/false \"" + std::string(key) + "\": " + entry.dump());
    }
    return iter->get<bool>();
}

}



std::string box_catalogue_file_name(const std::string& basename){
    const std::string example = "e.g. \"agent_box_catalogue\"";
    if (basename.empty()){
        throw AgentToolError("basename is empty: pass the OUTPUT_FILE you set on Box Sorter, " + example);
    }
    if (basename.find_first_of("/\\:") != std::string::npos || basename.find("..") != std::string::npos){
        throw AgentToolError(
            "basename must be a plain name, not a path: read_box_catalogue reads only SerialPrograms' own output folder. "
            "Set Box Sorter's OUTPUT_FILE to a plain name, " + example + ", run it again with dry run, and pass that name"
        );
    }
    if (basename.ends_with(".json")){
        throw AgentToolError(
            "pass the basename without \".json\" (Box Sorter's OUTPUT_FILE option), e.g. \"" +
            basename.substr(0, basename.size() - 5) + "\""
        );
    }
    if (basename.size() > MAX_BOX_CATALOGUE_BASENAME_LENGTH ||
        !std::all_of(basename.begin(), basename.end(), is_basename_character)
    ){
        throw AgentToolError(
            "basename may only have ASCII letters, digits, '_' and '-', at most " +
            std::to_string(MAX_BOX_CATALOGUE_BASENAME_LENGTH) + " of them. "
            "Set Box Sorter's OUTPUT_FILE to such a name, " + example + ", run it again with dry run, and pass that name"
        );
    }
    if (is_windows_device_name(basename)){
        throw AgentToolError(
            "\"" + basename + "\" names a device on Windows, not a file. "
            "Set Box Sorter's OUTPUT_FILE to another name, " + example + ", run it again with dry run, and pass that name"
        );
    }
    return basename + ".json";
}


json box_catalogue_result(const std::string& file_name, const std::string& text){
    json catalogue = json::parse(text, nullptr, false);
    if (catalogue.is_discarded()){
        not_a_catalogue(file_name, "it isn't valid JSON");
    }
    if (!catalogue.is_array()){
        not_a_catalogue(file_name, "it isn't a JSON array of slots");
    }

    json entries = json::array();
    size_t boxes = 0;
    size_t shinies = 0;
    for (const json& slot : catalogue){
        if (!slot.is_object()){
            not_a_catalogue(file_name, "a slot isn't an object: " + slot.dump());
        }
        size_t box = entry_index(file_name, slot, "box", SIZE_MAX);
        size_t row = entry_index(file_name, slot, "row", Pokemon::BOX_ROWS);
        size_t column = entry_index(file_name, slot, "column", Pokemon::BOX_COLS);
        boxes = std::max(boxes, box + 1);

        //  Box Sorter writes only the position of an empty slot.
        auto name = slot.find("name");
        if (name == slot.end()){
            continue;
        }
        if (!name->is_string() || name->get<std::string>().empty()){
            not_a_catalogue(file_name, "a Pokemon's \"name\" isn't a species slug: " + slot.dump());
        }
        const std::string& species = name->get_ref<const std::string&>();
        const Pokemon::PokemonNames* names = Pokemon::get_pokemon_name_nothrow(species);
        bool shiny = entry_flag(file_name, slot, "shiny");
        shinies += shiny ? 1 : 0;

        //  Box, row, column and slot count from 1, as the game shows them.
        entries.push_back({
            {"box", box + 1},
            {"slot", row * Pokemon::BOX_COLS + column + 1},
            {"row", row + 1},
            {"column", column + 1},
            {"species", species},
            {"display_name", names == nullptr ? json() : json(names->display_name())},
            {"shiny", shiny},
            {"alpha", entry_flag(file_name, slot, "alpha")},
        });
    }

    size_t pokemon = entries.size();
    return {
        {"file", file_name},
        {"boxes", boxes},
        {"slots", catalogue.size()},
        {"pokemon", pokemon},
        {"shiny", shinies},
        {"entries", std::move(entries)},
    };
}



}
}
