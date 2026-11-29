/*  All Panel Lists
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The program lists the app offers, one per game or group, in the order the
 *  program selector (PanelLists.h) shows them. Code outside the GUI that needs
 *  the list of programs uses this too, so both see the same programs.
 */

#ifndef PokemonAutomation_AllPanelLists_H
#define PokemonAutomation_AllPanelLists_H

#include <memory>
#include <vector>
#include "CommonFramework/Panels/PanelList.h"

namespace PokemonAutomation{


//  Depends on the developer mode setting, so call it after the settings are loaded.
std::vector<std::unique_ptr<PanelListDescriptor>> make_all_panel_lists();


}
#endif
