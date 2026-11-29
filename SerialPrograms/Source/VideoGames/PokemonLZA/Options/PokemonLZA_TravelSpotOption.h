/*  Travel Spot Option
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#ifndef PokemonAutomation_PokemonLZA_TravelSpotOption_H
#define PokemonAutomation_PokemonLZA_TravelSpotOption_H

#include "Common/Cpp/Options/EnumDropdownOption.h"
#include "VideoGames/PokemonLZA/Resources/PokemonLZA_Locations.h"

namespace PokemonAutomation{
namespace NintendoSwitch{
namespace PokemonLZA{


// A choice of one of TRAVEL_SPOTS(), saved as its slug
class TravelSpotOption : public EnumDropdownOption<Location>{
public:
    TravelSpotOption(std::string label, LockMode lock_while_running, Location default_value);
};


}
}
}
#endif
