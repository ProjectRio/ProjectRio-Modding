/*###########################################################
# Test New Boot Match
###########################################################*/
// Author: LittleCoaks
// Payload layout, field semantics and the boot state machine: docs/boot_to_match.md

#include "Include/Rio/ForceSwapBoot.h"
#include "Include/Rio/DupCharModelBind.h"
#include "Include/menus/yd_step.h"
#include "Include/menus/stadium_select.h"

// Rosters and per-player arrays are in draft-slot order.
typedef struct BootMatchSpec
{
    u8 captain[2];            // charID of each team's captain
    u8 roster[2][9];          // charIDs
    u8 battingHand[2][9];     // 0 = right, 1 = left
    u8 fieldingHand[2][9];    // 0 = right, 1 = left
    u8 superstar[2][9];       // 0 = off, 1 = on
    u8 captainOrderLoc[2];    // captain's slot in the batting order, 0-8
    u8 logo[2];               // team logo id, 0-0x2F

    u8 stadiumCursor;         // stadium-select CURSOR index (0=Mario..5=DK), not the stadium id; no Toy Field
    u8 firstBatter;           // who bats when play resumes: 0 = P1, 1 = P2 (the true home player on a bottom-of-inning boot)
    u8 starSkills;            // 0 = off, 1 = on
    u8 innings;               // actual inning count
    u8 mercy;                 // 0 = off, 1 = on

    u8 isCpuMatch;            // 1 = P1 vs CPU (P2 is the CPU)
    u8 p2Port;                // physical controller port for the second human, 2-4 (1-based)
} BootMatchSpec;

// Where in a game to land. Applied every pre-pitch frame because game init
// overwrites these values partway through the load.
typedef struct BootStateConfig
{
    u8 apply_state;        // 0 = fresh match; 1 = jump to the state below
    u8 inning;             // current inning, 1-based; keep <= the spec's `innings`
    u8 bottom_of_inning;   // 0 = top, 1 = bottom
    u16  score_away;         // total runs; must equal the sum of inningRuns_A_H[0]
    u16  score_home;
    u8 balls;              // 0-3
    u8 strikes;            // 0-2
    u8 outs;               // 0-2
    u8 stars_p1;           // 0-5
    u8 stars_p2;
    u8 star_chance;        // 0 = off, 1 = star chance active

    // Batting order + fielding positions, AWAY/HOME order, current-batter-first.
    u8 apply_order;           // 0 = leave the game's default order alone
    u8 orderChar_A_H[2][9];   // charID batting in each slot
    u8 orderPos_A_H[2][9];    // fielding position in each slot

    u8 currentBatter_A_H[2];  // current batter's slot, 1-indexed (away, home)

    // Per natural batting slot, P1/P2-indexed.
    u8 orderFieldHand_P1P2[2][9]; // 0 = right, 1 = left
    u8 orderBatHand_P1P2[2][9];   // 0 = right, 1 = left
    u8 orderSuperstar_P1P2[2][9]; // 0 = off, 1 = on

    // Runners on base: index 0 = 1B, 1 = 2B, 2 = 3B.
    u8 runner_present[3];
    u8 runner_rosterLoc[3];
    u8 runner_charID[3];

    u8 positionSwap[2][9];    // positionSwapMapping: each draft slot's fielding position

    // Pitcher stamina per natural batting slot (the inMemRoster index), P1/P2-indexed.
    // TBM_STAMINA_KEEP leaves the game's starting value.
    u16 stamina_P1P2[2][9];

    // Line score, AWAY/HOME order (g_Scores.scores is indexed by half inning, so
    // row 0 is the true away team even on a bottom-of-inning boot). The game
    // recomputes each total as the sum of these whenever a run scores, so the
    // client keeps score_away/home equal to the row sums.
    u16 inningRuns_A_H[2][18];

    // Team hits shown on the scoreboard (g_Scores.hits[team].total), AWAY/HOME.
    // Per-inning hits are left alone: only the totals are displayed.
    u16 hits_A_H[2];
} BootStateConfig;

// The Rio client patches this blob in place by scanning for `magic`; any layout
// change here must be mirrored in the client. See docs/boot_to_match.md.
typedef struct BootMatchPayload
{
    u32            magic;      // BOOT_PAYLOAD_MAGIC ('RIOB')
    BootMatchSpec   spec;       // payload offset 4
    BootStateConfig config;     // payload offset 90 (spec is 85 B + 1 pad for u16 align); 336 B in all
} BootMatchPayload;

#define BOOT_PAYLOAD_MAGIC 0x52494F42  /* 'RIOB' */

static const BootMatchPayload boot_payload =
{
    .magic = BOOT_PAYLOAD_MAGIC,
    .spec =
    {
        .captain = { CHAR_ID_BOWSER, CHAR_ID_PEACH },
        .roster = {
            { CHAR_ID_BOWSER, CHAR_ID_PEACH, CHAR_ID_DRYBONES_RED, CHAR_ID_BIRDO, CHAR_ID_TOAD_BLUE, CHAR_ID_LUIGI, CHAR_ID_KOOPA_RED, CHAR_ID_PARATROOPA_RED, CHAR_ID_MAGIKOOPA_BLUE },
            { CHAR_ID_PEACH, CHAR_ID_PEACH, CHAR_ID_TOADETTE, CHAR_ID_NOKI_BLUE, CHAR_ID_PIANTA_RED, CHAR_ID_YOSHI, CHAR_ID_MONTY, CHAR_ID_SHYGUY_RED, CHAR_ID_BOO },
        },
        .battingHand      = { { 0,1,0,1,0,1,0,0,0 }, { 1,0,1,0,0,0,0,0,0 } },
        .fieldingHand     = { { 0,1,0,1,0,1,0,0,0 }, { 1,0,1,0,0,0,0,0,0 } },
        .superstar        = { { 1,0,0,0,1,0,0,0,0 }, { 0,1,0,0,0,0,0,0,1 } },
        .captainOrderLoc  = { 3, 6 },   // captains bat 4th (P1) and 7th (P2)
        .logo             = { 5, 12 },
        .stadiumCursor    = 3,      // 0=Mario 1=Bowser 2=Wario 3=Yoshi 4=Peach 5=DK
        .firstBatter      = 1,      // P2 bats first
        .starSkills       = 1,      // ON
        .innings          = 5,
        .mercy            = 1,      // ON

        .isCpuMatch       = 0,      // two humans (the tested force-swap path)
        .p2Port           = 2,      // second human on controller port 2
    },

    .config =
    {
        .apply_state      = 1,
        // MUST be <= the spec's `innings`.
        .inning           = 3,
        .bottom_of_inning = 0,      // TOP of the inning
        .score_away       = 8,
        .score_home       = 3,
        .balls            = 3,      // full count
        .strikes          = 2,
        .outs             = 2,
        .stars_p1         = 5,
        .stars_p2         = 2,
        .star_chance      = 1,

        // Placeholder order chosen so each captain lands at captainOrderLoc {3,6}
        // above, keeping the placeholder self-consistent for the Client's self-test.
        .apply_order      = 1,
        .orderPos_A_H  = { { 0,2,3,4,5,6,1,7,8 }, { 1,2,3,0,4,5,6,7,8 } },
        .orderChar_A_H = { { 0x04,0x0F,0x18,0x16,0x06,0x12,0x04,0x10,0x0E },
                           { 0x04,0x32,0x11,0x09,0x1D,0x01,0x2A,0x14,0x21 } },
        .currentBatter_A_H = { 1, 1 },
        .orderFieldHand_P1P2 = { { 1,0,1,0,0,1,0,0,0 }, { 1,1,0,0,0,0,0,0,0 } },
        .orderBatHand_P1P2   = { { 1,0,1,0,0,1,0,0,0 }, { 1,1,0,0,0,0,0,0,0 } },
        .orderSuperstar_P1P2 = { { 0,0,0,1,1,0,0,0,0 }, { 0,0,0,0,0,0,1,0,1 } },
        .runner_present   = { 0, 0, 0 },   // no runners in the placeholder
        .runner_rosterLoc = { 0, 0, 0 },
        .runner_charID    = { 0, 0, 0 },
        // placeholder roster is in position order, so positionSwap is identity
        .positionSwap = { { 0,1,2,3,4,5,6,7,8 }, { 0,1,2,3,4,5,6,7,8 } },
        // placeholder: P1's leadoff is tired, everyone else keeps the starting value
        .stamina_P1P2 = { { 3, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF },
                          { 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF } },
        // placeholder line score: rows sum to score_away (8) / score_home (3)
        .inningRuns_A_H = { { 2, 0, 6 }, { 1, 2 } },
        .hits_A_H = { 10, 5 },
    },
};

// Launder the payload pointer so -O1 cannot constant-fold its fields into
// immediates, which would make the Client's byte patching a no-op.
#define OPAQUE_PTR(p) __asm__("" : "+r"(p))

// claimed free memory: post-start BGM-override frame counter (shared with Boot Directly To Game; never run together)
#define tbm_bgmWaitCounter VAR_ADDRESS(u8, 0x802EC01A)

// claimed free memory: once-per-session latch. DOL .bss is zeroed at cold boot but not when a
// REL reloads, so it survives the match -> main menu trip; without it every return to the menu
// (rel == 4) would stage the boot match all over again.
#define tbm_bootPhase   VAR_ADDRESS(u8, 0x802EC01F)
#define TBM_PHASE_IDLE   0   // cold boot: stage the match on the first menu frame
#define TBM_PHASE_STAGED 1   // boot match is loading / its state is being applied
#define TBM_PHASE_DONE   2   // handed off; never touch the game again this session

// Runner-on-base staging (1B/2B/3B); the clear instruction is nop'd during the load and restored after.
#define tbm_runnerRosterLoc(i)  VAR_ADDRESS(u16,  0x8088F04C + (i) * 0x154)
#define tbm_runnerCharID(i)     VAR_ADDRESS(u16,  0x8088F04E + (i) * 0x154)
#define tbm_runnerClearInstr(i) VAR_ADDRESS(u32, 0x806C9420 + (i) * 0x30)
static inline u32 tbm_runnerRestoreInstr(int i) { return (i == 0) ? 0xB0650234 : 0xB06500E0; }

// PitcherStats_P1_P2[team][rosterID].stamina (u16 at +0x10 of the 0x1E-byte entry). The ASM
// header doesn't name the field; initializeStats() resets it to 10 during the load.
#define tbm_pitcherStamina(team, i) VAR_ADDRESS(u16, 0x803535D8 + ((team) * 9 + (i)) * 0x1E)
#define TBM_STAMINA_KEEP 0xFFFF

// The match load fetches the fielders' models for home_AwaySetting ^ 1, the team
// that fields in a top half (challengeMapRelated: lbz r0, home_AwaySetting;
// xori r3, r0, 1; bl practice_loadAllGraphics). A bottom-of-inning boot stages
// the true away player as home_AwaySetting, and that player fields, so while the
// boot match loads the xori becomes mr r3, r0. Everything else in the load reads
// teamFielding. Put back when the match starts.
#define TBM_FIELD_MODELS_TEAM_INSTR 0x8001A73C
#define TBM_XORI_R3_R0_1            0x68030001   // the game's: home_AwaySetting ^ 1
#define TBM_MR_R3_R0                0x7C030378   // home_AwaySetting

static inline void TestBoot_RestoreFieldModelsTeam(void)
{
    PatchInstruction_Conditional(TBM_FIELD_MODELS_TEAM_INSTR, TBM_MR_R3_R0, TBM_XORI_R3_R0_1);
}

// The game starts the stadium BGM (track 0x15) only when an at-bat begins with
// 0 outs, a hit streak or the _33 override set (soundControl in m_sound.c), so a
// boot with outs on the board would never start it. Hold _33, the game's own
// override, until the BGM is picked. Then the game runs the music as usual:
// with outs and no hit streak it fades over 3000 frames, as after any out.
// sound_crowd_EffectsStruct: decomp symbols.txt .bss 0x00034C58 (REL .bss base 0x808610E0)
#define tbm_soundState         VAR_ADDRESS(struct SoundCrowdEffects, 0x80895D38)
#define TBM_TRACK_STADIUM_BGM  0x15
#define TBM_BGM_WAIT_FRAMES    240   // give up holding the override after 4 s

// The menu's gameSettings object (decomp symbols.txt: .bss 0x803C5F04, size 0x70), not in the synced headers
#define GAMESETTINGS_FIRST_BATTER VAR_ADDRESS(u8, 0x803C5F40)
#define GAMESETTINGS_STAR_SKILLS  VAR_ADDRESS(u8, 0x803C5F41)
#define GAMESETTINGS_MERCY        VAR_ADDRESS(u8, 0x803C5F43)


// The true away player (0 = P1, 1 = P2). firstBatter is who bats when play
// resumes, which on a bottom-of-inning boot is the true home player.
static inline u8 TestBoot_TrueAway(const BootMatchSpec* s, const BootStateConfig* c)
{
    return (c->apply_state && c->bottom_of_inning) ? (u8)(1 - s->firstBatter) : s->firstBatter;
}

// Stage the predetermined match and request the swap. Runs once per session:
// the caller only stages from TBM_PHASE_IDLE.
static inline void TestBoot_StageMatch(const BootMatchSpec* s, const BootStateConfig* c)
{
    ForceSwap_RequestGameRel();
    ForceSwap_RegisterPlayers(s->isCpuMatch != 0, s->p2Port);

    Static_Stats_Tables.captainSelectedID[0] = s->captain[0];
    Static_Stats_Tables.captainSelectedID[1] = s->captain[1];

    ForceSwap_ClearTakenGrid();
    for (int team = 0; team < 2; team++)
        for (int slot = 0; slot < 9; slot++)
            Static_Stats_Tables.charOnCharacterGridSelected[s->roster[team][slot]] = 1;

    // positionSwapMapping must be set before the chain (characterSelectScreen reads it)
    for (int team = 0; team < 2; team++)
    {
        for (int slot = 0; slot < 9; slot++)
        {
            cursorPositions.roster.rosterCharID[team][slot]        = s->roster[team][slot];
            cursorPositions.roster.positionSwapMapping[team][slot] = c->positionSwap[team][slot];
            cursorPositions.roster.rosterSpotFilledInd[team][slot] = 1;
        }
    }

    ForceSwap_StageRosterKeepPositions();

    g_d_GameSettings.StadiumID = (u8)cursorToStadIDMapping[s->stadiumCursor];

    // The true sides, even when the home player bats first: match_main builds
    // homeTeamInd and the CPU control flags (pitcherAIInd, batterAIInd, ...) from
    // this. TestBoot_ApplyGameState then starts play in the bottom half.
    const u8 trueAway = TestBoot_TrueAway(s, c);
    g_d_GameSettings.home_AwaySetting            = trueAway;   // 0 = P1 away
    inningSetting.inningCount               = s->innings;
    inningSetting.starSkillsSetting  = s->starSkills;
    inningSetting.runsNeededForMercy          = s->mercy ? 10 : 0; // MSSB mercy = 10 runs; 0/off UNVERIFIED

    // The menu's copies, which the menu fills before setting up a match. Rio's HUD reads these.
    GAMESETTINGS_FIRST_BATTER = trueAway;
    GAMESETTINGS_STAR_SKILLS  = s->starSkills;
    GAMESETTINGS_MERCY        = s->mercy;

    setPortOfEachPlayer();

    // handedness / superstar are applied per batting slot in TestBoot_ApplyGameState, after the reorder
    Static_Stats_Tables.capLocationInOrder[0] = s->captainOrderLoc[0];
    Static_Stats_Tables.capLocationInOrder[1] = s->captainOrderLoc[1];
    Static_Stats_Tables.teamName[0]           = s->logo[0];
    Static_Stats_Tables.teamName[1]           = s->logo[1];

    tbm_bgmWaitCounter = 0;
}

// Land the match on a specific game state. Only runs while the boot match is
// STAGED: hasGameStarted_ is 0 during EVERY match load, so without the phase
// check a later, normally-played match would be overwritten too.
static inline void TestBoot_ApplyGameState(const BootMatchSpec* s, const BootStateConfig* c)
{
    if (!c->apply_state || g_MenuControl.rel != FORCESWAP_REL_GAME)
    {
        TestBoot_RestoreFieldModelsTeam();
        tbm_bootPhase = TBM_PHASE_DONE;          // left the boot match (or nothing to apply)
        return;
    }

    if (g_GameLogic.EventTriggers_GameHasStarted == 0)
    {
        // during the load: the whole state, re-applied every frame
        g_Scores.Inning     = c->inning;
        g_Scores.halfInning = c->bottom_of_inning;
        // Start in the bottom half as the game's own Bowser Jr. challenge match
        // does (startChallengeModeMatch): the half, the batting side (indexes
        // the per-side tables) and the batting player (indexes the rosters) all
        // flip together. Flipping only the side leaves the pitcher and batter
        // control flags on the wrong teams, in this half and every one after.
        g_GameLogic.homeTeamBattingInd_fieldingTeam  = c->bottom_of_inning ? 1 : 0;
        g_GameLogic.awayTeamBattingInd_battingTeam = c->bottom_of_inning ? 0 : 1;
        g_GameLogic.teamBatting  = s->firstBatter;
        g_GameLogic.teamFielding = s->firstBatter ^ 1;
        // The challenge match also flips home_AwaySetting once match_main has
        // read it, so that the graphics load fields the right team. That flip
        // would have to land between two load steps; patching the load's one
        // read of it has no timing to get wrong.
        if (c->bottom_of_inning)
            PatchInstruction_Conditional(TBM_FIELD_MODELS_TEAM_INSTR, TBM_XORI_R3_R0_1, TBM_MR_R3_R0);

        for (int team = 0; team < 2; team++)
        {
            for (int i = 0; i < 18; i++)
                g_Scores.scores[team].byInning[i] = c->inningRuns_A_H[team][i];
            g_Scores.hits[team].total = c->hits_A_H[team];
        }
        g_Scores.scores[0].total = c->score_away;
        g_Scores.scores[1].total = c->score_home;

        g_BallsStrikesOuts.balls      = c->balls;
        g_BallsStrikesOuts.strikes    = c->strikes;
        g_BallsStrikesOuts.outs       = c->outs;
        g_BallsStrikesOuts.storedOuts = c->outs;

        g_GameLogic.TeamStars[0] = c->stars_p1;
        g_GameLogic.TeamStars[1] = c->stars_p2;
        g_GameLogic.IsStarChance = c->star_chance;

        // mapping slot 0 is the pitcher copy; slots 1-9 are the batting order
        if (c->apply_order)
        {
            for (int team = 0; team < 2; team++)
            {
                for (int i = 0; i < 9; i++)
                {
                    int pos = c->orderPos_A_H[team][i];
                    // [0] is the batter's inMemRoster index, which is i in this ordering
                    g_GameLogic.battingOrderAndPositionMapping[team][i + 1][0] = i;
                    g_GameLogic.battingOrderAndPositionMapping[team][i + 1][1] = pos;
                    if (pos == 0)
                    {
                        g_GameLogic.battingOrderAndPositionMapping[team][0][0] = i;
                        g_GameLogic.battingOrderAndPositionMapping[team][0][1] = 0;
                    }
                }
                g_GameLogic.currentBatterPerTeam[team] = c->currentBatter_A_H[team];
            }

            for (int team = 0; team < 2; team++)
            {
                for (int i = 0; i < 9; i++)
                {
                    inMemRoster[team][i].stats.FieldingArm    = c->orderFieldHand_P1P2[team][i];
                    inMemRoster[team][i].stats.BattingStance  = c->orderBatHand_P1P2[team][i];
                    inMemRoster[team][i].stats.UnusedBytes[0] = c->orderSuperstar_P1P2[team][i];
                }
            }
        }

        for (int team = 0; team < 2; team++)
        {
            for (int i = 0; i < 9; i++)
            {
                if (c->stamina_P1P2[team][i] != TBM_STAMINA_KEEP)
                    tbm_pitcherStamina(team, i) = c->stamina_P1P2[team][i];
            }
        }

        for (int i = 0; i < 3; i++)
        {
            if (c->runner_present[i])
            {
                tbm_runnerRosterLoc(i)  = c->runner_rosterLoc[i];
                tbm_runnerCharID(i)     = c->runner_charID[i];
                tbm_runnerClearInstr(i) = 0x60000000; // nop
            }
        }
        return;
    }

    // match started: put the patched instructions back
    TestBoot_RestoreFieldModelsTeam();
    for (int i = 0; i < 3; i++)
    {
        if (c->runner_present[i])
            tbm_runnerClearInstr(i) = tbm_runnerRestoreInstr(i);
    }

    // hold the BGM override until the game picks the stadium track
    if (tbm_soundState._20 == TBM_TRACK_STADIUM_BGM || tbm_bgmWaitCounter >= TBM_BGM_WAIT_FRAMES)
    {
        tbm_bootPhase = TBM_PHASE_DONE;          // done; hands off the match
        return;
    }
    tbm_soundState._33 = 2;
    tbm_bgmWaitCounter++;
}

// Per-frame entry: no .address, and no .state because it must run through the
// menu -> match transition.
CGECKO(TestNewBootMatch, .notes = "Boots directly into a predetermined match.");
void TestNewBootMatch()
{
    const BootMatchSpec*   s = &boot_payload.spec;
    const BootStateConfig* c = &boot_payload.config;
    OPAQUE_PTR(s);
    OPAQUE_PTR(c);

    if (tbm_bootPhase == TBM_PHASE_DONE)
        return;

    if (tbm_bootPhase == TBM_PHASE_IDLE)
    {
        if (g_MenuControl.rel != FORCESWAP_REL_MENU)
            return;
        TestBoot_StageMatch(s, c);
        tbm_bootPhase = TBM_PHASE_STAGED;
    }

    TestBoot_ApplyGameState(s, c);
}
