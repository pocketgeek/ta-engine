# TA Engine port plan

Total Annihilation engine built from the TAK Engine code base (imported without
history). Every retail behaviour is checked against `TotalA.exe` (GOG Commander
Pack 3.1c), statically and by emulating routines with unicorn (`tools/re/`,
venv `~/venvs/ta-re`). The retail specs live in `docs/retail-*.md`.

## Done

- Repo, build, rename (`ta::`, `taclient`, `taserver`, `TA_*`).
- HPI v1 archives (key, LZ77, zlib), TA mount precedence: loose > rev31.gp3 >
  *.ccx > *.ufo > *.hpi, first mount wins (0x41d4c0, 0x4bb320).
- TNT 0x2000 maps (0x483610) load/save, all 275 shipped maps round-trip;
  terrain drawn from the map's own tiles through palette.pal.
- GAF without version check (0x429700); COB v4 and 3DO parse for all shipped files.
- Sides from `gamedata/sidedata.tdf` (ARM, CORE) replace the five Kingdoms factions.
- Map features placed from TNT feature names (`features/<world>/*.tdf`).
- In-game music by battle status (`docs/retail-music.md`, `client/battlemusic.h`).
- Headless server+client game runs in lockstep with ARMCOM vs CORCOM.

## Port steps (all seven landed)

| Step | State |
| --- | --- |
| 1. Units and weapons (`retail-data.md`) | done: 278 units, weapons by section, build menus from guis/download |
| 2. Metal / energy economy (`retail-economy.md`) | done: 1 s settle, debt stalls, extractors on ore, wind/tidal, reclaim (`reclaim_test`) |
| 3. Kingdoms gameplay stripped | done, audited 2026-11-24: every `Kingdoms` / `KINGDOMS.icd` / monarch / mana / Crusade hit in src/sim and src/ai checked (TA-correct, or a kept engine feature); the Kingdoms rules still running in TA games replaced from TotalA.exe -- unit slots (first free record 0x485fea, freed at the death 0x486dc7; was 5121d8's CRT-ranked slot), SUPPRESS (0x4038a0; was 4040b0's melee / feature / minimum-range ring), the area clear order (no RECLAIMAREA row in 0x4fc6e8 / 0x4fca18: removed), death severity (0x4864b0 for every kind; was 512610's), the air pad list's rebuild after the units (0x495490 -> 0x464f80 -> 0x40b2c0); gods, auras, sacred sites, mana and monarchs went earlier. The ballistic shell, the last Kingdoms rule, is TotalA.exe's since the second pass (2026-11-24): AimX's pitch solve 0x49a890 (equal to the binary on 63 emulated cases, tools/re/ballistic_emu.py), the range gate 0x49aa80 in the fire path, the launch 0x49cde0 on the slot's AimX angles plus the spread with the barrel word (0x49e11b, 0x49ce6a), and the motion 0x49bce3 (move, the wind vector G+0x37ecc = 0x490cf7's, then gravity; once a tick); burst clones copy the emitter (0x49b83b). Kingdoms code left unreachable: the Classic brain and the engine's old Controller levels are deleted; the third pass (2026-11-24) removed the rest that TA data cannot reach: the stone / freeze / mind-control statuses (Unit freeze and stone timers and statue corpses, the charm and its capture gates, cantbestoned / cantbefrozen / cantbecaptured, the client's statue meshes and PETRIFIED / FROZEN labels), the Remote Effect and Wandering weapon kinds and their fields, cananimate / animatetype (Resurrect raises only the body's own unit), weaponswitching (World::setWeapon, the AI weapon switch, switchreloadtime, the HUD weapon buttons and Cycle Weapon / Select Melee / Select Magic keys; Cmd::SetWeapon is refused, its number kept) and melee weapons (footprint contact, Attack_Melee's approach and retarget, the cursor's melee range), the lodestones (onMana, the in-place upgrade, the sacred-site yards and income, mogriumbounty, the lodestone box and the order trail's deposit sites; the ore-patch list is World::depositSpots), the group records' pacing (51b890 / 4d95f0), Kingdoms' experience routines (experiencepoints, getLevel / setLevel, noveteran: TA's veterancy is the kill count) and the Kingdoms side filters in Cartographer. The authored veteran rank became TA's kill count (2026-11-24, owner decision): a placement, a type's scenario stats, Cartographer's unit field (now VETERAN KILLS) and a mission's engine-only `v F` set Unit::kills, rank N = N x 5 kills (.crt 2.0 holds kills; a 1.0 file's rank converts on load and writes back unchanged; `v F` names rank round((F-1) x 10)), so TA's own rules read it -- damage taken 0x489bf3, damage dealt 0x499d9d (+6% per five kills, added 2026-12-01), the lead past 5 kills 0x48a324, the reload 0x49e468; vetMul / vetOverride / the rank levels, the veteran shot and unit models, the HUD rank mark and the script-less reload's veteran divisor are gone (stateHash folds a constant where they went). A mission's [units] `Kills` key is no longer read (TotalA.exe's parse 0x436c30 has none; 1100-odd shipped records say 1..66). Removed fields that sat in the Unit layout are pads; stateHash folds a constant where a folded field went. The single-resource pool and the restored Kingdoms construction / Classic AI World hooks went in the 2026-11-25 pass (see Resolved), with site decay ported to TotalA.exe's GetBuilt (0x402da0 / 0x41bcd0). Evidence: suppress / legion_suppress, retail_trace (slot pools), pathblock, transport*, click_rules, revive_order, server_commands, ta_ballistic, ta_weapon_script; legion baselines retaken for the slot order and the shell motion (tools/scenarios/baseline.json); authored_kills (rank 2 = 10 kills, 8% less damage, the lead; .crt 1.0 conversion; Cartographer round trip) |
| 4. GUI runtime, front end, sidebar (`retail-gui.md`) | done: MAINMENU, SINGLE, SKIRMISH, SELMAP, SELPROV/TCP, NEWGAME, MSNBRIEF, ENDMSN, in-game frame laid out as retail (side panel left, minimap top-left, top and bottom bars with sidedata readouts, game view (128,32)-(W-1,H-33)); factory build pages queue production (0x41aa00) |
| 5. AI (`retail-ai.md`) | done: every level runs the retail brain (RETAIL EASY/HARD plus the engine's levels) |
| 6. Pathfinding (`retail-pathfinding.md`) | Retail A* verified 613/613 against TotalA.exe; goals per 0x44cf60/0x44d3b0/0x44dc60; Legion kept |
| 7. Rendering, campaigns, Cartographer, random maps, MP, packaging | done: 3DO textures; TA campaigns (`retail-campaign.md`); Cartographer on TA planets: stamps v2/v3 .sct, pastes, undoes and symmetrizes (pixel-mirrored) the map's own tiles, 252x252 minimaps, cell-granular resize, saves missions losslessly; random maps from .sct sections; MP failures return to SELPROV; CPack TGZ builds |

## Pathfinding status (docs/retail-pathfinding.md)

Retail mode follows TotalA.exe. The whole change list is applied except item 17
(the map-load plane's last row/column band, negligible):

- A*: fixed costs, constant weight, no octant march / visit or node limits, no
  retries (an empty heap is an empty route); 613/613 routes match retail.
- Scheduler: 1333 work per tick into persistent per-player credits; 1 per slot
  visit, 100 per init with the tracer run inside it (1 per step), 1 per pop in
  100-pop slices; weight 9.0 / 4.5 / 1.5 per player from 150-tick slot sweeps.
- Grades: unexplored clear (6), outside the 32px plane blocked, cached grade only;
  one 30-tick body threshold with full re-rates.
- Navigator: 20 points, 60-tick request gate (a new goal reopens it after 10
  ticks), re-path only when the route is used up or the mover is blocked; an
  empty route ends a plain move; partial routes are walked.
- Goals: circle (r/16)^2, ring per 0x44d3b0, rect target the far side's middle.
- Motion: no ground scan, no road/water multipliers; the speed cap halves below
  sea level for non-hover, non-floater units; a refused cell entry clamps to half
  a cell and maxvel/2.

crowdbench (80 movers, 2 players), units reaching the goal before -> after:
doors 54 -> 79, bridges 43 -> 78, maze 35 -> 44, opposingdoors 0 -> 12, with
about half the search requests. sharedgoal still lands all 80 in the goal area,
but 12 keep re-asking for the crowded goal through the 60-tick gate (TA's
partial-route handling, [U] in the spec). Legion is unchanged (identical hashes).

## Weapon scripts (docs/retail-weapon-scripts.md)

TA units fire through TotalA.exe's call-ins (AimPrimary.. with the return-value
handshake, FirePrimary.., QueryPrimary.., AimFromPrimary.., RockUnit, TargetCleared,
SetMaxReloadTime), with retail's reload formula, accuracy spread, tolerance defaults and
burst emitters; the Kingdoms AimWeapon/FireWeapon/SET 21-23 handshake is gone. Units on a
plain Move fire on the move. Differences: section 7.8 of the spec.

Animation call-ins audited for ground and naval units (spec section 9, 2026-11-26):
Create / SetMaxReloadTime, StartMoving / StopMoving / MoveRate1..3 (0x43da70), Aim / Fire /
Query / AimFrom / SweetSpot / RockUnit / TargetCleared, Killed, SetSpeed / SetDirection.
Fixed: HitByWeapon gets TotalA.exe's two arguments (400 cos h, 400 sin h) and only for a
surviving, non-paralyzer hit (0x489efa..0x489f43; was Kingdoms' damage type / cos / sin /
damage, which tipped hit vehicles sideways); the display VM's AimX / RockUnit get whole
angle words (0x49e2da, 0x456200; was the high byte); a ship in an attack no longer pivots
to face its target (Attack_Chase 0x4035b7 posts no heading; turrets aim). Evidence:
ta_weapon_script sections 7 and 8, naval_combat. Still open: COB pass before the weapon
update (one tick late), aim only in range, and the engine's line-of-fire tests
(slotClearShot, blocked-shot write-off) that TotalA.exe does not have (0x49aa80).

## Known deviations from retail (deliberate)

- All *.hpi are mounted (retail stops after 10, hiding totala3/4 and worlds.hpi on the GOG layout).
- Battle-music monitor resets each game (retail carries it across games); default
  track table used on GOG installs, where retail plays only building music.
- Hold Position lift (owner's choice, kept 2026-11-24): a landed flyer on Hold
  Position lifts off to fight a target in range (tickHoldLift, hold_flyer).
  Retail stays down: VTOL_Standby 0x40f9d3 / LandIfCan 0x40f6a3 make the slots
  manual and 0x43b1f0 refuses an attack on Hold (0x43b211), so idle flyers keep
  automatic slots here.
- Builders clear their own and allied units out of the way (owner's
  requirement, 2026-12-05, both pathfinding modes). Retail's MobileBuild only waits out
  bodies on a site (31 tries 10 ticks apart, 405824..405911) and ends the order
  on an approach that fails beyond builddistance (CANNOTREACHCONSTRUCTION,
  0x403c2b); nothing in TotalA.exe moves a standing body. Here the idle or
  guarding units of the builder's player and its allies (World::yieldsToSite)
  step aside:
  on the site, to just outside it (World::clearBuildSite), or further out
  when a crowd holds every point next to it; and on the WAY to the site
  (World::clearWay / clearBuildWay): the builder's route over its static nav
  grid, bodies ignored, and every such unit on it walks to the nearest spot
  it can reach off that route, the units on its own way out in turn. The
  approach then starts again 45 ticks later instead of ending, up to 6 times
  per order (Order::approachClears); a Retail search that fell short on such
  bodies triggers the same. A unit on the way looks for its spot as far as a
  held move's do (48 cells: one deep in a corridor, the builder at its mouth,
  steps out past the far end). Net 429 (user report 2026-12-23: a CV stood 38
  s beside its site, and "if they can't get out of the way the builder should
  give up"): a ground builder still walking to its site that has stood within
  16 px for 2 s asks again every 45 ticks, whatever its navigator reports
  (Legion's never reports a failure, it holds), and after 15 s gives the
  order up ("I can't reach the construction site") for its next one
  (World::watchHeldUnits, Unit::stillX / stillZ / stillSince). Enemy units,
  and units walking, fighting or working, are never moved. The same rule lets allies' idle units step out
  of a factory's door and a producer's output room (clearYardDoor,
  clearProductionRoom) and not refuse a build site's placement. Evidence:
  blocked_build (a plugged gap, a ringed builder, a site inside two rings of
  units, a guard on the site, a walker in the gap, an ally's unit on the site
  and in the gap, a walker head on in a corridor; an enemy's unit on the site
  is not moved, enemy units in the gap make the builder give up and build its
  next job; a bystander beside the way never moves).
- Fight-move on any fire state (owner's choice, 2026-12-05): TotalA.exe has no
  fight-move; the engine's (response mode -1, World::markFightLeg) scans for
  targets and answers its last attacker on every fire state, Hold Fire
  included (fightLeg in World::retailHostScan / retailMissionScan /
  retailMoveFallback). The order is the player's leave to fire: a Thunder or a
  Shadow (StandingFireOrder=0 as shipped, commandfire bombs) bombs what it
  passes, and a Hold Fire ground unit engages and fires. Patrol, guard, idle
  and a plain Move keep TA's Fire At Will gate (4d8370). Evidence:
  flyer_combat (fight-move bombers incl. armthund / corshad on Hold Fire; a
  bomb-only flyer leaves a ground enemy alone only when idle),
  fightmove_fire (a Hold Fire Peewee fights as on Fire At Will).
- Builders help a land factory from beside it, off its door (owner's request,
  2026-12-06, both pathfinding modes). Retail's HelpBuild walks a helper to
  within builddistance of the output (retailHelpBuildRing round the output on
  the pad), so a builder guarding a factory stood in its yard or door, stepped
  aside for each output and walked back for the next. Here a ground helper of
  a land factory's output works from a ring round the factory instead
  (World::factoryHelpRing: a cell clear of its footprint, builddistance deep,
  at least 3 cells), and a builder guarding the factory idles in the same ring
  (guardRing), so it helps where it stands. The ring leaves out the door lane
  (RetailRingGoal's lane: its band and goal samples); the lane follows the
  factory's facing (every shipped land factory's yard opens to its front)
  rather than its QueryBuildInfo pad, which sits near the centre (armvp's 10 px
  behind it pointed the old lane out of the back). Shipyards keep the retail
  ring and no lane. Evidence: factory_guard_door (three armcv guarding an
  armvp, 12 Flashes: 6,968-8,658 ticks with 47-65 steps aside before, one run
  never finished; 2,982-3,172 ticks with 0-6 now; armlab with three armck,
  4,887-5,367 -> 4,110-4,228).
- A move held by idle units asks them out of its way (owner's request,
  2026-12-07, both pathfinding modes). Retail's Move_Ground ends on an empty
  route (0x403244); Legion held such a mover ~1,000 ticks and stood it down.
  Here a ground move of a small order (World::smallMoveOrder: at most 8 units
  given it, or a squad of at most 8) held short of its goal asks the
  player's and its allies' idle units on its way to step off it
  (World::clearMoveWay, the clearWay of the builders' entry): only units idle
  since before the order was given (Unit::idleSince; the order's own arrivals
  stay) or ones it already moved (Unit::asideFor), at most 12 of them (more is
  a crowd, left to the navigator), each looking up to 48 cells for its spot.
  It retries 45 ticks apart for up to a minute of the leg; under Retail the
  move waits and searches again instead of ending. A step aside never clears
  for itself. Legion only: a small click (Point::peak <= 8) held 150 ticks by
  still bodies nothing could clear searches the whole plane round them
  (LegionNavigator::longDetour) and walks the way it finds; with none, the
  order stands down as Retail's does (it waited for good). Evidence:
  blocked_move (a file of ten in a corridor, own / an ally's / an enemy's,
  with and without a way round: every own and allied case arrives, the enemy
  file is never moved and is gone round where it can be; with no way round
  the order ends), the Legion gates unchanged.
- Fight and Attack break through walls when that is the cheaper way (owner's
  request, 2026-12-10, both pathfinding modes). TotalA.exe never targets a
  feature; a player breaks a wall with a ground attack (Suppress, 0x4038a0).
  Here a ground Fight leg or an Attack on a unit (the AI attacks with these)
  plans its way at the start of the next tick (World::planBreaches,
  sim/breach.h): an A* over footprint origins in a window round start and
  goal, where enemy and neutral walls (the corpse of an isfeature type --
  Dragon's Teeth, Fortification Walls -- and its blocking featuredead chain)
  are passable at the time the group's members take to shoot them down,
  as walking distance plus a quarter; own and allied walls never. Since net
  428 (owner's request, 2026-12-13) anyone's wreckage (every other unit's
  corpse and its blocking featuredead chain) is breakable too, and each
  ground-capable weapon counts at its full damage, as a shot stopping on a
  feature now hits it (below); before, each counted by its splash against
  the wall's height, so lasers and the E.M.G. not at all. A group plans a
  way one cell wider than its widest body, and where none that wide exists
  its widest body's own size, then its lead's (net 429, user report
  2026-12-23: on The Pass a group with Samsons planned 4x4, which no way
  fits, and shot no wreck). A Fight or Attack leg held 3 s (it has stood
  within 16 px) is planned again with the rest of its order: wreckage the
  fight left in its way after the order (World::watchHeldUnits). When the way crosses a wall,
  every armed member gets a breach SUPPRESS ahead of the leg for each wall
  of that crossing (Order::breachCell); it stays the head after a shot, walks
  in closer after six shots that hurt nothing, ends when the wall is down
  and plans the way again. Evidence: breach_test (a column of teeth: neutral
  and enemy walls broken and crossed, own never shot, a short way round
  walked, an Attack broken through, a mixed group wider than a three-cell pass
  plugged by a wreck, before the order or after it; --aim and --gap the
  measurements).
- Bombers lead their bombs by the real fall (user report 2026-12-23, net 429).
  TotalA.exe's AirStrike release ring (0x4123a8) leads the bomb by a fall of
  cruisealt at the mover's whole pixels a tick; a flyer holds cruisealt over
  the highest ground within a sector of it (flightGround, 0x482dc0), so over a
  valley (The Pass) a Thunder's bombs fell half as long again and burst 100 to
  250 px past the target. Here the ring's carry is the bomb's own fall from
  the flyer's height to the target's ground (retailDroppedFallTicks, the
  projectile's gravity) at its 16.16 speed (RetailAirStrike::carry). Evidence:
  flyer_combat (a tank in a pit: the Thunder's mean miss 47 px, 135 with
  retail's ring, 39 on flat ground).
- Shots hit the feature they stop on (owner's request, 2026-12-13, net 428).
  TotalA.exe damages scenery only through the area pass (0x49a120: aoe>>1 to
  the cells' ground points, docs/retail-weapon-scripts.md), so a small-splash
  weapon stopping on a wreck's edge never touched it: 13 Peewees
  ground-attacking a wreck for 40 s did nothing. Here a shot that struck no
  unit and stops in a cell a destructible feature or wreck covers, at most its
  projectileHeight (16 px at least) above the ground there, deals that feature
  its full damage, unless the area pass already hit it (World::applyHit). A
  burst higher up (flak, an intercepted nuke) still spares it. Evidence:
  stockpile_test (the aoe-0 burst on a rock's cell), breach_test.
- Legion bodies face their motion (owner's request, 2026-12-07). A body more
  than a quarter turn from its way drops to its facing cap and turns
  (LegionNavigator::drive) instead of braking into the new way: ordered back
  the way they came, 16 Bulldogs backed up ~1 px/tick for 45-68 ticks facing
  the old way. Inside the course's 5.6 deg dead band the body eases onto its
  averaged motion (faceMotion; the course, which crowds read, is unchanged):
  vehicle columns drove 4-5 deg off their way, now 0.1-0.7 (Retail 0.4-1.0).
  A ship ordered behind itself (keelturn) now stops and turns (16-78 statue
  ticks) where it slid sideways. Evidence: unit_facing.
- Area reclaim (owner's choice, kept 2026-11-24): a right-drag box over the map,
  or the armed CLEAR box, gives each selected reclaimer one area order that
  reclaims (or raises) every wreck and feature in the box in turn
  (World::reclaimArea / tickReclaimArea, Cmd::ReclaimArea; reclaimarea_test,
  click_rules, the client's TA_AREA_DRAG_TEST). Retail TA has no RECLAIMAREA:
  neither mission table (0x4fc6e8 / 0x4fca18) has the row. The stages follow
  Kingdoms' RECLAIMAREA (KINGDOMS.icd 406670 and its cell walk 509cc0); each
  child is TA's own feature reclaim. Not dead code; Cmd::RetiredAreaBuild stays
  refused.
- Per-unit destinations (owner's requirement, kept 2026-11-25, both pathfinding
  modes): a player's group move, fight-move or patrol gives every unit its OWN
  spot, and the client outlines each unit's footprint there in player colour
  (the "blue box" markers, GameView::drawUnitSpots / UnitR::hasSpot), flashed
  after the order and held under Shift. sim/groupspots.h: a unit within TA's
  reach (the selection order 0x48cf30: the click plus its offset from the
  centre when within sqrt(3000 n) px) keeps TA's goal when that footprint is
  free and on the map; every other unit -- where retail sends it to the click
  itself, so several share the point and no marker shows -- takes the free
  footprint spot nearest the click (16 px grid, nearest units first). Ground
  units and flyers alike, and fight-move ground units too (retail: the click).
  Legion keeps its own slots for the surface movers it plans
  (legionSharedClick: the click, slotted on the shared point; the marker is
  the slot); its flyers and oversize bodies take groupSpots, keeping out of a
  room round the click held for the planned ground (was: TA's spread for the
  flyers, +-60 px per axis for the oversize). Network-safe: in a Retail net
  game the client's per-unit commands carry the spots; an explicit order
  (OrderShape::Offsets / FlyerOffsets) is re-spread by the sim
  (applySelectionOrder) from the members' positions at activation, integer
  16.16 only. The AI's group orders (0x480460) still give every member the
  same point. Evidence: group_spots_retail / group_spots_legion (every unit of
  a move, fight-move and patrol has its own destination; groupSpots' own
  rules), unit_spot_markers / unit_spot_markers_retail (debug harness: 22
  units incl. far stragglers and flyers, 22 distinct spots, 22 outlined).
- Alt+N formations (owner's requirement, kept 2026-11-25, both pathfinding
  modes): Alt+N puts the selection in formation N (Cmd::SetSquad, Unit::squad
  -N); its members walk at the slowest member's speed (a member behind the
  centre catches up at its own), its flyers fly at it too (World::flyerPace_
  in tickFlightBody; in Legion only a formation without ground members, the
  mixed ones keep Legion's flight stations), and an idle straggler of a
  resting formation rejoins the centre. TotalA.exe has no formations (no
  formation mission or group record, see "Groups and air traffic" below);
  Retail mode used to leave Alt+N inert after the Kingdoms group records went.
  Legion additionally keeps its formation slots (legionFormationGroup,
  legionStandbyCheck). Evidence: group_spots_retail / group_spots_legion (six
  walkers at 70 and 35 px/s, or flyers at 240 and 120: loose they arrive
  1047..2164 / 341..687 ticks, as an Alt+1 formation within 1 to 30 ticks of
  each other at the slow units' time; an idle straggler 900 px out walks
  back), movement_orders formation gait.

- Alt+number formations (owner's choice, kept 2026-11-25): Unit::squad < 0
  formations, Cmd::SetSquad, the pacing at the slowest member and the
  stragglers' rejoin, Order::formationLevel / attackFormation and the formation
  legs (retailGroundFormation / retailFlightFormation), Legion's formation
  slots, and the per-unit destination spots and their markers. TotalA.exe has
  no formations; nothing in a retail game builds a formation leg.
- Decay of an unfinished site's last refund: the refund a decay step puts on
  the site's own metal accumulator lands at its owner's next settle; one the
  site still holds when it dies goes with it (taSettle sums live units; how
  retail's settle treats a dying unit's accumulator is not traced).
- F1 unit-information dialog (UNITINFOx.GUI, docs/retail-gui.md §3.2;
  client/unitinfo.h, client/gameview_unitinfo.cpp; test `unit_info_dialog`). Where
  the engine differs from TotalA.exe, or retail was not read:
  - A press off the dialog goes on to the game (the world, the minimap, the side
    column). Retail hit-tests only the top GUI, so its sidebar gadgets are inert
    under the dialog; what its world mouse does with the dialog up (0x41ce90 and
    nearby) was not traced. Presses on the dialog, Enter and Esc are its own.
  - F1 with a dialog up closes it, wherever the pointer is, and opens no other
    (the owner's choice, 2026-12-02). Retail stacks another, on the static reading
    that nothing sets game +0x37ebe bit 11 (no write of that bit found).
  - The background is a plain dark panel inside a 5-px stone bevel, in the retail
    dialogs' own colours (bitmaps\drestart.pcx's frame and fill; unitinfo.h
    kPanelRings / kPanelFill), not commongui BackTile tiled over the 325x190
    container, which read as a grid of bars through the text (owner's choice).
  - Build Time is game time at normal speed, not the FBI `buildtime` number (owner's
    choice): the ticks the sim takes with one builder (floor(WorkerTime / 30) of
    BuildTime a tick, World::econBuildFraction) at 30 a second, shown "8.3 s" under
    ten seconds, else "45 s", "1 min 30 s", "2 min", "1 h 5 min". The builder is the
    first of the player's own selected units whose build menu lists the type; else
    a factory that lists it, else a mobile constructor, the highest WorkerTime of
    those (ties in name order); a type nothing builds (the Commanders) shows "N/A".
    Assist is not counted.
  - Sensors and Weapons (the owner's request, 2026-12-02; unitinfo.h `sheet`): the
    container is 480 px wide (retail 325) and grows with a weapon table; DONE stays at
    retail's (20, 145) for a type with no weapon (190 px tall, as retail) and moves
    under the table otherwise. A Sensors column beside Cost / Statistics: Sight, and
    Radar, Sonar, Radar Jammer, Sonar Jammer when non-zero, as the sim applies them
    (World::sightDistance / radarDistance / sonarDistance with DOUBLE SIGHT; radar
    grown by 2 x the unit's height where it stands, as the range rings; a picture's
    type at height 0). A Weapons table, one row per distinct WEAPON1..3: the TDF
    `name` (cut with "..." past 180 px), DAMAGE default (" xN" for a burst, "*" and a
    footnote when some unit takes another amount), range (an interceptor's coverage),
    reload in whole ticks ("-" for a stockpile weapon), splash radius areaofeffect >> 1
    in whole pixels as the sim's area pass ("-" at 16 and under: a hit on a unit hurts
    only that unit; a ground or feature hit still splashes aoe >> 1), and a note line:
    D-gun, manual fire, air only,
    water only, paralyzer, interceptor, a stockpile's build time and cost per missile,
    else the cost of a shot. Distances are metres at retail's 0.4 m a pixel, the scale
    of Max Velocity. At 640x480 the dialog is wider than the world view: it is held on
    screen over the side column's edge and the build row.
  - The engine's own type pictures (the selection's portraits, the IDLE BUILDERS
    icons) count as build pictures; its resource bar, selection panel and order
    page as other gadgets (nothing opens over them).
  - Visibility is 0x465ac0 on our sight: allies' units (and their cloaked ones) as
    the shared sight shows them; with no fog, every uncloaked unit.
  - The dialog is drawn at UI SCALE (retail: 1:1) and centred in the world view
    beside the side column, which may be on the right (retail: right of a 128-px
    left panel).
  - The added labels' colour 15 remaps hattfont12 through a table (0x4b8310,
    `[+0xc8]` row 15) that was not identified: they are drawn in the font's own
    colours, as colour 0 is. The FBI `name` is shown as parsed (retail runs it
    through its translation table, 0x4c5740 for the row labels too).
  - Values print with the C library's printf: an exact-half tie at the shown
    precision may round otherwise than the MSVC CRT (no shipped unit hits one).
  - Shift+F1 (retail's undrawn "Unit State Probe") does nothing; Alt+F1, which
    retail treats as F1, is a different chord here.
- Auto-share switches start off: TotalA.exe's thresholds start at 0
  (0x4647b3); the initial value of the player info +0x97 bits the console's
  ShareMetal / ShareEnergy toggle is not traced.
- Footprint boxes while placing (user request, 2026-12-02; client/footprintboxes.h,
  test footprint_boxes). Retail's main view draws one box while a placement is armed
  (mode 0xE): the footprint under the cursor, cell-snapped by 0x4197d0 (G+0x2c92..
  0x2ca6), two rectangles the second 1 px inside (0x469e13..0x469f1e), both in one
  colour byte (loaded 0x469e94, pushed 0x469eb6 and 0x469f02: a solid 2 px outline),
  UI colour entry 10 when the building test 0x47d2e0 passes and 4 when it fails
  (G+0x2cc6 bit 0x40, 0x4198d1). The engine draws that box (green / red) round its model ghost,
  which now stands on the snapped site the order stores (footprintSnap, as
  World::canPlaceOrder), and round each ghost of a build line or an extractor box.
  Ours: while the placement is armed, every building the main view shows (own,
  allied, an enemy's in sight; nanoframes and placed sites), every queued build ghost
  of the viewed player (a paler green) and every blocking feature no builder can
  clear (olive) gets the same box, its inner rectangle a shade darker (also ours, so
  side-by-side buildings' boxes stay apart). Retail draws no box but the placement's
  own.

## Out of scope (by decision)

- Save / load games (in-game and ENDMSN's between-missions save): skipped at the
  user's request; ENDMSN's Load/Save buttons are greyed.

## Closed in the final pass

- Campaign: briefing narration with SHUTUP, glamour victory pictures and sounds,
  the side's ending movies (Arm 3.zrb / Core 4.zrb, then 5.zrb; endgame.cpp
  0x41fc85), the 1.zrb intro; the static FFmpeg now has the Smacker decoders.
- Kingdoms leftovers removed: per-unit mana and wandering storms. Cloaking is
  paid from stored energy at the settle (it could not work on TA data before).
- Pathfinding change list item 17 (map-load plane edge band).
- Crusades (Kingdoms' alternate balance) and the Kingdoms random-map generator
  removed; random maps are TA-only (worlds Green, Mars, Archipelago, Metal, Moon,
  Lava) and save a 252x252 minimap.
- FBI keys: canreclamate, mobilestandorders / firestandorders; yardmap codes per
  retail-data.md 2.4 (walls block); TA mission condition units (pixels).
- Weapon scripts: AimX / FireX / QueryX / AimFromX per docs/retail-weapon-scripts.md;
  scripted TA units fire, on the move too.
- Tests: TMPDIR for every ctest test and a /tmp leftover guard (pref_guard_check).
- Front end and client (2026-11-23/24): mouse events mapped to renderer pixels
  (clicks on scaled displays); TA's cursors.gaf drawn with palettes/palette.pal;
  GUI labels centred on their glyph rows; the menus loop allsound [BGM] (drone2,
  0x426453) instead of music. Team-colour textures are logos.gaf 10-frame entries
  only (0x42a182..0x42a298); other multi-frame textures animate per tick
  (0x4b8b90) and play only on an activated structure or a moving mobile
  (0x458845). Movement call-ins StartMoving/StopMoving/MoveRate1..3 (0x43da70);
  ground StartBuilding passes the heading (0x4385a7). Nano spray (0x4720d0,
  0x473d50) and the nanoframe (0x458dd0) ported; root pieces draw (0x459958).
- Nano spray, rechecked (client/retailnano.h; tools/re/nano_emu.py emulates
  the spray object; nano_spray test). Each spraying wake makes one object on
  effect list 6 (0x4720d0, reverse 0x472200; at most 401, 0x47219f) that emits
  5 particles at once and 5 more on the next tick (0x471d70(1), 0x472f60) --
  10 a tick from a builder, not 5. A particle runs from the QueryNanoPiece
  point (0x43e400: position + piece origin, true 3D) to a random point of the
  middle 3/11 of the target's box in floor(len/4) ticks and steps a whole tick
  at a time; it is one world pixel, opaque, and its colour steps 0xa1..0xa7
  round every tick (0x4739b0; was a fixed green per particle). Boxes: a unit's
  position +-footprint*8 and 0..model height (no 8 px floor); a feature's
  footprint from its corner cell, from the ground there up by its TDF height
  (0x404ceb..0x404d37; was a 16 px cube). Cadence follows the sim's spraying
  wakes (Unit::constructionEmissions[0]): build/repair each tick (the old hp
  test caught one tick in three), ReclaimUnit one 0x472200 per two-tick wake
  (0x404a4e; was not sprayed), feature reclaim two per wake while the
  countdown is above 15 (0x404cb5..0x404d4c), RESURRECT each channel tick
  (0x40509d; was not sprayed); a factory's own BUILD (0x402abd) and the pad
  still read progress / hp. Each dot is shown by the LOS of its projected cell
  (0x473a7c..0x473b05), and list 6 draws after the whole ground pass
  (0x469b18), before the flyers: dots no longer hide behind units. Capture
  (0x404676, reverse, every 2 ticks) waits for a CAPTURE order. Harness:
  TA_CONJURE_TEST (+ TA_CONJURE_RECLAIM=feature|unit) with --shot.
- Sim (same pass): ground/naval chase closes to the order's weapon slot
  (0x4034a0/0x4897e0); Suppress/AirToGround have no group check or step-out
  (0x4038a0, 0x412710, 0x413470); flying builders never step out of a stack
  (0x413d80/0x414380/0x414e70); factory door clearing fits TA's centre pads.
  Release suite 716/716.
- Result plate and alerts (2026-11-24): the sim keeps TA's lifetime totals
  (produced / wasted energy and metal as doubles, 0x4019ce..0x401b27, hashed) and
  the map's killmul / timemul; the outcome0.pcx plate fills Name, Kills, Losses,
  Energy / Metal Produced, Excess Energy / Metal and Score as 0x41e420 lays them out
  (count-up bars, docs/retail-campaign.md 4.3). The under-attack alert is TA's
  (client/commanderalert.h): any own unit hit while off screen (0x4071d8 ->
  0x47f850), its own sound class's underattack slot, once per 600 game ticks
  from the last one heard (event table 0x5086dc: 20 s, 0x47feee). room_flow
  passes all 16 cases: a TA_MENU_PICK (debug) and a LAN game's return go to the
  engine menu, not TA's front end; the fallback map is Great Divide; the Test Map
  fixture drops Ashap Plateau's useonlyunits.
- Campaign picker (2026-11-24): the title screen's CAMPAIGN opens the engine's
  campaign picker (CampaignScreen) inside TA's front end. On TA data it is TA's
  any-mission screen: NEWGAME.GUI on playanygame4 (retail-gui.md "New campaign"),
  Arm / Core as the side tabs, Choose Campaign lists camps/*.tdf for the side or
  ALL (0x476a60), Choose Game the missions with DONE / PLAY and the next-up mission
  highlighted; Set Difficulty, Previous Menu, Start. A pick goes through MSNBRIEF to
  the mission (retail-campaign.md 1.3, any mission may start), ENDMSN's Main Menu
  returns to the picker, and a win is recorded in Settings::campaignCompleted (not
  retail, 1.4). The TaCampaign in play now outlives the session, so ENDMSN's Start
  launches the mission picked there.
- Death accounting, alert details, plate art (2026-11-24): Kills / Losses and the
  unit kill count follow TotalA.exe's death packet switch (0x486892, table
  0x486e64) at the death (0x4866d0), not at retirement: kinds 1 and 6 a loss, 5
  only when another player hit it last, 3 a loss never a kill; the kill when the
  victim is finished and +0xf4 names another player (owner test, no alliance);
  the killer unit's +0xb8 under the same test (0x4869ca). Engine causes mapped
  to TA kinds (retailTaDeathKind): weapon 1, self-destruct 3, change of owner 4,
  passenger 6 (3 when the carrier died of 3, 0x4867da), wall-to-feature 7,
  decay/abort 9, deadly water 11 (no loss now); the commander rule counts 3.
  TA has no experience/score/bounty per kill. TA's veterancy is the kill count:
  0x489bf3 scales every record by the victim's kills (4% per 5, max 20%;
  retailTaVeteranDamage), on hits, self-destruct and water. Under-attack: skipped
  while the current mission has flag 0x80 (Attack_NoMove / Attack_Chase /
  AttackSpecial, table 0x4fc490), and only when the previous record came from
  another player or was a weapon hit (Unit::lastHitKind = +0xf5, hashed); the
  cooldown starts only when the speech plays (0x47feee); "<unit>: Under Attack"
  goes to the message area (0x47ff69 -> 0x463ca0); Options UNIT SPEECH / UNIT
  CHAT TEXT are TA's SPEECH (sounds.gui) and UNITCHAT (speeds.gui), Off|Medium|
  Full = 0|5|10, defaults 10 / 5 (0x430537..0x430596). Plate: guipal.pal's EGA
  colours matched into palette.pal (0x4ac7d0): cell 84, bevel 0 / 82, well 90
  (+0xdd3, guipal 8), bar 213 (+0xdcf, guipal 4); PlayerColor is textures\
  logos.gaf "32xlogos" frame = colour, mapped from (1,1)-(31,31) onto 91x21
  (0x41e5b1, 0x4a4a1a).

## Resolved retail questions (docs/retail-weapon-scripts.md section 8)

- Idle Maneuver: the Standby scan (0x43b700) takes only enemies in sight AND in
  slot 0's range; Maneuver chases them at most maneuverleashlength from its post
  (unit-to-post), then walks back. Retail does not advance on an enemy beyond
  weapon range -- the engine already matched; the scan radius is now sight only
  and the picker has no line-of-fire test.
- D-gun: a plain Attack never fires the Commander's slot-2 commandfire weapon; the
  new D-gun order (Cmd::DGun, the BLAST button; AttackSpecial 0x403190) fires it
  once and ends. A bomber's slot-0 commandfire bombs still fire on Attack.
  BLAST armed (protocol 402): the cursor is Attack (TooFar while the stores cannot
  pay weapon3's shot) over anything, as TotalA.exe's 0x43e850 shows it; the click
  D-guns an enemy, else the point (SUPPRESS with FBI slot 2, one shot). A ground
  ATTACK's slots 0 and 1 are FBI slots, so a Commander's leaves the D-gun alone. A
  right press with any order armed only disarms it (0x499100), on the minimap too
  (the view's handler 0x499220 maps a minimap press first, 0x498da0), and drops a
  held armed left press so its release selects nothing. Protocol 403: World::dgun
  itself sends an own or allied target to the point (0x43f118..0x43f128), whoever
  sent the command.
- armwar / armcom sharing one aim signal: confirmed by emulating TotalA.exe's COB
  VM (tools/re/cob_signal_emu.py) -- the later AimX kills the earlier one, which
  never reports, so retail itself often fires only one of the two. Kept.
- Attack group checks: TotalA.exe has no formation or step-out missions (no
  Move_Ground_Formation, VTOL_Move_Formation or VTOL_StepOut row or name; its
  ground table runs Standby .. RepairUnitNoMove). Suppress (0x4038a0: the 0x800
  event exit, then stages 0-2), AirToGround (0x412710) and AirToGroundHover
  (0x413470) therefore never call an outlier back to its group, leave the order
  for it, or step out of an air stack; World skips Kingdoms' check and step-out
  for them (AirStrike already had neither).
- Groups and air traffic: TotalA.exe's mission tables (ground 0x4fc6e8, air
  0x4fca18; 0x19-byte rows: description, handler, ..., flags dword +0x11, name
  +0x15) hold no group bits, no formation and no step-out mission. So in TA no
  flyer mission steps out of a stack (VTOL_Move 0x40fa20, VTOL_Patrol 0x410e70,
  VTOL_Standby 0x40f7d0, VTOL_LandIfCan 0x40f2a0, VTOL_Follow 0x40fbe0,
  AirToAir 0x412d40, VTOL_SeekAttack 0x4103e0, VTOL_SeekGuard 0x410850,
  VTOL_Pickup 0x4111b0, VTOL_Unload 0x411560), and there are no group records:
  World::retailGroupOf is always null, so Kingdoms' group checks, formation
  legs, standby re-forms and group-record pacing never run. The engine's own
  Alt+N formations (pacing to the slowest member, the rejoin) run in both
  modes: "Known deviations".
  A multi-unit order spreads its goals once, at issue (the selection order
  0x48cf30): every selected unit but the target counts in the centre; a unit
  whose mission row has flag 0x2 (Move_Ground, VTOL_Move 0x402; Patrol,
  VTOL_Patrol, the repair patrols 0x412) takes the click plus its offset from
  the centre when within sqrt(3000 n) px, else the click -- ground units too.
  The engine keeps that offset for the units within reach and gives every
  other unit its own free spot instead of the click (sim/groupspots.h, both
  modes; "Known deviations"). The AI's group orders (0x480460) give every
  member the same point.
- Flying builders' hover: VTOL_MobileBuild (0x413d80) and VTOL_HelpBuild
  (0x414380) approach the site with radius builddistance (0x413f60, 0x4144ed),
  then on every 150th game tick re-pick a point builddistance from the site at
  the builder's bearing + 0xdb6e, facing it (0x414149..0x4141f9,
  0x414569..0x41461a; retailTaBuildHoverGoal); until the first such tick they
  hold where they arrived. VTOL_RepairUnit (0x414e70) hovers over the target's
  position from its stage 1 (0x415048) and repairs under it (0x415098).

- Ground construction (2026-11-26, assist_reach_test): HelpBuild (0x403f70)
  approaches on its ring within builddistance of the site (0x403fd9, 0x44d3b0;
  retailHelpBuildRing, Order::helpRing) instead of Kingdoms' rectangle round
  the footprint, ends on a failed approach ("I can't get there", no reach
  fallback), and calls StartBuilding then waits for INBUILDSTANCE before its
  first work (0x4040d4, 0x4040ee); MobileBuild does the same after placing
  (0x403de1, 0x403df5). Neither turns the body any more. A builder held at
  its job still reports its movement rate (StopMoving: ARMCOM's StartBuilding
  waits for its legs, MotionControl static 2), and a MobileBuild site counts
  as begun only once the stance is up (our site's GetBuilt timer was woken by
  the walk's site-work notes; retail's sleeps 300 ticks from placement). The client's ground
  build stance follows the sim's StartBuilding/StopBuilding
  (Unit::workScriptWorking) and a builder's nano sprays only on its own paid
  steps (constructionEmissions), so a helper walking to a factory's output no
  longer sprays at it from across the map (the output's progress was the
  factory's work). Open: retail's HelpBuild walks on to a site finished
  meanwhile and ends on arrival (ours ends at once); Follow_Ground (0x406300)
  also copies its ward's ReclaimUnit (flag 0x100000 with a target, 0x4065e7)
  and follows on a circle round ward + offset with radius +0x36/2, re-aimed
  every 30 ticks (0x4066ac..0x4066e9), where ours keeps Kingdoms' ring and
  15 + rand(15) look; RepairUnit's ground handler is TotalA.exe 0x405300
  (ours cites Kingdoms' 0x407190: unverified).
  Engine rule (user request 2026-12-02, guard_unreachable_test): a guard whose
  HelpBuild fails ("I can't get there", 0x404069..0x40408b, mission result 8)
  remembers that help (Unit::guardStallSite, hashed) and does not take it again
  until its ward moves 64 px or its work gives another job or none; retail's
  Follow_Ground puts the same help back at its next look and says it again (a
  boxed-in ARMCV in the user's replay asked 1327 times in 50 s).

## Ported details (formerly listed as Open)

What these entries describe is ported; what is left of each is under "Open".

- Stockpiles and interceptors (stockpile_test). The build menu's MAKENUKE /
  MAKEANTI button (0x419b00: left +1, right -1, Shift 5; Cmd::Train /
  Unqueue with that name, matchsetup stockpileButton) gives BUILDWEAPON slot
  0 through 0x43b0b0 (joins the last BuildWeapon on the slot, else appends;
  a negative count takes back from the last ones). BuildWeapon (0x402b70,
  row 0x4fc571 "Nanolathing", flags 0xc0140, no flag 4: a plain order clears
  it) is ScriptedOrder::Kind::BuildWeapon: stage 0 ends at count 0, sleeps
  300 at 200 stock (0x402cca), else stage 1: five more ticks of reloadtime
  (+0xe4), metal/energy step trunc(next*cost/reload) - trunc(prev*cost/reload)
  requested from the unit's books (0x4011c0; refused: 10-tick sleep, else 5),
  stage 2 stock++ (S+0x1a, Unit::stock), count--, back to stage 0. A stock
  takes (ceil(reload/5)-1)*5 ticks (armsilo: 5395 for 180000 E / 2000 M).
  Fire: a stockpile weapon needs stock (0x49e3e2; vlaunch aim too,
  0x49e33d), spends one (0x49e455), sets no reload and pays nothing
  (0x49e463 -> 0x49e4f2, 0x49e518). The build button shows "<stock> +<queued>"
  (0x4199b0, 0x439d80). Interceptors: the fire sweep (0x408b38..0x408b5c)
  asks 0x49d120 for an interceptor slot -- stock in the slot; the first live
  shot of another player, targetable (bit 29), whose target point (+0x28/+0x30)
  lies in the unsigned coverage square of the unit, chased by no shot -- and
  sets the slot's point to that shot's head (0x48a0a0); an auto interceptor
  slot keeps that point (syncSlotMode). The vlaunch routine scans again
  (0x49dc17..0x49dc36; none: no shot) and the spawner hands the quarry over
  (+0x56, 0x49cd25; Projectile::targetShot by serial). The rocket steers at
  the quarry's head (0x49b47a), bursts within its areaofeffect of it
  (0x49b106..0x49b1a9), and its burst bursts every other live shot within
  that radius (0x49a664..0x49a7ee, World::burstTaShot). Engine deviation: a
  quarry that is gone is let go (retail keeps a stale +0x56). With it the
  shot environment test is retail's (0x49b28a..0x49b3cd): feature and
  ground strike only strictly above the shot, a groundbounce bounce takes
  -(vy sar 2) (it was KINGDOMS.icd 0x52a6f3's <=, which burst a vlaunch
  rocket leaving at ground level).
- Carried units' orientation (sim): 0x43d78e -> 0x43e180 every mover tick
  of an attached unit, pad rider and transport cargo alike: heading = the
  carrier's + the attach piece's y turn, pitch + x turn, roll + z turn
  (World::carriedOrientation; piece -1 takes no turn, retail reads the words
  in front of the piece list). A flyer leaves its pad on the pad's heading.
- Factory output on the build piece (sim): BUILD attaches its new unit to
  the QueryBuildInfo piece (0x402948: 0x48aac0(output, factory, piece, 1);
  piece in unit +0xf9, factory in +0x86) and the mover's attached branch
  (0x43d6d0) puts it on that piece's point every tick (0x43e060; a floater
  held at sea less waterline, 0x43d712..0x43d75a) and turns it with the
  piece (0x43d78e -> 0x43e180). World::followBuildPiece does it for an
  output under construction (Unit::buildPiece, cleared at completion), so
  a Flash on armvp's pad turns with StartBuilding's `spin pad` (182 BAM a
  tick). The output used to sit unturned at its spawn point. Completion
  (BUILD's next stage 0x402b07 -> 0x41b8d0) detaches it (0x41b9a1:
  0x48aac0(output, 0, -1, 1); 0x48ab70 at 0x48acaf..0x48acdc unlinks it,
  clears +0x86 and puts it back on the map, 0x47cb40) and writes no
  heading: it leaves on whatever heading the pad gave it, as here.
  Fallout: a guard's door step aside (engine deviation) that is held where
  it began never counted as done, and the Retail navigator kept leading it
  back into the same gap; once no output leaves and no site is refused the
  door now ends such a held step and the guard resumes (clearYardDoor;
  landdoor_exit Retail armlab Ward).
- Aircraft activation (sim + client): 0x43d210 (the flight mode setter)
  calls 0x48b090(1, 1) on any change to a mode other than landed and
  0x48b090(1, 0) on landing (0x43d225..0x43d275), and VTOL_LandIfCan
  deactivates as it starts down (0x40f4c7); the edge runs Activate /
  Deactivate (0x48b0f7 / 0x48b11c). The landing mission's host now
  switches the script on those edges (World::switchScriptEdge; it only set
  Unit::active, so a flyer stayed activated after its first take-off).
  The display VM mirrored activation only for onoffable / activatewhenbuilt
  types, so no aircraft ever got Activate: TA flyers open their wings there
  (armfig activatescr: wing1/wing2 slide out 6 px and tilt) and fold them in
  Deactivate. A flyer now follows the script's bit (GET ACTIVATION word;
  client/retailactivation.h).
- Wheels: the shipped scripts that turn wheels are armyork, armmlv, cormlv
  (StartMoving: `spin wheelN around x-axis speed <150>`, StopMoving:
  stop-spin) and cormabm (StartMoving / StopMoving start its mobile /
  imobile scripts), all on 0x43da70's movement call-ins, which the display
  VM already got with the right tier (verified, unit_animation). armflash,
  armfav, corfav, armstump and the other TA vehicles have no wheel pieces
  (their wheels and treads are faces of `base`, textures `wheel`,
  `Tredside1/2`) and those textures have one frame each in the shipped GAFs,
  so TotalA.exe draws them still too: nothing to port.
- Animation captures: `TA_ANIM_TEST=factory:<factory>:<unit> | move:<unit> |
  air:<flyer>` with `--testbuild --time N --shot`, the camera on the unit,
  the display VMs run by advance(); TA_PIECELOG takes a comma list of ids
  and logs heading and position (TA_PIECELOG_PERIOD sets the interval).
  Evidence: unit_animation (new).
- Transports: 0x48ab70 calls 0x4384a0 only for a carrier without isairbase
  (0x48ad19, flagsA bit 9); 0x4384a0 keeps the descriptor-flag-4 missions
  (0x4384c3: ground rows BuildingBuild, Paralyze, GetBuilt, BeCarried,
  MakeSelectable, Wait, WaitForAttack, AttackUType, SelfRepair; no VTOL row)
  and puts BeCarried in front. BeCarried (0x402fc0): stage 0 at its first
  dispatch aboard, stage 1 a 10-tick sleep per wake (Unit::beCarriedWake);
  after a drop the unit holds (weapons only) until that wake, then its
  next mission or the default one starts. VTOL_PICKUP: event 0x10000 is the
  passenger cloaking (0x48b16e..0x48b195 through the mission listener's
  0x438870; kTargetCloakedEvent), waited on by stages 1..3 (0x100e8 /
  0x100ea) and failing the pickup (0x10048); event 2 is never posted in
  TotalA.exe (writer survey in retailtransport.h). The unit controllers'
  height (0x44e3c0 + 0x44e6c0): the passenger's own y plus the offset
  (cruisealt for stage 1, the link's negated height for stage 3), capped at
  0x1ff0000 (World::followHeight). transport_roster's retailBeCarried.

- Unit shadows (0x459200): 5 screen px right of the body (x + 0x85 against the
  body's + 0x80) on the ground row. A bmcode-0 structure that is not a digger
  casts its cached pieces sheared (x + y/4, -z - y/4) (0x45a790 -> 0x45a610);
  any other unit its body's object bitmap as a silhouette (0x45a470 ->
  0x4b96a0), so a flyer's shadow is its outline straight below, on the row of
  the raw terrain under it (0x485070, no sea floor), not its flight datum.
  Dont-cache pieces cast none (an armmex's arms), but its base does. The
  object path skips canhover and floater types (+0x241 0x81000, 0x45932b);
  ours keeps them on purpose: every unit casts a shadow (GameView::castsShadow).

- Nanoframe (client/nanoraster.h): drawn as retail's height-buffered object
  bitmap, one texel per game pixel -- whole-pixel vertices, retail's polygon
  walk (0x4c0820 / 0x4c8760: left chain backward, rows [ymin, ymax), the walk
  is the cull), byte heights compared `buffer <= own` and written (0x4c0acf,
  0x4c7b53), so they wrap past 205; bias 50, 125 for an FBI `digger` (UnitDef
  +0x241 bit 30, 0x42c885, 0x459a2f); outlines are each row's two end pixels
  of every primitive, depth-tested and writing (0x4c0a90).
- Under the sea (client/retailwater.h, user report 2026-12-24: a Triton under
  water looked surfaced): a `zbuffer=1` unit (every sub and amphibian) or a
  nanoframe whose whole-pixel height is under the sea level is drawn through
  the same object bitmap, and every pixel whose height byte is at or below
  (sea - height + bias) & 0xff is recoloured through the BLUE TABLE for the
  local player's (and, D2, allies') units and sonar contacts (0x4b96e0), else
  cleared (0x4ba1b0) (0x4596eb..0x459750). The blue table is each palette
  entry's nearest to (r/2, g/2, b/2 + 50) by retail's sum-sorted search
  (0x4baf30, 0x4ba920, 0x4ba9d0); `tools/re/blue_emu.py` runs those on the
  game palette and matches the header for all 256 entries. A live unit keeps
  its shadow under the sea (0x4592d5 skips it only for a dead one, +0xa6 == 0).
  `noFog` (spectating) tints every unit instead of clearing others'.
  `TA_NO_WATER_CUT=1` turns it off for comparisons.
- Animated textures: only dont-cache pieces play (cached ones are drawn with
  frame 0 into the cached layer, 0x4586a0(obj, 0, 1) -> 0x459830 arg 1 ->
  0x459b67); a `zbuffer=1` type (UnitDef +0x241 bit 7, 0x42c5bb -> unit +0x114
  bit 0, 0x485ad1) redraws them every frame with the playing frame (0x4586d6 ->
  0x459641 arg 0); others only while active / moving (0x458845, 0x458635).
  Under construction a mobile unit plays all, a structure none (0x45960d).
- Repair pads (client): a rider's orientation is the pad's plus its pad
  piece's own turns (0x43d78e -> 0x43e180: unit +0x64/+0x66/+0x68 = carrier +
  piece). Axes: 0x43def0 composes a piece as (piece +0x14 + unit +0x64, +0x12 +
  +0x66, +0x10 + +0x68) (0x43df67..0x43df9c; records of 0x36 from the list's
  +0x22) and 0x4b6cc0 turns about z, then x, then y, so the piece's x turn goes
  to +0x68 (the body's pitch), z to +0x64 (roll), y to the heading
  (client/padrider.h, pad_rider test: the body built from those words turns a
  point as the piece's script turn does). Drawn: heading, pitch and roll, the
  bank a plane landed with replaced (evidence: armasp before/after, a fighter
  parked banked before, level after). No shipped pad script turns its pad
  pieces (armasp, corasp, armcarry, corcarry), so the pad's own attitude is
  what shows. The pad sprays from its QueryNanoPiece to the rider's box on each
  tick SelfRepair mends it (0x402518 -> 0x40252e -> 0x4025ae, the builder
  repair's emitter).
- Model primitives (client/primitivedraw.h): every objects3d load
  (0x4cb560 -> 0x4cb4c0 -> 0x4cb370, called at 0x4cb552) swaps a piece's
  selection primitive into slot 0 (0x4cb37b..0x4cb3b7) and bubble-sorts
  primitives 1..n-1 by ascending average raw y (strict-greater swaps, int32
  sum / count with idiv; 0x4cb3e8..0x4cb4a5), so the draw loops that start at
  1 when +0xc != -1 (0x459aa5 object bitmap, 0x45908a nanoframe outline,
  0x458568 direct draw) skip exactly the selection primitive. The body and the
  nanoframe walk primitives in that order. Untextured primitives keep the
  file's flag word (0x42a140; bit 0 on all 6066 shipped ones) and are flat
  polygons of any vertex count in their raw palette index, unshaded (0x4c1000
  / 0x4c0310 -> span writer 0x4c06e0); index 0 is opaque black (the object
  bitmap's transparent key is 1: 0x4598ae, read at +8 by 0x458d30). The body
  draw had skipped them (a null atlas op); they now draw through 8x8 palette
  swatches (`#pal<index>`) in the atlas -- armcv's colour-0 face was a hole,
  now black. A texture name found nowhere is colour 0xd1 (0x42a204; none in
  the shipped models). A textured primitive is drawn only as a quad (0x4585e2,
  0x459b1a; none shipped besides selection primitives) and still outlined by
  the nanoframe (0x459080 has no count test). Evidence: primitive_draw test;
  armca / corlab / armcv finished and nanoframe captures (debug harness
  TA_CONJURE_REMAINING places a site at a chosen build fraction).
- Unit speech queue (client/speechqueue.h): the global queue (0x51e68c, made
  at 0x47edea: spacing +0xa1 = 30 ticks, 0x47ee07) takes a request unless the
  event's next-allowed tick is ahead (0x47faf0) or the event is queued
  (0x47fb0a); a full queue (8, 0x47fb1a) plays its last entry text-only
  (0x47fb27); entries go before the first of strictly lower priority. Once a
  frame (0x4999a6 -> 0x47f680) the head plays: its speech only when 30 ticks
  have passed since the last voiced turn (0x47f6bb), which then restarts the
  spacing (0x47f6d7), its text line regardless (0x47f6df). The under-attack
  alert goes through it (speech_queue test).
- Ring goal acceptance (sim/retailgoal.h) is TotalA.exe's: accepts
  `(in/16)^2 <= d^2 <= (out/16)^2` (0x44d800 against the squares 0x44d3b0
  stores at +0x14 / +0x18) and measures 18*max + 7*min against in / out
  (0x44d840). Retail has the same acceptance gap (a cell whose octile distance
  is 0 the squared test refuses); a PARK round a TA factory meets it as retail
  does (navyyard_exit counts such ships). A PARK round a *mobile* producer is
  an engine deviation no TA data reaches (no shipped BMcode=1 unit has a
  mobile unit in its build menu, guis/*.gui and download/*.tdf), kept only for
  the production / movement_orders fixtures, which settle.
- Death accounting (countTaDeath, retailveterancy.h, retaildeath.h): non-weapon
  damage goes through taDamageRecord (0x489bb0 -> 0x489ce0: the damagemodifier
  under 30000, kill scaling, +0xf5 / +0xf0 / +0xf4); the commander rule (only
  the commander's own death, 0x48667e) sweeps with commanderSweep (0x486f10: a
  30000 kind-3 record from itself to each unit not already dying, 0x486f6f); a
  dying carrier gives each passenger a 30000 kind-6 (3 when it died of 3)
  record from its killer and lets it go (0x4867da..0x48681d); a change of owner
  resets +0xf4 / +0xf5 to 10 / 0 (0x485c83); a reclaim (kind 5) pays the
  reclaimer at the death (0x486c9e). The death severity is TotalA.exe's death
  sender's for every kind (2026-11-24 audit; 0x4864b0, retailTaDeathSeverity:
  0 for a change of owner, a reclaim, a feature conversion and a decay,
  0x48653d..0x48654d; else the overkill plus the sample of a second before,
  halved, 1..100, 0x486552..0x4865a4; Killed only when it is not 0, 0x4865c3)
  -- Kingdoms' 512610 severity is no longer called. Unit::deathType keeps the
  engine's cause numbers, mapped onto TA's kinds by retailTaDeathKind.
- Hit response: TotalA.exe 0x406f80..0x4071aa (taHitResponse) for weapon hits
  and every taDamageRecord but water: event 0x10; a cancapture type of a
  computer player rolls its AI's threat deadline (now + 30 + rand(300)) and
  drops its missions (0x439eb0(0)); retaliation only from no mission or a
  Standby (descriptor flag 0x20000; a patrol does not answer), then the auto
  slots. The under-attack request rides World::recordHurt for records
  (HitFx::hurtUnits for weapon hits).
- Air missions (air table 0x4fca18): VTOL_Move 0x40fa20 (take-off over the spot
  to cruisealt/2 when landed, a radius-0 controller at the footprint-snapped
  goal, done), VTOL_Patrol 0x410e70 (320 px past the leg, radius 0x150, sleep
  30), VTOL_RepairPatrol 0x4152f0 (legs at cruisealt, radius 0, sleep 45; job
  search tickFlyingPatrolLook), VTOL_Standby 0x40f7d0 / VTOL_LandIfCan
  0x40f2a0, VTOL_Follow 0x40fbe0, VTOL_SeekGuard 0x410850, AirToAir 0x412d40
  (with VTOL_Evade 0x413bc0), VTOL_SeekAttack 0x4103e0, VTOL_RepairUnit
  0x414e70 (radius 0 over the target, no range test), VTOL_Reclaim 0x414770,
  AirToGround 0x412710 (stage 0's take-off climb, half-way approach, a
  controller on the target of radius slot 0's range, the run 3 x range past
  it, the 90-degree turn, back to stage 2) and AirToGroundHover 0x413470 (the
  hold two thirds of the range out on the near side, 45 degrees either side of
  the bearing in turn), both on slot 0's range (retailairground.h,
  World::tickTaAirAttack). No air-traffic counter (TA has no step-out). The
  flyers' cell grid (word +2) is TotalA.exe's (below, "Flyer cell grid");
  TA's landing test 0x47e2d0 and the projectiles read it.
- Repair pads (retailairpad.h): VTOL_Landing 0x4118e0 and SelfRepair 0x402430
  run, with the under-3/4-health detours of VTOL_Patrol (0x410f3e),
  VTOL_RepairPatrol (0x415397), VTOL_SeekAttack (0x410518), VTOL_SeekGuard
  (0x410972), AirStrike (0x4125c2), AirToGround (0x412b3f) and
  AirToGroundHover (0x413a8a). Landing by order: the default order on an own
  or allied air base (0x43f0e0 action 1, 0x43faf5..0x43fb26) is VTOL_LANDING
  -- Cmd::Land (protocol 340, World::landOnAirBase). VTOL_GetRepaired 0x415250
  is dead in retail (no code refers to its row 0x4fcc0c or handler, no
  "VTOL_GETREPAIRED" string for 0x438760, no index path through 0x438b90; the
  shipped FBIs name only Standby, VTOL_Standby and GUARD_NOMOVE) and is not
  ported. The pad pick (0x40b530) walks the AIPlayer record's pad list (+0x25),
  which 0x40aa40 rebuilds every 30 ticks per player (0x40b2c0, +0xed from 0) in
  slot order (World::refreshAirPadCaches), now in the player loop after the
  units (0x495490: units 0x48ad30 at 0x4954ed, then 0x464f80 at 0x49555f ->
  0x40b2c0 at 0x465037), from the unit slots (below).
- Unit slots (2026-11-24 audit): a new unit takes the first free record of its
  owner's block (0x485fea..0x486051, a record whose type word +0xa6 is 0), the
  death frees it (0x486dc7); the path scheduler walks the block, holes
  included, at 1 a visit and skips free records (0x40eb70: 0x40ed0c ..
  0x40ed33). World::allocateEntitySlot does exactly that, with no random draw
  (Kingdoms' 5121d8 CRT-ranked free slot, freed at retirement, is gone; the
  air pad list reads the same table). The restored Kingdoms replay fixtures
  (tools/retail_replay_probe) keep their own fixed pools.
- SUPPRESS (2026-11-24 audit; World::suppressStage): TotalA.exe's ground row 4
  (0x4038a0). The head ends it on a commandfire shot (0x800); stage 0 refuses
  a flyer (8) and takes slot +0x36's range as the reach; stage 1 makes slots
  0 and 1 manual and points both at the ground (slot 2 alone when +0x36 is 2,
  0x40396b..0x4039c2), wait 0x1c00 (TA's shot 0x400, commandfire shot 0x800,
  no aim 0x1000 -- 0x49e4f2..0x49e50b, 0x49d664; World's 0x10000 / 0x40000 /
  0x100000); stage 2 makes every slot automatic, goes to the back of the list
  after a shot (6), else ends with no mover or no reach left (9), else walks
  a circle of radius reach on the point (0x438930) and takes rand(range / 3)
  off the reach (0x40392e..0x403957). The resolver (0x43f17e..0x43f1a9) reads
  slot 0's weapon only: toairweapon gives no order, a flyer the air branch.
  Kingdoms' SUPPRESS (melee walk to a feature, the feature target, the
  minimum-range ring, the weapon-switch event) is gone with its click rule.
- No area orders (2026-11-24 audit): neither mission table (0x4fc6e8,
  0x4fca18) has a RECLAIMAREA (or any area build), so Kingdoms' RECLAIMAREA
  (406670: World::reclaimArea / tickReclaimArea, the right-drag box's step C
  and the armed CLEAR box) is removed; Cmd::ReclaimArea and Cmd::RetiredAreaBuild
  keep their numbers but the server refuses them and the sim no longer applies
  them.
- Transports read TA's keys (0x489a90: passenger footprint x <= transportsize,
  count < transportcapacity, asked when LOAD is given). LOAD is the carrier's
  order (0x43f701 -> 0x43fb61): GROUND_PICKUP / VTOL_PICKUP for the carrier and
  no mission for the passenger (TA has no Move_Seek_Pickup; World::loadInto).
  GROUND_PICKUP (0x406780; retailGroundPickup): size test, BUSY wait
  (0x438730), a counted TransportPickup call + sleep 15, BUSY wait, aboard ->
  5, third failed call -> 9, else a radius-0 circle on the passenger (wait
  0xe8), controller off and round again. VTOL_PICKUP (0x4111b0;
  retailVtolPickup), VTOL_UNLOAD (0x411560; retailVtolUnload), GROUND_UNLOAD
  (0x406900; retailTransportUnloadApproach / retailSurfaceUnloadTransfer). The
  attach (attachCargo, 0x48ab70 + 0x4384a0) puts the passenger at the head of
  the carrier's list, clears its orders and makes its slots automatic
  (BeCarried 0x402fc0); the release (releaseCargo, DROP_UNIT 0x4813b0) orders
  nothing. The carriers' own scripts run: ATTACH_UNIT / DROP_UNIT (0x4b1b92 /
  0x4b1b7d -> 0x481340 / 0x4813b0) and TA's GET 6..16 (0x480770); SET 6 writes
  BUSY and every SET posts event 4 (0x480b20); GET answers ids 1..20 only
  (0x480781 -> 0x480abb).
- RECLAIMUNIT (World::reclaimUnit / tickReclaimUnit, sim/retailreclaimunit.h,
  Cmd::ReclaimUnit protocol 340): ReclaimUnit 0x404730 (ground row 20) and
  VTOL_ReclaimUnit 0x414a80 (air row 16), from the resolver 0x43f0e0 (action
  12, 0x43f6aa; action 1, 0x43fa13); stage 0 refuses an airborne flyer or a
  cancapture type (0x489960); RepairUnit's rectangle (0x438ad0); a kind-5
  record of 0x438650's rate every 16 ticks within builddistance + the
  target's +0x184; the death pays (1 - remaining) x buildcostmetal
  (0x486c9e..0x486d1e).
- Mission dispatcher (0x43b7c0, retailDispatchMissions): code 3 sleeps
  30 + rand(15) (0x43b890) and code 9 sets mission flag 0x800000 and, alone,
  sleeps 30 + rand(30) (0x43b8e5..0x43b973). Its event 0x10000 test (0x43b840:
  TargetCleared on slots 0..2) is dead in TotalA.exe: the unit event word
  +0xba is 16 bits, the navigator posts only 0x20..0x200 into a mission's
  +0x4e (0x44ced0, nine callers), the dispatcher sets only bit 0 (0x43b7f9),
  and every other write masks it (0x438915, 0x4389b1, 0x438a8a, 0x438b4c,
  0x4110b1) or copies a mission record (0x43a64d). World posts none either.
- Resurrection follows TotalA.exe RESURRECT (0x404db0): any reclaimable feature
  (0x440043, flag 0x80) whose name up to its first '_' names a unit type
  (0x404f36 -> 0x488b10); timer ftol(buildtime x 0.3 / (workertime/30)); the
  unit comes back finished at 1 HP (0x405215) and the caster's REPAIRUNIT on it
  goes to the head of its queue (0x405243..0x40529f, 0x43acb0); a full unit
  cap retries in 300 ticks (0x405119).
- Projectiles: line-of-sight, selfprop/vlaunch and dropped shots follow
  TotalA.exe (spawners 0x49c9c0 / 0x49cc20 / 0x49dd60, motion 0x49b9ae;
  `sim/retailtashot.h`, `World::tickTaSelfProp`). The bomber's AIRSTRIKE run
  follows 0x411f50 (retailAirStrike).
- Shot timing and body test (2026-11-24). World's tick runs the projectile
  pass after the units, as TotalA.exe's 0x495490 does (0x4954ed units, whose
  0x48adda -> 0x49e1a0 fires; then 0x495513 -> 0x49b720 projectiles): every
  shot moves and is tested in its fire tick, against the bodies where the
  units' pass left them. The spawners set +0x42 to the fire tick and +0x46
  to now + lifetime (LOS / selfprop 0x49cb5f..0x49cb65, vlaunch
  0x49ccf6..0x49cd17, ballistic and dropped from the fire tick); burst clones
  join after the pass's count (0x49b720 reads it once) and move from the next
  tick. The ground bodies and the flyers (word +2, "Flyer cell grid"
  below) are met where the units' pass left them.
  Every shot kind tests a point with 0x49b090 (World::projectileCollision):
  off the map gone (0x49b0ac), the cell's body (word +0) when not the shot's
  owner's and the point is below its y + model height (0x49b1c7..0x49b211,
  no outline: the Kingdoms selection-quad test, projectilePointInUnit, is
  deleted), the cell's flyer (word +2) from its y + type +0x162 (0) to its
  y + model height inclusive (0x49b222..0x49b275), then features, water and
  ground. Evidence: ta_shot (a shell, a rocket and a bomb have moved one step
  when their fire tick ends; a tall 2x2 tower and a low 5x5 solar struck at
  their corner cells under their tops; an LLT laser and a rocket at a
  walking corak burst in it where it stands that tick), ta_beam,
  ta_ballistic, retailgap_weapons, scenery_damage; legion baselines retaken
  for air-stack-duel, air-stack-barracks and air-stack-barracks-5 (their
  fights land a tick sooner).
- Beams and the other line-of-sight shots (2026-11-24) fly as TotalA.exe's
  (rule 2 of 0x49b9ae; `World::tickTaLineOfSight`, `taLineOfSightStep`): the
  head moves one velocity step a tick until the expiry (range << 16) /
  weaponvelocity (0x49cb17), then the shot is gone without a burst
  (0x49bc8b); a beamweapon's tail starts at the muzzle (0x49c761) and moves
  from the second tick after the counter passes launch + `duration`
  (0x49bbe1..0x49bc07; most lasers' duration truncates to 0, so they fly as a
  two-step streak; the Zeus's 10 s keeps its bolt joined to the muzzle). Only
  the head is tested, once a tick (0x49bd86 -> 0x49b090): the enemy body
  owning its cell, when the point is below that body's y + model height
  (0x49b1c7..0x49b211, no outline test), a flyer there, or the ground bursts
  it (damage on contact, 0x499eb0); own bodies and anything below it pass. noexplode (the D-gun)
  deals its damage every tick it meets something and flies on (0x499ede).
  The client draws
  rendertype 0 as 0x49bf3a..0x49c097 does (color, and color2 a pixel off the
  major axis, through the guipal -> palette.pal map 0x4ac7d0) and rendertype
  7 as 0x49c48c's two jittered strands of 5 px steps (`client/tabeamdraw.h`,
  `GameView::drawTaLineShot`). Evidence: ta_beam, beam_fx (debug).
- Flyer cell grid (2026-11-24, revised in the close-out pass;
  World::stampAirOccupant, RetailAirOccupancy::taStamp / taUnstamp /
  restamp). TotalA.exe writes cell word +2 from the position setter
  0x48a9f0, which the mover's commit calls inside the unit's own update
  (0x43d6d0 -> 0x43da0e; the attached branch 0x43d775): when the footprint
  origin ((x - footx << 19) + 0x80000) >> 20 or the layer (+0x110 & 3, 2 =
  airborne; a layer change waits in mover +0x2e for the commit, 0x43d210 /
  0x48ab70) changes (0x48aa35..0x48aa56), 0x47d0e0 clears the recorded cells
  still holding the unit's index (0x47d23b..0x47d284; skipped after an
  off-map stamp, +0x82 = G+0x142b7) and 0x47cc30 stamps the new ones
  (0x47cf98..0x47d042): off the map nothing, an empty cell takes the unit,
  an occupied one keeps its holder, which is flagged overlapped (+0x110
  0x4000000) while the newcomer is flagged waiting (0x8000000); a remote
  holder (player +0x73 == 3, 0x47cfda..0x47cfe9) would give the cell up, but
  every owner is local to the lockstep simulation. The flags are read by the
  grid code itself: 0x47d0e0 drops the unit's waiting flag and, when it was
  overlapped, walks the sector buckets for every unit touching its old
  footprint (0x47e5c0, strict overlap 0x47e674..0x47e697) and restamps each
  (0x47ed30 -> 0x47c790): a waiting one drops its flag and stamps its
  footprint again, taking the cells left -- and, meeting its own cells too,
  flags itself again (0x47ca04: any nonzero cell). World stamps at the
  flight commit (tickFlightBody), a layer change (groundMove), a pad
  rider's and a passenger's attached commit, creation (0x48610f, 0x48630c;
  the grid is sized on first use) and death (0x48682d -> 0x47cbd0); debug
  builds check after every unit update that no other writer left a stamp
  stale (TA_VERIFY_AIR=1 aborts). The touching walk goes by sector column,
  row, then unit id (retail's in-bucket order is the bucket's link order,
  not kept). Kingdoms' overlap lists, insert / clear / remove passes and
  random owner are gone (retail_visual_test's fixtures replaced by TA
  ones). Evidence: retail_motion (overhead flyer), air_pad, air_traffic
  (counts waiting flyers), the debug verifier over the air / transport /
  pad tests. Legion baselines retaken for the air-stack fixtures.
- Combat sight test (2026-11-24; World::combatLineOfSight,
  NavGrid::obstacleLosBetween). The engine's 2D line test for line-of-fire
  weapons (an engine deviation: TotalA.exe admits a shot on range alone)
  takes only the obstacle overlay (buildings, blocking features, wrecks) as
  a wall, no longer the sight grid's terrain: a slope too steep to climb,
  a cliff face or deep water is a movement limit, and terrain that does stop
  a shot is found by its impacts (noteShotImpact / repositionForShot, which
  test the 3D chord). TotalA.exe's Attack_Chase (0x4034a0) holds and fires
  once 0x49abb0 says the target is in range (stage 1, 0x4035d0..0x40360b);
  World's sight test had kept a ground unit with a laser in range of a
  target on a plateau walking at the foot of the slope, never firing. That
  was watch_end's all-AI stall: after the shot-pass change its stress game
  ended with ~73 Core units below Arm's last units on the Ashap plateau,
  299 of 338 in-range samples of the line-of-fire ones refused for no line
  of sight; it is decided now (tick 49687). Evidence: blocked_shot
  (plateau: a Can stops at its range below a 50-high step and hits the
  Peewee above it within 15 s), naval_combat (a ship behind raised land puts
  three shots on it, which write the target off), watch_end; legion
  baselines retaken for attackring-river-64 (the bank strip fires across the
  river: damage was 0; fewer ever reach the ring, licensed).
- Navigator failure on an unreachable circle (2026-11-24, retailtransport.h,
  World::deliverSearchRoute / tickNavigationMovement): GROUND_PICKUP's
  radius-0 circle on a standing passenger (0x40686f -> 0x438930) and
  GROUND_UNLOAD's drop-point circle (0x406a5e) wait on the navigator only
  (0xe8, no timer); the stand-in 60-tick wake (flag 0x80000000) is gone. The
  route to the nearest cell is walked, the navigator asks again when it has
  fewer than two points (0x44f1a0) through wantsPath's 60-tick gate
  (0x44f260), the tracer finds no closer cell (0x40e630: r >= h0), the
  deliver posts the failure 0x40 for an unsatisfied goal (0x44f080; World's
  0x200) and the mission calls again. What had stopped it: the old arrival
  radius stopped a load leg 16..32 px short with no event (a leg the
  navigator drives now ends only on its controller), the re-ask skipped an
  unload-approach leg, and terrain-only harnesses refused cell entry on a
  non-square footprint's bounding square while the search planned on the
  rectangle (0x47db70 tests the rectangle). Evidence: transport (the circle
  wakes on the failure, no timer), transport_roster (its coast explored:
  unexplored cells read clear, D7), transport_post_unload,
  transport_map_roundtrip, legion_transport.
- The navigator's 0x800000 reader (2026-11-24, retailProvisionalRoute):
  setGoal installs the provisional route [unit, target] only when the head
  mission lacks 0x800000 (0x44f3e9..0x44f3f2), the flag a return 9 leaves
  (0x43b8e5). SUPPRESS's approach reads SUPPRESS's mission (its circle,
  0x40392e), the transport approaches their own. Evidence: suppress (a
  flagged SUPPRESS waits for the search, an unflagged one starts at once),
  retail_mission.
- The second mission list (2026-11-24, retailDispatchSecondList): 0x43bad0,
  after the main dispatcher in the unit update (0x48af98 -> 0x48af9e), the
  timer alone wakes a mission (no events), a sleeping one is passed over,
  the walk restarts from the head after each run, 6/7 end it, the rest
  remove (jump table 0x43bc60). Its rows are the common table's 9 and 10
  (flag 0x40000; 0x43ac60 links by it): World's self-destruct countdown
  (0x402010) runs as that list's mission, after the main dispatch, not
  before the unit's orders. Evidence: retail_mission (the walk), kill_credit,
  building_death.
- RepairPatrol's look (2026-11-24): a canreclamate builder's ground patrol is
  RepairPatrol (0x43f3b9..0x43f41d, retailGroundRepairPatrol): stage 0's
  return waypoint (0x43a020), stage 1 moves on at a navigator event (6,
  0x4059ac), else re-installs a radius-16 circle on the waypoint (0x4059c5),
  sleeps 60 (0x4059cf) and looks for work (groundPatrolLook): 6 for a repair,
  3 for a job ahead, a reclaim clearing the wait word first (0x405c13).
  VTOL_RepairPatrol's look (flyingPatrolLook) runs at its stage-1 wake
  (sleep 45, 0x415386) the same way (0x415564, 0x415603, 0x415790). The
  separate timers are gone. Evidence: reclaim (the look at the start and at
  the next 60-tick wake), flyer_combat.
- Flyer take-offs (audited 2026-11-24): VTOL_RepairUnit 0x414fe1,
  VTOL_Reclaim 0x41485e, AirToAir 0x4133fa, VTOL_SeekAttack 0x4107c6 and
  AirStrike 0x41215c take off through flyerTakeOff (0x43d210(2), the climb
  controller at cruisealt / 2, 0x44e2d0 / 0x44e6c0); AirToAir's one-tick
  sleep (0x413444) lets its stage 1 head off while it climbs. AIRSTRIKE's
  stage-0 wait (0x4121a3) and stage-6 pad detour (0x4125c2..0x4126b4) and
  LandIfCan's off-map return (0x40f2e3) are in retailAirStrike /
  retailflight.h. Evidence: air_pad (each take-off).
- A flyer's attack at a point (2026-11-24): the resolver's point branch
  (0x43f1b7..0x43f302) gives AIRSTRIKE for a dropped slot-0 weapon, else
  AIRTOGROUND, a hover gunship too (hoverattack is read only with a target,
  0x43f2fa); the engine's hover at a point is gone. AirToGroundHover's
  two-miss branch waits on 0x110e8 (0x413996), its 0x1000 the refused aim
  (World's 0x100000). Evidence: suppress, mission_orders, retail_mission.
- The hover gunship's jink (2026-11-26, a "Brawler strafes" report):
  AirToGroundHover's stage 3 wakes only on the target controller's arrival
  (0x20 from the navigator 0x490690 while 0x44e5b0 has the flyer within 16
  px, 0x44e730(0x10); the controller is kept, 0x44e3a0) and puts the next
  hold 45 degrees the other way round the bearing it then has, so the holds
  alternate between two points about 188 px apart for the Brawler and it runs
  back and forth between them, nose on the target (0x44e530), about 76 ticks
  a leg. The whole loop (mission 0x413470, controller 0x44e330 and its
  vtable 0x4fd3b8, the flyer navigator 0x4fd9b0 / 0x4fd9e0 -> 0x490690 /
  0x490650, the VTOL mover 0x43d290, attitude 0x43d0d0) replayed on
  TotalA.exe under unicorn (tools/re/airhover_emu.py) matches World tick for
  tick, bit for bit, over 1299 ticks and 17 holds. Three differences found on
  the way are fixed: the mover's distance and approach factor are 53-bit, not
  floats (0x43d51b..0x43d5bc), its X correction goes through a float as the
  Z one does (0x43d5fe), and the retention is an integer division
  (0x43d326); the attitude's denominator is the map's gravity (game +0x14263,
  0x43d186), not 8155; a flyer's bankscale defaults to 1.0 (0x42c186; Core
  Shadow, Hurricane, the seaplane fighters). Not fixed: World gives every
  unit its own maximum speed (individualSpeed, 0.9..1.1 x maxvelocity, a
  gameRand(201) at birth: Kingdoms' 0x512430); TotalA.exe's movers read the
  type's +0x192 (0x43d301, 0x43cc76) and it has no such draw, so a TA unit's
  speed is its type's. Evidence: flyer_combat ("hover jink", "attitude").
- The hit response's tests (2026-11-24, World::taWeaponReach,
  taHitResponse, slotHitResponse): 0x49abb0 line by line (waterweapon:
  floater / hover against the sea; else the shooter's and target's tops,
  toairweapon on a flying target, a ballistic arc via 0x49a890; then the
  range from the squares' high dwords); part (a) tests nochasecategory
  (+0x23d) and slot 0's badtargetcategory (+0x231) and 0x49abb0 (no leash
  reach); part (b) 0x4070f2..0x4071aa. The weapon path responds before the
  HP drop (0x489da2 before 0x489eb5). Evidence: fire_sweep retaliation
  (range, categories, waterweapon, a lethal hit answered).

## Open

Classes: (a) Kingdoms gameplay still running in a TA game; (b) a retail detail
approximated (marked "cosmetic" when it changes no simulation state); (c) a
test or fixture note; (d) Kingdoms code still compiled but unreachable from TA
data (cleanup, no gameplay).

None left: see "Resolved (close-final pass, 2026-11-25)".

## Resolved (2026-11-24 audit)

- corbats at 1110 px: not the shared-aim signal (its aims use signals 2 and 4).
  Its cannon (cor_bats, 350 px/s) has no arc past ~1094 px on level ground at
  gravity 112, so the range gate 0x49aa80 (ballistic -> 0x49a890 = 0x8000)
  refuses it: retail behaviour.
- Legion-mode air attacks (air-stack-barracks / -5): waiting_no_progress
  135 / 225 is the landed Drakes' (armfig) take-off climb, not a Legion
  conflict. AirToGround's stage 0 (0x4128b5 -> 0x43d210(2)) climbs over the
  spot to cruisealt / 2 before stage 1 moves off, so each Drake stands at its
  spawn x/z from the order (tick 2) to tick 57-58 (dump: every still run of
  the five is 0..57), i.e. 45 unit-ticks counted as waiting (stillRun 10..150)
  x 3 / x 5. Retail and Legion modes give identical keys and hashes (flyers do
  not use Legion's ground mover or stacking), and VTOL_Move's identical
  take-off already shows in air-stack-move (498). The movement keys
  (sideways, backward, back, reversals) are the run and the 90-degree turn
  passing over the target.
- The AI's group orders (0x480460) give every member the same point: the
  retail brain issues one Move / Patrol / Attack per unit to the group's
  point (ai/taretail.cpp), with no spread shape.
- Stale entries removed: the nanoframe outlines (client/nanoraster.h
  rasterises per pixel), the result plate's Kills / Losses (countTaDeath
  follows 0x486892), the under-attack speech line and options (ported, see
  "Closed in the final pass").

## Resolved (close-out pass, 2026-11-24)

- Flyer cell grid: stamped at the mover's commit, with TA's overlap flags
  and hand-over (see Ported, "Flyer cell grid").
- Fire gate's out-of-range bit (unit word +0xba 0x1000, World 0x100000):
  World::noteSlotOutOfRange raises it for a loaded slot whose range gate
  refuses (0x49e3ae, 0x49e3cf -> 0x49e53a) -- the fire path's surfaced / arc
  tests, the callers' horizontal test (tickSlotWeapons,
  tickAttackWalkWeapons, tickCombat for the slots the attack aimed) -- and
  for a turret aim with no solution (0x49d65b..0x49d664); setSlotTarget /
  setSlotPoint clear it (0x48a060 / 0x48a0a0, & 0x83ff). Its readers are
  the mission dispatcher's wait masks (0x43b7fe: unit +0xba | mission
  +0x4e): Suppress (0x1c00) and AirToGroundHover (0x110e8, 0x413996; World's
  hover handler must add 0x100000 to its mask to wake on it).
- 0x49b090's interceptor test: within reach of the shot it chases (+0x56,
  weapon word +0xd6) the shot bursts (0x49b1a9 -> 0x499eb0) and the body
  tests still run (0x49b1ae): ProjectileCollisionResult::intercepted beside
  the body struck (ta_shot_test). Shots are handed targets now (see Ported,
  "Stockpiles and interceptors").
- Kingdoms projectile kinds: no TA weapon reaches them -- every weapon some
  unit fires is claimed by a TA spawner (scan of every weapons/*.tdf in the
  GOG install: lineofsight / selfprop -> 0x49c9c0, turret ballistic ->
  0x49cde0, dropped -> 0x49dd60); the Core Contingency mines' ARMMINE* /
  CORMINE* records (ballistic, no turret, no aim handler: 0x49e010 gives
  them none) are only their units' explodeas / selfdestructas, no unit
  fires them through 0x49e1a0. Removed: flame streams, the straight /
  lightning / status shots and their launch delays (start + 1, nimbustime),
  the non-selfprop guided launch and pass, Weapon::losStatus,
  statusShotRefused, Weapon::nimbus / nimbusTicks, UnitType::hasNimbusArt,
  the hweffect lightning, gaf/nimbus.h and the gameplay hash's nimbus and
  storm-timing parts (mod_packs now uses feature burn timing). A TA weapon
  no spawner takes (a turret neither lineofsight, selfprop nor ballistic,
  0x49d74b..0x49d783) fires and pays nothing (0x49e441); the remaining
  2D / instant paths are the synthetic test armies' (taAim None).
- Transports: VTOL_PICKUP attaches at the QueryTransport piece (mission
  +0x36, 0x4114a0..0x4114a6) and the passenger rides it (attached branch
  0x43d6d0 -> 0x43e060, cargoAttachPoint).
- Death accounting, network only: proved without effect in lockstep. The
  remote-owner branch of 0x486f10 (0x486f7e: owner record +0x73 not 1 / 2 ->
  0x49b000(unit, 1), +0x110 |= 0x4000, 0x4864b0(unit, 3)) is the proxy path
  of retail's per-owner simulation: the owner's machine runs the 30000
  kind-3 record (0x486f94) and its death packets drive the proxies. Every
  lockstep peer runs every unit as its owner does, so the local branch on
  all peers is the deterministic equivalent (commanderSweep). The kind-3
  loss guard (0x4869f5..0x486a31: the local player's +0x1c8c[owner] byte)
  is set only when a remote player's final statistics packet arrives
  (0x457540 / 0x45768a, packet 0x29); a lockstep game exchanges no such
  packet, so the byte stays 0 and every peer counts the loss; it only
  touches the statistics word +0xfe, never a kill or veterancy.
- The pad list's rand(30) (0x40b301 -> 0x4b6c30, the global stream
  [0x51fc88] the sim also draws from): retail draws it on the host that runs
  the AI, interleaved with that host's own simulation. Here the AI runs on
  the server only (server/roomtick.cpp: Controller::tick with a const World,
  its orders sent as commands); a draw from the sim's stream there would
  advance it on the server alone and desync every client. So it stays on
  the AI's own deterministic stream (TaRetailBrain::random,
  docs/retail-ai.md "RNG in lockstep"): the retail interleaving cannot be
  reproduced in lockstep.
- Kingdoms code removed: the line-of-sight status branch and nimbus (above);
  RetailAirOccupancy's Kingdoms passes and Unit::airOccupant's overlap lists
  (retail_visual_test's fixtures replaced by TA ones); Unit::weaponSlot (a
  pad, reads are slot 0); the group records and checks (World::retailGroupOf,
  retailAttackOutOfSlot, the Move_Ground / VTOL_Move / guard / standby group
  checks, AirAttackGroup's formation push, pushGuardFormation,
  flightFormation, retailgroup.h's record helpers -- Legion keeps
  legionFormationGroup, legionStandbyCheck and the formation numbering);
  the client's Kingdoms build-sparkle art names; unbuilt nimbus_test and
  effect_inventory.

## Resolved (mana pool and client pass, 2026-11-25)

- The engine's single-resource pool is gone: Player::mana / income / storage /
  manaCapacity / manaMult / constructionShare / displayResources /
  manaShareMask, UnitType::income / storage / buildCost, the accrual and the
  allied overflow sharing, creditCreationStorage, RetailConstructionResources
  and with it Kingdoms' replayed construction (Unit::retailSite / retailBuild,
  now pads; tickRetailConstruction, tickRetailGetBuilt, initializeRetailSite,
  completeRetailConstruction), the replayed Classic AI's World side
  (Player::retailAi / buildCache, tickRetailAiBase / Strike; the build-cache
  priority refresh; the bookkeeping clock keeps its rand(30) draw), the
  allocation-paced corpse revive (unreachable: reviveKind is 1 or 0), the
  unused workProduction, and the client's mana readouts (the legacy top-left
  bar, the MANA panel, the mana bulb). TA's metal / energy books
  (sim/taeconomy) are the only economy. stateHash folds, where the pool's
  double went, the value it held at a tick's end (a TA player's stored metal,
  which the pool mirrored, else 100), so the hashes of TA games are unchanged.
  MatchSlot::manaMult is incomeMult (PlayerBooks::mult).
- Auto-share (TotalA.exe 0x457d30, after the wind 0x49563a, every 60 ticks;
  World::taShare): a human player with ShareMetal / ShareEnergy on (info +0x97
  bits 2 / 4, toggled at 0x418d04 / 0x418dc4) above its threshold (+0xe4 /
  +0xe8; SetShareMetal / SetShareEnergy store min(N, cap), 0x419340 /
  0x419400) gives the last allied human by index storing less
  min((stored - threshold) x 1/3 (metal, 0x4fd4b8) or 1/2 (energy,
  0x4fd4bc), their room) through the manual give (0x464c60 / 0x464b30): paid
  at once, credited to the receiver's own accumulator. Cmd::ShareMana is
  Cmd::ShareResources (same number: targetId econ::M / E, queue bit 0 on,
  bit 1 also the threshold); the diplomacy menu's SHARE MANA column is your
  row's SHARE M / E switches. Evidence: unit_gift (the switch's wire round
  trip and hash, the last poorer allied human, the room cap, a third / a half
  above the threshold, enemies and computers skipped), map_transfer (server
  stamped, referee and spectator lockstep).
- ATM is TotalA.exe's (0x4170c0): stored energy and metal += 1000 (-(-1000.0f),
  0x4fcc7c), capped at the next settle. MANAME, Kingdoms', is retired
  (PowerCode::RetiredManaMe, never parsed, refused by the server and the sim).
  Evidence: power_codes.
- Map scenario resource conditions 24 / 25 read TA's books: the one scenario
  "resources" figure is metal and energy alike (as actions 16..20 write it), so
  "less than v" holds when either store is under v and "greater than v" when
  both are over it. TA's own campaigns have no resource condition
  (docs/retail-campaign.md). Evidence: scenario_resources.
- Site decay is TotalA.exe's GetBuilt (0x402da0): sleeps 300 / 30, then on a
  timer wake with no work 0x41bcd0(site, 11) and a sleep of 11 (was Kingdoms'
  sleep of 1); the step 0x41ba60 with amount -(buildtime x 11) /
  buildcostenergy takes 11 / buildcostenergy of the build, the HP word the
  matching points, and refunds buildcostmetal x the step as the SITE's metal
  production (x0.5 / x0.7 easy / medium computer, 0x4fcc98 / 0x4fcc90), no
  energy; the site dies (kind 9) once nothing is left, after its last refund.
  Kingdoms' 429d70 (0.5 / buildtime a tick, refund into the pool, none on the
  last step) is gone. Evidence: site_decay (new), queue_modifiers,
  structure_combat_site.
- COB GET is one routine for both hosts (sim/retailscriptget.h, TotalA.exe
  0x480770, table 0x480ac4): the display VM answers from the sim's words in the
  snapshot (World::scriptGetWords: ACTIVATION / INBUILDSTANCE / BUSY / YARD /
  BUGGER_OFF from the script, the standing orders, HEALTH, BUILD_PERCENT_LEFT
  from the remaining work 0x480a44), UNIT_XZ / Y / HEIGHT from the argument's
  unit, PIECE_XZ / Y from its own VM's pieces posed as 0x43e060 does,
  GROUND_HEIGHT from the map. The sim's GET 17 reads TA's remaining work
  (was 1 for any unfinished TA site). Evidence: ta_get_range.
- Unit speech: the sim posts TotalA.exe's 0x47f780 requests
  (World::unitSpeech); the client keeps its local player's, through the speech
  queue and the event table 0x5086dc (client/unitspeech.h: priority, cooldown,
  slot, line). RECLAIMUNIT: "Reclamation failed" / "That unit cannot be
  reclaimed" (event 7, 0x404791..0x4047e6, 0x414d61 / 0x414d89) and the work
  event 11 "working" (0x4048be, 0x414d20). The status line is TotalA.exe's
  mission status text (table 0x4fc490..: "Reclaiming", "Nanolathing", "Under
  construction", "Being transported", "Resurrecting", ...; client/unitstatus.h),
  not Kingdoms' unitmissions.tdf labels. The armed CLEAR cursor over a
  raisable feature is Reclaim, as retail's. Evidence: unit_status,
  click_rules.
- Client Kingdoms names and art: the old HUD's Kingdoms .gui command panel,
  info bar and order column (guis/<side>ingame.gui, anims/<side>ingame.gaf,
  actionbuttons / igcommonbuttons -- none in TA's data), the per-side art
  swap, the generated maps' Kingdoms shoreline waves (TA ships no wave
  feature), the lobby preview's Kingdoms TNT branches and kingdom palettes,
  the "aramon" feature-world defaults; Monarch names are Commander
  (CommanderAlert, SelectCommander, startAtCommander; the saved hotkey keeps
  "select.monarch"), and the user-facing Kingdoms text (data folder help,
  sound help). Retained: KINGDOMS.icd citations in comments, and the
  commander-expendable option's saved names (the settings key and room-script
  rule "monarchExpendable"); its C++ identifiers are commanderExpendable and
  its dev variable TA_COMMANDER_EXPENDABLE.
- tdf orderedChildren lists a duplicate section where it stood (it listed
  the first definition's slot with the later one's body).
- Unbuilt tools/ sources: ported and registered -- site_decay (rewritten for
  TA's decay), hp_overflow, scenario_actions, scenario_info,
  scenario_outcome, scenario_selectors, scenario_placement (TA copyright line
  in their FBIs), tdf_limits (TA's first-definition and value rules);
  deleted (Kingdoms fixtures or Kingdoms rules: mana pool, unit mana / xp,
  canbuild/ build trees, buildtime / workertime timing, multiplier damage,
  the lightning quad, the retail replay probe) -- production_test,
  ai_economy_test, owner_change_test, campaign_conditions_test,
  scenario_test, retail_replay_probe, retail_visual_test,
  crusades_damage_test, stuckrepro, cartographer_validation_test,
  duration_test, helpbuild_test, factory_death_test, command_validation_test,
  scenario_restrictions_test, cartographer_aiprofile_test, match_codec_test
  (its pinned bytes predate the current codec); retail_construction_test
  (built; Kingdoms' construction object) deleted with
  RetailConstructionResources; retail_ai_test keeps its map-boundary,
  mobile-placement and patrol-point probe modes (its Kingdoms planner modes and
  self-test went with sim/retailai.h), its World checks went with Player::retailAi. Of the nine first left unbuilt:
  built again -- acme_test_driver (docs/public-server.md), featburn_bench and
  legion_staticsync_bench (their scripts; TA map defaults); ported and
  registered -- replay_writer (found the ".takrep"-length cut in the
  recovered name), cartographer_document (TA's ten starts and rule banks;
  found the ';' lost from .ota text), cartographer_playtest (a map with its
  own tiles), music_decode (music/16.mp3); deleted -- footprobe (a throwaway
  on Kingdoms maps), retail_cost_test (its oracle script is gone) and
  featburn_build_base.sh (linked the old libtak-* names). Three more had
  lost their targets in the same prune: scn_truth is built again;
  aura_bench (World::tickAuras is gone) and viewcount_bench (it no longer
  compiled: RetailSightRows is gone) are deleted. Every tools/*.cpp now has
  a target except tools/re/path_engine_cmp.cpp, which is compiled by hand
  (docs/retail-pathfinding.md).

## Resolved (close-final pass, 2026-11-25)

- Fire gate to the SweetSpot: the weapon update runs the whole range gate
  0x49aa80 at 0x49e3c8 (World::taRangeGate): the horizontal range from the
  shooter's origin to the slot's target point (a unit's SweetSpot, 0x48a1e0
  -> 0x43e3c0 -> 0x43e0b0's bounds centre, or its led point), the surfaced
  and the arc tests. Why the first attempt left units standing: Attack_Chase
  tests the target's ORIGIN (0x49abb0 at 0x4035d6 / 0x4037d7), but it does
  not stop on that test -- stage 2 paths into the circle of the slot's range
  round the target (0x438930, substate 0) and stage 3 re-tests only every 30
  ticks without stopping the walk (0x4037fd), so retail ends inside the
  range -- whereas World stops the walker the tick the origin test passes,
  where a SweetSpot past the origin keeps the gate shut for good. An attack
  free to move now keeps closing until its target point passes the gate too
  (tickCombat, sweetShort). Evidence: sweetspot_gate (six walker / target
  pairs from out of range: all fire, every shot's target point within
  range); air-stack-barracks-5's hashes retaken (a Drake's run refuses a
  shot whose target point is out of range).
- Non-turret LOS / selfprop weapons (0x49d9c0): the world heading (0x49da11)
  and the line-of-sight pitch (0x49da4d) from the QueryX point are tested by
  0x49d880 against the body's heading +0x66 and pitch +0x68 (World's
  groundPitch); a ballistic or selfprop weapon of that class takes the LOS
  pitch too. (docs/retail-weapon-scripts.md 7.8.)
- The cruise branch of 0x49b3e0 is tested: armsilo's nuclear_missile
  (cruise=1) turns over above the cruise height after its vertical launch,
  glides for its target at 700 px (+0x16 = 0x2bc) while more than 1024 px
  out (never climbing, never below 700), dives inside 1024 px for the ground
  at the target point and bursts within its area of it (stockpile). The port
  needed no change.
- Lightning strands (rendertype 7): TotalA.exe's CRT stream 0x4e4870 is
  seeded with the clock at start (srand(time(0)), 0x49e8b2..0x49e8bb and
  0x4971a5..0x4971ae) and shared by 61 call sites; the client keeps one such
  stream (GameView::crtRand_, seeded from time(nullptr)) advanced by every
  strand draw, frame after frame (was: reseeded per frame from the frame,
  the shooter and the launch). Drawing only, it never reaches the lockstep
  sim; the interleaving with retail's other CRT callers is not observable
  under a clock seed.
- D-gun pose (rendertype 3, 0x49c1f2..0x49c263): the model is drawn by
  0x46bae0(surface, &position, weapon model +0x74, &local 0x38). Traced:
  nothing in 0x49be60 writes locals 0x38..0x3d (rendertype 1 builds its
  pose at local 0x30 from the shot's +0x34 / +0x36 / +0x38 plus 0x8000;
  0x4b8500 and 0x46bae0 clean their own arguments, so the pointer is the
  frame's local), so retail's D-gun pose is whatever the stack held: there
  is no retail value to port. The client keeps drawing the model through
  the generic model path, oriented along its flight.
- The acos quirk (a target below a ballistic weapon at short range is aimed
  with acos's unsigned angle, 0x49a9ce: the shell goes up and long) is
  retail behaviour, ported.
- ARMORED: SET 20 (0x480be3 -> 0x48b090(2, value); no call-in for that bit)
  is stored (UnitScript::armored, hashed while set) and GET 20 answers it
  (0x480aa9; sim host and the display VM through retailscriptget.h). Its
  effect: 0x489bb0 scales a hit or record under 30000 by the type's
  damagemodifier when +0x10e & 2 (0x489bcd..0x489bf1) -- the ARMORED bit, not
  the activation (World applied Kingdoms' 51a16e rule, activated units);
  so the Toaster (cortoast, 0.15) takes 15% while closed. SET 1 ACTIVATION
  (0x480b49 -> 0x48b090(1)) now switches the script and starts Activate /
  Deactivate on a change (armsolar's HitByWeapon closes and reopens it).
  Evidence: armored (new), kill_credit, scenario_actions.
- A passenger re-picked before its BeCarried wake: 0x4384a0 keeps the old
  BeCarried (flag 4) and pushes a new one in front, whose schedule runs from
  its first dispatch aboard (attachCargo resets Unit::beCarriedWake; after
  the next drop the old one retires at once, 0x402fce). Evidence: transport
  roster "re-picked".
- The boom race (an unload given while TransportPickup still swings the
  boom races it for the same pieces) is retail behaviour.
- The watch / spectator harness checks were already on TA units (d1e1577);
  the render study's churn now spawns armpw / corak / armrock / corstorm
  (was Kingdoms' roster), and a stale Kingdoms capacity note went.
- The script-less carrier stand-in is gone: TotalA.exe has no unit without
  a script, so GROUND_PICKUP / GROUND_UNLOAD only call TransportPickup /
  TransportDrop (0x40680f, 0x4069bf) and World now does the same (removed:
  the fifteen-tick BUSY, the BoomCalc reach test in the sim, the hull-point
  drop, retailSurfaceUnloadTransfer / retailHullPoint /
  World::scriptedTransport). The engine-built fixture carriers carry a real
  script (tools/test_carrier_script.h: armtship's BoomCalc reach, BUSY,
  ATTACH_UNIT, the boom turned and run out to the point and DROP_UNIT on a
  link piece). Legion classifies an unload approach that a TransportDrop
  call has folded its unload into as the Unload mission still.
- A hover pinned by a cliff with its crane astern: traced as retail. The
  first TransportDrop is out of reach, so 0x406a23..0x406a5e installs the
  drop-point circle of ftol(1.5 x footprintz x 16) = 96 px (armthovr); the
  hover comes to rest against the cliff inside it (61.6 px from the point),
  the navigator arrives, BoomCalc's 87.5 px boom does not reach; after the
  third call 0x406a13 returns 9 and, with no next order, the dispatcher
  calls again every 30 + rand(30) ticks with the count kept (0x43b8e5..
  0x43b973) without a new circle -- retail stands too. Evidence: transport
  roster "hover unload against a cliff".

## Resolved (ten players, 2026-11-26)

- Player limit 8 -> 10, as retail: TotalA.exe's game struct holds ten 0x14b-byte
  player records at game+0x1b63 (index math 0x4473b1..0x4473c3; the loop at
  0x445799..0x4457ae steps to +0x2851 = 10 x 0x14b past the first); 98 maps of
  the installed data define StartPos1..StartPos10 and textures/logos.gaf has ten
  colour frames. `sim::kMaxPlayers` and `net::kMaxSlots` are 10 (static_assert
  in net/matchconfig.cpp); random maps take 2..10 players (`mapgen::kMaxPlayers`).
- The map scenario's neutral owner is one named id, `sim::kNeutralPlayer` = 10
  (`crt::kNeutralOwner`), no longer the literal 8. It keeps colour slot 9, which
  a tenth player may also wear (retail has no neutral owner in skirmish).
- .crt 3.0: owners 0..9, neutral 10, banks 0 = All Players, 1..10 = players,
  11 = neutral. `crt::parse` renumbers a 1.0 / 2.0 file (owner 8 -> 10, banks
  from 9 on up two), `crt::write` renumbers back for those versions (byte-exact
  round trip) unless the model needs the new numbering; Cartographer saves 3.0.
  Its rule-name sidecar is version 2 (version 1 banks renumber the same way).
- Protocol 343: RoomState and the replay header carry ten slots; Chat and VoiceUp
  recipients are u16 (`net::SlotMask`, `kEverySlot` = 0xffff).
- The retail path scheduler's record table (`RetailSearchScheduler::playerCount`)
  is retail's ten plus one for the neutral owner; that record is empty outside
  map scenarios and an empty record is skipped, so the walk is retail's.
- Client: the battle room's slot rows are 24 px (ten rows above the rules on the
  540-high canvas), the diplomacy panel shrinks to fit eleven rows, the skirmish
  front end's ally groups take their first member's slot as the team (the old
  `10 + group` folded onto other seats' teams under `team % kMaxSlots`).
- Load screen: TA's own (retail-gui.md "Loading screen": loadgame2bg.pcx, six part
  bars in hattfont12 with the light-table flash, map line, network player strip fed
  by Msg::LoadProgress, retail's packet 0x2a). A client's own load blocks its poll,
  so peers' cells move only between its parts and after; the 3D Data and Explosions
  parts fill at the end, as their art loads on first use.

## Resolved (Kingdoms leftovers in sim / ai / campaign / cob, 2026-11-30)

Dead code only: every item was unreachable on TA data, and the fixed-seed
skirmish hash and the mission hashes (`missiontool <install> <mission> 120`) are
what they were before. No `kNetVersion` bump.

- `setupMission` is TA's loader alone (`maps/<missionfile>.ota`); the Kingdoms
  `missions/<stem>.tnt/.ota/.cob` branch is gone, with `forcedOutcomeMission`'s
  and the client's `missions/` lookups. `missiontool` loads a TA mission and
  prints its standing and state hash.
- `MissionScript(header, registry)` is the placed units' InitialMission queues
  and the `.ota` conditions under TA's rules. Its god-script half is gone: the
  cob VM and hooks, the MAP_COMMAND verbs, GET handlers, trigger regions, the
  non-TA condition branches. `foldHash` still mixes the regions' 112 zero words
  (see below).
- `cob`: START_CALL_V, GET_Q1 / GET_Q0, ENGINE_CMD1 / ENGINE_CMD2 and MAP_COMMAND
  left the op table and the display VM (none occurs in the install's 841 cobs).
  The 0x10035000..0x1003B000 numbering is marked unverified for TotalA.exe.
- `cob::Vm` (the display VM) is the retail interpreter alone
  (`cob/retailstate.h`, the one the sim runs): its own float interpreter
  (`Vm::run`, with its threads, statics and `std::mt19937`) is gone, and with it
  `enableRetailAnimation()` and the constructor's `deterministicRand`. The game's
  units, the model viewer and the Cartographer preview were on the retail
  interpreter already; only tests still ran the float loop, and those keep
  their retail side.
- `ai`: `Controller` takes no `Profile`; `loadProfile`, `paramsFor`, `DiffParams`
  and the server's `ai/taengine.txt` load are gone. `sim/retailai.h` (Kingdoms'
  planner templates) is gone, and `classicUnitSpelling` (araseige).
- `sim`: the city gates (`gate=`), Standby_Wander, `fireatwillrandom`,
  `totalallowed` and `builderlimited` are gone: no TA FBI has the keys and
  TotalA.exe has none of the strings.
- `campaign`: the chapter titles of `translate/*.tdf`, the Book of Darien / Iron
  Plague ordering, the ipalt alternate ending and `loadObjectives` are gone.
- Names: the scenario summary says COMMANDERS; `commanderExpendable`,
  `hadCommander_`, `placeCommander`, `buildHover*` replace the Monarch / conjure
  names. Saved names keep their spelling: the settings key and room-script rule
  `monarchExpendable`, the hotkey `select.monarch`. (The dev variable is
  `TA_COMMANDER_EXPENDABLE`.)

Left for a deliberate protocol break (they pin the hash's shape, the wire
numbering or the Unit / Order layout, and `tools/navigation_checkpoints.json`
stores state hashes): the constant folds in `World::stateHash` (the old rank,
the Remote Effect count, the statue override) and `MissionScript::foldHash`'s
region words, `scoreAutomaticDisabled_` (only `World::setScriptScore` sets it,
and no script calls that now), `PowerCode` 2, `Cmd::SetWeapon` and
`Cmd::RetiredAreaBuild`, and the `pad*_` fields.

The rest of the engine-AI profile layer went in a second step (protocol 384):
`src/ai/builtinprofile.{h,cpp}` (`ai::Profile`, `builtinProfile`,
`levelProfile*`, `applyProfileText`, `engineProfileText`), the Cartographer's TA
ENGINE AI tab with its second file grammar and PREVIEW LEVEL, and
`ai/taengine.txt` in map packages. The AI Profiles window edits the one profile
every level plays, the map's `ai/<aiprofile>.txt` (`ai/classicprofile.h`). A map
or pack that already has an `ai/taengine.txt` keeps the file; nothing reads it
and a map package no longer sends it (a map with one packs to a different
digest than before, which is what the bump is for). That holds for a map
downloaded by an older build too: its `MapCache/<digest>.kmp` still has the
file and `maps::build` leaves it out when the map is picked from the list
(the `<digest>.tamap` beside it no longer decodes and `loadCache` drops it).
The skirmish hash did not move.

Removed afterwards, with no producer or reader left: the client's in-mission
objectives panel (`missionObjectives_`, the O key), `World::requestShake` with
the client's `shakeReq` copy (the ScreenShake verb was its only caller), and
`MissionSetup::playerDefs`. None was hashed or on the wire.

## Resolved (Kingdoms leftovers in the client, 2026-11-30)

Client, `src/gui` and `src/video` only. The fixed-seed skirmish hash is what it was
before (two commits drop loader-only `UnitType` fields; neither is hashed). No
`kNetVersion` bump.

Two were bugs a player could see:

- **HUD text.** `GameView` gated its text on four Kingdoms GAF fonts TA does not
  ship, so PAUSED, VICTORY / DEFEAT / TEAM N WINS, every notice, the NETWORK and
  BEHIND BY banners and the self-destruct countdown never drew. They draw in the UI
  face (`blockText` -> `ta::uiText`) now. `TA_SHOT_HUDTEXT=[p][v|d]` puts them up
  for a `--shot`.
- **`src/gui/gui.cpp`.** The Kingdoms token-stream `.gui` parser threw on every TA
  `.gui` and its callers fell back silently. It is gone; `src/gui/tagui` +
  `client/taguiview` is the only `.gui` loader.

Removed with them, all unreachable on TA data:

- `CampaignScreen`'s Book of Days picker (TA's any-mission picker is the screen).
- `MainMenu`'s three-door title screen, its hover hotspots (`dooranimation.h`), the
  Ctrl motto and its embedded Cinzel font. The menu is the engine's screens over
  TA's backdrop; when its last screen closes it returns to TA's title screen.
- The Kingdoms F1 Unit Info dialog. `Act::UnitInfo` now opens TA's own UNITINFOx.GUI
  (docs/retail-gui.md §3.2, below under "Known deviations").
- `ResultScreen`'s `victory<side>.gui` / `defeat.gui` plates and fonts; the
  briefing overlay's fonts; the GAF `Font` class (`client/font.h`) once nothing
  loaded one.
- The blood system (QueryBlood, flesh spray, stains) and the procedural particle
  list only it fed; `UnitType::blood` / `bloodColors`.
- Damage flames (`gamedata/damageflames`), the transport swirl (mindspin /
  transportfx), the FBI `ghost` material, and the probes for `palettes/cursors.pcx`,
  `palettes/fx.pcx`, `anims/buildpic/<id>.jpg`, `gamedata/soundclasses/` and
  `anims/<bank>_4444.taf`. `effectFor` always decodes through the game palette (it
  read an uninitialised one when `fx.pcx` was missing).
- `GameView` methods with no callers, the `anims/shadows.gaf` shadow bank and the
  `gamedata/explosions/explosions.tdf` class table.
- Names: `ta::video::Movie` / `movietool` (were BinkVideo / biktool; they play TA's
  Smacker `Data/*.zrb`), `GameView::buildMenu`, the engine panels' click kinds as
  allsound.tdf entries. `KINGDOMS.icd` citations in `src/client` are marked
  unverified for TA.

Still Kingdoms, left for a decision or a port rather than a delete:

- The summon fade (`birthFx_`, the "conjuring" material): every unit leaving a
  factory fades in for 0.9 s. It is the Kingdoms summon effect; no TotalA.exe
  counterpart is cited for it.
- Unit smoke, steam and fire (EMIT_SFX 257 / 258 / 265 and `sfxAnimFor`), feature
  smoke, the weapon `weaponart` sprite, `radiusart` rings, `shadowart` and the
  firestarter flame all name Kingdoms banks (`bigsmoke`, `smoke`, `steam`, `flames`,
  `flame`, `shadows`) that TA does not have, so they draw nothing. TotalA.exe's own
  smoke and fire (0x472810 / 0x472ab0, as cited in `gameview_impl.cpp`) are not
  drawn; they need porting, not renaming.
- `skipLiveModelPiece`'s helper-piece name rule: it hides a flat plate on armah,
  corckfus and cormine1 (see `client/modelpiece.h`).
- The sim still records `World::transportEffects()`; no client code reads them.
- `tools/cursor_test`'s data check still expects Kingdoms' cursor roster.
- The debug `TA_CONJURE_*` fixture names and the "conjure" vocabulary in comments.

## Resolved (Kingdoms leftovers in the formats, 2026-11-30)

`src/terrain`, `src/tnt`, `src/hpi`, `src/gaf`, `src/net/mappackage.cpp` and what
reads them. The fixed-seed skirmish hash, a random map's hash and the stock gameplay
hash are what they were before. `kNetVersion` went 374 -> 377 in three steps, each
for what counts as game data or what a map package may carry, not for a sim change.

- **Terrain.** `terrain::Compositor` draws a block from the map's own tile and
  nothing else: the content-addressed `terrain/<8hex>.jpg` path, its `stockTerrain`
  flag and `tnt::Map::stockTerrain` are gone. `tnt::Map` lost `tileCols` /
  `tileRows` (always zero) and `tileKeys` (a copy of `tileIndex`); the renderer's
  key per block is `tileIndex`.
- **Minimap.** A map has one radar picture, 252 x 252 (`terrain::generateMinimap`,
  `minimapPreview`, `loadGamePalette`). The 126 x 126 minimap, the ~430 px
  "overview" (`tnt::Map::overview*`, never read or written by the TNT code) and the
  per-world `palettes/<world>.pcx` are gone.
- **Map packages** (`net/mappackage`) carry the map, its companions, AI profiles
  (`ai/default.txt` and the `.ota`'s `ai/<aiprofile>.txt`; no `ai/taengine.txt`, 384),
  feature TDFs and `anims/*.gaf`. No `terrain/*.jpg`, `palettes/*.pcx` (376) or
  `anims/*.taf` (377). A map without tile graphics is refused when a package is
  built and when one is decoded.
- **GAF.** Encodings 4 / 5 (Kingdoms' truecolour TAF) are refused like any unknown
  encoding; `gaf::animationTiming` reads `anims/<name>.gaf` only (377).
- **Feature palette.** Feature art is coloured through `palettes/palette.pal` and
  nothing else, in a match (`GameView::featurePalette`) and in the Cartographer and
  the lobby's big map preview (`cart::FeatureLibrary::decodeSprite`): the
  `palettes/<world>_features.pcx` / `palettes/<world>.pcx` probes are gone, and with
  them `cart::FeatureRef::world`. Display only.
- **Data hash.** `hpi::affectsGameplay` no longer counts `*gods*.tdf` and
  `gamedata/effects/*.tdf` as gameplay data (375).
- **Names.** `tnt::Scenario::planet` (was `kingdom`; the `kingdom=` header fallback
  is gone), `hpi::describe`'s v2 label, the server's "commander" rules-diff word,
  and the KINGDOMS.icd-derived comments in `hpi.h` / `tnt.h` marked unverified for
  TA. The lobby's big map preview scans the map's own planet folder for feature art
  (it read `kingdom=`, always empty, and so scanned `features/green` for every map).

Left as they are:

- The feature keys `seqnamefrontflame` / `seqnamebackflame`: no TA feature TDF
  uses them, but `gaf::FeatureBurnTiming::duration` (sim burn time, data hash), the
  packer and the client's flame draw all read them. Removing them is one sim-facing
  change with a protocol bump, and wants a TotalA.exe check that TA has no such
  keys first.
- The `.ota` text-escape section keeps its on-disk names (`[TAKText]`, inner key
  `kingdom`): maps saved so far carry them.
- `hpi::Vfs::read`'s `skipMapResources` (stock data under a map's own files) is a
  separate mechanism and stays.

Found on the way, not Kingdoms leftovers:

- `gamedata/los.tdf` and `gamedata/meteor.tdf` are read by the sim
  (`sim/matchsetup.cpp`) but `hpi::affectsGameplay` does not class them as gameplay,
  so they are neither hashed nor kept out of a cosmetic pack. Classing them changes
  the data hash of every install: a protocol bump of its own.
- A debug `taserver` spends longer than the client's 15 s receive timeout in
  `hpi::gameplayHash` when a room starts on a random map
  (`gaf::FeatureBurnTiming::body` decodes every feature GAF in full to add up frame
  delays), so the headless harness cannot start a random map against a debug server.
  A Release server is quick enough.

## Resolved (harvested worlds carry their donors' features, recipe 17, 2026-12-02)

User report: Urban's shipped maps have lamp posts, wrecked cars and the like, the random
Urban map had none. The nine harvested worlds cut their terrain windows from the shipped
maps but dropped the windows' feature planes: only METAL, TREES, ROCKS and the vents laid
features afterwards, so Urban's streets were bare (version 16, 8 x 8, seed 1: 283
features, all Green's trees, Lava's ore and manholes).

What the donors carry (the shipped maps of each world, base archives, by category; B
blocking, R reclaimable, I indestructible): Urban 3240 cars (BR, 20..37 metal), 1685
machines (lamp posts, BR 25 metal), 1062 buildings (BR, up to 12 x 11 cells, up to 11000
metal), 318 trucks, 250 barriers and 248 rail tracks (B-I), scars, 9805 of Green's trees;
Lush 39917 trees, 38252 foliage and vines (-R-), 1671 smudges; Crystal 753 spires (B-I);
Slate 593 fog strata and slate strata (B-I, up to 12 x 11), 400 rocks; Desert 584 rocks, 40
ruins; Ice 1311 ice chunks (B--); Water World 877 anemones, 216 corals, 92 kelp; Wet Desert
342 rocks; Acid 2939 gas plants; plus every world's metal deposits and vents. The cut
windows (library pieces) hold, per piece: Urban 18.2 features, Lush 12.7, Desert 1.4, Acid
1.1, Slate 0.8, Crystal, Ice and Water World 0.6, Wet Desert 0.3. Most of Water World's are
its aqua ore, but its open-sea pieces still hold some 1300 decor piece-cells (the windows
overlap about four times: 300-odd placements; Encounter on the Coral Sea 292 in 262
pieces, EXP1AC01 533 in 411). Its cut keeps those windows; the first cut of recipe 17
carried none of them because its seam score passed them over for plain water (their reef
art stands off the open sea's colour), so its maps matched version 16's (below).

Recipe version 17, `kNetVersion` 419 -> 420. Every branch is under `v17` (a harvested
world, recipe 17); version 16's terrain is built unchanged and then:

- **Where.** Every map block knows the donor block its tile came from (version 15's
  provenance, the re-cut's stand-ins included), so each map cell has a donor cell. A
  donor feature anchored there goes down when every cell of its whole TDF footprint (not
  the slider lists' 8-cell clamp: Urban's buildings run to 12 x 11) came from the same
  place in the same donor -- one that straddles a join or a re-cut seam, whose art is cut,
  stays behind -- on the side of the sea it stood on in its donor, inside the map's
  feature margin, clear of every feature, deposit and extractor ground laid before it and
  of the starts' ground (6 cells); a blocking one also keeps 16 cells from every start,
  and a map rebuilt to join its starts (relax 2) takes no blocking one at all.
- **Reach.** Every harvested map that carried a blocking feature, with a sea or without,
  is checked the way a dry one is (a 3 x 3 vehicle, MaxSlope 15, docs/retail-pathfinding.md
  1.3): if two land starts share a stretch of ground with the other features in place
  but the carried blockers part them, the map is built again without the carried
  blockers (the rest of what its pieces carry stays). A start in the sea (Water World's)
  has no footing and is not asked. A dry map's own `joined` check (relax 1, 2) weighs
  its ground and the other features alone. Seeds 1..6 of Acid, Crystal, Ice, Lush, Slate
  and Wet Desert at WATER 64 / 128 / 200 for eight players: no map was cut.
- **Water World.** Its pieces are picked to carry its decor: each piece counts the
  world's own features its window holds whole (TREES' anemones, corals and kelp, so none
  at TREES 0), every cell scores 100 in a piece's favour for each (to 8), and a reef cell
  also weighs the 48 open-sea pieces richest in them (as version 16's reef art pieces).
  8 x 8 for four, seeds 1..6: 19, 44, 62, 24, 16, 61 carried (about the donors' average
  of 20 for the ground a map takes); at TREES 0 the map is version 16's.
- **What.** Only features of the world's folder and its extra folder (Urban: Green's
  trees), the ones a window may hold (a wreck, dragon's teeth or another world's art a
  re-cut block brought stays behind), and never the donor's metal deposits (indestructible
  with metal: METAL lays the world's ore, Urban's Lava metal included, and the ore totals
  stay METAL's) or vents (the vents' rule lays those).
- **Sliders.** A feature of the categories the world's TREES or ROCKS lays (Lush's trees,
  Acid's gas plants, Desert's ruins and rocks, Crystal's spires, Ice's chunks, Water World's
  corals, Urban's trees) is that slider's: all of them come from the middle setting (128)
  up, a per-cell share below it (a seeded draw), none at NONE; each one carried stands in
  for one of the slider's own draws within its middle setting's count (the woods' trees,
  the rocks), so the slider fills what the donors leave short and adds above the middle.
  Everything else -- Urban's lamp posts, cars, trucks, buildings, barriers, rails, scars;
  Lush's foliage, vines and smudges; Slate's fog strata; scars -- is the terrain's own and
  comes whatever the sliders say. Lush 256 x 256 seed 1 by TREES 0 / 64 / 128 / 255: 664 /
  1628 / 2612 / 2852 features; Urban 977 / 1065 / 1171 / 1393; Desert's RUINS 92 / 129 /
  179 / 257; Crystal's SPIRES 0 / 128 / 255: 52 / 81 / 87.

Features per map, 8 x 8 for four, seeds 1 and 2, versions 16 -> 17: Acid 279 -> 312, 272 ->
291; Crystal 57 -> 76, 57 -> 66; Desert 158 -> 179, 155 -> 181; Ice 60 -> 73, 58 -> 129; Lush
307 -> 2612, 286 -> 4409; Slate 74 -> 121, 68 -> 82; Urban 283 -> 1171, 265 -> 781; Water
World 188 -> 199, 174 -> 191 (its carried corals stand in for TREES' draws); Wet Desert 70
-> 96, 69 -> 103. In game every one installs
(`features: N placed` equals the generator's count: no footprint overlaps, every name is a
feature of the base archives, so every client resolves it; the map digest covers the plane).

Checks: ids of versions 10..16 build their maps unchanged (204 ids over the fifteen worlds,
versions 10..16, hashed before and after); `mapgen_test` pins seven version-17 maps and
checks that Urban carries lamp posts, cars and buildings and Lush its foliage where
version 16 has none, that Water World's map differs from version 16's but at TREES 0
(no anemone, coral or kelp), that no two footprints overlap or name an unknown feature,
and that TREES 0 lays no Lush tree and SPIRES 0 no Crystal spire; the harvested worlds'
reach, ore and building-room checks pass
with the carried features. No Crystal, Desert, Slate or Urban map at seeds 1..6 needed a
rebuild to join its starts. A 10-minute all-AI game (four AIs, uncapped speed) on Urban and
on Crystal: every AI builds extractors, wind or solar plants and a factory and expands; on Urban
two are beaten by tick 9000, as on the same seed's version-16 map (by tick 12000). A
Commander reclaiming a car (car15, 30 metal) or a lamp post (light06, 25) is paid its metal.
`tagen --marks` outlines every feature's whole footprint (as carried, up to 64 cells;
red blocking) and crosses the starts.

Decided (owner, 2026-12-02): Urban's carried buildings and cars keep their TDF metal, as
on its shipped maps (buildings 3000..10400 each). An 8 x 8 Urban map holds 325,054 /
229,000 / 339,807 reclaimable metal at seeds 1..3 (buildings 294,963 / 207,899 /
318,586 of it), where version 16's held none; the deposits METAL lays are unchanged, so
a builder by a city block can reclaim more than the whole METAL slider gives. That is
how the shipped Urban maps play, and it stays.

## Resolved (harvested worlds' joins, review of recipe 15, 2026-12-02)

Recipe version 16, `kNetVersion` 416 -> 417. Every branch is under `v16` (a harvested
world, recipe 16): ids of versions 10..15 build their maps unchanged (51 ids, one or more
per version and 26 of version 15, hashed before and after) and a version-16 id of a
section world builds its version-12 map. `mapgen_test` now pins six version-15 and seven
version-16 maps (Desert, Lush, Urban with its Lava ore, Water World and Wet Desert at
8 x 8; Lush and Urban at 16 x 12), so a later tweak cannot change a shipped id silently.

- **Joins the re-cut could not reach.** Version 15 picked each piece knowing only the
  neighbours laid before it (coasts never saw the land), and its re-cut moved a join at
  most three blocks and only where the stand-in block kept to the same side of the sea
  within 12, so land / sea, chasm and cliff joins could never move. Version 16: once all
  pieces are laid, every cell is picked again against its four neighbours (`repick`, twice
  round, island cells excepted: ISLANDS wants their land); the re-cut works four blocks
  either side and every stand-in block brings its own donor heights (not on a start's cell
  or an island's), so the cut crosses the shore, a rim or a ridge as the art does, and the
  heights are feathered along the cut afterwards (`featherCut`, every block border whose
  blocks do not lie side by side in one donor). Then each join is measured as the metric
  below measures it; one louder than nine in ten lines through the pieces has one cell
  (the one that fits worse; never a HILLS cell or an island) picked again without its
  piece, from the map before the re-cut, and the joins re-cut: up to three rounds, the
  layout with the fewest loud joins kept, the tiles only a discarded round used dropped.
- **Urban's lawns.** Version 15's filter (relief under 20 and 20 off the flat pieces'
  brightness) kept bumpy parks. Version 16 drops every Urban land piece with more than
  four lawn blocks (a tile whose mean colour has G over 1.25 R and 1.25 B, over 50), and
  the re-cut brings no lawn tile into the city. Green blocks (the reviewer's count, 32 px
  blocks of the render), Urban 16 x 12 seeds 1..4: version 14 0, 0, 0, 0; 15 622, 165,
  629, 647; 16 0, 0, 0, 0.
- **Coasts.** A map with a sea takes more coast donors (in the seed's donor order, while
  any corner pattern has fewer than eight coast pieces and the 16384-tile budget holds:
  Lush had 4 or 7 pieces for some patterns, which laid one shore down a whole run), asks
  each coast cell for a land share drawn per cell (its pattern's, +-20), and charges a
  coast or sea piece 250 a block for drawn shore in straight runs of six blocks or more
  (deep water against the rest, by tile brightness). With the re-cut crossing the shore
  the joins of a coast now bend with the art. **Not done:** the coarse land / sea corners
  are still version 15's 32-cell lattice, so large outlines keep its square turns. `tagen`
  prints `drawn shore:` (block edges between deep-water tiles and the rest, the share in
  straight runs of 6+ blocks); 16 x 12, seeds 1..4, versions 14 / 15 / 16: Acid 2.5 / 1.1 /
  1.3%, Crystal 9.6 / 10.0 / 9.3, Ice 11.8 / 11.7 / 7.7, Lush 8.1 / 5.5 / 6.0, Slate 25.4 /
  21.7 / 24.2 (its chasm art is blocky), Water World 16.8 / 2.4 / 2.2, Wet Desert 17.0 /
  13.8 / 13.3 -- about level.
- **The metric.** Version 15's seam metric took the step on the exact 16-block line less
  the lines two blocks off, which lie inside the re-cut's band, so it rewarded the re-cut
  by construction. `tagen` now also prints `bands:` -- per row the largest block-border
  step within four blocks of the line (as far as version 16 moves a join), averaged over
  the line, piece borders against the same through the middle of every piece (the two
  share one border line), no reference lines -- and `green:`. Loud share (borders over
  the middle lines' p90; about 10% is as quiet as the art), 16 x 12, seeds 1..4, the
  game's sea defaults, versions 14 / 15 / 16: Acid 45.0 / 18.1 / 15.2%, Crystal 10.1 /
  11.0 / 6.8, Desert 19.1 / 13.3 / 10.7, Ice 10.7 / 10.2 / 4.3, Lush 7.8 / 6.0 / 2.5, Slate
  13.0 / 13.1 / 9.8, Water World 3.6 / 6.7 / 5.0, Wet Desert 20.9 / 18.6 / 9.3; Urban 96.7 /
  60.9 / 61.7 (its street grid repeats every eight blocks, which this measure cannot
  tell from a join: by the line measure its loud share is 0.1 / 5.7 / 5.8). The reviewer's
  band.py (three blocks, the renders) agrees: band / line loud, versions 15 -> 16: Acid
  20.6 / 20.5 -> 15.8 / 13.8%, Crystal 9.8 / 10.7 -> 5.7 / 11.2, Desert 14.1 / 12.0 -> 11.0 /
  9.7, Ice 8.3 / 9.3 -> 3.3 / 3.0, Lush 5.9 / 5.5 -> 2.0 / 1.0, Slate 13.0 / 12.3 -> 8.6 /
  6.4, Water World 5.1 / 2.5 -> 4.1 / 2.5, Wet Desert 18.3 / 23.0 -> 10.9 / 14.8; Urban's
  line share stays 14.3% (version 14: 6.7): edition 1's donors' street grids do not line
  up where pieces of two of them meet.
- **HILLS and reefs.** A HILLS cell's relief bonus was 50 a unit of relief (to 80), which
  let a world's few highest pieces win on every seed (the same mesa on Desert seeds 1
  and 2); it is now 1600 for any relief of 16 or more, 25 a unit to 80, 4 a block of art,
  and a seed-drawn 0..2400 per piece. Desert's library is gentle (169 hilly pieces, most of
  relief 11..35, five over 60), so its maps stay flat at the default HILLS: 1.7% of the land
  more than 10 off the plain (version 15 2.3%; 2.3..3.5% at HIGH). Water World's reef cells
  ask for sea art (blocks whose tile is more than 12 off the open sea's brightness) rather
  than raised floor, which TA does not draw, and weigh its 48 most-art open-sea pieces as
  well (its donors hold some 70 among 3645); its sea stays mostly plain blue because its
  maps' is. ISLANDS prefers the larger island pieces (150 a percent of land).
- Still showing in the in-game shots (games-v16-own, each map's busiest junction): some
  straight sea-against-sea and land-against-sea edges where a piece's shoal or shore
  reaches past the four-block band (Acid seed 1 and 2, Wet Desert seeds 1 and 2, a reef
  block on Water World seed 1), and Urban's misaligned streets where two donors meet.

## Resolved (harvested worlds' joins, Urban's metal, Desert and Water World, 2026-12-02)

Recipe version 15, `kNetVersion` 415 -> 416. Every branch is under `v15` (a harvested
world, recipe 15): ids of versions 10..14 build their maps unchanged (25 ids, one or
more per version, hashed before and after; `mapgen_test` pins five version-14 maps) and a
version-15 id of a section world builds its version-12 map.

- **Square seams.** Pieces cut from different maps met in straight lines where their art
  jumped (water texture, shoals, colour). A piece now keeps its donor's own heights
  (`harvest::rawHeight`) and a neighbour's continuation in its donor (the window beside it
  there) is a candidate and wins (no seam at all); other candidates are scored by the
  touching tile edges' colours (eight 4 x 4 pixel squares per edge, RGB) as well as the
  heights, never overlap a window already laid in the same donor, prefer their
  district's donor (the map is shared out among the donors in Voronoi patches), and
  are charged for art (a ridge, a seamount) cut at an edge nothing can carry on. Coast
  shores aim at a place drawn for each coarse edge (6..26 cells along), so a coast
  wanders. Then every join that is no continuation is feathered over six cells each
  side (heights) and re-cut (tiles): within three blocks of the join each row takes one
  piece's art up to a cut and the other's from there, both run on from their donors,
  the cut chosen by dynamic programming for the least colour step (a donor block only
  where its heights agree with the map's or both lie under the sea, then with its
  depths; within the 16384-tile budget).
  `tagen` prints a seam metric: the colour step across 16-block lines less the two
  parallel lines two blocks off, at piece borders against lines through the middle of
  pieces, and the share of borders louder than nine in ten inside lines. At 16 x 12
  sections, seeds 1..4 (sea worlds WATER 128), border excess / loud share, version 14
  -> 15: Acid 13.8 / 69% -> 2.8 / 19%, Crystal 4.1 / 24% -> 0.6 / 12%, Desert 1.5 / 25%
  -> -0.5 / 16%, Ice 5.4 / 18% -> 2.6 / 11%, Lush 2.8 / 25% -> 1.0 / 13%, Slate 12.8 /
  61% -> 7.8 / 18%, Urban -5.4 / 0% -> -5.2 / 6% (its joins lie on streets), Water World
  0.0 / 7% -> -0.4 / 9%, Wet Desert 9.2 / 39% -> 4.5 / 28% (about 10% is as quiet as the
  art itself).
- **Urban's metal** was Green's ore (a ring of grass on a street). Recipe 15 lays Lava's
  bare metal (LavaMetal1..3: silver ore in dark pits, reading as scrap), indestructible
  with metal, so it stamps the ore map (`WorldRules::oreFolder`). Both AIs of a 10-minute
  all-AI Urban game build 13 and 14 extractors on it.
- **Urban's one grid.** Edition 1 of the library (`harvest::library(world, vfs, 1)`,
  recipe 15 on the dry worlds) counts a blank-planet map's extra-folder features as the
  world's when the world's own are at least 50 and a tenth (Eastside Westside, Town &
  Country, Assault on Suburbia join Krocark and Steel Jungle; Crater Islands, all
  Green's, stays out) and takes no window with a cell at or under the donor's sea (their
  rivers). Districts give each donor's character a patch; a low-relief piece more than
  20 off the flat pieces' brightness (a lawn no neighbour carries on) is left out.
- **Desert's flat sheet.** Edition 1 takes a dry donor's plain wherever it stands (AC11
  joins with 73 hilly pieces); HILLS cells lie in patches and ask for relief and art
  (craters, mesas, rock fields), the dead-end charge keeps a ridge from stopping at a cell
  edge, and a window overlapping one laid already counts against it.
- **Water World's blue sheet.** Its open-sea pieces are nearly all one flat floor; a
  third of its coarse cells (in patches) now ask for risen seabed (reefs, seamounts),
  which its maps hold in places. Its islands stay what its maps give (rocks a few cells
  across).
- Still showing: a donor's own art cut by its window where no continuation exists (a few
  cliff strips on Wet Desert, a lawn block in Urban), and the coarse 32-cell lattice in
  large sea outlines.
- `TA_SHOT_LOOK=<x>,<z>` centres a `--shot` view on a map point (px).

## Resolved (deadly water and the map digest at load, 2026-12-02)

`kNetVersion` 414 -> 415.

- **Deadly water** (docs/retail-water-damage.md). TotalA.exe reads `waterdoesdamage`
  / `waterdamage` from the `.ota` in every game type (0x43659c / 0x4365b2, the header
  reader campaign, skirmish and multiplayer share) and the unit update applies them
  (0x48aeb5..0x48af32, checked under unicorn: `tools/re/water_emu.py`): once a second,
  every unit at or below sea level that is not canhover takes the whole waterdamage as
  a kind-11 record with no hitter, through its armour and its kills, and dies of it
  with no kill or loss counted. The engine applied it in campaign missions only:
  `setupMatch` now sets it for every map (the ten Acid maps: 10, 6 or 100) and a random
  Acid map (10, `mapgen::climate`), and the update routes it through
  `World::taDamageRecord`. No other world's sea does damage; retail's AI does not know
  it either (no read but the update's), so the engine's AI is left as it is.
  `water_damage_test`.
- **Map digest at load.** `sim::mapDigest` (size, sea level, heights, features and
  their names, tile map and art, the `.ota` bytes, a random map's starts and the
  header values setupMatch derived) is taken as `setupMatch` builds the map
  (`World::mapDigest`); `Msg::Loaded` carries it after the data hash. The server
  compares it with the referee's: before the first tick a mismatch calls the start off
  for the room, every peer told `game not started: player "<name>" (seat N) generated
  the map differently from the server ... -- their install data likely differs`; after
  it (a seat resumed mid-game) only that client is turned away, told `cannot rejoin:
  your map was generated differently from the server's ...`. Shipped and mission maps
  are covered alike. A match is logged on the server (`map digest <hex> matches the
  referee's`) and the client prints the digest it reports (`loaded: reporting map
  digest <hex>`). `map_digest` (tools/map_digest_test.py: a debug hook,
  `TA_TEST_MAP_DIGEST_XOR`, fakes the mismatch on a random Acid map and the refusal
  names the client's printed digest; the same game runs without it, and the server's
  match line carries the client's nonzero digest, so a client that reported none
  fails).

## Resolved (harvested-world review fixes, 2026-12-02)

Recipe version 14, `kNetVersion` 413 -> 414.

- **Lush seeds threw** "random map: too many source tiles" (14 of seeds 1..120): the
  donors were picked against the tiles their pieces use, but every tile of each donor
  went into the harvest's 16-bit tile map. Only the used tiles go in now (a per-donor
  remap); the map is interned by content, so every map that built is unchanged.
  `mapgen_test` builds every harvested world at 16 seeds and Lush at 120.
- **Third-party maps fed the manifest.** The harvest candidates come only from the
  archives TA shipped (the GOG Commander Pack's root: `totala1..4.hpi`, `worlds.hpi`,
  `rev31.gp3`, the Core Contingency and Battle Tactics `.ccx`, `tactics1..8.hpi` and
  Cavedog's map `.ufo` downloads; `hpi::Vfs::archiveNameOf`), so a map dropped in the
  root neither feeds a random map nor changes `gameplayHash`. A stock install's
  manifest and maps are unchanged.
- **Urban had no extractable metal** (its METAL laid cars and trucks, 20..35 metal of
  scrap each, which stamp no ore). From recipe 14 it lays Green's ore patches
  (RockMetal), as Urban's shipped skirmish maps (Eastside Westside, Town & Country) do;
  a version-13 id still builds its map, Urban's included (pinned). `mapgen_test`
  counts only ore-stamping features (indestructible with metal) near the starts.
- **Cartographer label.** ISLANDS on Water World (no WATER field, all sea) no longer
  reads "(NEEDS WATER)": the label's sea follows `mapgen::sliderActive`
  (`cart::generatorSea`).

## Resolved (random maps of the nine section-less worlds, 2026-12-02)

`src/tnt/mapgen_harvest.{h,cpp}`, recipe version 13, `kNetVersion` 412 -> 413.

- **Worlds.** Acid, Crystal, Desert, Ice, Lush, Slate, Urban, Water World and Wet
  Desert (`mapgen::MapType` 6..14) are built from terrain pieces cut at generation time
  from the install's own shipped maps of the world: every `maps/*.ota` + `.tnt` pair in
  the base mounts (no Maps/ archive, downloaded map or pack), the world by its `.ota`
  planet (a blank-planet map joins the world owning 60% of its features; a map whose
  own features are under half, Trout Farm, is left out). Nothing of them is stored in
  the repo. Pieces are 32 x 32 cell windows on a 16-cell grid, refused on a void cell,
  another world's feature, a start position or cliffs, mapped onto the world's sea and
  land levels, classed by corner pattern like the section worlds' coasts, and their
  land edges feathered to the plain. `mapgen_harvest.cpp` caches them per process.
- **Joins.** Each coarse cell's piece is the best of up to 48 candidates by how its
  edges meet the neighbours laid (heights, edge-tile and whole-piece brightness, an
  open-ground edge where nothing is laid yet); every land cell gets a whole land piece;
  sea seams are smoothed over three cells; tiles go in through a content interner,
  from at most four donor maps (plus any piece kind they lack) within 16384 tiles.
- **Rules.** Slate is a lava world (its 18 maps say lavaworld=1). Water World is all
  sea (ISLANDS lays its reef pieces; no WATER or SHORELINE). Acid has no islet coasts:
  its ISLANDS digs a lake and lays an island piece in it. Per-world features (gas
  plants, ruins, spires, ice chunks, corals, Urban's cars and trucks, Green's trees in
  Urban), one geothermal vent per start and per 65536 cells, the worlds' wind and tide
  (`mapgen::climate`, also in a saved copy's .ota and the Cartographer's new maps). A
  harvested map without a sea is checked for a vehicle route between the starts as Lava
  is (built again without hills, then without trees, rocks and sea).
- **Hash.** `gameplayHash` folds `mapgen::harvestManifest` (each candidate's .tnt path
  and size and its .ota bytes). Version-10..12 ids build their maps unchanged and a
  version-13 id of a section world its version-12 map (`mapgen_test` pins 15 hashes).

Left as they are:

- (Acid's deadly water and the map digest at load: "Resolved (deadly water and the map
  digest at load, 2026-12-02)".)
- The six section worlds' random maps keep tide 0.5 (shipped maps hold about 20).
- The Cartographer's non-random New Map of a harvested world has no sections to fill
  from.

## Resolved (random map generator, 2026-11-30)

`src/tnt/mapgen*`, the CHANGE MAP panel's RANDOM MAP tab, the room's recipe lines and
the Cartographer's RANDOM MAP SETTINGS. `kNetVersion` 377 -> 378.

- **Recipe version 11.** An id is `~gen1~` + 23 fixed bytes (version, seed, world,
  size, players, trees, rocks, metal, water, hills, shoreline, islands) + the name.
  The five bytes of version 10 that no TA generator read (Kingdoms' layout, scatter
  and plateau / mountain / town densities) are gone from it; `manaDensity` is
  `metalDensity`.
- **Version 10 still builds.** Saved rooms, settings, `.ota` recipes, scenarios and
  the test scripts hold version-10 ids. `parseMapId` reads both versions, a
  version-10 id encodes back to itself, and `generateTa` keeps that version's code
  as it stood (doubles and libm included) behind `formatVer == 10`. Checked on 65
  version-10 ids over the six worlds (map hash before and after, at -O0 and -O2)
  and on a headless game on a 64 x 64 Metal id (same state hash at tick 3600).
  Version 9 stays refused. The one order the language left open in it -- a tree's
  and a rock's three draws were arguments of one call -- is now stated, as GCC made
  it (last argument first).
- **Version 11 is integer only**: the start circle and the deposit clusters use a
  table sine, the sea field is 16-bit integers, the counts are integer divisions.
- **SHORELINE** biases the sea field by the corner's distance from the map edge
  (0 lakes, 128 anywhere, 255 round the edge) under a rank cut that keeps WATER's
  share. **ISLANDS** sets islets of one or four land corners in open sea and lays
  the world's island sections (sea on every edge) over it. A sea edge may carry
  shoals up to 40 under the sea level, which admits Archipelago's north-west corner
  pieces (version 10 could lay no closed island there) and Green's island sections.
  On a map too small to give every start sixteen land corners and still have a sea,
  a start keeps nine.
- **Sliders by world** (`mapgen::worldHas`, `sliderLabel`, `sliderLevel`): Green all
  seven; Mars no TREES; Archipelago no ROCKS; Metal WATER, SHORELINE, ISLANDS and
  SCRAP (its metal features), no HILLS; the Moon HILLS, METAL, ROCKS (no coast
  sections, so no sea); Lava as Mars with LAVA for WATER. Version 11 reads a slider
  only on a world that has it. SHORELINE and ISLANDS are off while WATER is 0.
  METAL never reads NONE (deposits are always placed). `mapgen_test` holds the
  table to the data: every shown slider changes the map its way, every hidden one
  changes nothing.
- **Every editor of a recipe uses the table**: the RANDOM MAP tab (sliders shown,
  named and dimmed by world; the TYPE cycle brings a world's own sea -- Archipelago
  starts mostly water with islands -- unless the player set one), the room's recipe
  lines, and the Cartographer's settings (a field per slider, shown and named by the
  WORLD chosen in the dialog; New Map's planet and the dialog's WORLD field bring a
  world's own sea the same way, `mapgen::changeWorld`). A version-10 recipe opened in either becomes version
  11 with its first change; the Cartographer regenerates an unchanged one as it was
  (from version 12: a version-10 or -11 recipe becomes 12).
- `tagen` builds a map from an id or from recipe fields and prints its hash and the
  sea / land-mass / relief / feature numbers; `TA_ROOM_SCRIPT` has `panel:<id>` (the
  CHANGE MAP panel opened on a map, for a picture).

- **Recipe version 12** (`kNetVersion` 385 -> 386). The same 23-byte layout; version
  11 and 10 ids still build what they always did (`generateTa` keeps version 11's
  branches as they stood; checked on 144 version-10 / -11 ids over the six worlds,
  map hash before and after, and `mapgen_test` pins two version-11 hashes).
  - ISLANDS was nearly an on/off switch at the default 8 x 8 for four (one islet at
    most there: version 11 asked for a tenth of the sea corners, and only where the
    field had left a 3 x 3 block of sea). Now an islet makes its own ring of sea; on a
    map too small for sixteen corners a start, only the start's own section is kept
    from it; the slider runs from one islet to as many as fit (at least four asked
    for); and island sections go on any open sea -- the sea side of a coast too --
    with a block of open sea round them. Measured with `tagen` (land masses at
    ISLANDS 0 / 64 / 128 / 192 / 255, WATER 128, seed 3): at 8 x 8 Green went from
    3-2-2-3-3 (version 11) to 2-5-6-9-12 and Metal from 1-1-1-1-1 to 1-2-3-4-5; at
    16 x 16 Metal from 1-1-1-1-1 to 1-5-9-13-18. Seeds 9 and 17, WATER 64 and 200,
    Mars and Archipelago rise the same way (Archipelago, already islands, with
    some dips of a few masses at 16 x 16). `mapgen_test` holds every ISLANDS world to more land masses at HIGH
    than NONE and three distinct maps at NONE / MED / HIGH on the 8 x 8 map.
  - Each slider's part of the map (islets, island sections, hills, metal, trees,
    rocks, the coast sections' picks) rolls from its own stream, so one slider no
    longer reshuffles another's work.
  - Lava has no ISLANDS (version 11 still reads it): its sea is blocked
    (docs/retail-pathfinding.md 1.7), so an island is land nothing reaches. Instead
    every start's corner is joined to the first start's land by the path that lands
    the fewest lava corners, and the finished map is checked as TotalA.exe grades a
    vehicle (TANKSH3, a 3 x 3 footprint and MaxSlope 15, retail-pathfinding 1.3, the
    lava block of 1.7, blocking features, the boundary cells). A map that still cuts
    a start off is built again without HILLS, and then without LAVA.

Left as they are:

- WATER can put starts on separate land masses (it always could); nothing joins them
  -- except on Lava from recipe version 12, whose sea nothing crosses (below).
- Metal's walls sections (`walls/center*`, a 139 / 255 two-level set) could give
  Metal a WALLS slider through the same corner-pattern routine; not done.

## Resolved (final Kingdoms sweep, 2026-11-30)

- Cartographer: the tile-less "bare key plane" path is gone (`stampSection`,
  `copyTerrain`, `symmetrize`, `mirrorClip` work on the map's own tiles alone;
  `SectionMatcher::attribute` and `mirrorTerrain` are deleted, and the by-name twin
  lookup the live section brush still uses is `SectionTwins`). `newBlankMap` has no
  Kingdoms sea-level ladder. Thumbnails read `unitpics/<id>.pcx` and `.sct`
  sections only; the section library no longer lists a `.tnt` under `sections/`.
- `scenarioinfo`: the army-seat rule no longer skips the sides LIF / NPC / MON.
- sim: `RetailAimState` / `retailWeaponUpdate` / `retailWeaponReload` /
  `retailWeaponFireEvent` and `World::scriptStandingOrder` had no caller and are
  gone; `sim.cpp` builds without unused-variable warnings.
- Comments in `src/` no longer point at documents or `tools/re` scripts that are
  not in this tree, every `KINGDOMS.icd` citation that stands for a TA rule says
  "unverified for TA", and comments say Commander where they said Monarch.
- tools: the scenario scripts set the `TA_*` variables the code reads
  (`TA_PHASE`, `TA_PMU`, `TA_LPROBE` ...) and default to `~/ta_install`; the dev
  variable is `TA_COMMANDER_EXPENDABLE`; `hidden_fade_bench.sh` and five scenario
  fixtures that load Kingdoms units or maps are deleted; `map_edge_gryphons` is
  `map_edge_bombers` and the `structsquad-keep` scenario `structsquad-still`.
- tools (leftovers): `desync-hunt.sh` / `desync-hunt-remote.sh` (Kingdoms map tables,
  `TA_GODS`), the `attackring-melee-30` fixture (`araknigh`) and its baseline entries,
  and the four `we-timing` situations (cut on a Kingdoms map) are deleted. `navblock`
  runs on Ashap Plateau with a TA 2 x 2 feature (MarsPlant01) and fails on a missing
  map; pace_check / speed_stall_check / legion_identity take `TA_MAP` (default Ashap
  Plateau), and every timing script, `simperf`, `featburn_bench` and `aitool` default
  to `~/ta_install` and a TA map; `aitool`'s `TA_FACTION` is ARM / CORE.
- client: `retailquality.h` (an unincluded port of a KINGDOMS.icd renderer refresh
  rule) is deleted.

Still carrying Kingdoms names, on purpose or for a later port:

- `src/cartographer/sectiongroups` parses section names with Kingdoms' naming
  rules as well as TA's (the browser runs it on every world).
- Test fixtures name synthetic units and keys after Kingdoms things (`monarch`,
  `aramon`, a "Total Annihilation Kingdoms" path): arbitrary strings in live tests.
- `tools/ctest_costs.txt` has no cost lines for the six TA-world cartographer
  tests that replaced the Kingdoms ones; regenerate it from a full run.
