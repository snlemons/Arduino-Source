/*  Agent Server: Program Backend
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include "CommonFramework/Panels/OptionsPanel.h"
#include "AllPanelLists.h"
#include "AgentServer_ProgramBackend.h"

namespace PokemonAutomation{
namespace AgentServer{



namespace{

//  "---- Shiny Hunting ----" -> "Shiny Hunting"
std::string heading_text(const std::string& display_name){
    size_t start = display_name.find_first_not_of("- ");
    if (start == std::string::npos){
        return "";
    }
    size_t end = display_name.find_last_not_of("- ");
    return display_name.substr(start, end - start + 1);
}

std::vector<AgentProgramInfo> read_program_lists(){
    std::vector<AgentProgramInfo> ret;
    for (const std::unique_ptr<PanelListDescriptor>& list : make_all_panel_lists()){
        std::string section;
        for (const PanelEntry& entry : list->make_panels()){
            const PanelDescriptor* descriptor = entry.descriptor.get();
            if (descriptor == nullptr){
                section = heading_text(entry.display_name);
                continue;
            }
            //  Settings panels can't be started, so they are not programs.
            if (dynamic_cast<const OptionsPanelDescriptor*>(descriptor) != nullptr){
                continue;
            }
            AgentProgramInfo info;
            info.identifier = descriptor->identifier();
            info.display_name = descriptor->display_name();
            info.category = descriptor->category();
            info.section = section;
            ret.emplace_back(std::move(info));
        }
    }
    return ret;
}

}



ProgramBackend::ProgramBackend()
    : m_programs(read_program_lists())
{}

std::vector<AgentProgramInfo> ProgramBackend::list_programs() const{
    return m_programs;
}



}
}
