/*  Agent Server: Option Rules
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <map>
#include "AgentServer_BoxCatalogue.h"
#include "AgentServer_OptionRules.h"

namespace PokemonAutomation{
namespace AgentServer{

using nlohmann::json;



namespace{

//  One option a program must have when an agent runs it: "check" returns
//  what is wrong with a value, or "".
struct OptionRule{
    std::string option;
    std::string (*check)(const json& value);
};

std::string check_box_sorter_dry_run(const json& value){
    if (value == true){
        return "";
    }
    return "must be true for agents: Box Sorter without a dry run moves Pokemon. "
        "Set it with set_options {\"DRY_RUN\": true}";
}

std::string check_box_sorter_output_file(const json& value){
    if (!value.is_string()){
        return "must be a catalogue basename, e.g. \"agent_box_catalogue\"";
    }
    std::string problem = box_catalogue_basename_problem(value.get_ref<const std::string&>());
    if (problem.empty()){
        return "";
    }
    return problem + ". For agents it must be a basename read_box_catalogue can read, "
        "e.g. set_options {\"OUTPUT_FILE\": \"agent_box_catalogue\"}";
}

const std::map<std::string, std::vector<OptionRule>>& option_rules(){
    static const std::map<std::string, std::vector<OptionRule>> rules{
        {BOX_SORTER_IDENTIFIER, {
            {"DRY_RUN", check_box_sorter_dry_run},
            {"OUTPUT_FILE", check_box_sorter_output_file},
        }},
    };
    return rules;
}

std::string rule_problem(const OptionRule& rule, const json& value){
    std::string problem = rule.check(value);
    if (problem.empty()){
        return "";
    }
    return "option '" + rule.option + "' " + problem;
}

}



bool has_agent_option_rules(const std::string& identifier){
    return option_rules().contains(identifier);
}

std::string agent_option_problem(const std::string& identifier, const std::string& option, const json& value){
    auto program = option_rules().find(identifier);
    if (program == option_rules().end()){
        return "";
    }
    for (const OptionRule& rule : program->second){
        if (rule.option == option){
            return rule_problem(rule, value);
        }
    }
    return "";
}

std::vector<std::string> agent_options_problems(const std::string& identifier, const json& options){
    std::vector<std::string> ret;
    auto program = option_rules().find(identifier);
    if (program == option_rules().end()){
        return ret;
    }
    for (const OptionRule& rule : program->second){
        auto value = options.find(rule.option);
        std::string problem = rule_problem(rule, value == options.end() ? json() : *value);
        if (!problem.empty()){
            ret.emplace_back(std::move(problem));
        }
    }
    return ret;
}



}
}
