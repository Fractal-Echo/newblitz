# Co-op Season

Two players on the same team in a Season game: player 1 and a friend against the CPU, as Arcade allows. Two humans
at most. The CPU's side stays closed. It's a setting, in the app and on exported carts, **off by default**. Off,
Season plays exactly as before, even with two controllers, and carts are byte-identical to ones exported without it.

velvetkayak4821 found the switch (blitzrecomp/newblitz PR #3) and proved it on a real N64. The game already supports
two humans on one side. Season just never asks for it.

Both ways in use the game's own screens: **Controller Select**, the screen Arcade opens before a game, with the right
side (the CPU's) closed; and **"press START to join in"**, Arcade's way in mid-game. The app and carts do the same.

## Using it

### In the app

Turn on **Settings → Season → Co-op Season** (next to Season Mode; hidden in Original 1999, which keeps the game as
it was). Off by default. It's read as each Season game starts.

- **Before each Season game**, with a second controller connected, pressing PLAY on the week's game (Standard,
  Advanced and 32-team seasons) opens the game's **Controller Select**. Push your controller left and press A. Player
  2 pushes theirs left too, or leaves it in the middle to watch. No controller goes right of the middle: that's the
  CPU's team. B (back) plays one player; it doesn't return to the season menu. With one controller connected, Season
  goes straight to the game.
- **During a Season game**, a controller that isn't playing presses START while the ball is live, as in Arcade:
  Controller Select comes up over the game with player 1 already on the left. Push left and press A, and player 2
  plays your team from the next snap. Between plays START does nothing (Arcade's rule).
  A toast says so: "Player 2 is in: you'll get your player from the next play" (the game hands each human his man as
  a play lines up, so the rest of the play he joined in is the CPU's). Arcade's own join is the same code and the same
  toast. Log: `[coop] player 2 joins (controller 2, Season): humans 3; his man comes at the next play`.
- **Player 1's controller disconnected** (any game, any mode, not only co-op): see "Player 1's controller" below.

Each new Season game starts from the beginning again: Controller Select asks again, or it's one player until START.
`BLITZ_SEASON_COOP=1` or `0` overrides the setting, for tests.

### On a cart (Export ROM)

Turn on **Settings → Export → Co-op Season**. It's on the Export screen with the other options. It isn't part of any
shortcut (Lite, Full, Team Extension): they leave it as you set it, and changing it doesn't switch the screen to
Custom. Off by default; off, the export is byte-identical to one without it.

The cart does both, as the app does:

- **Before each Season game**, with two or more controllers plugged in when the N64 was switched on (the game counts
  them once, at power-on), PLAY opens Controller Select with the CPU's side closed. Same buttons as the app; B plays
  one player. With one controller, nothing changes.
- **During a Season game**, player 2 presses START while the ball is live and joins your team.

Any controller can be player 1. This works for the cart's 2026 season and the game's own 1999 Season: both play
through 0x8026376C.

## How it works

| Address | What |
|---|---|
| `0x802EA418` | Humans: a bit per player slot. Slots 0 and 1 are the left team, 2 and 3 the right. 1 = one player; **3 = two players on the left**. `0x802E94E8` is a copy. |
| `0x80283BE8` | Four-player flag. 1 in every ROM (initialised .data, ROM 0x6A908), and no game code writes it. |
| `0x8002AD94` | The port in each slot, a word each. The Season setup writes player 1's port to the first word (0x80000D0C(0, s0)). |
| `0x8028B998` | Game mode: 0 Arcade, 1 Tournament, 2 Season. `0x8025A26C()` returns 1, 2, 3 for them. |
| `0x802EA420` | Game state: 2 in a game. Controller Select skips its own start-up then (it's re-entering over a game). |
| `0x800311F8` | Byte: how many controllers the game found at power-on (boot 0x80000884). |
| main `0x8026376C` | A Season game's setup (s0 = player 1's port): it puts that port in slot 0, sets humans = 1 (0x802637D4), shows the VS screen and plays the game. Called only from ovl_b 0x802FD094 (Season's match). |
| main `0x80265150` | Controller Select. v0 1 = go, -1 = back. It writes humans, the slot table and 0x80283C68. Arcade makes the shutters (0x80261EBC, create_plates) before it and runs 0x8025A3EC after it. Controller Select opens the shutters as it starts; Back closes them again (except with 0x802EA420 = 2), go leaves them open. |
| `0x8028BF50` | The shutters (the arcade source's `plates_on`): 0 open, 1 closing, 2 closed, 3 opening; their four sprites at `0x8028BF68`. main 0x80261CB4 closes them and waits, 0x80261DD4 opens them (only if not already open); the transition process 0x80262154 opens them if the sprites exist and makes and closes them if not. |
| `0x80265BBC` | Controller Select's per-controller icon process. A right move is `slti v0,s2,2` / `addu s2,s2,v0` at 0x80266090. |
| `0x802942A0` / `0x8029429C` / `0x802942B0` | Controller Select's state: the port in each slot (-1 = empty), the taken slots (a bit each), each port's position (0 left, 1 middle, 2 right). |
| main `0x80249840` | Gives each slot a START handler: humans get the pause (0x802495BC); the others get the join (0x802496DC), except in Season, which gives them a do-nothing one (0x80249838) at **0x80249928**. |
| main `0x802496DC` | The join handler. In a game it starts the join process (0x8026646C: Controller Select over the game, then 0x80249840 again), except in Season, which skips at **0x802497CC**. |

**App** (src/game/season_coop.cpp; every hook checks the setting, mode 2 and not Original 1999):

- `blitz_season_cs` at main 0x802637AC, just before the setup moves player 1 into slot 0: with a second controller
  connected, it makes the shutters (0x80261EBC) and runs Controller Select (0x80265150) as Arcade does, keeps its
  humans and slot table, closes the shutters again (0x80261CB4, drawing on for it), then puts the clean slate back
  (0x8025A3EC, 0x80248F58) and the registers as they were. The close matters: the setup had closed the shutters
  before (0x8026378C) and the rest counts on it. Left open (as "go" leaves them, until 2026-12-12), the VS screen's
  open (0x8024C91C) skipped its fresh closed plates, the game's close at load opened them, and its open at the first
  play closed them over the kickoff: "double shutters, then no kickoff" (the team's two-DualSense test, 1.1.0-beta.2).
- Hot drop (`blitz::coop_drop_tick`, from the dispatcher's loop head): a joined player whose controller disconnects
  drops out at the next moment no play is live: his human bit (and the copy 0x802E94E8) off, Controller Select's
  state with his controller in the middle, the men he ran back to the CPU (controlling slot -1 at +0xB20 of each
  player record), and the START handlers dealt again (0x80249840(1)), so his slot shows PRESS START and joins again
  on START once the pad is back. Never slot 0, never the last human. Log: `[coop] player N's controller is gone`.
  Arcade (and Original 1999) keep a player whose controller went, as the game always did.
- `blitz_season_cs_move` in the icon process at 0x80266094 turns a right move from the middle into no move.
- `blitz_season_coop` at 0x802637E0, after the setup writes humans = 1: if Controller Select was "go" with somebody on
  the left and nobody on the right, it writes its slot table, four players = 1 and humans back. Otherwise it fills
  Controller Select's state as if player 1 had taken the left alone, so a START join opens with player 1's icon where
  it should be. Logs: `[coop] Controller Select: go (humans 3, ...)`, then `[coop] week N: Controller Select's sides
  (...)`.
- `blitz_season_join` at 0x80249928 and 0x802497CC makes 0x8025A26C's 3 (Season) look like Arcade there.

- The join watch (`blitz::join_watch_tick`, the dispatcher's loop head too): a human bit gained across a stretch with
  the START handlers off (0x80282778 = 0 while a join's Controller Select is up; it deals them again as it ends) is a
  join, in any mode. It logs the line above and posts the toast. The hot drop, Autopilot and a game's setup change the
  bits with the handlers on, and any save state load starts the watch over, so none of those count.

The game's own reset after the match (0x802638BC) puts the slots back. The rules for "go" and the right move are in
src/game/season_coop.h, tested by `make test-coop`.

**Cart:** `patch_options` in src/game/export_rom.cpp makes nine changes, each checked against the game's words first
(an unknown ROM gets none of them: "(Co-op Season left out: unknown ROM)"). The stubs' source is
tools/rom_picker/coop.asm; armips assembles it to exactly the words in export_rom.cpp.

| Where | Was | Now |
|---|---|---|
| main 0x80249928 (ROM 0x30648) | `bne v0, v1` | `b`: the CPU's slots get the join handler |
| main 0x802497CC (ROM 0x304EC) | `beq v0, v1` | `nop`: the join process starts |
| main 0x80266090 (ROM 0x4CDB0) | `slti v0, s2, 2` | `jal coop_move` |
| main 0x80266094 (ROM 0x4CDB4) | `addu s2, s2, v0` | `nop` (coop_move does it) |
| main 0x802637A4 (ROM 0x4A4C4) | `jal 0x80248F58` (the clean slate) | `jal coop_cs` |
| main 0x802637D8 (ROM 0x4A4F8) | `lui at, 0x802F` (repeats 0x802637D0's) | `jal coop_back`; the delay slot is the game's own store of the humans copy |
| guRandom 0x8001D400 (ROM 0x1E000) | unused | coop_move, 9 words |
| guScaleF 0x8001D710 (ROM 0x1E310) | unused | coop_init, 17 words |
| alAudioFrame 0x8001B35C (ROM 0x1BF5C) | unused | coop_cs, coop_back (0x8001B41C) and their 5-word result (0x8001B474), 75 words |

- **coop_move**: Controller Select's right move, but in Season only from the left to the middle.
- **coop_cs**: does the clean slate it replaced; then, if the game found two or more controllers, the shutters
  (0x80261EBC) and Controller Select; on "go" with humans only on the left (bits 0-1), it keeps humans and the slot
  table in its result; then the shutters closed again (drawing on, 0x80261CB4, drawing off), 0x8025A3EC and the clean
  slate again, as the app does.
- **coop_back**: after the setup wrote humans = 1, writes the result back (humans and its copy, four players = 1, the
  slot table); with no result it jumps to **coop_init**, which sets Controller Select's state to player 1 (s0) alone on
  the left, for the START join.

guRandom, guScaleF and alAudioFrame are libultra code the game links but never calls or names: no jal, j, %hi/%lo or
data word points at them anywhere in the ROM (the game's audio runs on n_alAudioFrame). They're the same in the
plain and Team Extension ROMs, and no other export option uses them. The stubs only touch t0-t3 (none live at either
call) besides their own stack frame.

**Why not the Playoffs' Arcade route** (Controller Select through Arcade's own flow, then writing the result back to
the season): dropped as too much.

## Player 1's controller

Not co-op only (src/game/player1_notice.cpp, after the team's two-DualSense test, 2026-12-12). Before, when player 1's
controller went, nothing happened: player 1 stayed human with no input, and the hot drop never drops slot 0. Now, when
port 1's controller disconnects and no waiting controller takes the port (controllers.cpp `player1_lost_since`), for a
second, in a game where player 1 plays (not Autopilot), the game holds as under Settings (settings_hold.cpp, whatever
Freeze Game in Settings says) under a notice: **Player 1's controller disconnected**, "The game needs a player 1.
Reconnect it to keep playing, or open Settings → Players and choose Make Player 1 on another controller." Buttons
**Open Settings** (Settings on the Players tab; Select + Start or Esc does the same; closed with port 1 still empty, the
notice comes back) and **Continue** (or Back: the game goes on, on a computer with the keyboard as player 1; not asked
again until the controller is back). Reconnecting, or Make Player 1 / Swap giving port 1 a controller, closes it; in the
middle of a play the game's own pause menu is up then (Start, as when the app goes to the background), so the play
doesn't run on the moment it goes. The game ending under it closes it too. Outside a game, or in one player 1 doesn't
play, a toast says "Player 1's controller disconnected" once. Not on phones and Android handhelds (their touch controls
or built-in controls play as player 1), and not for a phone controller's page going. Logs: `[pads] player 1's controller
is gone in a game: the game holds under a notice`, `[pads] player 1's notice closed: ...`.

## What was tested

On the Mac. In the app: Modern build, muted, virtual pads (`BLITZ_VIRTUAL_PADS=2`), dev_input live commands, RAM read
with `PEEK`. Carts: ares in the background (never focused), controllers driven only through its GDB stub, writing the
game's pad buffer (0x800311E0) right after each controller read. No keyboard or mouse input to any app. Evidence in
the worktree's build/evidence_coop/ (not committed).

- **Setting off, two pads** (app): the week's game went straight from PLAY to the game; no `[coop]` log; humans 1
  (14).
- **Setting on, before the game** (app, Advanced season, Arizona v the Chargers): `[coop] Controller Select for this
  Season game`. P2 right twice stayed in the middle; P1 left took PLAYER 1 (15). P2 left, A: `[coop] Controller
  Select: go (humans 3, slots 0 1 2 3)`, `week 1: Controller Select's sides (humans 3, four players 1, ...)`; RAM
  humans 3, four players 1, slots 0 1 2 3 (16).
- **Setting on, START join** (app): Controller Select with only P1 left, A: humans 1, and Controller Select's state
  as coop_init would set it. After the snap, P2 START opened Controller Select over the game (17); P2 right twice was
  blocked (18); P2 left, A: humans 3, four players 1, and the game went on to play select.
- **Cart, before the game** (Full export with Co-op Season on, ares, new season as Arizona): PLAY opened Controller
  Select (20). P2 right twice: still in the middle (21). P2 left took PLAYER 1, P1 left took PLAYER 2 (22). A: RAM
  humans 3, copy 3, four players 1, slots 1 0 2 3, coop_cs's result `3, 1 0 2 3` (23); the game loaded and kicked off
  (24).
- **Cart, Back and START join** (a fresh boot, same season): B on Controller Select: humans 1, four players 1, no
  result, and Controller Select's state as coop_init sets it; the VS screen followed (25). During the first snap, P2
  START opened Controller Select over the game with P1 on the left (26). P2 right twice: blocked (27). P2 left, A
  (28): humans 3, copy 3, four players 1, and two turbo bars on Arizona's side (29).
- **Export ROM:** off is byte-identical to an export made with the code from before any Co-op change (`cmp`: no
  differences, two runs). On differs only in the header CRC and the nine places above; the three stubs read back as
  armips' output, and the five changed words of main as listed.
- **The first version** (a CO-OP row on the pre-game screen, a hold-a-button cart; commits ec40ec3, 631c6dc, since
  removed): Standard and Advanced seasons and three pads gave humans 3; Arcade afterwards untouched.
- `make test`: all suites pass, including `test-coop`.

**Again on the 1.1.0 line** (branch coop-110, beta-1.1 + coop-season, 2026-12-12; Modern build, `make test` passes):

- **`tools/coop_season_test.sh`** runs the app checks without anyone at the Mac: a throwaway app folder (copied from
  build/appdata2026 or TEMPLATE=), two virtual pads (real controllers left alone), a new Advanced season as Arizona,
  live commands, `PEEK`, and the game's own screenshots. It prints PASS/FAIL for: off (straight to the VS screen,
  humans 1; player 2's START, left, A in a live play: still humans 1), on (Controller Select; player 2 right twice stays
  in the middle; both left + A: humans 3, four players 1; player 2's stick moves his man, player 1's stays), Back (one
  player, humans 1), and START join in that game (Controller Select over the game, right closed, left + A: humans 3;
  player 2's stick moves his man). Player 2's man is found by the player records' controlling slot (0x802D1590,
  stride 0xB98, slot at +0xB20; receiver_targets.cpp). About 4 minutes.
- By hand the same, with screenshots: the two humans also get the 1 and 2 markers, blue and green turbo bars, and
  play select goes to player 2's cursor on some possessions. START during a **kickoff return** did not open Controller
  Select; on scrimmage plays it did (Arcade's own join wasn't compared).
- **Cart** (Full export, Co-op Season on, ares through its GDB stub, `tools/ares_pad.py`): Controller Select before the
  week 1 game; player 2 right twice stayed in the middle; both left + A: humans 3, copy 3, four players 1, slots
  1 0 2 3, coop_cs's result `3, 1 0 2 3`; the game kicked off with the 1 and 2 markers and two turbo bars, and player
  2's D-pad moved his man. After a fresh power-on: B on Controller Select gave humans 1 and the VS screen; START on
  controller 2 during a play opened Controller Select over the game, right twice blocked, left + A: humans 3. ares
  connects four controllers, so "one controller plugged in" wasn't tried.
- **Shutters, hot drop, Guide (2026-12-12, after the team's two-DualSense test of 1.1.0-beta.2):** the script now also
  checks each kickoff (setting off, on, and Back): once it's live, the shutters must be open (plates_on 0x8028BF50 = 0,
  no plate sprites at 0x8028BF68), with a recording's stills as evidence; and the hot drop (step e: PAD -2 → `[coop]
  player 2's controller is gone`, humans 1, slot 2's START handler the join's 0x802496DC, no man on slot 2; PAD +2,
  START, left, A → humans 3); and that Guide opens no Settings while a Select tap does. On the build before the fix,
  the "on" kickoff failed (stills: Controller Select, then New Blitz shutters with no VS screen, a glimpse of the field,
  then BLITZ shutters over the kickoff); after it all pass, the stills read Controller Select, shutters closing, the VS
  screen, shutters, the kickoff with the 1 and 2 markers and two turbo bars. The cart had the same bug in ares (VS
  screen covered, plates_on 2 with the plates up at the kickoff) and is fixed the same way (coop_cs closes the
  shutters; VS screen, then kickoff in view, humans 3). Co-op Season off still exports byte-identical; on differs from
  the earlier co-op export only in the header CRC, the alAudioFrame cave and coop_back's jal at 0x802637D8.
- **Export:** with Co-op Season off, the Full export is byte-identical to beta-1.1's own (the blitz-110 build at
  d75245b, same app folder, headless `--export-rom full`); with it on, only the header CRC, the three caves and the
  six main words differ.

## What's left

- **Two real controllers, in the app and on a cart.** The steps are in docs/HUMAN_TESTS.md.
- **Back on Controller Select** plays one player rather than returning to the season menu.
- **Save states** can't be taken while the app's pre-game Controller Select is up (it runs inside a hook).
- **The end of a co-op game.** No full game was played (by rule). The slot reset at 0x802638BC is from reading the
  code.
- **The two-humans side of the app's extras:** Onside Assist, Receiver Buttons (and their phone tap rings),
  cpu_smart, Pick Your Crew and the uniform picker go by the slot table and the human bits, so they should follow
  player 2, but that wasn't played.
- **Playoffs** (1.1.0): in the app a bracket game is an Arcade game (mode 0, playoff.cpp), so the setting doesn't
  touch it (Arcade's own Controller Select applies). On a cart, the bracket weeks are Season weeks, so the cart's
  Co-op Season would apply there too; not tried.
- **A cart's controllers** are counted at power-on (boot 0x80000884, which also sets each port's flags at
  0x8005DEFC that the pad reader checks). A controller plugged in later likely isn't read at all, as in Arcade; not
  tried.
