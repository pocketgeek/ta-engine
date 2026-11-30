#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace ta {
// Ordered display callbacks emitted by authoritative commands and combat.
// Aim/fire updates need at most three clears, three starts and three fires;
// incoming hits and command bursts may add further callbacks.
struct RetailWeaponAnimation {
    enum Kind : uint8_t { Aim, Fire, Clear, Switch, Hit };
    Kind kind=Clear;
    uint8_t slot=0;
    uint16_t heading=0,pitch=0;
    uint16_t damage=0; // HitByWeapon packet damage; slot carries its damage type
};
struct RetailWeaponAnimations {
    // count and overflow first: World::tick clears every unit's packet each tick,
    // and clear() then touches the first 32 bytes only (WE D1).
    size_t count=0;
    // Commands may switch repeatedly before a simulation update. Keep the
    // ordinary combat packet inline without dropping or overflowing that burst.
    std::vector<RetailWeaponAnimation> overflow;
    std::array<RetailWeaponAnimation,9> events{};
    const RetailWeaponAnimation& at(size_t i) const {
        return i<events.size() ? events.at(i) : overflow.at(i-events.size());
    }
    void clear() { count=0;overflow.clear(); }
    void add(RetailWeaponAnimation::Kind kind,int slot,uint16_t heading=0,uint16_t pitch=0,uint16_t damage=0) {
        // Full angles: TotalA.exe hands the local unit's AimX the whole words
        // (0x49e2da..0x49e3ab) and RockUnit the shot heading (0x49cbe6); the
        // display VM plays that unit. Even the multiplayer copy, packet 0x10
        // (0x456200), sends the script arguments as whole dwords. (The
        // high-byte packets were Kingdoms'.) The hit bearing arrives already
        // cut to its high byte (0x489c81).
        const RetailWeaponAnimation event{kind,uint8_t(slot),heading,pitch,damage};
        if(count<events.size())events[count]=event;else overflow.push_back(event);
        ++count;
    }
};

// TotalA.exe weapon slot record (unit+4+0x1c*slot, docs/retail-weapon-scripts.md
// sections 0 and 2): the angles handed to the last AimX (S+0x16 heading
// relative to the body, S+0x18 world pitch) and the handshake bits. kRequested
// is S+0x1b bit 0 (an AimX was started and not yet consumed by a shot or a
// re-aim); kReady is S+8 (that AimX returned nonzero, callback 0x481490).
struct TaAimState {
    static constexpr uint16_t kRequested=1,kReady=2;
    uint16_t heading=0,pitch=0,flags=0;
    bool requested() const { return flags&kRequested; }
    bool ready() const { return flags&kReady; }
};

} // namespace ta
