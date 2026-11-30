// The LAN listener's list (net/discovery.h) under a flood of forged announcements:
// bounded, and a server already listed stays listed. No socket is opened.
#include "net/discovery.h"
#include "net/protocol.h"

#include <cstdio>
#include <string>

using namespace ta::net;

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", name); ++failures; }
    };
    const auto announce = [](uint64_t nonce, const char* game) {
        LanAnnounce a; a.version = kNetVersion; a.nonce = nonce; a.port = 7677; a.game = game; a.host = "host"; a.map = "map";
        return a;
    };
    const auto row = [](const LanListener& l, uint64_t nonce) -> const LanGame* {
        for (const auto& g : l.games()) if (g.announce.nonce == nonce) return &g;
        return nullptr;
    };

    LanListener l;
    // A real server: its loopback copy, then its network copy -- one row, the network address.
    l.heard(announce(1, "real"), "127.0.0.1", true, 1000);
    l.heard(announce(1, "real"), "192.168.1.20", false, 1000);
    l.heard(announce(1, "real"), "127.0.0.1", true, 1001);
    check(l.games().size() == 1 && row(l, 1) && row(l, 1)->address == "192.168.1.20", "one server heard twice is one row at its network address");
    // Another protocol's server is not listed.
    auto other = announce(2, "old"); other.version = kNetVersion + 1;
    l.heard(other, "192.168.1.21", false, 1000);
    check(l.games().size() == 1, "a server of another protocol is not listed");

    // A flood of forged nonces: the list stops at kMaxGames and keeps the real server.
    for (uint64_t n = 100; n < 100 + 10000; ++n) l.heard(announce(n, "forged"), "192.168.1.66", false, 1100);
    check(l.games().size() == LanListener::kMaxGames, "the list is bounded");
    check(row(l, 1) != nullptr, "a flood does not push out a server already listed");
    // The full list still refreshes the rows it has.
    l.heard(announce(1, "real, renamed"), "192.168.1.20", false, 3000);
    check(row(l, 1) && row(l, 1)->announce.game == "real, renamed" && row(l, 1)->seenMs == 3000, "a full list refreshes its rows");
    // Forged rows run out like any other and free their places.
    l.expire(1100 + LanListener::kForgetMs);
    check(l.games().size() == LanListener::kMaxGames, "a row lives kForgetMs");
    l.expire(1100 + LanListener::kForgetMs + 1);
    check(l.games().size() == 1 && row(l, 1), "rows not heard again drop out; the refreshed server stays");
    l.heard(announce(3, "new"), "192.168.1.22", false, 5000);
    check(l.games().size() == 2 && row(l, 3), "a new server is listed once there is room");
    // poll() without a socket only expires.
    l.poll(5000 + LanListener::kForgetMs + 1);
    check(l.games().empty(), "poll expires rows");

    // The datagram codec bounds the strings a row holds.
    const auto bytes = encodeAnnounce(announce(9, std::string(300, 'g').c_str()));
    const auto back = decodeAnnounce(bytes.data(), bytes.size());
    check(back && back->game.size() == 64 && bytes.size() <= 512, "an announcement fits one 512-byte datagram");

    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
