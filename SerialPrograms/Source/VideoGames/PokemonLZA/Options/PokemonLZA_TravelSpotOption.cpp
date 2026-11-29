/*  Travel Spot Option
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include "PokemonLZA_TravelSpotOption.h"

namespace PokemonAutomation{
namespace NintendoSwitch{
namespace PokemonLZA{


EnumDropdownDatabase<Location> make_travel_spot_database(){
    EnumDropdownDatabase<Location> database;
    for (const TravelSpot& spot : TRAVEL_SPOTS()){
        database.add(spot.location, spot.slug, spot.display_name, true);
    }
    return database;
}
const EnumDropdownDatabase<Location>& TRAVEL_SPOT_DATABASE(){
    static const EnumDropdownDatabase<Location> database = make_travel_spot_database();
    return database;
}


TravelSpotOption::TravelSpotOption(std::string label, LockMode lock_while_running, Location default_value)
    : EnumDropdownOption<Location>(std::move(label), TRAVEL_SPOT_DATABASE(), lock_while_running, default_value)
{}


}
}
}
