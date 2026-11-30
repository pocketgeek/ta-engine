// The server's accept rules (server/admission.h): one address cannot hold the whole
// sign-in pool, and a full pool gives way to a newcomer at the cost of a connection
// that never sent its Hello.
#include "server/admission.h"
#include <cstdio>
#include <string>
#include <vector>

using namespace ta::srv;

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", name); ++failures; }
    };
    std::vector<std::string> names;   // PendingLogin holds views
    names.reserve(1024);
    std::vector<PendingLogin> pending;
    auto add = [&](const std::string& address, bool hello, uint64_t at) {
        names.push_back(address);
        pending.push_back({uint32_t(pending.size() + 1), names.back(), hello, at});
    };
    auto from = [&](const std::string& a) { size_t n = 0; for (const auto& p : pending) n += p.address == a; return n; };
    auto admit = [&](const std::string& a) { return admitConnection(a, pending.size(), from(a), pending); };

    check(kMaxPendingPerAddress * 4 <= kMaxPendingLogins, "one address is a small share of the sign-in pool");
    check(kHelloDeadlineMs < kLoginDeadlineMs && pendingDeadlineMs(false) == kHelloDeadlineMs &&
              pendingDeadlineMs(true) == kLoginDeadlineMs, "a silent connection has the short deadline");
    check(loopbackAddress("127.0.0.1") && loopbackAddress("::1") && !loopbackAddress("203.0.113.9") &&
              !loopbackAddress("2001:db8::1") && !loopbackAddress("?"), "loopback addresses");

    // One address fills its share and no more; everyone else still gets in.
    for (size_t i = 0; i < kMaxPendingPerAddress; ++i) {
        check(admit("203.0.113.9").accept && !admit("203.0.113.9").evict, "an address within its pending share is accepted");
        add("203.0.113.9", false, 100 + i);
    }
    check(!admit("203.0.113.9").accept, "an address past its pending share is refused");
    check(admit("198.51.100.7").accept && !admit("198.51.100.7").evict, "another address is accepted meanwhile");

    // Loopback is exempt from the per-address share (a --local server), not from the pool.
    pending.clear();
    for (size_t i = 0; i < 24; ++i) add("192.0.2." + std::to_string(i), false, 50 + i);
    for (size_t i = 24; i < kMaxPendingLogins - 1; ++i) add("127.0.0.1", false, 100 + i);
    check(admit("127.0.0.1").accept && !admit("127.0.0.1").evict, "loopback may hold more than the per-address share");
    add("127.0.0.1", false, 500);
    const auto local = admit("127.0.0.1");
    check(local.accept && local.evict == 25, "a full pool takes the newcomer and closes the crowd's oldest silent connection");

    // Sessions as a whole keep their own limits.
    check(!admitConnection("198.51.100.7", kMaxClients, 0, {}).accept, "the server's connection limit refuses");
    check(!admitConnection("198.51.100.7", 100, kMaxClientsPerAddress, {}).accept, "the per-address session limit refuses");
    check(admitConnection("198.51.100.7", 100, kMaxClientsPerAddress - 1, {}).accept, "a LAN party below the session limit is accepted");

    // A pool filled from many addresses: the most-represented address's oldest silent
    // connection gives way; connections that are signing in are never the victim.
    pending.clear();
    for (size_t i = 0; i < kMaxPendingLogins; ++i) {
        const bool crowd = i >= 10 && i < 10 + 5;
        add(crowd ? "2001:db8::bad" : "2001:db8::" + std::to_string(i), i == 10, 100 + i);
    }
    auto full = admit("198.51.100.7");
    check(full.accept && full.evict == 12, "the victim is the crowd's oldest connection without a Hello");
    for (auto& p : pending) if (p.address == "2001:db8::bad") p.helloReceived = true;
    full = admit("198.51.100.7");
    check(full.accept && full.evict == 1, "else the oldest connection without a Hello");
    for (auto& p : pending) p.helloReceived = true;
    check(!admit("198.51.100.7").accept, "a pool of connections that are all signing in refuses the newcomer");

    // Uploads: a reservation is held only while bytes back it.
    const uint64_t mib = 1u << 20, big = 256 * mib;
    check(!uploadOverdue(0, 0, 1u << 30, 1u << 30), "no upload, nothing overdue");
    check(!uploadOverdue(big, 0, kUploadFirstChunkMs, kUploadFirstChunkMs) &&
              uploadOverdue(big, 0, kUploadFirstChunkMs + 1, kUploadFirstChunkMs + 1), "the first chunk has its own short deadline");
    check(!uploadOverdue(big, 64 * mib, 60000, kUploadIdleMs) && uploadOverdue(big, 64 * mib, 60000, kUploadIdleMs + 1),
          "a pause past the idle deadline is overdue");
    check(uploadOverdue(big, big - 1, kUploadTotalMs + 1, 0), "the whole upload has a deadline");
    // A one-byte chunk every 29 s: on time for the idle deadline, not for the size claimed.
    check(uploadOverdue(big, 2, 60000, 1000), "a trickle does not hold a large reservation");
    check(!uploadOverdue(1000, 500, 200000, 1000), "a small package may dawdle within the total deadline");
    // A steady upload that would finish exactly on time is never overdue (twice the floor).
    bool steady = true;
    for (uint64_t t = 1000; t <= kUploadTotalMs; t += 1000) steady = steady && !uploadOverdue(big, big / kUploadTotalMs * t, t, 0);
    check(steady, "an upload on course for the deadline is never overdue");
    // The server's own pacing (4 MiB/s per connection) is far above the floor.
    check(!uploadOverdue(big, 4 * mib * 20, 20000, 0) && !uploadOverdue(big, big / 2, kUploadTotalMs, 0), "a paced upload is on time");
    check(partyMapMemory(512 * mib) == 256 * mib && kMaxValidationsPerParty < kMaxValidations, "one party's share leaves room for another");

    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
