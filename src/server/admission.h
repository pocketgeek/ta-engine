#pragma once
// Which new sockets the server takes, and which connection that has not signed in yet
// gives way when the sign-in pool is full. Pure, so tools/server_admission_test.cpp
// checks it without sockets.
//
// A connection is PENDING from accept until it reaches the lobby: first in Handshake
// (TLS and the Hello not yet received), then, on a server with accounts, in Auth. The
// pool of pending connections is small (kMaxPendingLogins) and every connect, including
// an in-game Rejoin after a link drop, passes through it. So:
//  - one address holds at most kMaxPendingPerAddress of it (loopback is exempt: a
//    --local server's clients all come from 127.0.0.1). kMaxClientsPerAddress stays the
//    limit on its sessions as a whole, so a LAN or NAT party is unaffected;
//  - a connection that has sent no Hello within kHelloDeadlineMs is closed (the server
//    loop); kLoginDeadlineMs is for the sign-in exchange after it. Both run from the
//    accept, so trickled bytes do not extend them;
//  - when the pool is full all the same (many source addresses), the newcomer is taken
//    and the oldest connection still without a Hello gives way -- of the address
//    holding the most pending connections. A real client sends its Hello at once; a
//    connection that sits in Handshake is the one squatting. With none in Handshake the
//    newcomer is refused, as before.
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace ta::srv {

constexpr size_t kMaxClients = 256, kMaxPendingLogins = 64, kMaxClientsPerAddress = 64;
constexpr size_t kMaxPendingPerAddress = 8;
constexpr uint64_t kHelloDeadlineMs = 10000, kLoginDeadlineMs = 30000;

inline bool loopbackAddress(std::string_view a) { return a == "::1" || a.starts_with("127."); }

// The deadline of a pending connection, from its accept.
constexpr uint64_t pendingDeadlineMs(bool helloReceived) { return helloReceived ? kLoginDeadlineMs : kHelloDeadlineMs; }

struct PendingLogin {
    uint32_t id = 0;
    std::string_view address;
    bool helloReceived = false;   // in Auth; false = still in Handshake
    uint64_t connectedMs = 0;
};
struct Admission {
    bool accept = false;
    uint32_t evict = 0;   // a pending connection to close first (0 = none)
};

// `clients`: every connection the server holds; `fromAddress`: those from `address`,
// pending or not; `pending`: the open connections that have not reached the lobby.
inline Admission admitConnection(std::string_view address, size_t clients, size_t fromAddress,
                                 std::span<const PendingLogin> pending) {
    if (clients >= kMaxClients || fromAddress >= kMaxClientsPerAddress) return {};
    size_t mine = 0;
    for (const auto& p : pending) mine += p.address == address;
    if (mine >= kMaxPendingPerAddress && !loopbackAddress(address)) return {};
    if (pending.size() < kMaxPendingLogins) return {true, 0};
    const PendingLogin* victim = nullptr;
    size_t victimCrowd = 0;
    for (const auto& p : pending) {
        if (p.helloReceived) continue;
        size_t crowd = 0;
        for (const auto& q : pending) crowd += q.address == p.address;
        if (!victim || crowd > victimCrowd ||
            (crowd == victimCrowd && (p.connectedMs < victim->connectedMs ||
                                      (p.connectedMs == victim->connectedMs && p.id < victim->id)))) {
            victim = &p; victimCrowd = crowd;
        }
    }
    if (!victim) return {};
    return {true, victim->id};
}

}  // namespace ta::srv
