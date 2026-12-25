#pragma once

// Wire protocol for the client-server multiplayer (docs/multiplayer-design.md).
// A central taserver relays a server-sequenced deterministic lockstep: clients
// send commands, the server assigns them to ticks and broadcasts one TickBundle
// per tick. This header is shared by the server and the client.
//
// Framing: u32 LE length prefix (payload size + 1) then a u8 message kind then
// the payload. All integers little-endian.

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "sim/pathmode.h"

#include "net/lockstep.h"   // Command / Cmd (the 35-byte command wire format is reused)

namespace ta::net {

// The protocol number. Client and server must match it exactly (Hello/Welcome), and a
// replay plays only under the number it was recorded with (supportedReplayProtocol).
// Bump it whenever the wire layout changes or the simulation can compute a different
// result from the same inputs -- a peer or replay of another number would desync.
// The CHANGELOG records what each release changed.
constexpr uint32_t kNetVersion = 429;      // 429: engine deviations, user report 2026-12-23: a ground builder walking to its site that has stood within 16 px for 60 ticks asks the units on its way to move every 45 ticks, and after 450 gives the order up for its next one (World::watchHeldUnits; Unit::stillX / stillZ / stillSince / stillController, hashed when set), and those units look for their spot as far as a held move's (48 cells); a Fight or Attack leg held 90 ticks is planned again for a way through walls and wrecks with the rest of its order; a breach plan where no way one cell wider than the group's widest body exists tries that body's size, then the lead's; and a bomber's release ring leads the bomb by its real fall, from the flyer's height to the target's ground at its 16.16 speed, not cruisealt at whole pixels (RetailAirStrike::carry); 428: a shot that struck no unit and stops in a cell a feature or wreck covers (on it or on the ground under it, at most its projectileHeight -- 16 px at least -- above the ground) hits that feature with its full damage unless the area pass already did (an engine deviation, user request: retail reaches scenery only through 0x49a120's aoe>>1 pass, so the E.M.G. or a laser could not clear a wreck); and a ground Fight leg or Attack plans through anyone's wreckage as well as enemy and neutral walls, every ground-capable slot counting at its full damage (World::breachDamage); 427: no building goes down on a map-boundary cell (TotalA.exe 0x4833b0 steps 2 to 4: the last two columns and the rows that project above the top or below the playable height, pixel height - 128), as the building test 0x47d567..0x47d5f5 refuses every 0xfffd cell under a yard cell but 'G'; only a lava world's sea was refused, so an extractor could stand in the hidden bottom strip where no camera reaches it; 426: a Legion plane refresh settles a possible split on the plane's region graph first (Impl::regionsJoined: the sides still meet, nothing to label) and runs the cell search only for a real cut; and planes of different classes with the same footprint, cells and origins share one refresh, the later one first taking the earlier one's component numbering (Impl::joinTwin): every component, route and field is the same, but the work a refresh charges to planeDebt (and the hierarchy sectors it builds) differ; 425: a building stands at TotalA.exe 0x47d820's height (an all-water yard at sea - waterline, else its land cells' lowest corner) and guns may target any building over water; 424: a factory output's hits (direct or splash) go to its factory; 423: BuildWeapon on the second mission list (TotalA.exe +0x60: no order clears a stock build); 422: the settle gates a unit's EnergyUse on the activation bit the radar, sonar and jammer sweeps read (TotalA.exe unit +0x10e bit 0 at 0x4013c5 / 0x401617; World::retailActivated, the script's state where it has one) instead of the on/off word alone, so a flyer its flight mission activated (0x48b090(1, 1)) pays its EnergyUse hovering as well as moving; EnergyMake stays paid on or off (0x4016c5); 421: a feature reclaim pays the feature's whole energy and metal into the RECLAIMER's own production on its removal wake (TotalA.exe 0x4237d0 from 0x404d66 / 0x414a4a, into unit +0xbc / +0xd4; sim::retailFeatureReclaimCredit, a computer's x 0.5 / 0.7 as the double add retail makes), summed in unit order at the next settle, where it went to the player's own accumulator: the same lump, the same tick, so only the income's float rounding can differ -- and the reclaimer's unit info shows it as one second of its make; 420: random-map recipe 17: the nine harvested worlds lay, on version 16's terrain (but Water World's, whose pieces are picked for the anemones and corals their windows hold), the features each piece's donor map drew there (a donor feature goes down where every cell of its footprint came from the same place in the same donor, on the side of the sea it stood on, clear of the features and deposits laid before it, the starts' ground and -- a blocking one -- 16 cells round each start, and on a map rebuilt to join its starts no blocking one; a map whose carried blockers part two land starts its ground joins, with a sea or without, is built again without them): Urban's lamp posts, cars, trucks, buildings and barriers, Lush's foliage, Slate's fog strata, Crystal's spires, Water World's anemones and corals; the donors' metal deposits and vents stay behind, and TREES' and ROCKS' categories are those sliders' (all from the middle setting up, a per-cell share below, each standing in for one of the slider's own draws within its middle count); ids of versions 10..16 build their maps unchanged; 419: a guard's stall (418) is held against its ward's job read apart from the ward's repair (World::guardWardJob): a hit on the ward, repaired or healed, no longer clears it, so a ward under fire gives one "I can't get there", not one per hit; and every guard order, queued (Shift) or not, clears it (World::guard); 418: a ground builder's guard whose HelpBuild on its ward's job failed its approach ("I can't get there", TotalA.exe 0x404069) does not put that help ahead of itself again until the ward moves 64 px or its work gives another job or none (Unit::guardStallSite / guardStallWard / guardStallX / guardStallZ, hashed when set; an engine rule, user request: retail's Follow_Ground puts it back at every look and says it again); 417: random-map recipe 16: the nine harvested worlds take a second look at every piece once all are laid (each cell picked again against its four neighbours), re-cut the joins four blocks either side with each donor block bringing its own heights (so a cut crosses the shore, a chasm's rim or a ridge as the art does; not by the starts or on an island) and feather the heights along the cut, then pick again the cells of joins still louder than nine in ten lines through the pieces (up to three times, the layout with the fewest kept); Urban lays no piece with lawn in it and its re-cut brings none; a map with a sea takes more coast donors, asks each coast for a land share drawn per cell and passes over coasts whose drawn shore runs straight; HILLS weighs relief by a seed-shuffled bonus, Water World's reefs are asked by their sea art; ids of versions 10..15 build their maps unchanged and a version-16 id of a section world its version-12 map; 416: random-map recipe 15: the nine harvested worlds lay their pieces to hide the joins (a neighbour's continuation in its donor first, joins matched by edge colour and heights, donor districts, no art cut off with nothing to carry it on, coasts crossing each coarse edge at a drawn place, HILLS in patches asking for relief, Water World reef patches; the pieces keep their donor heights, the joins are feathered and their tiles re-cut along the quietest path), Desert and Urban cut from a wider library (Desert's campaign maps, Urban's Eastside Westside, Town & Country and Assault on Suburbia, no river window) and Urban's METAL lays Lava's bare metal; ids of versions 10..14 build their maps unchanged and a version-15 id of a section world its version-12 map; 415: deadly water in every game type -- a skirmish / multiplayer map whose .ota says waterdoesdamage (the ten Acid maps: 10, 6 or 100) and a random Acid map (10) take its waterdamage once a second off every unit at or below sea level but a hover (TotalA.exe 0x43659c / 0x4365b2 read it for all game types, 0x48aeb5..0x48af32 apply it as a kind-11 record), where only a campaign mission did; and Msg::Loaded carries the map the client built (u64 sim::mapDigest after the data hash): the server calls off a start whose peer built another map than the referee's, naming the player, instead of desyncing at the first tick; 414: random-map recipe 14: Urban's METAL lays Green's ore patches (its shipped skirmish maps' RockMetal), which stamp the ore map, where recipe 13 laid cars and trucks; a version-13 id builds its map as before, Urban's included; and the harvest manifest in gameplayHash counts only the maps in the archives TA shipped (a third-party map dropped in the install's root no longer changes it), the same digest for a stock install; a harvested recipe whose donor maps' tiles passed 16 bits (about one Lush seed in nine) builds instead of throwing; 413:random-map recipe 13: Acid, Crystal, Desert, Ice, Lush, Slate, Urban, Water World and Wet Desert from terrain pieces cut at generation time from the install's own shipped maps of each world (base archives only; mapgen_harvest.cpp), with their own features, vents, sea and weather (Slate a lava world; a harvested world's wind and tide from its maps); version-10..12 ids build the maps they always did, and a version-13 id of a section world builds its version-12 map; gameplayHash folds the harvest manifest (each candidate map's .tnt path and size and .ota bytes), so installs whose maps differ fail the handshake; 412: the engine's AI levels earn their own income steps (ai::incomeMultFor, hashed PlayerBooks::mult set at match setup): Easy and Passive x0.65 (were x1.0), Normal and Defensive x0.8 (x1.0), Hard x1.0, Absurd x1.5 (x2.0), Absurdly Defensive x2.0; the RETAIL levels keep retail's x0.5 / x0.7 / x1.0; and a smart (engine-level) Commander builds no site farther than 1280 px from its base (TaRetailBrain::kSmartCmdLeash; retail's ((W-32)+(H-128))/3 still applies to the RETAIL levels); 411: a blast's feature side follows TotalA.exe 0x49a120 cell by cell (0x49a427..0x49a62b): every cell of the unit side's window (far edges exclusive) whose feature word names a feature, a tail resolved to its head only to know which (0x49a443..0x49a474), is measured from THAT cell's point -- cell*16 + footprint*8 on the ground (0x49a491 -> 0x421eb0) -- and the feature is hit when any of its cells' points is under aoe>>1 in 3D, once while the 64-head list has room (0x49a5c8..0x49a60e); a big wreck whose head lies outside the window, or whose centre is past r with a tail inside, is now hit, and one in the inclusive far row no longer; and the impact cell's own feature or wreck is no longer hit at any distance (DamageFeature 0x4244b0's only local caller is 0x49a626): an aoe 0..1 weapon never damages scenery, and a nuke caught on its cruise leg or a flak burst at an aircraft spares the feature under it; 410: a blast reaches a feature or wreck when the 3D distance from the impact to its footprint centre on the ground, truncated to whole px, is under areaofeffect>>1 (TotalA.exe 0x49a120's feature side, 0x49a427..0x49a62b, 0x421eb0; sim::retailFeatureSplashDistance); it was the flat distance within max(aoe/2, 8): a shell bursting above the ground no longer flattens the scenery under it, and a nuke spares a rock 255.6 px off flat but past 256 in 3D; 409: a unit's Killed corpsetype k puts down its FBI corpse followed k - 1 times along featuredead (TotalA.exe 0x486360, from 0x4866d0's 0x486d55): a corpsetype 2 (most scripts at severity 26..50) leaves the wreck's heap, where it left nothing; Unit::deathCorpseFeat (hashed where the statue override's -1 was) is the feature, reclaim and resurrect of a body read it; 408: the map-feature install is one walk (sim::retailInstallMapPlane) that World::setMapPlacementFeatures and the lobby's map view (sim::installedMapFeaturePlane) share -- the installed plane, names, refusals and stateHash are unchanged; 407: a geothermal plant (a TA yard map with a 'G' cell: armgeo, corgeo) is placed only with some 'G' cell on a geothermal feature, a vent (TDF geothermal, flags +0xfe bit 5) -- TotalA.exe's building test 0x47d2e0 (0x47d684..0x47d711, refused at 0x47d769); it went down anywhere; the smart AI puts one only on a vent and never picks one on a map without; 406: a skirmish / multiplayer game's start positions (and the map's aiprofile) come from the same .ota schema as its SurfaceMetal, meteor storm and [features] -- TotalA.exe 0x436860's pick for the seats (0x436c30 reads that one schema's [specials] and [features]; sim::pickOtaSchema) -- not the first Network schema: King of the Hill (3 seats), Lava Run (4, 6, 7), Metal Heck (3, 5, 7), Painted Desert (2, 4), The Cold Place (6) and Yerrot Mountains (4, 6) start at that schema's StartPos specials, next to its features; and a map package carries the feature files its .ota schemas name (not only the TNT's), so a custom map's own schema features travel with it; 405: the played .ota schema's [features] go down with the map (TotalA.exe 0x436c30 reads them, 0x423160 places them after the TNT's at map load, 0x483b4e): cells, a 3D-object feature centred by half its footprint, each removing the removable features under it and refused by an indestructible one, a road or the edge; 44 shipped maps gain deposits, vents, wrecks, trees and dragon's teeth (King of the Hill's, Lava Run's metal), which stamp the ore map, block, burn and reclaim like the TNT's; a campaign mission places its difficulty's schema (MatchConfig::otaSchema); and a skirmish / multiplayer game plays the schema TotalA.exe 0x436860 picks -- the last whose start count equals the highest seated slot + 1, else the one with the most starts (Network 1..4 in order) -- not the nearest count: King of the Hill, Lava Run, Painted Desert, The Cold Place and Yerrot Mountains change SurfaceMetal / meteor / features at some seat counts; 404: a ground builder works a site it placed from anywhere MobileBuild's reach test admits it (TotalA.exe 0x4057ec, retailBuildWithinReach; the work stage 0x403e0c measures nothing): a 3x3 builder with builddistance 40 (armcv, corcv) that came in at a corner of its approach rectangle builds instead of standing 8 s and dropping the site; 403: a D-gun order on an own or allied unit (Cmd::DGun with that targetId) is SUPPRESS at the unit's position with FBI slot 2, as TotalA.exe's resolver 0x43f0e0 sends a non-enemy target to the point branch (0x43f118..0x43f128, 0x43f17a); it was Attack_Chase on the unit (a target whose alliance changed before the order applied, or a non-reference sender); 402: a D-gun order with no target (Cmd::DGun, targetId 0, at x / z) is SUPPRESS at the point with FBI slot 2 (TotalA.exe AttackSpecial 0x403190 -> 0x43f0e0 action 3, +0x36 = 2), one commandfire shot (0x4038a7); the BLAST click over ground, a feature or an own or allied unit gives it; and Suppress's slots are FBI slots (0x40396b..0x4039c2): a Commander's ground ATTACK puts only its laser (weapon1) on the point, no longer its D-gun (weapon3, local slot 1); 401: a veteran's lead flight time keeps only the low 32 bits of the 64-bit (dist << 16) / velocity quotient, sign-extended (cdq at TotalA.exe 0x48a3a4, ta::taAimLead): only a weapon slow enough to take 32768 ticks or more (mod data) leads differently; 400: an unfinished unit is under construction at 0 HP before its Create runs (TotalA.exe 0x485e90 -> 0x485a40, 0x485b27..0x485b37, then Create at 0x485efe): a new site's Create and SmokeUnit read BUILD_PERCENT_LEFT 100 and wait, so SmokeUnit no longer smokes and draws RAND every 400 ms of a build; 399: a veteran's lead (more than 5 kills) takes the flight time from the weapon's 16.16 velocity by 64-bit integer division and sums the squares x, y, z (TotalA.exe 0x48a324..0x48a42a, ta::taAimLead): weaponvelocity 1000 / 700 / 554 / 550 lead by a fixed-point unit differently; 398: nochasecategory and wpri_/wsec_/wspe_badtargetcategory are one category name each, not split on spaces (TotalA.exe 0x42c00f..0x42c08d -> 0x488c50), and a slot's bad-target category is its native slot's (0x408ae6): a gapped unit's weapon3 reads wspe_ (no shipped data changes); 397: a noexplode weapon (the D-gun) needs no 2D clear line (Weapon::needsClearLine; TotalA.exe 0x49aa80 has no line test, 0x499ede keeps the shot flying): a D-gun order fires through a rock in the way instead of walking round it; 396: a new unit's Create runs at once, before the barrel words are measured and SetMaxReloadTime starts (TotalA.exe 0x4b0940 immediate at 0x485de1, then 0x49e070): armbats' rear turret measures its own flare (no more shells into the sea), corbats' about 60 px; every script's Create slice runs a tick earlier; 395: a shooter's kills raise the damage its shots deal, 6% per five kills, at most 30% (TotalA.exe 0x499d9d..0x499dec, retailTaShooterDamage), direct and area hits alike; 394: a hit deals exactly its table damage times its factor, truncated (TotalA.exe 0x499cd0, 0x499d73..0x499d7b): Kingdoms' +-15% spread and its CRT draw per recipient are gone; 393: a paralyzer hit (weapon flag paralyzer: armspid, armemp) takes no hit points and paralyzes for its amount in ticks (TotalA.exe 0x489deb kind 2, Paralyze mission 0x402d10: at most 1800 per wait, later hits queued in Unit::paralyzePending, hashed); immunetoparalyzer, unfinished and neutral units are untouched; 392: a D-gun order keeps Order::dgun on every leg of its route (World::replaceLeg; TotalA.exe AttackSpecial 0x403190 / Attack_Chase 0x4034a0 keep slot 2), so a commander that walks to its target fires the D-gun, not its laser; 391: a bomber's fight-move pick (slot-0 `dropped`, AirStrike) is put in with no leash, so the strike passes, turns and releases instead of ending at maneuverleashlength on its first pass (engine fight-move; AirStrike 0x412084 / 0x4121ba); 390: Patrol and VTOL_Patrol put their scan's attack in with force 0 (TotalA.exe 0x4033e7..0x4033eb, 0x411076..0x411079 -> 0x43b1f0): a Hold Position patroller attacks nothing, a Roam one attacks with no leash and no return Move, a Maneuver one as before; 389: a bomber (a flyer whose slot-0 weapon is `dropped`) gets no attack mission on an enemy whose type can fly (TotalA.exe resolver 0x43f0e0 -> 0x43f31d: World::retailAttackMissionExists): an explicit Attack is dropped, a scan, hit response or fight-move pick never builds one, and one already queued ends; 388: a Hold Fire unit answers no stored attacker on a Move wake (World::retailMoveFallback): a Hold Fire fight-move (or a response-mode move) walks on instead of putting an automatic chase of whoever last hit it ahead of itself; 387: the submerged-aim-point test (World::aimPointSubmerged) asks a target's SweetSpot of a copy of its COB VM (World::peekSweetSpotPiece), never of the VM: the VM's skipped-tick debt is no longer paid and no finished query thread is left in its slots there, so stateHash differs wherever a body under the sea was tested (no position, hp or order does); it also stops the server's AI (canHitNow, on the referee only) writing the referee's hash, which desynced a human and broke the replay trail on water maps; 386: random-map recipe version 12 (ISLANDS graded at every size: islets make their own sea ring and come up to a small map's start sections, island sections go on any open sea with a block round it; each slider rolls its own stream; Lava has no ISLANDS and its starts are joined over the ground, the hills and then the lava given up where they cut them apart); version-11 and -10 ids still build the maps they always did; 385: a lava world's sea is blocked -- on a map whose .ota says lavaworld (a random Lava map included) every cell at or under the sea level is 0xfffd: no ground, ship or hover class enters it and no building goes down on it (TotalA.exe 0x48359a / 0x47de60 / 0x47d570; World::setLavaWorld); other maps play as before; 384: map packages carry no ai/taengine.txt (the file of the removed engine-AI profiles, which no AI level read; a map whose archive has one packs without it, so its package digest differs, and decode refuses a package that carries one unless the map's own aiprofile names it); 383: the three integer readers 380 missed saturate like tdf::Node::intOr (weapons/*.tdf scaled numbers in sim/taweapons.cpp, the FBI turnrate, the skirmish / multiplayer map gravity) -- only data with a number outside int range loads differently; 382: past its first deeper try, a Legion ring counts band 0's spots at each depth over one sorted list instead of planning the whole ring again (buildRing: the same ring; the work charged to the field budget, navc.ringCells, is what the count visits, not a plan's boxes); 381: Legion rings over 2048 px plan no shadow band and no deep firing band, and no ring deepens once band 0 holds 256 spots (buildRing); 380: integers read from TDF / FBI / OTA text saturate at the int32 limits and read NaN as 0 (tdf::Node::intOr; a bare int(double) of such a number was undefined and differed by CPU) -- only data with a number outside int range loads differently; 379: a unit-script fault ends that thread and the match goes on (cob/retailvm.h SCRIPT FAULTS: bad stack / pc / static / piece index, zero divisor, unknown opcode, 100000 instructions without a yield; was an exception out of World::tick), a query whose thread faults has no answer; 378: random-map recipe version 11 (ids of 23 fixed bytes with SHORELINE and ISLANDS, built in integers and only from the world's own sliders; version-10 ids still decode and build the map they always did); 377: Kingdoms' TAF art is gone (GAF encodings 4/5 refused; feature flame timing and map packages read anims/<name>.gaf only, no _4444.taf / _1555.taf / .taf); 376: map packages carry no palettes/*.pcx (the packer no longer chases Kingdoms' per-world feature palettes; decode refuses one); 375: hpi::affectsGameplay no longer counts Kingdoms' *gods*.tdf and gamedata/effects/*.tdf as gameplay data (a mod pack shipping one hashes differently; the stock hash is unchanged); 374: Legion rings over 640 px are never deep, over 2048 px get no upkeep flood; 373: random maps take their world's SurfaceMetal; 372: game speed MAX (level 111, Ctrl+ past +100); 371: a unit being built in a factory takes no hits (direct or splash); 370: a unit being built in a factory is no target (the factory is); 369: amphibious flyers (the seaplanes) land on the sea floor (TotalA.exe 0x42c78a / 0x47e3f1); 368: Player::safeNukes (engine AI levels: an auto-fired nuke never onto its own side); 367: Cmd::Capture (TotalA.exe CAPTURE, Capture 0x404270); 366: Cmd::AirRepair / Cmd::AutoRepair (aircraft REPAIR and AUTO REPAIR); 365: the target picker applies the whole of TotalA.exe 0x49abb0 (waterweapon / submerged / toairweapon / ballistic arc); 364: flying builders circle past the site's footprint; 363: Legion ring upkeep shares one tick unless more than 16 attack groups; 362: sites start at 0 HP (TotalA.exe 0x485b27), full exactly when done; 361: server frames up to 8 MiB (kMaxServerFrame); 360: random-map HILLS covers a share of the land with hilly sections; 359: extractor upgrades only where the ground takes the better one; 358: extractor upgrades (a build queued behind its reclaim of a weaker extractor); 357: random-map open ground from a mix of flat tiles; 356: factories take Guard (a guard rally for their output); 355: random-map deposits on buildable ground, aqua ore on the sea floor; 354: Targeting Facility radar targeting (TotalA.exe 0x40ad80 fallback to the radar list); 353: random Lava/Metal maps on their real land families, lava seas, per-world sea level; 352: random-map WATER (coast sections by corner pattern), deposits spaced 6 cells, no aqua ore where a world has patches; 351: random maps lay trees, rocks and metal deposits by world (METAL / TREES / ROCKS), portable draws; 350: doubled True sight casts rays to every cell of its disc (no lattice); 349: DOUBLE SIGHT/RADAR passes retail's sight caps (True rays scaled x2, Circular discs past 14 cells); 348: a seen enemy inside mincloakdistance blocks the cloak 90 ticks (TotalA.exe 0x467680); 347: units under construction see (TotalA.exe 0x482ac0 at creation); 346: LINE OF SIGHT option (GameOptions::losType, True LOS rays from los.tdf) and +LOSType, submerged units need sonar; 345: TA Circular sight (anims/vismasks.gaf at the projected centre) and campaign vision (mapping=1 is the shroud on); 344: TA's cheat codes (Cmd::PowerCode admits Meteor, ATM's unitId names the viewed player, LOS takes no argument, DoubleShot/HalfShot independent) and the meteor storm; 343: ten players (kMaxSlots 10: RoomState/replay slot tables, u16 Chat/VoiceUp recipient masks; sim::kNeutralPlayer 10); 342: Cmd::StandingOrder (TA's separate move / fire standing orders); 341: Cmd::Land (a flyer's landing on an air base); 340: Cmd::ReclaimUnit (TA's RECLAIMUNIT; the server admits DGun and ReclaimUnit); 339: Cmd::DGun (TA's D-gun order; plain Attack no longer fires commandfire); 338: random maps only from TA sections (Kingdoms generator and its sanitize sizing gone); 337: GameOptions/replay header drop the Kingdoms Crusades byte; 336: Legion: unfinished ground bodies (conjures, sites) block and are walked round
constexpr uint32_t kMaxFrame = 1u << 18;   // 256 KB frame cap (hardening) on what a client sends
// What the SERVER may send a client: a tick bundle carries every server-run AI's
// orders, and ten AIs moving thousands of units (the top Benchmark) can pass 256 KB
// in one tick. The server sends, and a client accepts, frames up to this; frames
// from clients keep kMaxFrame (Conn::allowServerFrames).
constexpr uint32_t kMaxServerFrame = 8u << 20;
// Players per game: retail's ten (TotalA.exe's ten 0x14b-byte player records at
// game+0x1b63; StartPos1..10). Equals sim::kMaxPlayers (static_assert in matchconfig.cpp).
constexpr int kMaxSlots = 10;
// A set of seats on the wire (Chat and VoiceUp recipients): bit N = slot N.
// kEverySlot is "the whole room" (spectators included, as the Chat rules say).
using SlotMask = uint16_t;
constexpr SlotMask kEverySlot = 0xffff;
constexpr int kServerHz = 30;              // sim/tick rate
constexpr int kHashPeriod = 30;            // ticks between StateHash reports; the
                                           // referee hashes only these ticks too
// The disconnect wait. The server stops the room when it has heard
// nothing from a seated player for kStallMs (a healthy client is never that quiet: it
// reports progress every few ticks and answers a ping within the ping interval), or at
// once when the connection closes without a Leave, and waits for it to come back before
// a server AI takes the seat. kDropWaitMs is each seat's wait for the whole game, spent
// over all of its stalls from each one's last contact (whole seconds per stall, rounded
// up): a stall waits only what is left less the silence before it, and one whose silence
// has used it all is taken over at once. A shorter silence that still holds the game
// (flow control) is charged past a 1 s grace (server.cpp trackHolds). A test server may shorten
// both (TA_STALL_MS, TA_DROP_WAIT_MS); the client reconnects within the same window.
constexpr uint32_t kStallMs = 8000;
constexpr uint32_t kDropWaitMs = 30000;
// Commands one client may land in one tick. The server enforces it as flood
// protection and DISCARDS the excess, so the client has to know it too and spread
// a bigger batch over several ticks -- otherwise ordering a large selection
// silently loses everything past the cap. Shared here so the two cannot drift.
constexpr int kCmdCapPerTick = 64;
// How many commands the server will hold for one client that has run ahead of the
// drain. The client's send credit is capped at exactly this, which is what makes
// overflow unreachable for an honest client: it can never have more outstanding
// than the server can hold, whatever its frame rate or how its uplink batches.
constexpr int kCmdQueueCap = 8 * kCmdCapPerTick;

// Commands a client may send after `ticks` sim ticks have passed, carrying `have`
// unspent credit. Shared so the two sides cannot drift: the server drains
// kCmdCapPerTick per tick, so credit accrues at exactly that rate.
//
// Crediting by ELAPSED TICKS rather than per call is the point. Gating on "once
// per tick" still let the frame rate set the throughput -- one batch per rendered
// frame, so at 10fps a client offered 640 commands/sec against a server willing to
// take 1920, and a 2000-unit order crawled out over three seconds while a Stop
// issued behind it waited its turn.
//
// This is a RATE limit and nothing more. It does NOT bound how much is in flight:
// over a 16-tick uplink stall a client spends and re-accrues, sending 1024 while
// the server's 512 queue sees none of it, and half is dropped when the stall
// clears. Outstanding is bounded separately, by cmdSendWindow below.
inline int cmdSendCredit(int have, uint32_t ticks) {
    const long long c = (long long)have + (long long)ticks * kCmdCapPerTick;
    return int(c > kCmdQueueCap ? kCmdQueueCap : c);
}

// How many commands may be sent right now given `inFlight` already sent but not
// yet seen coming back, and `credit` from the rate limiter above. The window is
// the server's queue, so a client physically cannot overrun it however long its
// uplink stalls.
//
// The acknowledgement is free and already on the wire: this is a lockstep relay,
// so the server broadcasts each tick's bundle to EVERY peer including the sender.
// A client's own commands coming back in a bundle are proof the server took them.
// No new message, no version bump.
inline int cmdSendWindow(int credit, int inFlight) {
    const int room = kCmdQueueCap - inFlight;
    const int n = credit < room ? credit : room;
    return n > 0 ? n : 0;
}

// Explicit selection orders (Cmd::Order). One click of the player's
// over a selection travels as ONE order whatever its size, instead of one command
// per unit through the 64-a-tick drain above: a 10,000-unit Move used to need 157
// ticks of drain at best (308 with the uplink window), so its members started out
// over several seconds and became several crowds.
//
// Uplink: a transaction, in one client's FIFO stream --
//   OrderBegin   u32 serial, template command (Writer::cmd), u8 shape, u32 members
//   OrderMembers u32 serial, u32 count, count member ids (putMembers: varint deltas,
//                continuing from the previous chunk's last id) -- at most
//                kOrderChunkMembers per message, so a frame stays far under kMaxFrame
//   OrderCommit  u32 serial, u32 members, u64 orderDigest(members)
//   OrderAbort   u32 serial
// The server checks the framing (one open transaction per client, serials strictly
// increasing per player per game, counts, digest, the template) and the limits
// below; a committed order joins that client's FIFO behind the commands sent before
// it and is drained whole into one tick, which is its ACTIVATION tick, by a byte
// budget per tick (kTickOrderBytes) shared by the room's clients in rotation. The
// sim checks ownership and existence per member at activation (applyCommand), where
// that state is. Chunks never reach the sim, so no partial order is ever visible.
//
// Limits (an honest client keeps them through orderSendWindow): members per
// order, orders and record bytes outstanding per client (staged at the server,
// queued there, or sent and not yet seen back). The server can still drop an
// order the window allowed -- over the per-second byte budgets, which several
// connections of one account (or one address, without accounts) and the whole
// server share -- and then says so (Msg::InputDropped), which is what releases
// it from the client's window: an order the server drops never comes back in a
// bundle, and without the notice it would hold its place in the window for the
// rest of the game, and with enough of them the outbox, Stop included, for good.
constexpr uint32_t kOrderMaxSerial = 0x7ffffffeu;  // the top bit tags an explicit area key (sim/convoy.h); 0 = none
constexpr uint32_t kOrderMaxMembers = 16384;
constexpr uint32_t kOrderChunkMembers = 2048;
constexpr size_t kOrderMaxBytes = 96 * 1024;       // one order's bundle record (16384 ids of 5 bytes fit)
constexpr size_t kTickOrderBytes = kOrderMaxBytes; // order records in one tick bundle: any order fits an empty tick
// An order's bundle record before its members: kind, player, serial, template, shape,
// count (orderVerb never appends x2/z2). Each member then adds its varint delta.
constexpr size_t kOrderRecordHeader = 2 + 4 + 35 + 1 + 4;
// The window is mostly bytes (the server's memory per client); the order count is
// generous so that many small clicks are never throttled by it: at 8 orders a
// 16-tick round trip carried only half an order a tick, and the scale suite's
// many-10000 (400 squads clicked over 600 ticks) waited up to 196 ticks for it.
constexpr int kOrderWindow = 64;
constexpr size_t kOrderWindowBytes = 4 * kOrderMaxBytes;
// May another order of `bytes` record bytes go out with `inFlight` orders of
// `inFlightBytes` outstanding?
inline bool orderSendWindow(int inFlight, size_t inFlightBytes, size_t bytes) {
    return inFlight < kOrderWindow && inFlightBytes + bytes <= kOrderWindowBytes;
}
// The verbs an order may carry: the per-unit commands the client gives a whole
// selection. Each member gets exactly that command (Offsets: Move only).
bool orderVerb(Cmd c);
// A command coordinate the sim can take: finite and inside signed 16.16 (the
// server's check for PlayerCommands and order templates alike).
inline bool commandCoordinate(float v) { return v == v && v >= -32768.0f && v < 32768.0f; }

// Flow control (WE S3). A client reports the tick it has PROCESSED every
// kProgressPeriod ticks with Msg::Progress, and the server runs at most
// flowLeadTicks() past that report instead of a flat kMaxLeadTicks past a hash
// sent every kHashPeriod. A client-bound game then queues a few dozen ticks
// instead of 120-150 (0.15 s of command latency at 8x instead of 0.5 s).
//   lead = clamp(kProgressPeriod + 2 * rttTicks + kFlowReserve, 16, 120)
// rttTicks is the client's measured round trip (its ping, which also carries one
// rendered frame of polling delay) in ticks at the room's speed. The reserve is
// fixed: an earlier cut let the client add its jitter-buffer depth, but under flow
// control bundles arrive in bursts, the measured jitter grows, and the lead fed
// back into itself (a slow client's backlog crept from 27 to 40 over 2 minutes).
// The RTT comes from the client, so a lying client can only buy back the old fixed
// lead of 120, never more.
constexpr int kProgressPeriod = 4;
constexpr uint32_t kFlowLeadMin = 16, kFlowLeadMax = 120, kFlowReserve = 16;
inline uint32_t flowLeadTicks(int speedTenths, uint32_t rttMs) {
    if (rttMs > 60000) rttMs = 60000;
    const uint64_t sp = uint64_t(speedTenths > 0 ? speedTenths : 10);
    // ticks per second = 30 * speed / 10 = 3 * speedTenths; round the RTT up.
    const uint64_t rttTicks = (uint64_t(rttMs) * 3 * sp + 999) / 1000;
    const uint64_t lead = uint64_t(kProgressPeriod) + 2 * rttTicks + kFlowReserve;
    return uint32_t(lead < kFlowLeadMin ? kFlowLeadMin : lead > kFlowLeadMax ? kFlowLeadMax : lead);
}

// Message kinds. Lobby and game messages share one stream per connection.
enum class Msg : uint8_t {
    // handshake / session
    Hello = 1,          // C->S: version, buildId, dataHash, name
    Welcome,            // S->C: sessionId, your name accepted
    Reject,             // S->C: reason string (version/data mismatch, etc.)
    Ping, Pong,         // keepalive (either direction)
    Bye,                // clean shutdown, reason string
    // lobby
    ListGames,          // C->S
    GameList,           // S->C: list of GameInfo (allowSpectators last)
    CreateGame,         // C->S: name ("" = the server's "<name>'s Game"), password, mapId, mission,
                        // options, capacity, spectate, priv. A name or password past the limits
                        // below is refused with JoinResult(0, 0, why).
    JoinGame,           // C->S: gameId, password
    JoinResult,         // S->C: u8 ok, u8 slot (0xFF = watching), str why, u32 roomRev
    LeaveGame,          // C->S
    SlotUpdate,         // C->S: slot edit (own, or any if host): u8 slot, type, faction, color,
                        // team, ready, aiLevel, u32 roomRev (the revision the sender last saw:
                        // a READY sent on an older view is stored as not ready)
    LobbyState,         // S->C: RoomState (full slot table + settings; broadcast). In a running game too, as
                        // the host changes: hostId is the connection holding the host's powers (the
                        // host's seat's, or a successor's); none of the room's (0, or one gone) while
                        // nobody connected holds them.
    Chat,               // C->S: str text, u16 recipients (SlotMask), u8 spectators; S->C: str name, str text
    Kick,               // C->S (host): slot
    StartGame,          // C->S (host)
    GameStarting,       // S->C: final setup + seeds + resume token
    Loaded,             // C->S: u64 gameplay-data hash, u64 map digest (sim::mapDigest; 0 = none): loaded, ready to tick
    // in-game
    PlayerCommands,     // C->S: n commands (player byte overwritten by server)
    TickBundle,         // S->C: tick, commands (sorted), events
    StateHash,          // C->S: tick, hash
    Desynced,           // S->C: tick, reason
    PlayerStatus,       // S->C: u8 slot, u8 status, u32 value (informational). status 0 connected,
                        // 1 dropped, 2 loaded, 3 loading (value = its percent, from LoadProgress)
    // durability (M5)
    Rejoin,             // C->S: u32 gameId, u64 resume token, u32 fromTick (the first tick whose
                        // bundle this client does not have). Only a seat still held for the
                        // disconnect wait (or still seated: the old connection is replaced) ->
                        // Reseated, then the bundles from fromTick; refused with JoinResult.
    Pause,              // S->C: cause, player (host-requested pause; ticks stop)
    Resume,             // S->C: cause, player (game resumes)
    Spectate,           // C->S: gameId, password -> GameStarting (slot 0xFF) + log
    SetGameOptions,     // C->S (host): full GameOptions (lobby: rebroadcast; in-game: speed)
    SpeedUpdate,        // S->C: game speed changed in-game (speed byte) -> client re-paces
    MissionOutcome,     // S->C: campaign mission won/lost (int8: +1 victory, -1 defeat)
    SetPause,           // C->S (host/only-human): u8 want -- pause or resume the game.
                        // Distinct from the disconnect wait (Msg::Waiting): it never
                        // expires, because nobody is disconnected; it ends if the host leaves.
    // account login (SCRAM-SHA-256; see src/net/auth.h). Listed here, not beside
    // Hello where they belong logically: these values are written into replay
    // files, so renumbering the existing ones is a wire change.
    AuthRequired,       // S->C: this server wants an account -- sent INSTEAD of Welcome
    AuthBegin,          // C->S: username, client nonce
    AuthChallenge,      // S->C: does the account exist?, salt, iterations, server nonce
    AuthProof,          // C->S: the client's proof  (existing account)
    AuthRegister,       // C->S: StoredKey + ServerKey  (creating a new account)
    AuthResult,         // S->C: status, server signature, message [, sign-in token: a success
                        // on an encrypted connection only (src/net/auth.h)]
    MapOffer,          // both: room, map id, SHA-256, byte count
    MapRequest,        // both: room, SHA-256, xfer; request the offered package (xfer: the
                       // requester's transfer id, net/mappackage.h Receiver)
    MapChunk,          // both: room, xfer, offset, <=64 KiB raw bytes
    MapReady,          // C->S: room, verified SHA-256
    MapError,          // both: room, explanation
    ModOffer, ModRequest, ModChunk, ModReady, ModError,   // as the Map* ones; the label is "mods"
    Progress,           // C->S: u32 tick (last tick PROCESSED), u32 rttMs (the client's smoothed ping),
                        // u32 received (the newest tick whose bundle has ARRIVED, >= tick).
                        // Flow control only (WE S3), every kProgressPeriod processed
                        // ticks: it moves the sender's ack tick and its
                        // lead (flowLeadTicks), is never hash-checked and never recorded. A tick
                        // the server has not closed is ignored, as for StateHash. `received`
                        // tells a slow link (bundles late to arrive) from a slow machine
                        // (bundles waiting to run): voice is paused only for the first.
    // Selection-order transaction (formats beside kOrderMaxMembers).
    OrderBegin,         // C->S
    OrderMembers,       // C->S
    OrderCommit,        // C->S
    OrderAbort,         // C->S
    InputDropped,       // S->C: u32 commands, u32 order serial (0 = none). Input of this
                        // connection the server dropped over a budget or a window (a
                        // PlayerCommands message, or an order transaction at its
                        // Commit): it will never come back in a bundle, so the sender
                        // releases it from its send windows (cmdInFlight, OrderWindow)
                        // instead of waiting for an acknowledgement that cannot come.
    // Voice chat (constants below). Presentation only: the server relays
    // these beside the game and never puts them in a tick bundle, a replay or the
    // referee, and drops them rather than let them delay game traffic.
    VoiceListen,        // C->S: u8 on. Whether this connection wants voice at all (voice chat
                        // switched on). Off by default, so a client that never asks -- the
                        // headless harness -- is sent no voice.
    VoiceUp,            // C->S: u16 seq | u16 recipients | u8 flags | u16 len | len bytes Opus.
                        // recipients (u16 SlotMask since 343) is the talker's diplomacy VOICE mask,
                        // with the same rules as Chat's: kEverySlot (or a room not yet running) is the whole room,
                        // spectators included; otherwise the seated players whose bit is set.
                        // Never echoed to the talker. len <= kVoiceMaxOpus; 0 exactly with END
                        // (which is never combined with START).
    VoiceDown,          // S->C: u32 talker client id | u8 talker slot (0xFF = spectator) | u16 seq |
                        // u8 flags | u16 len | len bytes | str name (only with kVoiceHasName).
    MoveSeat,           // C->S: u8 slot. A seated player (the host too) takes that OPEN seat
                        // (type 0, inside the map capacity), in the lobby only and never in a
                        // campaign mission room; anything else is ignored.
                        // Side, colour, team and READY move with the player; the old seat
                        // opens with the target's colour and team. The server answers the
                        // mover with JoinResult (ok, new slot) and then broadcasts LobbyState.
                        // The host may also give kWatchSeat (leave its seat and watch), and a
                        // watching host may take an OPEN seat again (323).
    // Disconnect wait (docs/multiplayer-design.md section 4).
    Waiting,            // S->C: u8 n, then n x (u8 slot, u32 ms left), then u8 running, u32 ms.
                        // The seated players the room is waiting for, each with its own
                        // countdown to the AI takeover; sent to the whole room whenever the set
                        // changes (n = 0: nobody, the game goes on) and to a spectator or a
                        // reseated player as it arrives. While n > 0 the server closes no tick.
                        // The tail is the recipient's own wait budget: running 1 = its seat is
                        // being waited for and ms is that countdown, else ms is what its seat
                        // has left to spend (the window its client reconnects within).
    Reseated,           // S->C: u8 slot, u64 rotated resume token, u32 fromTick, u32 logEnd. The
                        // answer to a good Rejoin: the client keeps its world, and the bundles
                        // from fromTick follow (those before logEnd are history it catches up on).
                        // Before them come what no bundle carries: LobbyState (the room as it is
                        // now: the game speed, and the host -- this new connection when the seat is
                        // the host's), Pause while the host has the game paused, then Waiting.
    // The sign-in token (src/net/auth.h), on an encrypted connection only. Answered by
    // AuthResult; a failure counts against the login throttle.
    AuthToken,          // C->S: username, token  (sign in with it, instead of AuthBegin)
    AuthRevoke,         // C->S: username, token  (the player quit: it is no longer good)
    // Room editing (323): the host changes its room's map and name in the lobby.
    SetRoomMap,         // C->S (host): u32 serial, str mapId, u8 capacity, u8 mapScenario,
                        // u8 randomStarts. Answered by a LobbyState carrying the serial
                        // (RoomState::mapSerial), after a RoomError when refused.
    SetRoomInfo,        // C->S (host): u8 flags (kRoomInfoName | kRoomInfoPassword), str name,
                        // str password. Only the flagged fields apply.
    RoomError,          // S->C: u8 request (RoomRequest), u32 serial (SetRoomMap's; 0 for
                        // SetRoomInfo), str reason. A refusal the host can act on; never fatal,
                        // always followed by a LobbyState to the same client.
    // The end of a watched game (docs/multiplayer-design.md section 4, "Game end").
    GameOver,           // S->C: u32 ticks, u8 winning team (0xFF = nobody). The server has ended
                        // this running game and closes no more ticks: its bundles 0..ticks-1 are
                        // the whole game (a watcher still catching up is sent the rest of them),
                        // and the team is World::winningTeam() after the last one. Sent to
                        // everyone still in the room -- its watchers -- when the match has its
                        // result with no human seated (one team left, or nobody), or when the
                        // last seated player has gone with a watcher still there. Never recorded
                        // and no sim state: the replay simply ends at that tick.
    // The loading screen's player strip (TotalA.exe 0x497ce0; retail's packet 0x2a).
    LoadProgress,       // C->S: u8 percent (0..100), the mean of the six load parts. Seated
                        // players only, between GameStarting and Loaded; relayed to the room
                        // as PlayerStatus status 3. Presentation only, never recorded. Added
                        // without a version bump: an older server ignores it (no case), an
                        // older client reads only status 2.
};

// Room editing (323). MoveSeat to kWatchSeat: the host leaves its seat and watches.
constexpr uint8_t kWatchSeat = 0xFF;
constexpr size_t kRoomNameMax = 32;           // bytes, printable ASCII (0x20..0x7e)
// A player's name on a server without accounts, where it is whatever the Hello says
// (an account server uses the validated account name, net/auth.h): the server keeps
// its printable ASCII, without leading or trailing spaces, up to kPlayerNameMax bytes
// -- "" when nothing is left, and the server then names the player itself. Filtered
// rather than refused, so a client sending an OS or typed name still connects. The
// name goes into every room table, chat line, voice frame and the server's log, so it
// may not be 4 KiB (Reader::str's limit) nor carry control bytes.
constexpr size_t kPlayerNameMax = 32;
inline std::string cleanPlayerName(std::string_view name) {
    std::string out;
    for (const unsigned char ch : name) {
        if (ch < 0x20 || ch > 0x7e || (ch == ' ' && out.empty())) continue;
        if (out.size() == kPlayerNameMax) break;
        out += char(ch);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}
constexpr size_t kRoomPasswordMax = 128;      // bytes, printable ASCII (as the CONNECT box allows)
constexpr uint8_t kRoomInfoName = 1, kRoomInfoPassword = 2;   // SetRoomInfo flags
enum class RoomRequest : uint8_t { Map = 1, Info = 2 };       // RoomError
// RoomState::changeBits: what the last roomRev bump changed.
enum RoomChange : uint8_t { kChangeMap = 1, kChangeScenario = 2, kChangeOptions = 4,
                            kChangePlayers = 8, kChangeMods = 16, kChangeCapacity = 32 };
// Printable ASCII only (0x20..0x7e), as room names and passwords must be.
inline bool printableAscii(const std::string& s) {
    for (unsigned char ch : s) if (ch < 0x20 || ch > 0x7e) return false;
    return true;
}

// Voice chat (Msg::VoiceUp / VoiceDown): Opus, 48 kHz mono, one 20 ms frame per message.
constexpr size_t kVoiceMaxOpus = 400;      // bytes of one frame's packet (24 kbit/s is ~60)
constexpr uint8_t kVoiceStart = 1;         // first frame of a transmission (resets the receiver)
constexpr uint8_t kVoiceEnd = 2;           // the talker released push-to-talk; carries no audio
constexpr uint8_t kVoiceHasName = 4;       // VoiceDown: the talker's display name follows
constexpr uint8_t kVoiceSpectators = 8;    // VoiceUp (316): spectators hear it too (the Diplomacy SPECTATORS row);
                                           // stripped before VoiceDown

// The outcome of a login, as carried by Msg::AuthResult.
enum class AuthStatus : uint8_t {
    Ok = 0,             // signed in to an existing account
    Created = 1,        // no such account, so one was created -- and you are signed in
    BadPassword = 2,    // the account exists and the proof did not check out
    BadUsername = 3,    // the name breaks the naming rules (not "no such account")
    Throttled = 4,      // too many failed attempts; the payload carries the wait in ms
    NameTaken = 5,      // someone registered the name between challenge and register
    ServerError = 6,    // the server could not save the account
};

// A slot in a game's setup. type: 0=open, 1=human, 2=ai, 3=closed.
struct SlotInfo {
    uint8_t type = 0;
    uint8_t faction = 0;   // 0=ara 1=tar 2=ver 3=zon 4=cre
    uint8_t color = 0;     // 0..9 palette slot
    uint8_t team = 0;      // 0..kMaxSlots-1
    uint8_t ready = 0;
    uint8_t aiLevel = 2;   // AI difficulty: 0=passive (Defensive) 1=easy 2=normal 3=hard 4=absurd
                           // 5=absurdly defensive 6=classic (ai::Difficulty)
    std::string name;      // player display name ("" for open/ai)
};

// A game as seen in the browser.
struct GameInfo {
    uint32_t id = 0;
    std::string name;
    std::string mapId;
    uint8_t players = 0, capacity = 0;
    uint8_t running = 0;      // 0=lobby (joinable), 1=running (view only)
    uint8_t passworded = 0;
    uint32_t uptimeSec = 0;
    uint8_t allowSpectators = 1;   // 0 = the room refuses Spectate (GameOptions::allowSpectators)
};

// Live game speed, in tenths (10 = 1x). Retail's -10..+10 setting is linear:
// level d runs (d+10)/10 x normal, 0.1x steps up to 2x (multiplayer floors at
// 0.1x). The UI shows d = speed - 10. kMaxDevGameSpeed is only for the headless
// timing harnesses (TA_SPEED) on a test/loopback server. kMaxBenchmarkGameSpeed is the
// menu Benchmark's +100 (11x), allowed only in a benchmark room (private, local only).
inline constexpr int kMinGameSpeed = 1, kMaxGameSpeed = 20, kMaxDevGameSpeed = 80, kMaxBenchmarkGameSpeed = 110;
// Ctrl held with + carries past retail's +10, one level a step, up to +100 (an engine
// feature): the server accepts it in any room, as the host's unlocked speed.
inline constexpr int kMaxCtrlGameSpeed = 110;
// One Ctrl+ step past +100 is MAX: the server paces it at 1000x (10000 tenths), so the
// game runs as fast as the slowest machine in it can go -- the pacer rebases instead of
// paying back a deficit it cannot meet, and flow control holds the server to the
// clients' progress. The level travels as 111; paceTenths() is the rate it stands for.
inline constexpr int kUncappedGameSpeed = 111, kUncappedPaceTenths = 10000;
inline constexpr int paceTenths(int speed) { return speed >= kUncappedGameSpeed ? kUncappedPaceTenths : (speed < 1 ? 1 : speed); }

// Per-game settings chosen by the host.
constexpr uint8_t kStressImmediate = 1, kStressStaged = 2;
// Start Locations, GameOptions::randomStarts (see there). normalizeStartMode reads
// any nonzero value other than these three as RANDOM.
constexpr uint8_t kStartsFixed = 0, kStartsRandom = 1, kStartsBySlot = 2;
constexpr uint8_t normalizeStartMode(uint8_t v) {
    return v == kStartsBySlot ? kStartsBySlot : v ? kStartsRandom : kStartsFixed;
}

struct GameOptions {
    // Total Annihilation start resources, in hundreds (retail's lobby keeps the value
    // / 100 and multiplies on start: docs/retail-economy.md section 9). 10 = 1000.
    uint8_t startMetal100 = 10, startEnergy100 = 10;
    uint8_t forfeitSelfDestruct = 0;   // 0=units go inert on forfeit, 1=self-destruct
    // Game mods for this game: 0=off (no game packs), 1=on (the host's selected
    // mods/game packs are transferred to and mounted by every player). Cosmetic
    // mods are each player's own choice and never travel. The lobby always sends 1
    // (multiplayer works like single player; the host's always-enabled game packs
    // travel in the same package); 0 comes from a debug --mods launch, and the
    // server forces 0 for campaign mission and Benchmark rooms.
    uint8_t gameMods = 0;
    // Game speed in tenths (10 = 1.0x). Changes the server's tick CADENCE (and the
    // client's playout rate); the per-tick dt stays 1/kServerHz so the sim math is
    // identical -- only how fast ticks happen in wall-clock changes. Deterministic.
    uint8_t speed = 10;
    uint8_t speedUnlock = 0;   // 1 = the host may change speed in-game with -/+
    // Per-player unit limit (production/build halts a player at this many live units).
    // One of 250/500/1000/2000; 2000 default. Serialised as u32.
    uint16_t unitCap = 2000;
    // When 0 (default) losing your Commander loses the game; 1 makes it just a unit.
    uint8_t commanderExpendable = 0;
    // Stress test (SP all-AI spectate): spawn each AI at ~95% of the unit cap in its
    // faction's combat units at the start, to load-test the sim. 0 = off;
    // kStressStaged (2, what TA_STRESS asks for) spreads the fill over the first
    // kStressStageTicks ticks; kStressImmediate (1) spawns it all at setup.
    uint8_t stressTest = 0;
    // Fog of war (client-only display, never hashed -- every client applies the
    // same room rule, so it stays fair): 0 = NOT EXPLORED (terrain starts hidden),
    // 1 = EXPLORED (terrain starts mapped). Both retain seen terrain under fog;
    // 2 = FULL VISION (no fog at all: the whole map and every unit are visible).
    // Host-set in the room.
    // Start Locations (the name is from when it was a RANDOM toggle; the byte keeps its
    // place): kStartsFixed (0) = the SEATED slots take the map's starts in slot order
    // and an empty seat takes none, as retail does -- a human in slot 1 and an AI in
    // slot 10 start at StartPos1 and StartPos2; kStartsRandom (1) = the starts are
    // shuffled for the match; kStartsBySlot (2, not retail) = slot N takes StartPos N
    // whichever seats are empty, and a slot past the map's last start takes the lowest
    // start no seated slot claims (sim::startSpotsFor). Other values read as RANDOM
    // (normalizeStartMode). Deterministic -- derived from the match seed and the slot
    // table, so every peer agrees.
    uint8_t randomStarts = 0;
    uint8_t fogExplored = 1;
    // LINE OF SIGHT (retail's LOSType, game +0x14281 bit 2): 1 TRUE -- los.tdf's rays
    // over the terrain, retail's default -- 0 CIRCULAR, vismasks.gaf. A campaign
    // mission is always TRUE. Sim-affecting (MatchConfig::trueLos, in the replay header).
    uint8_t losType = 1;
    sim::PathfindingMode pathfindingMode = sim::PathfindingMode::Retail;
    uint8_t doubleSight = 0;   // skirmish/MP only; ignored for campaign missions
    // Benchmark INTENSITY: 0=off, 1=Low..6=Extra Absurd -- an all-AI perf run with a spawn ramp
    // (see MatchConfig::benchmark). Deterministic, so it IS part of the hashed sim.
    uint8_t benchmark = 0;
    // ALLOW SPECTATORS (host-set; 1 = on, the default):
    // 0 makes the server refuse every Spectate into this room -- a browser's WATCH, a
    // seated player who left and asks to watch, a dropped spectator reconnecting. The
    // host's own create-as-spectator seat is the host's choice and is exempt; seated
    // players' Rejoin is untouched. Changeable in the lobby, fixed once the game starts
    // (in-game SetGameOptions changes only speed). An admission rule, never part of the
    // sim.
    uint8_t allowSpectators = 1;
    // MAP SCENARIO: 1 = play the map's own scenario (.crt placements and rules, the
    // Use Only .tdf) instead of a skirmish. Chosen when the room is created; in the lobby
    // it changes only with the map (Msg::SetRoomMap: the capacity it implies moves seats
    // with it), never through SetGameOptions. The server clears it for missions,
    // generated maps, stress and benchmark rooms, forces randomStarts off with it, and
    // refuses START when the verified map has no scenario content or a seat the
    // scenario needs is empty. Sim-affecting
    // (MatchConfig::mapScenario, in the replay header). A Test Map copy's [TAPlaytest]
    // opt-in plays its scenario even with this 0.
    uint8_t mapScenario = 0;
    // CHEAT CODES (retail's battle-room "Cheat Codes" box, LOUNGE2.GUI CHEATING; the
    // host's option bit 13, TotalA.exe 0x49730f): 1 lets every player type the ten
    // +codes (sim/powercodes.h) in the chat box. Host-set in the lobby (a skirmish
    // room adopts it from SetGameOptions), fixed once the game starts. The server
    // clears it for campaign missions -- retail never allows cheats in one
    // (0x497462) -- and drops every Cmd::PowerCode while it is 0.
    // Sim-affecting (MatchConfig::powerCodes, in the replay header).
    uint8_t powerCodes = 0;
};

// A sim-affecting server decision, sequenced inside a TickBundle so every peer
// (and the referee) applies it on the same tick and the log replays identically.
struct Event {
    // Leave/Forfeit leave the player's army inert. Kind 3 is reserved and refused on
    // the wire (getBundle).
    // AiTakeover: the player stopped communicating and the disconnect
    // wait ran out, so a server-run Normal AI plays the seat from this tick. The units
    // keep their orders; the sim only marks the player computer-owned (automaticGates).
    enum class Kind : uint8_t { Forfeit = 1, Leave = 2, /* 3 reserved */ AiTakeover = 4 };
    Kind kind = Kind::Forfeit;
    uint8_t player = 0;
};

// ------- little-endian byte buffer writer/reader ---------------------------

struct Writer {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); }
    void u64(uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(uint8_t(v >> (8 * i))); }
    void f32(float v) { uint32_t x; std::memcpy(&x, &v, 4); u32(x); }
    void varint(uint32_t v) { while (v >= 0x80) { u8(uint8_t(v | 0x80)); v >>= 7; } u8(uint8_t(v)); }
    void str(const std::string& s) {              // u16 length + bytes (capped)
        uint32_t n = uint32_t(s.size() > 4096 ? 4096 : s.size());
        u8(uint8_t(n)); u8(uint8_t(n >> 8));
        b.insert(b.end(), s.begin(), s.begin() + n);
    }
    // Raw bytes, u16 length + payload -- nonces, salts and digests in the login
    // handshake. Same framing as str(), but it carries values with embedded NULs.
    void bytes(const void* p, size_t n) {
        uint32_t m = uint32_t(n > 4096 ? 4096 : n);
        u8(uint8_t(m)); u8(uint8_t(m >> 8));
        const uint8_t* q = static_cast<const uint8_t*>(p);
        b.insert(b.end(), q, q + m);
    }
    void bytes(const std::vector<uint8_t>& v) { bytes(v.data(), v.size()); }
    // Whole-file payloads (mod package entries): u32 length + payload,
    // never truncated. Not for login fields -- those keep str()/bytes() and their
    // 4 KiB cap. The caller bounds the total (e.g. maps::kMaxBytes).
    void blob(const std::vector<uint8_t>& v) {
        u32(uint32_t(v.size()));
        b.insert(b.end(), v.begin(), v.end());
    }
    void cmd(const Command& c);
};

struct Reader {
    const uint8_t* p; const uint8_t* end;
    bool ok = true;
    Reader(const uint8_t* d, size_t n) : p(d), end(d + n) {}
    bool avail(size_t n) const { return size_t(end - p) >= n; }
    uint8_t u8() { if (!avail(1)) { ok = false; return 0; } return *p++; }
    uint16_t u16() {
        if (!avail(2)) { ok = false; return 0; }
        const uint16_t v = uint16_t(p[0] | (p[1] << 8)); p += 2; return v;
    }
    uint32_t u32() {
        if (!avail(4)) { ok = false; return 0; }
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= uint32_t(*p++) << (8 * i);
        return v;
    }
    uint64_t u64() {
        if (!avail(8)) { ok = false; return 0; }
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= uint64_t(*p++) << (8 * i);
        return v;
    }
    float f32() { uint32_t x = u32(); float v; std::memcpy(&v, &x, 4); return v; }
    // LEB128, at most 5 bytes; an overlong or out-of-range encoding fails.
    uint32_t varint() {
        uint32_t v = 0;
        for (int i = 0; i < 5; ++i) {
            if (!avail(1)) { ok = false; return 0; }
            const uint8_t b = *p++;
            if (i == 4 && b > 0x0f) { ok = false; return 0; }
            v |= uint32_t(b & 0x7f) << (7 * i);
            if (!(b & 0x80)) return v;
        }
        ok = false; return 0;
    }
    std::string str() {
        if (!avail(2)) { ok = false; return {}; }
        uint32_t n = uint32_t(p[0]) | (uint32_t(p[1]) << 8); p += 2;
        if (n > 4096 || !avail(n)) { ok = false; return {}; }
        std::string s(reinterpret_cast<const char*>(p), n); p += n; return s;
    }
    // Counterpart to Writer::bytes. `want` (when non-zero) is the exact length
    // the caller expects -- a digest is always 32 bytes, and accepting any other
    // length would mean parsing an attacker-chosen size into a fixed buffer.
    std::vector<uint8_t> bytes(size_t want = 0) {
        if (!avail(2)) { ok = false; return {}; }
        uint32_t n = uint32_t(p[0]) | (uint32_t(p[1]) << 8); p += 2;
        if (n > 4096 || !avail(n) || (want && n != want)) { ok = false; return {}; }
        std::vector<uint8_t> v(p, p + n); p += n; return v;
    }
    // Counterpart to Writer::blob: a u32 length no larger than `maxLen` and no
    // larger than what is actually left, checked before anything is allocated.
    std::vector<uint8_t> blob(size_t maxLen) {
        const uint32_t n = u32();
        if (!ok || n > maxLen || !avail(n)) { ok = false; return {}; }
        std::vector<uint8_t> v(p, p + n); p += n; return v;
    }
    Command cmd();
};

// ------- shared codecs -------------------------------------------------------
//
// GameOptions and SlotInfo have ONE byte layout, used by CreateGame, SetGameOptions
// and LobbyState/GameStarting. Each used to be written out
// field by field at every site, and fixes landed in some copies only. get() is RAW:
// it checks nothing but the pathfinder byte (an unknown mode clears r.ok; the byte is
// still stored so the server can reject with a reason). The server's clamps, and which
// fields a running lobby adopts (SetGameOptions' table), stay explicit at its two readers.
void put(Writer& w, const GameOptions& o);
void get(Reader& r, GameOptions& o);
void put(Writer& w, const SlotInfo& s);   // type faction color team ready aiLevel, name
void get(Reader& r, SlotInfo& s);

// The room header of LobbyState and GameStarting, one codec for the server's writer and
// the client's reader (copies drift). GameStarting appends its own tail after it.
struct RoomState {
    uint32_t id = 0;
    std::string name, mapId;
    std::string mission;           // campaign mission stem (empty = ordinary skirmish/MP)
    GameOptions opts;
    uint32_t hostId = 0;
    bool mapsReady = false;
    uint8_t capacity = kMaxSlots;  // the room's seats (slots >= capacity are CLOSED)
    bool passworded = false;       // the room has a password (never the password itself)
    // A change counter: every host change in the lobby but the name, the password, the
    // speed and the host's own READY moves it on, and unreadies the ready guests. A READY
    // sent on an older revision is stored as not ready (Msg::SlotUpdate).
    uint32_t roomRev = 0;
    uint8_t changeBits = 0;        // RoomChange bits of the change that made roomRev
    uint32_t mapSerial = 0;        // the last SetRoomMap serial the server answered
    SlotInfo slots[kMaxSlots];
};
// id name mapId mission, options, hostId, mapsReady, capacity, passworded, roomRev,
// changeBits, mapSerial, then the kMaxSlots slots.
void put(Writer& w, const RoomState& s);
void get(Reader& r, RoomState& s);

// ------- selection orders ----------------------------------------------------
//
// Member ids travel as varint deltas: the first from `prev` (-1 for an order's
// first member), every one at least 1, so the ids are strictly increasing and a
// duplicate cannot be encoded. putMembers writes u32 count then the deltas;
// getMembers appends `count` ids continuing from `prev` (updated), failing on a
// zero delta, an id past INT32_MAX or a truncated stream.
void putMembers(Writer& w, const int32_t* ids, size_t n, int32_t& prev);
bool getMembers(Reader& r, uint32_t count, int32_t& prev, std::vector<int32_t>& out);
// FNV-1a over the member ids (u32 LE): OrderCommit's integrity check.
uint64_t orderDigest(const std::vector<int32_t>& members);
// The template an order may carry: an order verb, unit id 0, finite in-range
// coordinates, Offsets only on Move.
bool validOrderTemplate(const Command& t, OrderShape shape);
// A whole order is valid to activate: serial 1..kOrderMaxSerial, a valid template,
// 1..kOrderMaxMembers strictly increasing non-negative ids, record within kOrderMaxBytes.
bool validOrder(const SelectionOrder& o);
// Bytes of the order's bundle record (Writer::cmd of its Cmd::Order command).
size_t orderRecordBytes(const SelectionOrder& o);

// The commands + sequenced events the server assigned to one tick.
struct Bundle {
    std::vector<Command> cmds;
    std::vector<Event> events;
};

// One TickBundle payload: u32 tick, u32 count + commands, u32 count + events. The
// referee writes it (roomtick), clients decode it live and replays decode it from
// the file. A truncated bundle always fails. `strict` (replay files) also fails a
// command kind or player out of range, a non-finite coordinate, a Train / Unqueue count
// outside 0..kMaxProductionBatch, an unknown event or a trailing byte, and validates
// every order whole. The live stream is NOT strict: the
// referee has already applied that bundle, so a client must too -- dropping it would
// stall the client at that tick.
void putBundle(Writer& w, uint32_t tick, const std::vector<Command>& cmds, const std::vector<Event>& events);
bool getBundle(Reader& r, uint32_t& tick, Bundle& out, bool strict);

}  // namespace ta::net
