/*  Agent Server: Program Backend
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The production AgentBackend: answers from the app's program lists (the same
 *  ones the program selector shows, see AllPanelLists.h). Later tools add the
 *  program tracker (Integrations/ProgramTracker.h) and the main window here.
 */

#ifndef PokemonAutomation_AgentServer_ProgramBackend_H
#define PokemonAutomation_AgentServer_ProgramBackend_H

#include "AgentServer_Backend.h"

namespace PokemonAutomation{
namespace AgentServer{


class ProgramBackend : public AgentBackend{
public:
    //  Reads the program lists, which depend on the developer mode setting, so
    //  construct it after the settings are loaded.
    ProgramBackend();

    virtual std::vector<AgentProgramInfo> list_programs() const override;

private:
    //  Built once: the lists only change when the app restarts.
    const std::vector<AgentProgramInfo> m_programs;
};



}
}
#endif
