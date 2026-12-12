# Playoffs: brackets beyond the game's Tournament (research and prototype, 2026-12-07)

Branch `playoff-mode` (local, not merged, not pushed). **Status, end of 2026-12-07: the app side is built for the
CFP 2026 Challenge pak** (the field from the pak, a bracket screen, locked team select, Watch, saves per league): see
2.3-2.5. The cart side is on branch `cfp-cart`. Goal from the team: a 12-team bracket with 4 byes for a CFP pak
now (first round Dec 18-19, quarterfinals Dec 30 / Jan 1), and "almost unlimited" brackets later (the NFL's 14 teams:
two conferences of 7, the 1 seed rests, re-seeded each round, champions meet in a final).

**Verdict: the bracket lives in the app, over ordinary Arcade games.** A prototype of exactly that runs on the Mac: the
app arms a bracket game, the next Arcade game is played between those two teams, the final score goes back into the
bracket, and the next game is named. No new recompiled hooks were needed.

## 1. What the game already has

### 1.1 Tournament mode (2-8 people, not teams)

- One 0x238-byte image at `0x802B8800`: name, entrant count, best-of-3 flag, `entrant[8]` × 0x3C (name, games, wins,
  points for/against), then `node[15]` × 5 signed bytes at +0x1EC (entrant or winner, parent, left, right, series
  wins). Node 0 is the final. Flag word `0x8028BF48` bit 0x8000 = loaded. (`src/game/tournament.cpp`.)
- The 8 is structural: a fixed 15-node tree (template ovl_c `0x802F4320`, pruned for fewer than 8 entrants at
  `802F263C`), 8 entrant records that end exactly where the nodes start, a bracket screen drawn for 8 leaves, and the
  Controller Pak's tournament save holding this image.
- Entrants are **people**. Each match, both pick any team at team select. Nothing stores a team per entrant.
- **Widening it** (12 or 16 slots, byes for top seeds, team-locked entrants) means a bigger image than 0x238 bytes in
  a region the game owns, a 31-node tree, a new bracket screen, a new pak record and team locking. It touches ovl_c's
  menus, the pak format (old saves) and every reader of the image. **Not recommended**: high risk, cart-incompatible
  pak data, and it still wouldn't simulate CPU games.

### 1.2 Advanced Season's playoffs (NFL-shaped, already host code)

- `src/game/adv_engine.cpp` replaces the week driver (ovl_b `802FBBE4`), the week builder (`802FDEF4`) and the
  division standings (`802FEA74`) with host code. `adv_league.cpp::playoff_games()` already does **7 seeds per
  conference, the 1 seed rests, wild card 2v7 3v6 4v5, then 1 v the lowest seed left (re-seeded), conference finals,
  Super Bowl**: the NFL's 14-team format.
- Storage: season record `0x802EF6F0`: +1 week (18 wild card ... 21 Super Bowl, 22 over), +0x37F results
  [22 weeks][16 games] {home, away} (0xFF = unplayed), +0x758 seeds [2][7]. Saved in the `.adv` sidecar.
- A game: the host calls the game's `802FD094(home, away, simbuf, qlen, skills)`. If the user's team is in it, that
  function sets `0x802EA434/8` and calls main `func_8026376C`, which **plays the whole match** (VS screen to final
  stats; the user's team always on side 0); otherwise it simulates (skill table, 5% upset swap). The host records the
  score from sim slot `0x802EA1D0` (+0x1C).
- **A "playoff-only season" is possible for the NFL shape**: at a new season (hook HN1, main `0x80263AEC`) write the
  14 seeds and set the week to 18. The game's own week browser, schedule, messages (bye, advances, Super Bowl intro,
  rating screen) all work. About 1-2 days, NFL 2026 pack only.
- **It doesn't fit the CFP pak**: Advanced needs the 32-team pack's divisions and schedule (`adv_on_ovl_b` refuses
  anything else), league paks turn Season and Advanced off, the screens are built around 2 conferences × 8 divisions,
  and the builder's round sizes, week names and messages are NFL ones. Making Season run on a 12-team pak is a much
  bigger job than the overlay.

## 2. The overlay (built and tested here)

### 2.1 Design

| Part | Where | What |
|---|---|---|
| Bracket model | `src/game/playoff_bracket.{h,cpp}` | Pure C++. Any field size, byes for the top seeds (field padded to a power of two), **fixed** (college) or **re-seeded** (NFL) pairings, one group or two whose champions meet. Formats: `cfp12`, `nfl14`, `nfl12`, `single<N>` / `single<N>r` (2-64). Every round is recomputed from seeds + results, so the save is just the field and the scores. JSON save. The game's own sim odds (`sim_win_percent`). |
| Unit tests | `tests/playoff_bracket_test.cpp`, `make test-playoff` | CFP 12 with upsets (1 still meets the 8/9 winner; semis 1/8/9/4/5/12 and 2/7/10/3/6/11), NFL 14 re-seeding (1 meets the 7 seed after upsets), every size 2-64 both ways (n-1 games, one champion), JSON round trip, ties refused. |
| Overlay | `src/game/playoff.cpp` | Arms the next game; forces the teams; reads the result; saves `<app folder>/playoffs/<league>.json` (one bracket per league: the pak's id, `nfl` or `original`; with the armed game, so it survives a restart; the prototype's `playoff_bracket.json` moves to `nfl.json`); simulates CPU-only games; Settings rows; live command. |
| Bracket screen | `src/game/playoff_screen.cpp` (RmlUi; opened by Settings → Teams → PLAYOFFS → Show Bracket, Create, or `PLAYOFF screen`) | See 2.3. Also team select's top-left PLAYOFFS label. |
| Team select | `opponent_select.cpp` `blitz_opp_restore` (hook ovl_b `0x802F8BC8`, after the CPU block, before the confirm copy) | `playoff_force_teams`: Arcade only. One human side: keeps the human's pick if it's one of the two teams, else the player's bracket team (or the better seed); the CPU side gets the other. Two human sides: keeps a side's valid pick, else better seed left. Pick Your Crew's preview gets the forced CPU team too. |
| VS screen | `checkpoint.cpp` `blitz_checkpoint_vs` (main `0x8024C8E4`) | "PLAYOFFS  QUARTERFINAL" (or "AFC DIVISIONAL") under the helmets, where Season shows its week; the RESUMING line moves up when both show. |
| Final whistle | `checkpoint.cpp` `blitz_checkpoint_clear` (ovl_a `0x80302138`) | `blitz_playoff_game_over`: reads `0x802EA434[2]` (teams) and `0x802EA43C[2][7]` (points), records only if they are the armed game's two teams; a tie keeps the game armed (played again). Toast: "Quarterfinal: DET beat KC 17-10. Next: ...". |
| Settings | Teams tab, PLAYOFFS section (`settings_layout.h`; config `playoffs`) | Playoff Format, Field (codes by seed), Your Team, Create, Play Next Game, Simulate a Game, Show Bracket (text prompt). |
| Live command | `dev_input.cpp` | `PLAYOFF screen`, `new <format> <A,B,...> [USER]`, `pak [USER]`, `user <TEAM or any>`, `next`, `sim`, `simall`, `show`, `cancel`, `status`. |
| PSP | `src/psp/stubs_hooks.cpp` | stubs (no Playoffs there). |

Teams are matched by the league pak's **team id** (store slot k = the pak's k-th team, `league_team_ids()`), so two
schools with the same scoreboard code can't be confused; with no pak, by scoreboard code (`team_store` `live::abbr`)
among the list's teams (`blitz_v32_count`).

### 2.2 Tested on the Mac (2026-12-07, Modern app built in this worktree, own data folder `build/playoff_data`)

1. `PLAYOFF new cfp12 KC,BUF,BAL,HOU,LAC,PIT,DEN,DET,PHI,TB,LAR,MIN KC` (NFL teams standing in for the CFP pak),
   `PLAYOFF simall`: the four first-round games and the three quarterfinals without KC were simulated from the live
   CPU skills (`[playoff] simulated DET 34 - PHI 27 (skill 5 v 3, 70%)` ...). `PLAYOFF next`: `armed: KC v DET
   (Quarterfinal)`: 1 meets the 8/9 winner, as fixed.
2. Arcade, player 1 picked **Arizona**: `[playoff] team select: left KC (picked 0), right DET (picked 1), humans 1`;
   the VS screen showed Kansas City v Detroit.
3. A checkpoint (Resume Interrupted Games) of that game was edited to 10-17 with 0:04 left in the 4th; with Autopilot
   on, the resumed game ended at once: `[playoff] final whistle: KC 10 - DET 17`, `[playoff] recorded: Quarterfinal:
   DET beat KC 17-10. Next: Semifinal: (8) DET at (4) HOU.`, and that toast over the final stats.
4. Restart: `bracket loaded: cfp12, round 2`, `armed HOU v DET, round 2` (the set-up game kept). The VS screen of
   that game shows "PLAYOFFS  SEMIFINAL".
5. The Teams tab shows the PLAYOFFS rows after BRACKET.

Screenshots: `build/playoff_evidence/` in this worktree (team select, forced VS, recorded toast, VS round line,
Settings rows).

Not tested in this first pass: two humans, Choose CPU Opponent and Pick Your Crew on (both were off), a league pak, a
real full game, phones/touch, the Settings buttons themselves, save states mid-game. The league pak is covered in 2.4.

### 2.3 The app side for the CFP pak (built 2026-12-07, after the prototype)

- **The field from the pak.** A league pak's `"playoff"` object (2.5) gives the format, the seeds as team ids, the
  round names and a title. With one, Settings → Teams → PLAYOFFS hides Format and Field and Create starts the pak's
  bracket. NFL and no-pak behaviour is as before (Format and Field from Settings; the default is NFL 14 with the 2026
  field, which now matches the default format).
- **Bracket view** (RmlUi, `playoff_screen.cpp`; READ-ONLY since 12-09, the team's phone feedback): all rounds side by side on
  one screen with no scrolling at every size (CFP 12, NFL 14 mirrored round the final with AFC/NFC captions, 16, 24).
  Cards show seed, code, score (winner yellow, Your Team's row teal, TBD faint); the pak's round names; byes in a line
  under the tree; the champion in the header. Type shrinks with the busiest round (floor 12 design px); full team names
  only when the columns are wide enough. No Play/Watch/Simulate/Reset (the season drives games); Create stays for the
  no-bracket state. Close: Back (□ / B / Backspace), the Close button (as tall as the title block), or a tap outside the
  panel. Once the final is played, View Champion (bottom right) puts the champion screen up again. Evidence:
  `build/playoff_evidence/bracket_view/` (12/14/24, empty/mid/final, iPhone 15 Pro 2.17:1, 16:9, 4:3, 2:1).
  Model additions (additive): `GameView.group`, `View.groups`, `View.group_names`.
- **Team select** (`team_select_bar.cpp`, `engine32.cpp`'s `blitz_v32_moved`): when a game is armed, both cursors jump
  to its two teams and stay there; a side can switch only between those two (one human whose team is in the game:
  that team only). Random Team is off while locked. A "PLAYOFFS / FIRST ROUND · (9) IND AT (8) BYU" label at the top
  left, and a one-time hint. The prototype's force at the confirm (`playoff_force_teams`) still backs it up, so two
  humans, Choose CPU Opponent (its preview gets the forced team) and Pick Your Crew keep working.
- **VS screen:** "<title>  <round>" for a pak ("CFP CHALLENGE  QUARTERFINALS"), "PLAYOFFS  <round>" otherwise.
- **Watch** (team, 12-07): a CPU-only game armed with Watch is played CPU v CPU on the field by Autopilot
  (`playoff_watch_game`: engages at the VS screen even with Autopilot off, the Teams' skill, Start takes over) and the
  final score is recorded like a played game. Like any Autopilot game, it isn't written to the Controller Pak's
  records or the checkpoint.
- **Records:** a played bracket game counts in the Arcade record like any Arcade game (team, 12-07).
- **Saves:** `playoffs/*.json` ride in Save Sync / Cloud Sync bundles under the manifest's new `app_files` key (older
  apps skip it) and count in the saves fingerprint; an incoming bracket that differs is staged with the settings and
  applied at the next start. Reset Data's backup zips the app folder, `playoffs/` included. Controller Pak Backups are
  copies of the pak file alone, so a bracket isn't in them (it never was pak data).
- **Tournament is untouched;** everything above checks game mode 0 (Arcade).
- **Main menu entry:** a PLAYOFFS pill and **C-right** on the game's main menu (2.6); Settings → Teams → PLAYOFFS →
  Show Bracket still works.

### 2.4 Tested on the Mac with the CFP 2026 Challenge pak (2026-12-07)

The pak built with `make_league_pak.py --league cfp` and placeholder school-colour uniforms (with an alternate each),
real rosters laid in by `league_roster.py` (kept out of git), installed in `build/playoff_data`. Screenshots in
`build/playoff_evidence/app/` (numbered in order):

1. The pak loads (`[pack] applied 'CFP 2026 Challenge' (12 league teams)`); the empty screen, then Create:
   `created cfp12 (cfp): 12 teams`; the first round is 8v9 IND-BYU, 5v12 TEX-BSU, 7v10 MIA-TTU, 6v11 TEN-IOW, with
   GEORGIA, WAKE FOREST, UTAH and NOTRE DAME waiting in the quarterfinals (01-04).
2. Your Team: IND. Play Next Game armed `BYU v IU (FIRST ROUND)`. Arcade: team select opened on Indiana with the label,
   up and down didn't move it, the Uniform Picker showed Away and "Hoosiers Alt" (05-07). The VS screen: "CFP
   CHALLENGE  FIRST ROUND" (08).
3. The game reached its first play; the checkpoint was edited to 17-10 with 0:04 left; restart (the bracket and the
   armed game were kept: `bracket loaded (cfp): cfp12, round 0, armed BYU v IU`); Autopilot finished it:
   `recorded: FIRST ROUND: IND beat BYU 17-10`, IND moved into Georgia's quarterfinal (09-10).
4. Your Team: Any: a side could switch between TEX and BSU only; the hint (11-14).
5. **Watch:** BSU at TEX armed with Watch (its checkpoint made the same way): `Playoffs: watching this game`, the resumed
   game ended under Autopilot, `recorded: FIRST ROUND: TEX beat BSU 24-21`; Autopilot went off at the title (15-17).
6. Simulate Round through the first round, quarterfinals, semifinals and the championship to a champion (18-21);
   after a restart the finished bracket was still there (25). Reset asked, then started again (26-27).
7. Nothing armed: plain Arcade team select moved freely through all 12 schools, no label (22-23); Tournament's setup
   screen opened as usual (24).
8. No pak (NFL): Create made `nfl14`; the 6-game wild card column scrolls to the focused button; team select locked to
   BUF / DEN; the VS screen said "PLAYOFFS  AFC WILD CARD" (28-32).

Suites: `make test-playoff` (adds the pak round names and future sizes: single 13, 14, 16, 24, 32, `single14r`, a wrong
seed count, unknown formats), `make test-sync` (140 checks, a bracket in a bundle), `make test-league`, `make
test-pak`, `tests/test_settings_layout.py` (its `test_nfl_rows_hide_for_a_league` was failing on main too: 1.0.11's
`cpu_skill` row; fixed), `tests/test_pack.py`, `tests/test_season_pak.py`.

Not tested: a phone or Android (touch), a PS5 controller, two humans on one game, a real full game.

### 2.5 The `playoff` object (league paks)

Inside `"league"`:

```json
"playoff": {"format": "cfp12",
            "seeds": ["UGA", "UTAH", "ND", "WAKE", "TEX", "TENN", "MIAM", "BYU", "IU", "TTU", "IOWA", "BSU"],
            "rounds": ["FIRST ROUND", "QUARTERFINALS", "SEMIFINALS", "CHAMPIONSHIP"],
            "title": "CFP CHALLENGE"}
```

| Key | Rules |
|---|---|
| `format` | `cfp12` (12 teams, seeds 1-4 rest, fixed pairings: 5v12, 6v11, 7v10, 8v9, then 1 v 8/9, 4 v 5/12, 3 v 6/11, 2 v 7/10); `single<N>` (N = 2-64: one bracket, the top seeds rest until the field is a power of two, **fixed** pairings; `cfp12` is `single12`); `single<N>r` (the same, **re-seeded** each round: the best seed left meets the worst); `nfl14` / `nfl12` (two conferences of 7 or 6, re-seeded, the champions meet). |
| `seeds` | Team ids from the pak's `teams`, the 1 seed first, each once; exactly as many as the format holds (`nfl14`: one conference's 1-7, then the other's). |
| `rounds` | Optional: a name per round, first round first, 1-8 names of 1-15 characters; used only when there is one per round (else the defaults). Default: the format's own, or "Round 1", ..., "Quarterfinal", "Semifinal", "Final". |
| `title` | Optional, up to 15 characters: the screen's title and the VS line. Default: the format's title. |

- **Lenient:** a `playoff` this app can't use (a format it doesn't know, a seed count that doesn't fit, a bad entry)
  doesn't refuse the pak: Arcade and Tournament play as usual and Playoffs shows the reason ("its format "cfp14" needs
  a newer New Blitz"). Keys it doesn't know are skipped, so later apps can add some.
- **Builds:** the first app that reads `playoff` is **1.0.12** (1.0.11 is build 1147; any later build with this
  branch merged). 1.0.11 and older
  refuse any pak whose `league` has a `playoff` key (their key check is strict), so a pak with one needs 1.0.12 or
  later; leave the key out for a pak that must load on older apps.
- **Future fields** (a 14- or 16-team CFP, unknown byes): `single14`, `single16` and friends already work with no
  code change (top seeds rest; tested 13, 14, 16, 24, 32). A bracket whose byes don't go to the top seeds would need a
  new format name; older apps then show the notice instead of refusing the pak.

### 2.6 The pre-game screen and the main menu entry (built 2026-12-07, branch playoff-pregame)

Season's pre-game screen, for a bracket game (`playoff_pregame.cpp`, modelled on `season_pregame.cpp`).

- **The way in:** **Play** on a game card, or **Play Next Game**, opens it. **Watch** stays direct (the CPU plays both
  sides; there's nothing to choose).
- **What it shows:** "<TITLE> · <ROUND> · BEFORE THE GAME" and "(9) INDIANA AT (8) BYU", then a uniform row per team
  (away first, labelled YOU / CPU / PLAYER 2): GAME DECIDES, home, away and every extra set the pack or league pak
  has. When Your Team isn't in the game, a YOU PLAY row picks the lone player's side (two players: the left side's).
  The bar: **Back** (□ / Backspace / B: back to the bracket, focus on that game's Play), **Pick Your Crew** (when
  Rules → Pick Your Crew is on, with the Blitz 2026 pack or a league pak: 2.7) and
  **Play** (Start on a pad plays too). Picks are kept while the same game stays armed.
- **To the kickoff:** Play arms the game with the picks and drives the game's own menus from wherever it is: the
  title (Start), the Controller Pak menu (B), the main menu (Arcade), the Arcade menu (Play), Controller Select (one
  controller: to the left, A). Team select is locked to the game already and confirms itself (A on the human's pad);
  Pick Your Crew's panel is skipped there (it was picked on the pre-game screen). The picks go in at the confirm
  (`playoff_force_teams`, by team, through Season's `uniform_season_pick`), so they land on whichever side the team
  plays. A toast "Playoffs: FIRST ROUND: (9) IND AT (8) BYU. To the kickoff." With more than one controller connected
  it stops at Controller Select ("choose your sides") and team select still locks; from another mode or a game in
  progress it only arms the game ("Arcade, then Play"). It gives up after 45 s, leaving the game armed.
- **The old path is unchanged:** a game armed without the pre-game screen (Settings, `PLAYOFF next`, after a restart)
  plays as before: Arcade → Play, team select locked, the Uniform Picker (C-left) and Pick Your Crew's panel (the CPU's
  team is the forced one).
- **Main menu entry:** while there is a bracket (or the active league pak has one to start) and the game's main menu is
  up, a pill at the top right shows "PLAYOFFS" with the C-right glyph and "<TITLE> · <ROUND>" ("· KC WON IT" when
  it's over, "· NEW BRACKET" before a pak's first). **C-right** (any pad, keyboard's mapping) or a
  click/tap opens the bracket. It hides behind Settings, any other app screen, Autopilot and the drive above. A hint
  ("playoffs_menu") explains it once. Found on the way: the main menu's landmark (`gfx_ext.cpp`) never matched (its
  header sprite is "10j-256cMAIN"); fixed, which also brings back Autopilot Back to Back's main-menu step. A new
  landmark for Controller Select ("CONTR1.WMS").

Tested on the Mac (2026-12-07, Modern app built in this worktree, data in `build/pregame_data`, muted). Screenshots in
`build/playoff_evidence/pregame/`, numbered:

- CFP pak: the main menu pill (01), C-right opens the bracket (02), Play → the pre-game screen "(9) INDIANA AT (8)
  BYU" (03), IND Away and BYU's league alternate "All Navy 2026" (04), Back to the bracket with focus on that game
  (05), Play (06-07): main menu → Arcade → Play → Controller Select → team select picks IND itself → kickoff in white v
  navy (08, log `[uniform] kickoff: left away, right All Navy 2026`), the final whistle recorded ("IND beat BYU 29-10.
  Next: (12) BSU at (5) TEX", 09; the clock poked, Autopilot to finish).
- NFL bracket (no pak, BUF v DEN): the screen (10); Play with GAME DECIDES to the kickoff, no crew panel at team select
  (11); after a restart, the old path: team select locked on BUF, C-left cycles to Nickel City (12), the crew panel
  for BUF (13) and Pick CPU on the forced DEN (14), `[crew] kickoff: BUF, 1 picked slot(s)`; then the pre-game
  screen again: Red Helmet v Orange Crush Throwback (15), Pick Your Crew from it, a bench WR, #14 (16), Go Play to the
  kickoff in those uniforms with #14 on the field (17, `[crew] kickoff: BUF, 2 picked slot(s)`).
- Not tested: a mouse click or touch on the pill (C-right by a scripted press was), two players (the drive stopping at
  Controller Select), a phone, Android, a PS5 controller, a cart (the Uniform Picker cycling on a cart is the team's
  hardware check, HUMAN_TESTS).

### 2.7 Pick Your Crew with league paks (built 2026-12-07, branch playoff-pregame; the team's call for 1.0.12)

Pick Your Crew used to need the 2026 Season's player file (ESPN ids, positions, depth charts). With a league pak it now
picks from the pak's own players (`crew_league.h`, `content_pack_tp.cpp league_crew_players`):

- **Who's offered:** the team's players as its pak has them: whoever plays now (the opening roster, or the current
  lineup where League Lineups says Current and the pak has one), then everyone else the pak names for the team (the
  other lineup's players): the bench. Position by slot (line 0-2, QB 3, RB 4, WR 5-6, D-line 7-9, LB 10-11, DB 12-13;
  the kicker stays). The shipped paks have 15 players a team (CFP: 180, one per slot), so a CFP team's crew swaps
  among its own 15 (WR1 and WR2, the line, the back seven), and a row with no one else says **NO ONE ELSE IN THIS
  PAK**. The CFL pak's current lineup (end of season) makes its opening players a bench (Saskatchewan: a fourth WR).
- **Cards:** the Blitz portrait from the player's skin (pak players have no ESPN id, so no photo; their ids are
  `lg-<team>-<number>-<name>`), number, name and depth (QB1, WR2; WR3 for a bench player). The reset button reads
  **Pak Lineup** (NFL: This Week's).
- **The kickoff** writes what the NFL's does: name (the announcer call cleared), number, body (linemen heavy, the QB
  not, others his own) and skin, into this game's copy of the team. A pak player's `size` isn't written (the game's
  copy has no scale; no shipped pak sets one). The store isn't changed, so team select still shows the pak's own QB.
- **Saved per league:** crews.json keeps the NFL's under the franchise as before and a league's under
  `league:<pak>/<team>`, so a CFP "TEX" pick never reaches another league's team. The Roster Room (NFL) gets only the
  NFL keys. crews.json isn't in Save Sync or Cloud Sync bundles (it never was).
- **Where:** the Playoffs pre-game screen and team select's panel (Arcade, Tournament). League paks have no Season, so
  Season's pre-game screen is unchanged. Not in Original 1999; Pro Bowl stays NFL only.
- **Tests:** `make test-crew` (tests/crew_league_test.cpp, made-up names): a 15-player team, a current lineup and its
  bench, one player in both lineups, blank slots, ids.
- **Checked on the Mac** (`build/playoff_evidence/pregame/`): the CFP pre-game screen offers Pick Your Crew (20);
  Texas's panel with WR #3 picked over #1 (21); the kickoff with #3 and #1 on the field and `[crew] kickoff: league
  TEX, 2 picked slot(s) (WR #3 ..., FLEX #1 ...)` (22); the CFL pak at Arcade team select: Saskatchewan's panel with the
  bench WR #19 picked (23) and #19 on the field at the kickoff (24, `[crew] kickoff: league SSK, 1 picked slot(s)`); the
  NFL unchanged: BUF's photos and saved crew (25) and `[crew] kickoff: BUF, 2 picked slot(s) (QB #11 ..., WR #14 ...)`
  (26). crews.json then held `BUF`, `league:cfl/SSK` and `league:cfp/TEX`. Not checked: the Pac-12 pak (the same path;
  its pak has no bench).

Headshots (2026-12-09, branch league-headshots): the league paks' cards show ESPN photos by athlete id too; see
docs/design/SEASON_PAK.md "League paks' headshots".

### 2.8 A league pak's bench (built 2026-12-07, branch playoff-pregame; the team: one roster, the starters plus a bench)

The CFP pak has one roster: its 15 `players` are the players expected to start in the CFP, and a team's `"bench"` adds
extra players for Pick Your Crew. No second lineup. (lineups/current.json's other-lineup bench, 2.7, still works for the
Pac-12 and CFL paks; a pak can have both.)

- **pack.json** (`content_pack_tp.cpp parse_players`, key `"bench"`): a league team's optional list of the same player
  objects as `players`: `slot` (0-14: the starter's slot he backs up, which several may share), `last` and `number`
  (both required), `skin`, `heavy`, `size`, `announcer_call` optional, no `expect`; at most 30 a team, the same checks
  as `players`. A bench player never plays unless picked. **New Blitz 1.0.12 or later**: older apps refuse the key, as
  they do `playoff` and `set_vs_helmets`, which the CFP pak already has. Export ROM ignores it.
  ```json
  "bench": [{"slot": 3, "last": "Example", "number": 2, "skin": 3, "heavy": 0},
            {"slot": 5, "last": "Sample", "number": 88, "skin": 2, "heavy": 0}]
  ```
- **Research files** (`tools/league_roster.py`, and `make_league_pak.py --handoff --research`, which share
  `team_bench`): a top-level `"bench"` list in `<ID>/selected_players.json`, entries in the same wrapper as
  `"players"` (metadata around a `"blitz"` object, `blitz.slot` the slot he backs up). Only the `blitz` keys the game
  accepts go into pack.json; an empty list writes no key; art keys stay. The report line says how many are on the bench.
- **Pick Your Crew:** a bench player takes the position of the slot he backs up (crew_league.h `slot_pos`), so he's
  offered in the rows that slot's starters are, by the NFL crew's own grouping: QB (3), RB (4), WR (5-6), FLEX (RBs and
  WRs), the line (0-2), the D-line (7-9), the back seven (10-13). After the starters, depth numbered on (QB2, WR3, ...).
  A pak team's rows are longer than the NFL's (QB and RB 6, WR, FLEX, line and D-line 8, back seven 12). The kickoff
  writes him like any other league pick; crews stay per league (`league:<pak>/<team>`).
- **League Lineups:** the Settings row shows only for a pak with lineups/current.json (`league_lineups_row`), so the CFP
  pak has none; and with no current lineup the crew lays the opening roster whatever the setting says.
- **Tests:** `make test-crew` (bench players at their slot's position, never laid, after the starters, with and
  without a current lineup); `tests/test_league_roster_bench.py` (made-up names: written sorted with only game keys, art
  kept, no key for an empty bench; a slot past 14, a bad number or name, no name, `expect`, an unknown key and 31
  players are refused; the app knows the key).
- **Checked on the Mac** with a scratch copy of the vs_stage CFP pak and five made-up bench players for Texas (never
  committed): the panel offers them in QB, RB, WR and FLEX, a bench QB #2 and WR #88 picked (40); the kickoff with #88
  on the field and `[crew] kickoff: league TEX, 2 picked slot(s) (QB #2 ..., WR #88 ...)` (41); #2 under centre and #88
  split out at the first snap (42). NFL unchanged: BUF's panel and saved crew (43), `[crew] kickoff: BUF, 2 picked
  slot(s)` (44).

### 2.9 Playoffs only: the bracket played as a season (built 2026-12-09, branch playoffs-season; the team's call 12-09)

The app now plays a league pak's bracket the way exported carts do (3b): as a **playoffs-only Advanced season**, with the
game's own Season screens. The Arcade overlay (2.1-2.4) is kept in the code but not offered: its Settings rows and its
main menu pill are hidden (`BLITZ_PLAYOFF_OVERLAY=1` brings both back, the old way).

- **When:** a league pak with a `playoff` object (`adv_mode.cpp playoffs_only_mode`). The main menu's Season reads
  **PLAYOFFS**, its help "Pick a team and play through the whole bracket" (`adv_playoffs_menu_words`, main's label
  table at 0x8028B978 and its help strings in place). The season menu's title sprite reads PLAYOFFS. NFL 2026 (no pak)
  is unchanged: Season, Standard or Advanced, no bracket pill. In the app, TOURNAMENT is grey and the cursor skips it
  (`content_pack_tp.cpp menu_off`; Export ROM still reads the pak's Tournament through `mode_off`), and the league pak
  note isn't shown, so the choice reads Arcade or Playoffs (team, 1.1.0 beta). The team schedule's opponents sit past
  the bracket's longest round name (`blitz_adv_schedule_column`), not at the NFL's x 135 where "FIRST ROUND" ran into
  the "AT".
- **The weeks** (`adv_playoffs.cpp`, tested in `make test-playoff`): a bracket of R rounds starts at week 22 − R (CFP 12:
  first round week 18, the final week 21), so the game's own playoff code paths (messages, rating) run. New Season
  starts at the first round (hook 0x80263BC0); Results and the team schedule start there too (0x803019FC, 0x80301420).
- **A week** (`adv_engine.cpp run_week_po`): every game of the round is played (Your Team's by you, on the pre-game
  screen, the rest simulated); then the game's own message, retitled with the pak's round names: advanced (3, 5, 6),
  a bye (9), eliminated (7: the rest of the bracket is simulated at once), not in the field (1: the same), before the
  final (10), and after it the rating screen (won) or 8 (lost). The seed table replaces the standings (SEEDS 1-4 ...;
  no AFC/NFC headers for a one-part field). The VS banner shows the round ("FIRST ROUND"), the menu header and save
  slots "GEORGIA BULLDOGS IN THE SEMIFINALS".
- **One team per challenge.** A second player joins your team as in the game's own Season (not checked on the Mac
  yet); there's no Watch, and the other games can't be played. Bracket games count in the season, not in the Arcade record.
- **Several challenges:** each is a season save: four slots per pak, in `saves/original/advanced/<pak>/` with its season
  files in `saves/advanced/<pak>/season/`, apart from the NFL season's (`.../blitz2026`). Save Sync and Cloud Sync
  carry them like any Advanced folder ("Advanced (cfp)"; `make test-sync` 2b).
- **Pre-game screen** (`season_pregame.cpp`): kept for league paks in Playoffs only, eyebrow "CFP CHALLENGE · SEMIFINALS ·
  BEFORE THE GAME", uniforms with the pak's alternates, Pick Your Crew with the pak's roster and bench (crew_team_of_slot).
  Its Back returns to PLAY WEEK.
- **The bracket screen** is read-only here: `po::view()` reads the season's bracket from the record
  (`adv_playoffs_bracket`), so playoff_screen.cpp needs no change. Its actions (play, simulate, Your Team, create,
  reset) answer "The bracket is played in Playoffs". No pill on the main menu (team, 1.1.0 beta: the game's own PLAYOFFS entry
  is the only way in; `entry_line()` is empty in a playoffs season). It opens from a **View Bracket** pill
  with C-right on the season menu (`season_bracket_entry.cpp`).
- **The end:** `blitz::adv_playoffs_season_over(const adv::SeasonEnd&, ids, names)` in adv_engine.cpp is the one place
  the bracket ends (game thread, once per season, whoever wins, after the game's own last screen); log line
  `[adv] playoffs over: ...`. `adv::SeasonEnd` has the title, champion, seed, final score and runner-up, the champion's
  run round by round, Your Team's run and how far it got. The champion screen hooks in there.
- **Test switches:** `BLITZ_ADV_AUTOSIM=1` simulates your games too; `BLITZ_ADV_USER_WINS=1` makes your team win them,
  `=0` lose them (elimination, a CPU champion). With AUTOSIM, PLAY (not SIMULATE) shows the messages and the rating /
  payoff pages, and USER_WINS holds for it too (1.1.0). Live commands (tools/live.sh's input file), as the harness's
  presses reach the game and not the app's screens: `PREGAME play` (the pre-game screen's Play; the game takes the
  A it presses), `PLAYOFF screen close` (the bracket's Close), `CHAMPION continue|bracket|share` (the champion
  screen's buttons).
- **1.1.0 words** (adv_engine.cpp, Playoffs only, put back for the NFL): PLAY WEEK -> PLAY GAME (in place), the LOAD /
  SAVE lists' SEASON item -> PLAYOFF (its three pointers moved to a copy at po_label + 0x10), LOAD / SAVE PLAYOFF
  titles, "(playoff over)", "no playoff loaded" (`blitz_adv_text`, three hooks in tools/teamplus.py). The season
  menu's items are the game's text drawn on its plates, not pictures.
- **Checked on the Mac** (`build/playoff_evidence/season/`, own data folder): main menu PLAYOFFS (13) and its notice (14);
  first round menu, schedule, week, seeds (01-05); bye (06); pre-game screen, Back (16, 23), Pick Your Crew (29-30);
  VS banner FIRST ROUND (24); semis won, before the final, the champion and rating screens, season over (17-22);
  eliminated and the rest simulated, CPU champion on the bracket (26-28); two CFP challenges beside an NFL season (32);
  NFL main menu without the pill (31). The cart still passes: a headless Lite Season export with the CFP pak, then
  `host_test ... 1 cfp` and `... 1 24`.

### 2.10 The champion screen (built 2026-12-09, branch champion-screen; ships in 1.1.0 with the CFP 2026 Challenge)

A full-screen celebration when a playoff ends, for the champion whoever it is (the player's team, or a CPU team after the
player went out). `src/game/playoff_champion.{h,cpp}`, self-contained: one entry point, no dependency on the bracket or
season code. The look: the champion's colours as the background with turning rays, its logo on a ring, CHAMPIONS slammed in
(white flash, shake), the team's name, the final score, a card per game on the road to the title, Continue, View
Bracket and a Share button on a bar at the bottom (no hint row), a band across the top with the challenge's title, confetti in the team's colours (28
pieces; 14 in Potato Mode). The player's own title adds "YOU WON THE <TITLE>"; a CPU team's title adds "YOUR RUN WITH
<TEAM> ENDED IN THE <ROUND>". The art is read from the game's files (a league pak's logo is there under the NFL base team's
file name) and the colours are taken from the logo, unless the caller gives them. It runs on transforms and opacity only
(an entrance of about two seconds on every frame, then 30 updates a second).

**How the season code calls it** (any thread; it's put up on the next UI tick; `#include "playoff_champion.h"`):

```cpp
blitz::PlayoffChampionInfo in;
in.title = "CFP 2026 CHALLENGE";        // the band: the pak's playoff "title" / the format's name ("NFL PLAYOFFS")
in.crown_prefix = "";                   // "" for the CFP; "SUPER BOWL" for the NFL's final: a line above CHAMPIONS
in.team_id = "UGA"; in.abbr = "UGA";    // the bracket's id; the scoreboard code shown in the score
in.name = "GEORGIA BULLDOGS"; in.short_name = "GEORGIA";
in.art_base = "WAS";                    // the NFL team whose slot the champion fills (the pak's teams[].base); an NFL team: its own code
in.path = {{"QUARTERFINALS", "TTU", 28, 17, false}, {"SEMIFINALS", "TEN", 24, 21, false}, {"CHAMPIONSHIP", "ND", 34, 27, false}};
                                        // every game the champion played, in order, the last is the final (the score line is
                                        // path.back()); a round it sat out: {"FIRST ROUND", "", 0, 0, true} draws BYE (or leave it out)
in.user_is_champion = false;            // the player won
in.user_team_name = "TEXAS";            // "" when nobody played (CPU-only bracket)
in.user_out_round = "SEMIFINALS";       // where the player's run ended; "" when they won, or never played
in.on_continue = [] { /* back to the season's menu */ };          // always runs when the screen closes
in.on_view_bracket = [] { /* open the bracket screen */ };       // optional: without it the button isn't there
blitz::show_playoff_champion(in);       // a second call replaces it
```

Optional fields: `logo_file` (the logo's game file name, when `art_base` can't say), `primary` / `secondary` (0xRRGGBB;
0 = from the logo). With no known art the screen draws the team's code on the ring on a neutral background. The main
thread's `blitz::playoff_champion_shown()` says whether it's up (gate the menus' input with it, as the bracket screen's
`playoff_screen_shown()`). `blitz::playoff_champion_update()` is called every frame from main.cpp (already wired).

Buttons: Continue is the accept button (✕ / A / Enter), View Bracket is Apply (△ / Y / F), Back (□) continues too; both
buttons can be tapped or clicked. Closing latches the pad buttons (`playoff_latch_buttons()` in playoff_pregame.cpp), so the
press that closed it isn't also the menus'. Sizes are in dp (the UI is 1080 dp tall, whatever the screen), so every
aspect from 4:3 to 2.17:1 uses the same stack; it was checked at 4:3, 16:9, 2:1 and 2.17:1.

**Share** (the third button; R1 / the right bumper presses it, so Continue and View Bracket keep their buttons): a 1600x900
card of the champion screen (the same background, logo, name, score and cards; no confetti caught mid-flash, no buttons),
drawn in software (stb_truetype with the screen's font, written as a PNG) on a worker thread, plus a short line of words:
"We won the CFP 2026 Challenge with Indiana in New Blitz! newblitz.com" (the player won; with `crown_prefix` set it reads
"We won the SUPER BOWL with ..."), "My run with Texas ended in the Semifinals of the CFP 2026 Challenge in New Blitz.
newblitz.com" (a CPU team won and the player went out), "<Team> won the <Title> in New Blitz. newblitz.com" (no player
run). No player names, ever. What the button does depends on the platform (`BLITZ_HAS_SHARE_SHEET`, include/blitz_platform.h):
- iPhone / iPad / Android: label SHARE; the system share sheet with the PNG and the words (`blitz::share_image`,
  media_ios.mm / platform_android.cpp -> BlitzActivity.shareImage; Android serves the file through the existing BlitzFiles
  provider from the cache folder, so no manifest change).
- Mac / Windows / Linux: label SAVE IMAGE; the PNG goes into the Screenshots folder, the words go on the clipboard, a toast
  says so, and the button becomes OPEN FOLDER.
- PS5 / PSP: no button.

Dev trigger (live input file; `tools/live.sh` writes it): `CHAMPION user [TEAM]` (Indiana wins), `CHAMPION cpu [TEAM]`
(Georgia wins, Texas out in the semifinals), `CHAMPION nfl [CODE]`, `CHAMPION t <ms>` (draw that moment of the entrance and
hold it; `-1` runs again), `CHAMPION lean on|off` (the few-pieces look), `CHAMPION share` (the Share button), `CHAMPION close`. Results are made up. Evidence:
`build/playoff_evidence/champion/` in the worktree.

### 2.11 College overtime and no ties (built 2026-12-11, branch beta-1.1; internal "1.1.0 beta 1.1")

Why: last night's content run (build/cfp_content/rec/RUNLOG.md) ended a played first-round game 38-38 after Blitz's
3 overtimes, and the bracket then showed 39-38 (`score_tie_break`, home +1).

- **Settings → Rules → Realism → Overtime: College** (values: 3 Blitz's, 1 one then a tie, 0 college). Logic in
  `src/game/college_ot.h` (header-only, `make test-ot`), hooks in house_rules.cpp ("Overtime" section lists every
  address). No clock (the clock process's s0 held at the period's length, ticks 0x10 so time of possession doesn't
  roll), no kickoff: at 0x80302300 the new period's first possession is placed at the 25 (los 75, down 1, first down
  at min(75 + first-down yards, 100)); the order flips each period (OT1 the coin toss's receiver). A possession ends on a
  score (after the try), a turnover, a punt or failed 4th down (any play whose result gives the other side the ball);
  the other team then gets the ball at the 25 in place (no period change). After both have had it: one side ahead ends
  the game (the period's clock is zeroed so the game's own end-of-quarter test runs); level starts the next period.
  The second team's go-ahead score ends the game at once (no try); a defensive score ends it too. OT2: a touchdown
  must go for two (CPU: `blitz_cpu_go_for_two` says yes; humans: play select shows the offense's pages for the try, so
  no FREE kick). OT3 on: one two-point play each from the 3, alternating. Quarter word 4..6 (OT1, OT2, OT3; later
  periods stay "OT3"), toasts (`blitz::post_status`) at each period and possession. App only: an exported cart plays
  Blitz's overtime (Export ROM says so).
- **The free extra point** (the try's FREE slot, a human's or the CPU's, OT1 only) skips the play-end join: the hook at
  0x802FFAB0 ends the possession there. Play select leaves its backdrop up behind "KICK WAS GOOD!" for the kickoff,
  whose setup clears it (0x803000D4); with no kickoff the hook does the same (sprite groups 0x800-0x80F, processes
  0xF10-0xF1F, 80332B4C) plus two texture sweeps (80275FC0; released textures otherwise go two ticks later), or the
  next play select's 200 KB backdrop doesn't fit: "Out of Memory" and a frozen game (found in the Arcade test, fixed
  the same day). The box's lines say "TEAM n / BALL AT THE 25" (the 2nd possession's kick: "END OF / OVERTIME n")
  instead of "GET READY FOR KICKOFF". When the 2nd possession's kick ends the period, the game's own clock-out path
  runs (as a last-second extra point does), and the next overtime starts normally.
- **The CPU in overtime** (cpu_smart.cpp): never punts (a field goal only when it ties or leads, otherwise it goes for
  it) and kicks the 1st overtime's extra point unless only two ties it; OT2 on it must go for two. With Autopilot (no
  humans) the game skips play select, so CPU-v-CPU tries are always two-point plays: Blitz's own behaviour, before this
  work too.
- **League paks:** `"rules": {"overtime": "college" | "blitz" | "one"}` (content_pack_tp.cpp, strict keys; builds
  before 1250 refuse it, so a pak using it needs `MIN_BUILD=1250`). The CFP 2026 Challenge has `"name": "CFP Rules",
  "overtime": "college"` (tools/leagues/cfp.json; pak 2026.12.11.1).
- **Playoffs only** (Season = the pak's bracket): Realism stays as shipped except the overtime: with League Rules on the
  league's overtime applies (lock_realism; log `[rules] realism: ... overtime college, no ties (Playoffs: as shipped but
  overtime)`). Regular NFL Seasons are unchanged (Blitz's 3 overtimes, ties possible), my call: a regular season has
  ties in its standings and the NFL rule is Blitz's.
- **No ties in playoff games:** in Playoffs only every game keeps playing overtimes until someone wins, whatever the
  rule (Blitz's and One keep going past the 3rd; the quarter word stays 6, toast "OVERTIME n: no ties in the
  playoffs" from the 4th). Simulated bracket games (CPU v CPU) that come out level play an overtime in
  `adv_playoffs.cpp overtime_sim` (college or Blitz-style possessions, weighted by CPU skill; tested 40,000 times in
  `make test-playoff`, never tied). `score_tie_break` (home +1) stays as a logged last resort only
  (`[adv] WARNING ... last resort`).
- **Save states, Redo and Resume:** the overtime state is a save-state pod ("overtime"), so MARK/F5 states and Redo
  snapshots carry it; Resume Interrupted Games' checkpoint.bin gets an optional trailing block ("OTST", count, words;
  file version unchanged, older files load as before, an old checkpoint in an overtime plays that period as saved).
- **Live test commands:** `CLOCK 0x0200` (the running clock to 0:02), `OTPERIOD <n>` (overtime periods already played),
  `OTTRY` (the next college possession starts as a try from the 3: the OT1 extra point without a touchdown first),
  with `POKE32 0x802EA424 <quarter>` and the score words (0x802EA43C side 0 Q1, 0x802EA458 side 1 Q1). Recipe: a MARK at
  a Q4 play select, poke a tied score and the quarter, `CLOCK 0x0200`, snap: the period ends tied and the next one
  starts. Evidence of the 2026-12-11 tests: build/ot_evidence/ (README.md there).

## 3. Recommendation

**CFP pak now: the overlay.** It works with any pak, any number of humans, any bracket shape, and needs no engine
changes. What was left to ship it (all done 12-07 except the device checks, see 2.3-2.4):

| Work | Effort (agent-days) |
|---|---|
| A bracket screen (RmlUi, like the team select bar's popup / Roster Room): the tree, seeds, scores, "Play" / "Simulate" / "Watch" per game, Your Team | 1.5-2 |
| Team select UX: jump both cursors to the game's teams when it opens and lock them (team_select_bar's cursor jump), so the screen never shows a pick that gets replaced; a "PLAYOFFS" label | 0.5-1 |
| Field from the pak (a `playoff` object in league.json: format, seeds by franchise id; codes may clash, so ids not scoreboard codes), multiple saved brackets, Save Sync tree | 0.5-1 |
| Device checks (phone touch for the screen, Android, PS5 controller), hints, CHANGELOG | 0.5-1 + the team's play-test |

**About 3-5 agent-days** for a CFP pak release. Feasible before Dec 18 if it starts now; art is the parallel track.

**NFL playoffs / arbitrary brackets later:** already in the model (`nfl14` re-seeded, `single<N>`). The field could come
from the daily rosters job's standings (seeds after week 18, Jan 3-4). Optional extra: the same model could drive
Advanced Season's playoffs (replacing `adv_league::playoff_games`), and a "Playoffs only" Advanced start would give the
NFL bracket the game's own season screens (1-2 days, NFL pack only).

**Risks:** team codes clash in a pak (use franchise ids); a bracket game also counts in the Arcade player's record on
the Controller Pak (probably fine; say so); CPU-only "Watch" means Autopilot, which is internal today (the team's call);
the app-only bracket can't go to a cart (Export ROM keeps plain Arcade); a forced team select must not surprise
(lock the cursors).

## 3b. Playoffs on carts (built 2026-12-07, branch cfp-cart)

Export ROM puts a league pak's playoff on Lite: Season and Full carts. The cart runs the Advanced Season code
(src/cart/season.c, docs/BLITZ2026.md) in Playoffs only: no regular season, New Season starts at the first round.

**What the pak needs.** `league.playoff` (league_rules.h `LeaguePlayoff`) with one single-elimination bracket:
`cfp12` (12 seeds), `single<N>` (N seeds, 2-32, fixed) or `single<N>r` (re-seeded). The top seeds get byes (the
standard bracket order: for 16, 1 16 8 9 4 13 5 12 2 15 7 10 3 14 6 11), and the better seed is at home. Fixed:
winners keep their place. For 12 that is the CFP: 8v9, 5v12, 7v10, 6v11, then 1-4 at home against those winners,
then the semifinals and the final. Re-seeded: after each round the best seed left hosts the worst, the second best
the second worst, and so on (the first round is the same either way). 17-32 seeds take 5 rounds, weeks 17-21.
The CFP from 2027 is 24 (seeds 9-16 host 17-24, then 1-8 host): `single24` meets 1 with the 16/17 winner,
`single24r` with the worst seed left, so whichever rule the CFP picks is a pak change. The pak must also play
Tournament (Season sits after it on the menu). Anything else (`nfl14`, `nfl12`, more than 32 seeds, a seed count that
doesn't match the format) gets no Playoffs on the cart. Export ROM then says why and the cart plays Arcade and
Tournament. The NFL's own 2×7 re-seeded bracket (`CS_PLAYOFFS_NFL`) stays in the code
(host_test checks it), but no export uses it yet.

**The kinds of cart.**

| Kind | A playoff pak gets |
|---|---|
| Lite: Season | The league's teams through Houston's 32 slots (cart32), Playoffs on the main menu, home and away uniforms. Any N64. |
| Full | The same with every uniform. Playoffs only with an Expansion Pak; without one the menu shows Arcade and Tournament. |
| Lite: Arcade | The 31-slot league cart as before, every uniform, Arcade and Tournament. No Playoffs (the export result and the shortcut's text say Lite: Season has them). |

**How it works.**

- The league block (`CartLeague`, filled at export) holds `playoffs` = `CS_PLAYOFFS_BRACKET`, `field` (the seeds'
  slots, 1 seed first, up to 32), `line` (the first round's places in bracket order, a bye 0xFF), `first_week` (22 -
  rounds, so the final is always week 21; 17 for 5 rounds), `field_n`, `reseed`, the round names, the VS banner lines
  for weeks 17-21 and `repeat` (the league's team count).
- `bracket_games` builds any round from `line` and the recorded results, carrying seeds (not slots) through the
  rounds; re-seeded, it sorts the seeds left after each round and pairs best with worst. The week builder pads a
  round's byes (24 seeds: 8 games and 8 byes, 16 of its 18 entries); the standings show the seeds in groups of four
  ("SEEDS 1-4" ...); the leaders count the bracket games. The record's 22 weeks x 16 results hold a 32-team first
  round, so the save format is unchanged.
- Week 17 as a round: a bracket never takes the regular-season path (`games_of`, `run_week`, the week builder check
  `BRACKET`), so week 17 no longer seeds an NFL playoff. A boot patch moves the VS banner's "week %d" limit to 17
  so week 17 shows its round. Winning week 17 shows message 2 (the NFL's "made the playoffs", unused by a bracket),
  which the export rewrites as "advances to the <second round>".
- New Season (`cs_week_start`) starts at `first_week` and moves the picked team to its own (highest) slot, which is
  the slot the field names. Team select can leave a lower repeat of the same school.
- Boot patches in the league block, applied by `cart_init` only once the season is loaded: Season back on the main
  menu as PLAYOFF; the VS banner shows the round's name (`cs_vs_round`); the season menu header says "<team> IN THE
  <round>" (`cs_header_round`).
- The ovl_b patches (every cart) also start the team schedule at New Season's week, and stop the week browser there
  (`cs_schedule_column`, `cs_week_floor`).
- Export-time text (`install_playoff_words`): the round messages, the "not in the field" message, the bye message,
  the final's intro, the champion screens ("You have won the <final>!"), and "a playoff rating". The main menu help
  says "through the whole bracket". The game's two New York names (slots 19 and 20) are switched off, so league
  teams there go by their own names.
- CPU-only games are simmed by the season engine as in a season. The app can Watch them (Autopilot); carts can't, and
  don't need to.

**Room.** Lite: Season's code room is 40,960 bytes (0x800E4700-0x800EE700).

| Build | Size | Free |
|---|---|---|
| Before playoffs (main) | 39,832 | 1,128 |
| CFP 12 prototype | 40,344 | 616 |
| Generic bracket at -O2 | 41,448 | 488 over |
| `minsize` on the cold functions (league_index, run_week, the builders, cart_init ...), -O2 for the rest | 40,792 | 168 |
| Plus screen fixes (schedule start, week floor, team slot) | 40,952 | 8 |
| Plus the league block by its symbol (the Full fix below) | 40,408 | 552 |
| 2-32 seeds (5 rounds, week 17) and re-seeding (`single<N>r`) | **40,600** | **360** |

`-Os` for the whole file wasn't needed. The tiebreakers and the game sim keep -O2, so the season's speed is
unchanged.

**Full carts never had their season (fixed here).** season.c read the league block at Lite's fixed address
(`CS_LEAGUE`, 0x800E4740) in both builds. Full links at 0x80400000, so `cart_init` found no league and left the
game's own 1999 Season. Main's NFL Full carts have this bug too: their Season is the 1999 one even with an
Expansion Pak. Now `LEAGUE` is the linked `cs_league_space`; an NFL Full export shows the 2026 schedule at 8 MB
(evidence 30-31).

**Tested (2026-12-07):**

- `tools/cart/host_test ROM SEED cfp|N|Nr|nfl` runs the cart C on the Mac. 5 seeds each of 12, 16, 22, 24, 32, 17,
  24r, 32r, 17r, 22r, cfp, nfl, 2, 3, 9 and 14 pass. It checks round sizes, the byes in the week builder, that each
  game is two live teams from the same half (re-seeded: the best seed left against the worst), the first round's
  seed sums (P+1), the CFP's 12 pairings, the 24's (9-16 host 17-24, then 1-8 host; fixed 1 meets 16/17), one
  champion after N - 1 games, and the better seed at home. With the reseed flag flipped, 24, 24r and 16 fail.
- 24 seeds (2026-12-07): a throwaway 24-team pak (`build/test24`, not in git) exported to Lite: Season and Full
  (`single24`, and `single24r` with `reseed` set). Ares at 4 MB, audio off: "ALDER HAWKS IN THE FIRST ROUND" (t24_
  header_week17), By Team "FIRST ROUND BYE GAME" for the 1 seed, By Week FIRST ROUND with 8 games, 9-16 at home to
  17-24 (t24_first_round_by_week), simulated, the scores (t24_first_round_results; the week browser stops there),
  then SECOND ROUND with 1-8 at home, 1 against the 16/17 winner (t24_second_round_after_sim). The VS banner's week
  17 patch was read back over GDB (no game played).
- The regress comparison (host_test against tools/cart/compare.cpp, 20 regular seasons) is still 20 of 20 identical.
- Ares, the CFP 2026 Challenge pak (real rosters, own data folder), with audio off. Screenshots in
  `build/playoff_evidence/cart/`:
  - Lite: Season at 4 MB: PLAYOFF on the menu (01).
  - Georgia: "GEORGIA BULLDOGS IN THE FIRST ROUND" (02).
  - By Week FIRST ROUND: Indiana at BYU, Boise State at Texas, Texas Tech at Miami, Iowa at Tennessee (03).
  - By Team: "FIRST ROUND BYE GAME" (04). Standings as a seed list (05). The bye message (06).
  - Quarterfinals: BYU at Georgia, Boise State at Wake Forest, Miami at Utah, Iowa at Notre Dame (07-09).
  - VS banner "QUARTERFINALS" (10). Simulated QF, semis and final (11-14). The final's intro (15). The rating
    screen (16b).
  - Full at 8 MB: menu (20), champion screen "YOU HAVE WON THE CHAMPIONSHIP!" (21), leaders (24). At 4 MB, no
    Playoffs (25).
  - Lite: Arcade: no Playoffs (26). An Arcade game on the Lite: Season cart at 4 MB (27).
  - NFL Lite: Season and Full: week 1 of 2026 (30-33).
  - The champion screens were reached by setting the user's team to the simulated winner and the week back to 21
    over Ares' GDB server. No full game was played.

**Limits.**

- The standings screen keeps its AFC/NFC art, and W/L stays 0-0 (it counts the regular season).
- The rating screens still say "NFL Blitz 2000" where the game does.
- Round names longer than 13 characters are cut in the schedule and the header (15 in the VS banner).
- More than 32 seeds would need a sixth round before week 17's place in the record (the season's 22 weeks).
- With 2 seeds (the final only), a team outside the field gets no "not in the field" message.
- `tools/league_roster.py` rewrites pack.json without `league.playoff`. Run make_league_pak after it, or put the
  key back.

**App side (not done here):** the app's playoff overlay and the cart share no code. The cart's bracket is
`bracket_games` in season.c (freestanding C, host-tested). A shared C core (seeds, results by round, a round's games)
could serve both later.

## 4. How to test (Mac)

```
make test-playoff                                    # the bracket model
# a Modern app built in this worktree (build/app_modern); its own data folder:
export BLITZ_FLAVOUR=2026 BLITZ_APP=$PWD/build/app_modern BLITZ_DATA=$PWD/build/playoff_data BLITZ_LIVE_DIR=$PWD/build/live_playoff
tools/live.sh start
echo "PLAYOFF screen" >> build/live_playoff/input.txt     # the bracket screen; drive it with "KEY Up/Down/Left/Right/Return/Backspace"
# with a league pak installed in build/playoff_data/packs/<id> (packs/active.txt = <id>): Create on the screen, or "PLAYOFF pak [USER]"
echo "PLAYOFF new cfp12 KC,BUF,BAL,HOU,LAC,PIT,DEN,DET,PHI,TB,LAR,MIN KC" >> build/live_playoff/input.txt
echo "PLAYOFF simall" >> build/live_playoff/input.txt; echo "PLAYOFF next" >> build/live_playoff/input.txt
tools/live.sh press START; tools/live.sh press A; tools/live.sh press A; tools/live.sh press LEFT:0.6; tools/live.sh press A
tools/live.sh press A:0.3        # any team: the VS screen shows the bracket game
grep "\[playoff\]" build/live_playoff/app.log
```

Cart (no app needed):

```
tools/cart/build.sh
cc -O1 -w -DCART_HOST_TEST -Isrc/cart tools/cart/host_test.c -o build/cart/host_test
build/cart/host_test EXPORT.z64 1 cfp          # or nfl, or a seed count 2-32 (24r: re-seeded): the bracket from its first round, checked
# a real cart: a pak with league.playoff installed and active in your own data folder, then
APP_FOLDER_PATH=<data> BLITZ_EXPORT_DIR=<dir> build/app_modern/BlitzRecompiled.app/Contents/MacOS/BlitzRecompiled \
    --game blitz2026 --export-rom season         # or full; then Ares with its audio driver None (back up settings.bml)
```

For a quick final whistle without a full game: turn on General → Resume Interrupted Games, let the game reach its
first play, quit the app (`QUITPROMPT` then `QUIT`), edit `checkpoint.bin` (little-endian words: [6] clock
`0x00000400` = 0:04, [7] saved = 1, [10] quarter = 3, [11] and [18] the two sides' first-quarter points), restart,
`PLAYOFF next` if needed, start the same game, `tools/live.sh autopilot on` before the VS screen.
