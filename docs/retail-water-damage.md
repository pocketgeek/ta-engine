# TotalA.exe deadly water (`waterdoesdamage` / `waterdamage`), and the engine

Scope: Total Annihilation 3.1c (`TotalA.exe`, GOG Commander Pack, base 0x400000).
All addresses are **TotalA.exe**. Evidence: **[S]** read from the disassembly,
**[E]** run under unicorn (`tools/re/water_emu.py`: the update's water block
0x48aed3..0x48af37 and the record 0x489bb0 -> 0x489ce0 on synthetic structs, every
case matching the engine's model). Nothing from the binary is copied into the engine.

Notation: `G` = `[0x511de8]` (the game), `M` = `[G+0x391e9]` (the map rules).
Unit fields: `+0x6e` the 16.16 height (its whole part the signed word `+0x70`),
`+0x92` UnitDef, `+0x96` owner player record, `+0x108` HP word, `+0x110` state bits,
`+0xb8` kills, `+0xf0` / `+0xf4` last hitter unit / player, `+0xf5` last record kind.

## 1. The keys [S]

- The map loader 0x435da0 switches on the game type (`[this]`, table 0x436844):
  1 is a campaign mission (`MISSION%d`, `missionfile`), 2 and 3 load
  `maps\<name>.ota` (0x4360bf, skirmish and multiplayer). Both reach the one
  `[GlobalHeader]` reader at 0x43619a, which reads
  `waterdoesdamage` (0x43659c) and `waterdamage` (0x4365b2) with the int reader
  0x4c46c0 (default 0) into `M+0xd4c` and `M+0xd50`. **Every game type plays it.**
- The TNT header has no such field (of the sea it holds only the level): the `.ota`
  alone decides. Neither key is read anywhere else: the only other references to
  `+0xd4c` / `+0xd50` are the two reads below. No AI, pathfinder or build-site code
  knows the sea does damage (§4).

## 2. The rule [S][E]

The unit update 0x48ad30 walks every player's units. For a unit whose owner record
is live and of type 1 or 2 (0x48aeb5..0x48aecd; a remote player's units are its own
machine's to run) it first takes the second's HP sample (0x48ae5f, tick % 30 == 0),
then (0x48aed3..0x48af32):

1. `M+0xd4c` (waterdoesdamage) nonzero (0x48aedf) **and** `M+0xd50` (waterdamage)
   nonzero (0x48aee9);
2. the game tick `G+0x38a47` a multiple of 30 (0x48aef3..0x48af04): once a second,
   on the same ticks as the HP sample;
3. the height's whole part `+0x70`, a signed word, **at or below** the sea level byte
   `G+0x1427f` (0x48af0b..0x48af17: `jg` skips);
4. the type not `canhover` (UnitDef `+0x241` bit 12, 0x1000; 0x48af19..0x48af28).

Then `0x489bb0(0, unit, waterdamage, 11, 0)` (0x48af32): a damage record with **no
attacker** and **kind 11**.

So only the height counts. A ship floating at the sea level, a submarine, an
amphibian on the sea floor, a structure standing in the sea (an underwater
extractor, a floating platform), a seaplane landed in the sea and a carried unit
whose carrier is at sea level are all hurt; a hover (on land or water), anything on
land above the sea level, and a flyer aloft are not. Nothing else is exempt: no
category, no finished / unfinished test (the record's own `+0x110 & 0x10000000`
"exists" and not-dying test, 0x489d3f..0x489d53, is all).

## 3. The record [S][E]

`0x489bb0` (attacker, victim, amount, kind, extra), kind 11:

- An ARMORED victim (`+0x10e & 2`) takes a record under 30000 through its
  `damagemodifier` (16.16, 0x489bc3..0x489bf1); then every record but a repair (10)
  shrinks with the **victim's** kills: `k = min(kills / 5, 5)`,
  `amount = (25 - k) * amount * 4 / 100` (0x489bf3..0x489c32). The result's low
  word is the record's damage (0x489c71).
- No network packet: a type-3 owner's record is sent only for kinds other than 11
  (0x489c9f): every machine applies the water itself.
- `0x489ce0`: the minimap blink (`+0xfa = 240`, 0x467950, a hit of any kind but a
  repair); **no hit response** (0x406f80 is skipped for kind 11, 0x489d93); `+0xf5 =
  11`; the attacker fields `+0xf0` / `+0xf4` are left as they were (no attacker,
  0x489daa); the HP word loses the damage (0x489eb1); at or below 0 a live owner's
  unit is marked dying (`+0x110 |= 0x4000`, 0x489ee5). No `HitByWeapon` or
  `TakeDamage` (kind 1 only, 0x489efa). **It kills**: nothing leaves 1 HP.
- The same update ends with the death sender for a dying unit (0x48afb9 ->
  0x4864b0, kind `+0xf5`): the unit dies on the tick it was hurt, after its
  missions run once more (0x48af97 / 0x48af9e).
- The death packet's tally (0x486892, table 0x486e64) counts kinds 1, 3, 5 and 6
  only: **a death of kind 11 is neither a loss nor a kill**, and no score credit.

Shipped numbers: 10 a second takes a 560-HP Skeeter 56 s, a 1105-HP construction
ship 111 s; 100 (Cleanup on Kral) a Skeeter in 6 s.

## 4. The shipped maps and the AI [S]

Of the 277 `.ota` files in the GOG install's archives, exactly ten say
`waterdoesdamage=1`, all of planet Acid: Acid Foursome, Acid Pools, Acid Trip,
Checker Ponds, Gasbag Forests, Gasplant Plain and Surface Meltdown
(`waterdamage=10`, Core Contingency), Aqua Verdigris (6, Battle Tactics) and Less
Refreshing Sea (6) and Cleanup on Kral (100, the tactics missions). Many maps of other
worlds carry `waterdamage=100` (Spire Sports 4096) with `waterdoesdamage=0`, which
does nothing. No other world's sea does damage.

Retail's AI reads neither field (§1): it builds and moves ships and hovers on an Acid
map as on any other, and loses its ships to the acid. The engine's AI does the same;
nothing to change.

## 5. The engine

- `setupMatch` (src/sim/matchsetup.cpp) reads both keys from the map's `.ota` in every
  game type (campaign missions go through it) and `World::setWaterDamage`; a random
  Acid map takes its world's `mapgen::climate` (10, the shipped median), the value its
  saved copy's `.ota` writes (src/net/mappackage.cpp). Client and referee both build
  through `setupMatch` from the same map id, so both apply it.
- `retailDeadlyWaterDamage` (src/sim/retaildeath.h) is the test of §2 and
  `World::taDamageRecord(nullptr, unit, amount, tadeath::kWater)` the record of §3,
  run in the unit update after the HP sample; a unit it kills dies on that tick
  (`sweepDeath`, kind 11: `retailTaDeathCountsAsLoss` / `retailTaKillCounts` false).
- `tools/water_damage_test.cpp` (ctest `water_damage`): the cadence, who is spared,
  the kill, and the value setupMatch takes from Acid Pools, Aqua Verdigris, a random
  Acid map and maps without it.

Differences kept:

- World runs no mission step for a dying unit (any death); retail runs the unit's
  missions once more on the tick it is marked dying (§3).
- The damage's 16-bit record word and the 16-bit HP word wrap in retail; World's hit
  points are whole and clamped. Only a `waterdamage` past 32767 (none shipped) differs.
- The water's minimap blink (0x467950) is not drawn: the client blinks units on weapon
  hits only.
