#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace ta::net {

// Player command wire format, shared by the client and server and reused by the
// sim's applyCommand(). This was originally the payload of a 2-peer TCP lockstep
// session -- hence the file name -- but that Session is gone; the transport is
// now the server-sequenced client-server protocol in net/protocol.h.

enum class Cmd : uint8_t {
    Move, Attack, AttackMove, Patrol, Stop, Train, Build, Load, Unload, Guard,
    SetWeapon,     // retired (Kingdoms' weaponswitching): kept for the numbering, never applied
    RepeatTrain,   // ctrl+click a build icon: toggle infinite production of `type`
    Destroy,       // self-destruct unitId (Ctrl+D) -- via the command path so
                   // networked sims stay in lockstep
    Unqueue,       // remove `targetId` copies of `type` from unitId's build queue
                   // (Train also carries a count in targetId; 0 => 1)
    Assist,        // unitId (a mobile builder) resumes/assists building the
                   // existing construction site targetId (revives a decaying one)
    Disco,         // cosmetic emote: unitId dances for 10s (Shift+D); 0 = living Commander.
                   // queue=0 starts a real-time emote; queue=1 appends selection targets.
    Reclaim,       // mobile builder unitId reclaims feature targetId (metal / energy)
    Stance,        // set unitId's combat stance to targetId (0=offensive/1=defensive/
                   // 2=passive) -- gates auto-acquire and chase leash
    Cloak,         // canCloak unitId: targetId != 0 enables cloaking, 0 disables
    SetActive,     // onOffable unitId: targetId != 0 powers on, 0 powers down
    Repair,        // mobile builder unitId repairs damaged friendly targetId (restores
                   // HP, paid in energy through its books)
    Headbang,      // cosmetic emote: unitId headbangs 10s (Shift+H); 0 = living Commander.
    SetSquad,      // assign unitId to a control squad: targetId = 0 none, +N group N,
                   // -N formation N (N=1..10). A unit is in exactly one squad; formations
                   // move at their slowest member's speed and their stragglers rejoin.
    ReclaimArea,   // persistent area clear: x/z through x2/z2, chooses each next target in sim
                   // (an engine feature: TA has no RECLAIMAREA, docs/ta-port-plan.md)
    GiveUnit,      // unitId = owned eligible unit, targetId = allied recipient player
    ShareResources, // TA auto-share switch: targetId = econ::M (1) metal or econ::E (0) energy,
                    // queue bit 0 = on, bit 1 = also set the threshold to x; no unit required
    RetiredAreaBuild, // retired (Kingdoms' lodestone area build): kept for the numbering, never applied
    // An explicit selection order (Legion 10,000 stage 3): one
    // player intent over a whole selection, `order` holds it. Never sent in a
    // PlayerCommands message: the uplink carries it as an OrderBegin /
    // OrderMembers / OrderCommit transaction (net/protocol.h) and the server
    // puts the committed order into ONE tick bundle, its activation tick.
    Order,
    // A cheat code (sim/powercodes.h), honoured only in a match created with
    // CHEAT CODES on: targetId = the sim::PowerCode (Atm..NowISee, Meteor), queue
    // = the sim::PowerArg (Meteor's argument), unitId = ATM's recipient (1 + the
    // player the issuer views with +View, 0 itself). The server drops it when the
    // room's option is off, and the sim ignores it there as well. An ordinary
    // PlayerCommands item (base layout).
    PowerCode,
    // Protocol 305: the caster unitId raises the body of dead unit targetId
    // (retail RESURRECT: a resurrect, else an animate; World::resurrect). The
    // client sends it where retail's right-click resolver (0x4de530 mode 1)
    // would pick it over a reclaim. An ordinary PlayerCommands item (base layout).
    Resurrect,
    // Protocol 312: armed ATTACK on the ground: unitId fires at (x, z)
    // (retail 4de530 kind 3 with a point: SUPPRESS, World::suppress). An
    // ordinary PlayerCommands item (base layout); an order verb (Shared).
    AttackGround,
    // Protocol 312: the server's classic (Retail) AI tells the sims its squads
    // (World::setAiGroup): unitId != 0 puts that unit in squad targetId (0
    // none); unitId == 0 sets squad targetId's formation flag to queue != 0.
    // Applied only for a computer-owned player; never accepted from a client.
    AiGroup,
    // Protocol 315: the server's wall clock for a Benchmark run (World::benchmarkClock):
    // targetId = how many of the spawn plan's stages are due by now, queue != 0 = the run's
    // 60 real seconds are over. Sent only by the server, in a benchmark room; never
    // accepted from a client.
    BenchClock,
    // Protocol 339: a candgun unit (the Commander) fires its commandfire weapon
    // once at unit targetId (TotalA.exe AttackSpecial 0x403190; World::dgun);
    // protocol 402: with targetId 0, once at the ground point x / z.
    // An ordinary PlayerCommands item (base layout); an order verb.
    DGun,
    // Protocol 340: the reclaimer unitId takes live unit targetId apart
    // (TotalA.exe RECLAIMUNIT / VTOL_RECLAIMUNIT, 0x404730 / 0x414a80;
    // World::reclaimUnit): the order resolver 0x43f0e0 gives it for the armed
    // reclaim on a unit (action 12) and a non-attacker's right-click on an
    // enemy (action 1). An ordinary PlayerCommands item (base layout); an
    // order verb (Shift / Ctrl).
    ReclaimUnit,
    // Protocol 341: the flyer unitId lands on the own or allied air base
    // targetId, a repair pad or a carrier (TotalA.exe's default order on it,
    // 0x43f0e0 action 1 -> VTOL_LANDING, 0x43fb26; World::landOnAirBase). An
    // ordinary PlayerCommands item (base layout).
    Land,
    // Protocol 342: TA's standing orders, the sidebar's MOVEORD / FIREORD
    // (TotalA.exe 0x41a4d5 / 0x41a5d9): unitId's move state (queue 0,
    // Standing_MoveOrder 0x4030d0) or fire state (queue 1, Standing_FireOrder
    // 0x403100) becomes targetId (0..2; World::setStandingOrder). An ordinary
    // PlayerCommands item (base layout).
    StandingOrder,
    // Protocol 366 (engine feature, not retail): the flyer unitId flies to a random
    // repair pad of its own within 3840 px now (the sidebar's REPAIR on an aircraft;
    // World::airRepairNow). An ordinary PlayerCommands item (base layout).
    AirRepair,
    // Protocol 366 (engine feature): the flyer unitId's auto repair, targetId != 0
    // on (World::setAutoRepair). An ordinary PlayerCommands item (base layout).
    AutoRepair,
    // Protocol 367: the cancapture unit unitId captures unit targetId (TotalA.exe's
    // armed CAPTURE, resolver 0x43f0e0 action 13 -> Capture 0x404270;
    // World::capture). An ordinary PlayerCommands item (base layout); an order
    // verb (Shift / Ctrl).
    Capture,
};

struct SelectionOrder;

// Command::queue on an order verb (Move, Attack, AttackMove, Patrol, Build,
// Assist, Guard, Load, Unload, Reclaim, ReclaimArea,
// Resurrect, Repair, ReclaimUnit): the low two bits place the order -- kQueueReplace
// clears the queue, kQueueAppend adds it at the end (Shift), kQueueFront puts
// it at the head without clearing anything (Ctrl; retail 4d7a09 -> 4d7750) --
// and kQueueToggle marks a player's own click, whose Shift or Ctrl order
// instead removes a queued one of the same kind on its target or within 16 px
// of its point (retail 4d7a30). A producer's (or a repeating mobile builder's)
// Move, AttackMove, Patrol and Attack act on its rally list. Scripts send only
// kQueueReplace and kQueueAppend; the AI also a kQueueFront Move (a unit in its
// factory's lane to the door, TaRetailBrain::exitFirst). Other verbs keep their
// own uses of the byte (ShareResources, Disco, PowerCode).
inline constexpr uint8_t kQueueReplace = 0, kQueueAppend = 1, kQueueFront = 2, kQueuePlace = 3,
                         kQueueToggle = 4;

struct Command {
    Cmd kind = Cmd::Move;
    uint8_t player = 0;
    int32_t unitId = 0;
    int32_t targetId = 0; // target unit; for Unload, destination Y in signed 16.16
    float x = 0, z = 0;
    uint8_t queue = 0;
    char type[16] = {};   // unit type id for Train/Build
    float x2 = 0, z2 = 0; // ReclaimArea upper rectangle endpoint
    // Cmd::Order only: the order (immutable once built; shared by the copies a
    // command makes between the wire, the server's queue and the sim).
    std::shared_ptr<const SelectionOrder> order;
};

// PRODUCTION BATCH. A Train or Unqueue command's targetId is a count: 1, 5 (Shift) or
// 10 (Ctrl+Shift) from a build button, 1 from the AI; 0 reads as 1. Nothing sends more
// than kMaxProductionBatch, and three places hold a count to it, because World::train
// appends one queue entry per unit and a forged 0x7fffffff asked for 16 GiB of them:
//  - the server refuses a player's batch with a count outside 0..10 (server/commands.h);
//  - a replay file's bundle with one does not load (getBundle, strict);
//  - the sim applies at most kMaxProductionBatch whatever arrives (applyCommand), for the
//    live stream, which a client cannot refuse without stalling. Every count a game
//    ever carried is inside the range, so that clamp changes no game or replay.
inline constexpr int kMaxProductionBatch = 10;
inline bool productionCount(const Command& c) {
    return (c.kind != Cmd::Train && c.kind != Cmd::Unqueue) || (c.targetId >= 0 && c.targetId <= kMaxProductionBatch);
}

// How an order's members get their goal (only Move uses Offsets; only Move,
// Patrol and AttackMove use FlyerOffsets):
//   Shared        every member is given the template's command as it stands;
//   Offsets       the right-click move (client/gameview_clicks.cpp) and
//   FlyerOffsets  the armed MOVE / PATROL / fight-move: the same rule for both
//                 (sim/groupspots.h) -- every member its own spot: TA's goal
//                 (TotalA.exe 0x48cf30: the click plus its unclamped offset from
//                 the members' centre) within sqrt(3000 n) px when that spot is
//                 free, else the nearest free footprint spot to the click; in
//                 Legion mode a member Legion plans on a shared point
//                 (legionSharedClick) takes the click itself (the shapes differ
//                 only in which verbs they carry);
// The sim computes the offsets at activation from hashed positions (integer
// Fixed arithmetic), so no per-member coordinates travel.
enum class OrderShape : uint8_t { Shared = 0, Offsets = 1, FlyerOffsets = 2 };

// One explicit selection order: the player's intent over a selection, applied
// to every member in ONE tick (the activation tick the server gives it). The
// identity is (the issuing player, serial): serials are client-assigned,
// strictly increasing per player per game, 1..kOrderMaxSerial.
struct SelectionOrder {
    uint32_t serial = 0;
    Command tmpl;                    // the verb and its arguments; unitId and player unused
    OrderShape shape = OrderShape::Shared;
    std::vector<int32_t> members;    // unit ids, strictly increasing (no duplicates by construction)
    // The bundle record's size (orderRecordBytes), kept by whoever builds the
    // order (packClick, the decoder, the server's commit) so the send window and
    // the tick budget do not walk the members again; 0 = not known, computed.
    uint32_t bytes = 0;
};

} // namespace ta::net
