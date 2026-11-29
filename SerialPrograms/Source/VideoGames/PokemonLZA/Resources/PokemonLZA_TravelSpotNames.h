/*  Travel Spot Names
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The travel spots' slugs and names only, for code outside Legends Z-A
 *  (the agent API's list_locations tool). PokemonLZA_Locations.h has the rest.
 */

#ifndef PokemonAutomation_PokemonLZA_TravelSpotNames_H
#define PokemonAutomation_PokemonLZA_TravelSpotNames_H

#include <string>
#include <vector>

namespace PokemonAutomation{
namespace NintendoSwitch{
namespace PokemonLZA{


struct TravelSpotName{
    std::string slug;
    std::string display_name;
};

// TRAVEL_SPOTS()' slugs and names, in its order
std::vector<TravelSpotName> travel_spot_names();


}
}
}
#endif
