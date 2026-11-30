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


const std::string BOX_SORTER_DRY_RUN_STEPS =
    "open_program \"" + BOX_SORTER_IDENTIFIER + "\", "
    "set_options {\"DRY_RUN\": true, \"OUTPUT_FILE\": \"<basename>\", \"NUM_BOXES\": <boxes>}, "
    "start_program, then wait_for_program until it has stopped with last_stop \"finished\"";

std::string box_sorter_dry_run_steps(const std::string& basename){
    const std::string placeholder = "<basename>";
    std::string steps = BOX_SORTER_DRY_RUN_STEPS;
    steps.replace(steps.find(placeholder), placeholder.size(), basename);
    return steps;
}



namespace{

//  What an agent should do when the catalogue it asked for can't be used.
const std::string RUN_DRY_RUN_AGAIN =
    "run Box Sorter again with a dry run (" + BOX_SORTER_DRY_RUN_STEPS + "), then call read_box_catalogue";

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

//  The errors name the entry by its place in the file and never quote its
//  value: dump() recurses (a deeply nested file would overflow the stack),
//  and a value can be as large as the file.
[[noreturn]] void not_a_catalogue(const std::string& file_name, const std::string& why){
    throw AgentToolError("\"" + file_name + "\" isn't a Box Sorter catalogue (" + why + "); " + RUN_DRY_RUN_AGAIN);
}

std::string entry_name(size_t position){
    return "entry " + std::to_string(position + 1);
}

//  The non-negative integer "key" of the entry at "position", which must be
//  below "limit".
size_t entry_index(const std::string& file_name, size_t position, const json& entry, const char* key, size_t limit){
    auto iter = entry.find(key);
    if (iter == entry.end() || !iter->is_number_unsigned() || iter->get<size_t>() >= limit){
        not_a_catalogue(file_name, entry_name(position) + " has no valid \"" + key + "\"");
    }
    return iter->get<size_t>();
}

bool entry_flag(const std::string& file_name, size_t position, const json& entry, const char* key){
    auto iter = entry.find(key);
    if (iter == entry.end() || !iter->is_boolean()){
        not_a_catalogue(file_name, entry_name(position) + " is a Pokemon with no true/false \"" + key + "\"");
    }
    return iter->get<bool>();
}

}



std::string box_catalogue_basename_problem(const std::string& basename){
    if (basename.empty()){
        return "is empty";
    }
    //  The character rule below refuses all of these too; this check only
    //  gives paths their own message.
    if (basename.find_first_of("/\\:") != std::string::npos || basename.find("..") != std::string::npos){
        return "is a path, not a plain name: only SerialPrograms' own output folder is used";
    }
    if (basename.ends_with(".json")){
        return "ends with \".json\", which is added to it";
    }
    if (basename.size() > MAX_BOX_CATALOGUE_BASENAME_LENGTH ||
        !std::all_of(basename.begin(), basename.end(), is_basename_character)
    ){
        return "may only have ASCII letters, digits, '_' and '-', at most " +
            std::to_string(MAX_BOX_CATALOGUE_BASENAME_LENGTH) + " of them";
    }
    if (is_windows_device_name(basename)){
        return "names a device on Windows, not a file";
    }
    return "";
}

std::string box_catalogue_file_name(const std::string& basename){
    std::string problem = box_catalogue_basename_problem(basename);
    if (!problem.empty()){
        throw AgentToolError(
            "basename " + problem + ". Pass the OUTPUT_FILE Box Sorter's dry run wrote, "
            "a plain name such as \"agent_box_catalogue\"; if it had another one, " + RUN_DRY_RUN_AGAIN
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
    for (size_t position = 0; position < catalogue.size(); position++){
        const json& slot = catalogue[position];
        if (!slot.is_object()){
            not_a_catalogue(file_name, entry_name(position) + " isn't an object");
        }
        size_t box = entry_index(file_name, position, slot, "box", SIZE_MAX);
        size_t row = entry_index(file_name, position, slot, "row", Pokemon::BOX_ROWS);
        size_t column = entry_index(file_name, position, slot, "column", Pokemon::BOX_COLS);
        boxes = std::max(boxes, box + 1);

        //  Box Sorter writes only the position of an empty slot.
        auto name = slot.find("name");
        if (name == slot.end()){
            continue;
        }
        if (!name->is_string() || name->get_ref<const std::string&>().empty()){
            not_a_catalogue(file_name, entry_name(position) + " has a \"name\" that isn't a species slug");
        }
        const std::string& species = name->get_ref<const std::string&>();
        const Pokemon::PokemonNames* names = Pokemon::get_pokemon_name_nothrow(species);
        bool shiny = entry_flag(file_name, position, slot, "shiny");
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
            {"alpha", entry_flag(file_name, position, slot, "alpha")},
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
