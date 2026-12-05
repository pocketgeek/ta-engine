#pragma once

// Single source of truth for the engine's RELEASE version. The value is injected
// by CMake -- project(ta-engine VERSION x.y.z) sets PROJECT_VERSION, which the
// build passes down as the TA_VERSION macro. The fallback keeps non-CMake/tool
// builds compiling.
//
// This is the human-facing release version. It is deliberately SEPARATE from
// net/protocol.h's kNetVersion, which gates multiplayer WIRE compatibility --
// a release bump must never force a lockstep-incompatible protocol change.
#ifndef TA_VERSION
#define TA_VERSION "0.0.0-dev"
#endif

// The SOURCE fingerprint (git describe --always --dirty). Unlike kVersion this moves
// with every commit, which is what makes it useful for the thing kVersion cannot do:
// telling two peers whether they are running the same simulation. A "-dirty" suffix
// means uncommitted changes, so the id no longer fully describes what is running.
#if defined(TA_HAVE_BUILD_ID_H)
#include "ta_build_id.h"    // generated per build; see cmake/BuildId.cmake
#endif
#ifndef TA_BUILD_ID
#define TA_BUILD_ID "unknown"
#endif

#include <cctype>
#include <string>

namespace ta {
inline constexpr const char* kVersion = TA_VERSION;
inline constexpr const char* kBuildId = TA_BUILD_ID;

// The version a player sees (the title screen): the release alone for a build of
// its tag ("0.0.1" from v0.0.1) or with no git id to tell, else the release and the
// build id with its commit hash cut to 7 digits ("0.0.1 (v0.0.1-1-gd38a7e6)"), so a
// bug report says which build.
inline std::string displayVersion(const std::string& version = kVersion, const std::string& buildId = kBuildId) {
    if (buildId.empty() || buildId == "unknown" || buildId == version || buildId == "v" + version) return version;
    std::string id = buildId;
    if (const size_t g = id.rfind("-g"); g != std::string::npos) {   // describe's -g<hash>
        size_t end = g + 2;
        while (end < id.size() && std::isxdigit(static_cast<unsigned char>(id[end]))) ++end;
        if (end - (g + 2) > 7) id.erase(g + 2 + 7, end - (g + 2 + 7));
    }
    return version + " (" + id + ")";
}
}
