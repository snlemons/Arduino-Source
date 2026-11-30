/*  Agent Server: Box Catalogue
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  read_box_catalogue: the catalogue a Box Sorter run writes
 *  (save_boxes_data_to_json() in Pokemon/Pokemon_CollectedPokemonInfo.h),
 *  named by its basename (Box Sorter's OUTPUT_FILE option), as agent-facing
 *  structured data. Shared by every backend: the backend only reads the
 *  file (AgentBackend::read_output_file()).
 */

#ifndef PokemonAutomation_AgentServer_BoxCatalogue_H
#define PokemonAutomation_AgentServer_BoxCatalogue_H

#include <cstddef>
#include <string>
#include "3rdParty-Core/nlohmann/json.hpp"

namespace PokemonAutomation{
namespace AgentServer{


inline const std::string BOX_SORTER_IDENTIFIER = "PokemonLZA:BoxSorter";

//  How an agent writes a catalogue: a Box Sorter dry run. read_box_catalogue's
//  description in AgentTools.json has these steps word for word (the tests
//  check that), and its errors quote them.
extern const std::string BOX_SORTER_DRY_RUN_STEPS;

//  BOX_SORTER_DRY_RUN_STEPS with "basename" in place of "<basename>".
std::string box_sorter_dry_run_steps(const std::string& basename);

//  The longest basename read_box_catalogue takes.
const size_t MAX_BOX_CATALOGUE_BASENAME_LENGTH = 64;

//  What is wrong with "basename" as a catalogue's basename (and so as Box
//  Sorter's OUTPUT_FILE for agents), e.g. "is a path, not a plain name", or
//  "" if nothing is. It must be 1 to MAX_BOX_CATALOGUE_BASENAME_LENGTH ASCII
//  letters, digits, '_' and '-', and not a name Windows reserves for a
//  device (CON, NUL, COM1, ...). So it can't be a path, hold "..", or name
//  another folder or drive.
std::string box_catalogue_basename_problem(const std::string& basename);

//  The catalogue's file name, "<basename>.json". Throws AgentToolError, saying
//  what to do, if box_catalogue_basename_problem() finds a problem.
std::string box_catalogue_file_name(const std::string& basename);

//  read_box_catalogue's result for the catalogue "file_name" holding "text".
//  Throws AgentToolError if "text" isn't a Box Sorter catalogue. Never
//  recurses into the file's values, so any file read_output_file() returns
//  is safe.
nlohmann::json box_catalogue_result(const std::string& file_name, const std::string& text);



}
}
#endif
