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

//  How long get_options and set_options wait for the GUI thread to read or
//  change the options, which takes milliseconds, for the same reason.
const std::chrono::seconds OPTIONS_TIMEOUT(30);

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

//  The tracked program that is open, with its tracker id, or nothing.
std::optional<std::pair<uint64_t, ProgramTrackingState>> open_tracked_program(){
    return ProgramTracker::instance().open_program_state();
}

//  ProgramTracker::start_program() or stop_program() on "program_id", if it
//  is still the open program.
void control_program(
    uint64_t program_id,
    std::string (ProgramTracker::*control)(uint64_t, std::string*)
){
    std::optional<std::pair<uint64_t, ProgramTrackingState>> program = open_tracked_program();
    if (!program || program->first != program_id){
        throw AgentToolError(PROGRAM_CHANGED_ERROR);
    }
    std::string program_error;
    std::string error = (ProgramTracker::instance().*control)(program_id, &program_error);
    if (!error.empty()){
        //  It is no longer tracked, or is being destroyed: its panel closed.
        throw AgentToolError(PROGRAM_CHANGED_ERROR);
    }
    if (!program_error.empty()){
        throw AgentToolError(program_error);
    }
}

}



ProgramBackend::ProgramBackend()
    : m_programs(read_program_lists())
{
    ProgramTracker::instance().add_state_listener(*this);
}
ProgramBackend::~ProgramBackend(){
    ProgramTracker::instance().remove_state_listener(*this);
}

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
    std::optional<std::pair<uint64_t, ProgramTrackingState>> tracked = open_tracked_program();
    if (!tracked){
        return std::nullopt;
    }
    const ProgramTrackingState& program = tracked->second;
    return AgentProgramStatus{
        program.program_name, program.state, program.stats, program.last_state_change, program.last_stop,
        tracked->first
    };
}

//  Not on the GUI thread: like the Discord bot's start and stop commands,
//  these call the program session, which is thread-safe and tells the panel
//  (on the GUI thread) about the state change. The program checks its state
//  again, under its own lock.
void ProgramBackend::start_program(uint64_t program_id){
    control_program(program_id, &ProgramTracker::start_program);
}
void ProgramBackend::stop_program(uint64_t program_id){
    control_program(program_id, &ProgramTracker::stop_program);
}

StateChangeSignal& ProgramBackend::program_state_changes(){
    return m_state_changes;
}
void ProgramBackend::on_program_state_changed(){
    m_state_changes.notify();
}

AgentProgramOptions ProgramBackend::get_options() const{
    AgentProgramOptions ret;
    std::string error = ProgramTracker::instance().get_options(ret.identifier, ret.options, OPTIONS_TIMEOUT);
    if (!error.empty()){
        throw AgentToolError(error);
    }
    return ret;
}

AgentProgramOptions ProgramBackend::set_options(const JsonObject& changes){
    AgentProgramOptions ret;
    std::vector<std::string> errors;
    std::string error = ProgramTracker::instance().set_options(
        changes, errors,
        ret.identifier, ret.options,
        OPTIONS_TIMEOUT
    );
    if (!error.empty()){
        throw AgentToolError(error);
    }
    if (!errors.empty()){
        throw rejected_options_error(errors);
    }
    return ret;
}



}
}
