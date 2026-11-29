/*  Fast Travel To
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <atomic>
#include <memory>
#include <string>
#include "Common/Cpp/Exceptions.h"
#include "CommonFramework/Exceptions/OperationFailedExceptionWithScreenshot.h"
#include "CommonFramework/Exceptions/ProgramFinishedException.h"
#include "CommonFramework/ProgramStats/StatsTracking.h"
#include "CommonTools/StartupChecks/VideoResolutionCheck.h"
#include "NintendoSwitch/Programs/NintendoSwitch_GameEntry.h"
#include "Pokemon/Pokemon_Strings.h"
#include "VideoGames/PokemonLZA/Inference/Map/PokemonLZA_LocationNameReader.h"
#include "VideoGames/PokemonLZA/Programs/PokemonLZA_FastTravelNavigation.h"
#include "PokemonLZA_FastTravelTo.h"

namespace PokemonAutomation{
namespace NintendoSwitch{
namespace PokemonLZA{

using namespace Pokemon;


std::string fast_travel_arrived_message(const std::string& destination){
    return "Arrived at " + destination + ".";
}
std::string fast_travel_not_found_message(const std::string& destination){
    return "Couldn't find " + destination + " in the fast travel list. "
        "Unlock it in the game first, and check that the Game Language option matches the game's language.";
}
std::string fast_travel_pursued_message(const std::string& destination){
    return "Couldn't fast travel to " + destination + ": wild " + STRING_POKEMON + " are pursuing the player. "
        "Close the map, get away from them, then try again.";
}



FastTravelTo_Descriptor::FastTravelTo_Descriptor()
    : SingleSwitchProgramDescriptor(
        "PokemonLZA:FastTravelTo",
        STRING_POKEMON + " LZA", "Fast Travel To",
        "Programs/PokemonLZA/FastTravelTo.html",
        "Fast travel to a travel spot you choose, then stop.",
        PanelQualityStanding::OFFICIAL_BETA,
        ProgramControllerClass::StandardController_NoRestrictions,
        FeedbackType::REQUIRED,
        AllowCommandsWhenRunning::DISABLE_COMMANDS
    )
{}

class FastTravelTo_Descriptor::Stats : public StatsTracker{
public:
    Stats()
        : arrived(m_stats["Arrived"])
        , not_found(m_stats["Not Found"])
        , pursued(m_stats["Pursued"])
    {
        m_display_order.emplace_back("Arrived");
        m_display_order.emplace_back("Not Found");
        m_display_order.emplace_back("Pursued");
    }

    std::atomic<uint64_t>& arrived;
    std::atomic<uint64_t>& not_found;
    std::atomic<uint64_t>& pursued;
};

std::unique_ptr<StatsTracker> FastTravelTo_Descriptor::make_stats() const{
    return std::unique_ptr<StatsTracker>(new Stats());
}


FastTravelTo::FastTravelTo()
    : LANGUAGE(
        "<b>Game Language:</b><br>Must match the game's language, to read the fast travel list.",
        LocationNameOCR::instance().languages(),
        LockMode::LOCK_WHILE_RUNNING,
        true
    )
    , DESTINATION(
        "<b>Destination:</b><br>The travel spot to fly to. It must be unlocked in the game.",
        LockMode::LOCK_WHILE_RUNNING,
        Location::CENTRICO_PLAZA
    )
    , NOTIFICATIONS({
        &NOTIFICATION_PROGRAM_FINISH,
        &NOTIFICATION_ERROR_FATAL,
    })
{
    PA_ADD_OPTION(LANGUAGE);
    PA_ADD_OPTION(DESTINATION);
    PA_ADD_OPTION(NOTIFICATIONS);
}


//  The fast travel list shows the three Battle Zones with the same name, and
//  open_map_and_fly_to() finds a travel spot by the name it reads: it can't
//  tell them apart (it can tell the two Lumiose Sewers apart by the map).
std::string FastTravelTo::check_validity() const{
    std::string error = SingleSwitchProgramInstance::check_validity();
    if (!error.empty()){
        return error;
    }
    switch ((Location)DESTINATION){
    case Location::BATTLE_ZONE_1:
    case Location::BATTLE_ZONE_2:
    case Location::BATTLE_ZONE_3:
        return "Fast Travel To can't fly to the Battle Zones yet: the fast travel list shows all three with the same name, "
            "and it can't tell them apart. Choose another travel spot.";
    default:
        return "";
    }
}


void FastTravelTo::program(SingleSwitchProgramEnvironment& env, ProControllerContext& context){
    assert_16_9_720p_min(env.logger(), env.console);

    //  Connect the controller.
    require_player(env.console, context, BUTTON_L);

    FastTravelTo_Descriptor::Stats& stats = env.current_stats<FastTravelTo_Descriptor::Stats>();

    const std::string& destination = DESTINATION.database().find(DESTINATION.current_value())->display;
    FastTravelState state = open_map_and_fly_to(env.console, context, LANGUAGE, DESTINATION, false, true);
    switch (state){
    case FastTravelState::SUCCESS:
        stats.arrived++;
        env.update_stats();
        throw ProgramFinishedException(fast_travel_arrived_message(destination), env.console);
    case FastTravelState::NOT_FOUND:
        stats.not_found++;
        env.update_stats();
        OperationFailedExceptionWithScreenshot::fire(
            ErrorReportMode::NO_ERROR_REPORT,
            fast_travel_not_found_message(destination),
            env.console
        );
    case FastTravelState::PURSUED:
        stats.pursued++;
        env.update_stats();
        OperationFailedExceptionWithScreenshot::fire(
            ErrorReportMode::NO_ERROR_REPORT,
            fast_travel_pursued_message(destination),
            env.console
        );
    case FastTravelState::NOT_AT_FLY_SPOT:
        break;
    }
    throw InternalProgramError(
        &env.logger(), PA_CURRENT_FUNCTION,
        "open_map_and_fly_to() returned an unexpected state: " + std::to_string((int)state)
    );
}



}
}
}
