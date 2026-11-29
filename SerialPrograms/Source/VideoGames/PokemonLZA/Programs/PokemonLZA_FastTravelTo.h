/*  Fast Travel To
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#ifndef PokemonAutomation_PokemonLZA_FastTravelTo_H
#define PokemonAutomation_PokemonLZA_FastTravelTo_H

#include <memory>
#include <string>
#include "CommonFramework/Notifications/EventNotificationsTable.h"
#include "CommonTools/Options/LanguageOCROption.h"
#include "NintendoSwitch/NintendoSwitch_SingleSwitchProgram.h"
#include "VideoGames/PokemonLZA/Options/PokemonLZA_TravelSpotOption.h"

namespace PokemonAutomation{
namespace NintendoSwitch{
namespace PokemonLZA{


//  How a run ends, by outcome: the message of its last stop. "destination"
//  is the travel spot's display name.
std::string fast_travel_arrived_message(const std::string& destination);
std::string fast_travel_not_found_message(const std::string& destination);
std::string fast_travel_pursued_message(const std::string& destination);


class FastTravelTo_Descriptor : public SingleSwitchProgramDescriptor{
public:
    FastTravelTo_Descriptor();

    class Stats;
    virtual std::unique_ptr<StatsTracker> make_stats() const override;
};

class FastTravelTo : public SingleSwitchProgramInstance{
public:
    using Descriptor = FastTravelTo_Descriptor;
    FastTravelTo();

    virtual std::string check_validity() const override;
    virtual void program(SingleSwitchProgramEnvironment& env, ProControllerContext& context) override;

private:
    OCR::LanguageOCROption LANGUAGE;
    TravelSpotOption DESTINATION;
    EventNotificationsOption NOTIFICATIONS;
};



}
}
}
#endif
