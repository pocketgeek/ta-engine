#pragma once
#include <string_view>
// Shared live-unit helper-piece policy. Input is the lowercased 3DO piece name.
//
// TA draws the root piece like any other: the object draw loops (TotalA.exe
// 0x459958, the nanoframe outline 0x458fe1) test only the piece's visible bit
// (+0x28 & 1) and leave out the selection primitive (0x45908a), never a piece by
// position or name. Skipping the root (the Kingdoms engine's ground-plate rule)
// dropped the body of most structures -- armsolar's whole base, 514 root pieces
// with geometry across the shipped models. The name rules below are the Kingdoms
// helper-piece names. They are NOT a no-op on TA data: three shipped root pieces
// match and carry a primitive that is not the selection one (armah "GP", corckfus
// "GP", cormine1 "ground": flat untextured plates), so those plates are not drawn.
// Whether retail draws them is unchecked (0x459958 tests only the visible bit), so
// the rule stays until those three units are compared against TotalA.exe.
inline bool skipLiveModelPiece(std::string_view name,bool root) {
    (void)root;
    return name.ends_with("gp") || name.ends_with("null") || name.ends_with("off") ||
        name.find("ground")!=name.npos || name.find("gpoly")!=name.npos || name.find("gpoint")!=name.npos;
}
