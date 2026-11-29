/*  Agent Server: Program Backend
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The production AgentBackend. Programs are listed from the app's program
 *  lists (the same ones the program selector shows, see AllPanelLists.h), and
 *  opened and read through the program tracker (Integrations/ProgramTracker.h),
 *  which opens them in the main window's program list.
 */

#ifndef PokemonAutomation_AgentServer_ProgramBackend_H
#define PokemonAutomation_AgentServer_ProgramBackend_H

#include "Integrations/ProgramTracker.h"
#include "AgentServer_Backend.h"

namespace PokemonAutomation{
namespace AgentServer{


class ProgramBackend : public AgentBackend, private ProgramTracker::StateListener{
public:
    //  Reads the program lists, which depend on the developer mode setting, so
    //  construct it after the settings are loaded.
    ProgramBackend();
    virtual ~ProgramBackend();

    virtual std::vector<AgentProgramInfo> list_programs() const override;
    virtual void open_program(const std::string& identifier) override;
    virtual std::optional<AgentProgramStatus> program_status() const override;
    virtual void start_program(uint64_t program_id) override;
    virtual void stop_program(uint64_t program_id) override;
    virtual StateChangeSignal& program_state_changes() override;
    virtual AgentProgramOptions get_options() const override;
    virtual AgentProgramOptions set_options(const JsonObject& changes) override;

private:
    //  ProgramTracker::StateListener
    virtual void on_program_state_changed() override;

private:
    //  Built once: the lists only change when the app restarts.
    const std::vector<AgentProgramInfo> m_programs;
    StateChangeSignal m_state_changes;
};



}
}
#endif
