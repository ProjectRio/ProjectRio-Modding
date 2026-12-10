/*###########################################################
# Star Swing is Always -1 Star
###########################################################*/
// Author: Roeming
// Which cost applies to whom: docs/import_match_gameplay.md
#include "Include/game/UnknownHomes_Game.h"
#include "Include/game/match_setup/star_power_costs.h"

CGECKO(StarSwingIsAlwaysOneStar, .state = MSSB_GAME,
       .notes = "A captain character who is not your team captain pays 1 star\n"
                "for their special star swing instead of 2, like the team captain does.");
void StarSwingIsAlwaysOneStar(void)
{
    starPowerCosts.nonCaptain_CaptainStarCost = 1;
}
