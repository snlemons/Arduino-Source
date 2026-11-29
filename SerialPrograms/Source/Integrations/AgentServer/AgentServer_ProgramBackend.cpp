/*  Agent Server: Program Backend
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <chrono>
#include <map>
#include "CommonFramework/Panels/OptionsPanel.h"
#include "Integrations/ProgramTracker.h"
#include "AllPanelLists.h"
#include "AgentServer_ProgramBackend.h"

namespace PokemonAutomation{
namespace AgentServer{



namespace{

//  How long open_program waits for the GUI thread to open the panel. Opening
//  one takes well under a second; the GUI thread can be held up by a dialog
//  box the user has open.
const std::chrono::seconds OPEN_PROGRAM_TIMEOUT(30);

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

void ProgramBackend::open_program(const std::string& identifier){
    std::string error = ProgramTracker::instance().open_program(identifier, OPEN_PROGRAM_TIMEOUT);
    if (!error.empty()){
        throw AgentToolError(error);
    }
}

std::optional<AgentProgramStatus> ProgramBackend::program_status() const{
    //  The main window has one panel open, so normally one program is
    //  tracked. While a panel replaces another, both are: the new panel's
    //  program is made, and so tracked, before the old panel is closed
    //  (PanelListWidget::handle_panel_clicked(), then MainWindow::load_panel()).
    //  The tracker's ids only rise, so the highest id, the last entry, is the
    //  program that is open or about to be.
    std::map<uint64_t, ProgramTrackingState> programs = ProgramTracker::instance().all_programs();
    if (programs.empty()){
        return std::nullopt;
    }
    const ProgramTrackingState& program = programs.rbegin()->second;
    return AgentProgramStatus{program.program_name, program.state, program.stats, program.last_state_change};
}



}
}
