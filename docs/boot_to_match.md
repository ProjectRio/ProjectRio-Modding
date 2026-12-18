# Booting straight into a match (and straight to the menu)

Reference for the three boot codes. Used by:
`Gecko Codes/Global/Boot To Match.c` (predetermined match, patched by the Rio
client), `Gecko Codes/Global/Instant Randoms.c` (random match) and
`Gecko Codes/Global/Boot To Main Menu.c`. The loader mechanics they lean on are
in `rel_loader.md`.

## The force-swap sequence (Instant Randoms)

Runs once, on the first frame `rel == 4`, and flips `rel` to 5 so it never
re-enters (returning to the menu re-boots). The order is `loadDemoMatch`'s
(`0x80642054`):

1. `inningSetting.rel = 5; trigger_rel_change = 1;` then `sndFXStartEx(0x1bb)`
   (the Rio bat sound) as an audible "boot started".
2. Register who is playing, which is what the captain-select load and "P2
   press A to join" would do: `g_d_GameSettings.p2_CPU_match_code =
   P2_CPU_CODE_2_PLAYER_GAME`; `Static_Stats_Tables.playerNumberByPort[0] = 0`,
   `[1] = 1`; `portsActiveInMatch = {0, 0, 0xFF, 0xFF}` (0 = active);
   `player2Ind = 1`; `g_MatchInfo.player2Ind2 = 1`.
3. Captains: two draws with the game's own RNG (`randRange_FUN_80042bf0(high,
   low)`) over the 12-cell captain-select grid `mapCaptainCursorPositionToCharID`
   (Mario, Luigi, Peach, Daisy, Yoshi, Birdo, Wario, Waluigi, DK, Diddy,
   Bowser, Bowser Jr.). The real screen stops P2 taking P1's captain; the code
   nudges to the next cell rather than re-rolling (a reroll loop could never
   terminate, and a hang is worse than a hair of bias).
4. Grid bookkeeping the chain expects: clear `charOnCharacterGridSelected[54]`,
   mark the two captains.
5. Draft: `cursorPositions.roster.rosterCharID[team][slot]` (the
   `structCharSelect` at `0x803C6726` that `copyInfoToInMemRoster` reads; slot 0
   = captain) and `rosterSpotFilledInd = 1`. Duplicates allowed over all 54 ids.
6. Conversion chain, once: `copyInfoToInMemRoster`, `teamLogoDetermination(0/1)`,
   `unsure_FillRosterPositions(0/1)`, `characterSelectScreen(0/1)`,
   `setCaptainLocInRoster`. `unsure_FillRosterPositions` is the CPU/demo
   auto-picker: it ignores `positionSwapMapping`, gives the captain pitcher and
   everyone else a position from their class's preferences, and writes its picks
   back over `positionSwapMapping`. Boot To Match uses
   `ForceSwap_StageRosterKeepPositions`, which puts the staged positions back
   before `characterSelectScreen` copies them into `lineUpInfoStruct[team][slot][2]`,
   the table the fielders are placed from. Instant Randoms keeps the auto picks.
7. Stadium: `PatchInstruction_Conditional(0x80067220, 0x38800005, 0x38800006)`
   lets `selectRandomStadium()` pick Toy Field too.
8. Settings: `inningSetting.inningCount` (`0x800E8754`) is the actual inning
   count, not a cursor index. `g_d_GameSettings.home_AwaySetting` = who bats
   first (0 = P1 away). `inningSetting.starSkillsSetting` = the match-wide
   star-swing toggle. The boot also writes the menu's own copies in
   `gameSettings` (`0x803C5F04`): +0x3C first batter, +0x3D star skills and
   +0x3F mercy (0 or 1). The menu normally fills these before the match, and
   Rio's HUD file reads them. Boot To Match writes the true away player to
   both `home_AwaySetting` and +0x3C, so a bottom-of-inning boot writes
   `1 - firstBatter` (see "Starting in the bottom half" below).
9. Superstars: the team-management menu stars a character by parking
   `aiPosSwapInputs.teamManagement_cursorPos[team]` on its slot (1-indexed) and
   calling `transferStatsToInMemRoster(team)`. The boot drives that primitive
   directly for slots 1..9, then parks the cursor at 0 as the menu does. This
   must come after the roster chain so nothing overwrites it. (The Auto-Superstar
   menu walk at `0x8005A4F4` does not fire in a force-swap boot.)
10. `setPortOfEachPlayer()` derives `g_d_GameSettings.playerPorts`
    (`0x800E874C/D`) from `playerNumberByPort`; with `p2_CPU_match_code != 0` it
    takes P2's port from `playerNumberByPort[1]`.

Other symbols: `batsFirstSetting 0x800E870A`; `Static_MSSB_Data` via
`Static_Stats_Tables 0x8034E9A0`.

Toy Field bunting: `ToyFieldBanBunting` (hook `0x80009404`, game state) writes
`b +0x34` at `0x806532F0` when `StadiumID == STADIUM_ID_TOY_FIELD` to branch
over the bunt path.

### Duplicate characters in a booted match

Two C2 hooks fix the model bind when a roster holds the same character twice:
see `duplicate_characters.md` ("dup-load model bind"). Both hooks *replace*
the instruction they overwrite (no `.instruction`).

### Bundled codes

Instant Randoms `#include`s `Menu/Duplicate Characters.c` (its draft-screen
patches are inert because the boot never visits the draft; the chemistry
writer is what matters) and `Rio Built-in/Game ID.c` (temporary, until the Rio
client ships the REL-link Game ID code: the client's built-in version only
rolls an id on the menu's Start Game button, which this boot never presses).

## Boot To Match: the patchable payload

The Rio client (`MSB_GenerateQuickMatchSetupGeckoCode.cpp`) regenerates this
gecko code from a HUD file: it scans the compiled code for the magic `'RIOB'`
(`0x52494F42`) and overwrites the spec/config bytes that follow. Consequences:

- any layout change to `BootMatchSpec` / `BootStateConfig` / `BootMatchPayload`
  must be mirrored in the client's payload offsets, and the client's embedded
  template refreshed from the newly compiled output;
- every field must be read at runtime. `OPAQUE_PTR(p)` (`__asm__("" : "+r"(p))`)
  launders the pointer so GCC forgets it points at const data. Without it, -O1
  constant-folds every scalar into immediates (equal constants even share one
  register: inning 3 / score_home 3 / balls 3 became a single `li`) and the
  client's byte patching silently stops applying.

Payload layout: `magic` at 0, `spec` at 4 (85 bytes + 1 pad), `config` at 90
(246 bytes; `stamina_P1P2` at payload 224, `inningRuns_A_H` at 260, `hits_A_H`
at 332). 336 bytes in all, so the C0's PIC `bl` is `0x48000155` (336 + 4).
New fields go at the END of `BootStateConfig` so existing offsets never move.

### BootMatchSpec

Rosters and per-player arrays are in the game's native draft-slot order
(matching the HUD's "Roster N" indexing), paired with `positionSwap`.

| field              | meaning                                                  |
| ------------------ | -------------------------------------------------------- |
| captain[2]         | charID of each team's captain                            |
| roster[2][9]       | charIDs                                                  |
| battingHand/fieldingHand[2][9] | 0 = right, 1 = left                          |
| superstar[2][9]    | 0/1                                                      |
| captainOrderLoc[2] | captain's slot in the batting order, 0-8                 |
| logo[2]            | team logo id, 0-0x2F                                     |
| stadiumCursor      | stadium-select *cursor* index, mapped through the game's own `cursorToStadIDMapping`: 0=Mario 1=Bowser 2=Wario 3=Yoshi 4=Peach 5=DK. Toy Field is not on this table; a Toy Field boot needs the `selectRandomStadium` toy-field patch instead. Written to `g_d_GameSettings.StadiumID` (`0x800E8705`). |
| firstBatter        | Who bats when play resumes: 0 = P1, 1 = P2. On a bottom-of-inning boot this is the true home player. The code stages the true away player (`1 - firstBatter` on a bottom boot) as `home_AwaySetting` and starts play in the bottom half; see "Starting in the bottom half". `logo[]` stays P1/P2. |
| starSkills, innings, mercy | mercy writes `runsNeededForMercy = 10` (MSSB mercy = 10 runs); 0/off handling is unverified |
| isCpuMatch         | 1 = P1 vs CPU (P2 is the CPU). Bullpen's `bullpen.boot_check` checks top and bottom boots with the human away, home, and against a second human, through a half change: who pitches and bats, the batter, the pitcher and every fielder (logic and models). |
| p2Port             | physical port of the second human, 2-4 (1-based)         |

### BootStateConfig

Where in a game to land. Applied every pre-pitch frame because game init
overwrites these partway through the load; `hasGameStarted_` is 0 only during
that load, so the gate is self-limiting.

| field              | meaning                                                  |
| ------------------ | -------------------------------------------------------- |
| apply_state        | 0 = fresh match, 1 = jump to the state below             |
| inning             | 1-based; keep <= the spec's `innings` (a value past regulation boots into extras and the loader never stages that BGM) |
| bottom_of_inning   | 0 top, 1 bottom; also sets `homeTeamBattingInd_fieldingTeam` / `awayTeamBattingInd_battingTeam` and `teamBatting` / `teamFielding` (see "Starting in the bottom half") |
| score_away/home    | run totals (`g_Scores.scores[0/1].total`, `0x808928A4` / `0x808928CA`). Must equal the row sums of `inningRuns_A_H`: the game recomputes each total as the sum of its 18 innings (capped at 99) whenever a run scores. |
| balls, strikes, outs, stars_p1/p2, star_chance | as named                     |
| apply_order        | 0 = leave the game's default order alone                 |
| orderChar_A_H[2][9], orderPos_A_H[2][9] | batting order and fielding position per slot, AWAY/HOME order, current-batter-first |
| currentBatter_A_H[2] | current batter's slot, 1-indexed                       |
| orderFieldHand/BatHand/Superstar_P1P2[2][9] | per natural batting slot, P1/P2-indexed |
| runner_present/rosterLoc/charID[3] | 1B/2B/3B                                 |
| positionSwap[2][9] | `positionSwapMapping`: the fielding position each roster slot plays, in draft order. Restored after the auto-picker overwrites it (step 6), so it reaches the fielders as staged. |
| stamina_P1P2[2][9] | pitcher stamina (u16) per natural batting slot, P1/P2-indexed; `0xFFFF` keeps the game's starting value. Written to `PitcherStats_P1_P2[team][slot].stamina` (`0x803535D8 + (team*9 + slot)*0x1E`), which `initializeStats()` resets to 10 during the load, so it is re-applied every load frame like the score. |
| inningRuns_A_H[2][18] | runs per inning (u16), AWAY/HOME. Written to `g_Scores.scores[team].byInning[i]` (away `0x808928A6`, home `0x808928CC`, 2 bytes per inning). `g_Scores.scores` is indexed by half inning, so row 0 is the true away team even on a bottom-of-inning boot. The client caps each inning at 99 and keeps the totals equal to the sums; if a HUD's innings don't add up to its total it books the whole total into inning 1 instead. |
| hits_A_H[2]        | team hits (u16), AWAY/HOME, written to `g_Scores.hits[team].total` (`0x808928F0` / `0x80892916`), which the scoreboard's H column shows. Per-inning hits are left at 0; the game only increments them and nothing restored reads them. |

`characterSelectScreen()` only builds a default order from the position-ordered
roster, so the real batting order, the fielder at each position and the current
batter are all wrong for a mid-inning boot. The config overwrites
`g_GameLogic.battingOrderAndPositionMapping[team][slot][0..1]` directly: slot 0
is the pitcher copy (position 0), slots 1-9 are the batting order, `[0]` is the
batter's index into the natural-order `inMemRoster` (which is just `i`, since
the char hook builds `inMemRoster` in that same order) and `[1]` the position.
Handedness/superstar are then written into `inMemRoster[team][i].stats`
(`FieldingArm`, `BattingStance`, `UnusedBytes[0]`) after that reorder; doing it
in position order during staging would land them on the wrong players.

`g_Scores` (`GameScoresControlsStruct`, `0x808928A0`) is bound by address
because this code touches a game-REL object while bound to the menu REL's
symbols; `Include/Symbols` refuses to bind both (they share an arena slot).

### Starting in the bottom half

The game keeps two indexes for "who is batting", and a match only works if they
agree:

- `g_GameLogic.homeTeamBattingInd_fieldingTeam` (despite the name, the batting
  *side*: 0 away, 1 home) indexes the per-side tables:
  `battingOrderAndPositionMapping`, `g_Scores.scores` and the control flags
  `pitcherAIInd` / `batterAIInd` / `teamAIInd` / `autoFielding` /
  `autoRunningInd`. `awayTeamBattingInd_battingTeam` is its opposite, the
  fielding side.
- `g_GameLogic.teamBatting` / `teamFielding` are the batting *player* (0 = P1,
  1 = P2) and index the rosters (`inMemRoster`, `TeamStars`, the controller).

Side = player ^ `homeTeamInd`, and `homeTeamInd` = `home_AwaySetting` = the
away player. A match always starts with the away player batting, so both
indexes start at "away". At each half `switchHalfInning` flips both.

Each at bat latches who controls the pitch from the side tables:
`g_Pitcher.AIInd = pitcherAIInd[awayTeamBattingInd_battingTeam]` (pitcher.c)
and `g_Batter.aiControlledInd = batterAIInd[homeTeamBattingInd_fieldingTeam]`
(batter.c). `match_main` fills those tables from `home_AwaySetting` when the
match loads.

The 2.3.0 code staged the first batter (the true home player) as
`home_AwaySetting` and flipped only the side index to "home". The players at
the plate were right, but `homeTeamInd` named the wrong side, so the control
flags were on the wrong teams in the first half and every half after. In a CPU
match with the human away, the CPU pitched for the human and then the CPU's
pitcher waited for input; with the human home, the CPU's pitcher waited on
controller 2 and then the CPU pitched for the human.

The fix does what the game's own Bowser Jr. challenge match does to start in
the bottom of the ninth (`startChallengeModeMatch`): stage the true away player
as `home_AwaySetting` and flip the half, the side and the player together.
`TestBoot_ApplyGameState` writes the side from `bottom_of_inning` and
`teamBatting = firstBatter` on every load frame. On a top-half boot these are
the values the game sets anyway.

#### The fielders' models

Who is on the field comes from two places. The game logic (the pitcher actor,
`g_Fielders`, the throws and catches) reads `inMemRoster[teamFielding]`. The
fielders' *models* are loaded once, during the match load, by
`practice_loadAllGraphics(team)`, and `challengeMapRelated` (`0x8001A6B0`, run
from `match_flow` by way of `fn_8001AAA4`) passes it `home_AwaySetting ^ 1`:
the team that fields in a top half. At each half after that,
`match_transitions` reloads them for `teamFielding`.

`startChallengeModeMatch` handles this by flipping `home_AwaySetting` too, at
its end, once `match_main` has built `homeTeamInd`, the control flags and the
logos from it (it flips it back in `exitToMenuControl`). ProjectRio-Modding#21
missed that step: with the true away player staged, a bottom-half boot loaded
the home team's models into the field. The home team batted and fielded, and the
pitcher's model was the home team's pitcher, moving with the away pitcher's
animations. Two humans or a CPU, it didn't matter.

Flipping `home_AwaySetting` would have to land after `match_main` reads it and
before the graphics load, a frame or two apart. Instead, while a bottom-half
boot match loads, the code patches the load's one read of it
(`0x8001A73C`, `xori r3, r0, 1` to `mr r3, r0`), so the load fields the true
away player, and puts the instruction back when the match starts or the boot
is abandoned. Nothing else in a match reads `home_AwaySetting`: the readers in
the disassembly are `match_main` (`transferSomeValuesOnMatchLoad`,
`gameInitRelated`), `challengeMapRelated`, the challenge match's own code and
the menus.

Bullpen's `bullpen.boot_check` checks a boot against its HUD at every pitch: who
controls each side, the batter, the pitcher, and each fielder in both the game
logic (`g_Fielders`) and the loaded models.

### Runners on base

| item                     | address                              |
| ------------------------ | ------------------------------------ |
| runner roster loc (i)    | `0x8088F04C + i*0x154` (u16)         |
| runner charID (i)        | `0x8088F04E + i*0x154` (u16)         |
| clear instruction (i)    | `0x806C9420 + i*0x30`                |
| original clear (1B)      | `0xB0650234`                         |
| original clear (2B/3B)   | `0xB06500E0`                         |

The clear instruction stores the runner's roster id to 0 during game init.
It is NOP'd (`0x60000000`) while the load runs so a staged runner survives,
and restored once `EventTriggers_GameHasStarted` is set.

### Outs, and the first at-bat's music

The outs are written on every load frame with the rest of the state, so the
first pitch, however soon it comes, plays with the HUD's outs, and the stat
tracker's first event (logged on the first `GAME_STATUS_AT_BAT` frame) records
them.

Outs on the board at the start would otherwise silence the first at-bat's BGM.
`soundControl` (mssb-dtk `m_sound.c`) picks the music on every at-bat frame:
with `storedOuts == 0` it plays the stadium track (0x15); with outs on the board
it plays it only while `storedInningInfo.consecutiveHits` is non-zero, and
otherwise calls `playOverSounds(-1)`, a 3000-frame fade. Despite its name,
`consecutiveHits` counts home runs in a row: `play_result_tracking.c` raises it
on a home run, zeroes it on any other hit or an out, and
`resetGameControlVars_duringNewInning` clears it each half; the music check is
its only reader in the decompiled source. This is the game's "the music dies
after an out" rule, so a match that starts with outs never starts its music.

So when the HUD has outs, the code holds `consecutiveHits` (`0x80893BB2`: game
.bss `0x32A94` + `0x3E`) at 1 through the load and the first at-bat, until its
first pitch (`g_Stats.atBatPitchThrown`) or a pickoff (`GAME_STATUS_LIVE_BALL`).
The first at-bat plays its music as it would at 0 outs. When it ends, the game
sets the counter from the result as usual, and the music follows the game's own
rule from then on.

Before this, the outs were written 180 frames after the match started, and
skipped if a pitch came first, so a pitch thrown within about 3 seconds of the
boot played with 0 outs, and the first event in the stat file always said 0.

### Once per session

Unlike Instant Randoms, Boot To Match must NOT re-boot when the player returns
to the main menu (a fast reset that restarts on "quit to menu" traps the
players in the same game). `0x802EC01F` (u8) is a persistent phase in DOL
.bss, zeroed at cold boot only: 0 = not booted, 1 = staged (staging and the
game-state writes run), 2 = done (the code does nothing). Staging happens only
from 0. It goes to 2 at the first pitch or pickoff, or as soon as `rel` leaves 5
while staged (the players quit the boot match early). The game-state writes
also need the guard: `EventTriggers_GameHasStarted` is 0 during EVERY match
load, so without it the next normally-played match would get the boot state
too. A console/Dolphin reset re-zeroes .bss, so a reset boots the match again.

## Boot To Main Menu

### Part 1: skipping intro and title

The boot sequence is a per-frame task (`0x8063F904+`) that walks the boot
screens through a jump table at `0x806D7118`: substate 7 -> screen 1 (the title
screen, which performs the memory-card check) and substate 9 -> screen 5 (the
main menu). Forcing the substate-9 dispatch to `li r3, 5` jumps straight to the
main menu, which is the original gecko:

    280E877C 00000000   if half[rel] == 0
    0463F964 38600005      [0x8063F964] = li r3, 5
    E2000001            endif

### Part 2: loading the slot-A save the title screen would have

The load is the game's memory-card check, queued by `0x8003F23C`: a 35-state
async task that mounts slot A, finds or creates the Mario Baseball file, reads
it, and unmounts, staging through ARAM and scattering the data into the live
save structures. It is the only practical loader (the save is unpacked
field-by-field into dozens of globals). Set `0x80366177 = 1` before firing it.
The catch: it is a user-facing wizard that posts a dialog at nearly every state.

Desired behaviour matrix:

| situation                 | result                          |
| ------------------------- | ------------------------------- |
| card with MSSB data       | load it                         |
| no memory card            | silently ignore and continue    |
| card but no MSSB data     | silently create MSSB data       |
| not enough space          | silently ignore and continue    |

Two methods, selected by `CARD_LOAD_METHOD`:

- `CARD_LOAD_GAME_WIZARD` (0): just fire `0x8003F23C`. Proven loader, but
  shows "loading from Slot A" and yes/no prompts. Kept as reference/fallback.
- `CARD_LOAD_SILENT` (1, the shipped one): probe slot A first with the SDK
  `CARDProbeEx(chan, *memSize, *sectorSize)` at `0x80086144` (0 = ready, -1 =
  busy/still detecting, -3 = no card; needs no mount, the game uses it the same
  way at `0x800ABBA0`) and only invoke the wizard when a card is present, then
  hide the wizard's dialog and auto-confirm its prompts for ~600 frames.

The wizard's dialog lives in the card-check struct at `0x803C50E8`:

| offset | address      | meaning                                                  |
| ------ | ------------ | -------------------------------------------------------- |
| +0x3e  | `0x803C5126` | "dialog active" flag the on-screen box reads every frame |
| +0x44  | `0x803C512C` | response field A                                         |
| +0x45  | `0x803C512D` | response field B; the wizard branches on 3-4 = proceed/confirm |

Holding +0x3e at 0 hides the box; writing 1 / 3 into the response fields
auto-answers the "create?" prompt.

State kept in claimed RAM: `0x802EC01B` (u8) is a persistent "already loaded"
latch, set once a load succeeds and never cleared, so the load runs once per
session rather than every menu reload (DOL .bss is zeroed at cold boot but not
when only the menu REL reloads). It must not be `0x803C50E8`: the card task
reads that u8 as an abort flag. `0x802EC01E` (u8) is the per-menu-load phase
(0 probe, 1 suppression window, 2 idle), re-armed every `rel == 0` frame so a
boot with no card re-checks on the next menu load. `0x802EC01C` (halfword) is
the frame counter.

The code has no `.state` because it must see rel 0 (force the boot walk) and
rel 4 (drive the card load).
