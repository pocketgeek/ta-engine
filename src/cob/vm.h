#pragma once

#include "cob/cob.h"
#include "cob/retailpieces.h"
#include <span>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ta::cob {

// The display side of a unit script: the interpreter the simulation runs
// (cob/retailstate.h: the retail integer scheduler and piece controller, where
// a script fault ends its thread) with the piece poses exported as floats for
// the renderer. Never hashed. What a script asks of the engine goes to the
// hooks below; an unset hook answers 0 / does nothing.

struct PieceState {
    float move[3] = {0, 0, 0};      // world units
    float rot[3] = {0, 0, 0};       // radians
    float spin[3] = {0, 0, 0};      // current rate, radians/sec
    bool visible = true;
    bool cached = true, shaded = true, rendered = true;
    // Native RENDER_OFF disables this piece's projected shadow, not its body.
    // Noncached pieces render in the dynamic body pass but have no shadow.
    bool castsShadow() const { return visible && cached && rendered; }

    // Spin ramp: SPIN accelerates the rate toward spinTarget, STOP_SPIN
    // decelerates it toward 0, both at spinAccel rad/sec^2 (0 = jump instantly).
    float spinTarget[3] = {0, 0, 0}, spinAccel[3] = {0, 0, 0};

    // In-flight animations (target + speed per axis).
    float moveTarget[3] = {0, 0, 0}, moveSpeed[3] = {0, 0, 0};
    bool moving[3] = {false, false, false};
    float rotTarget[3] = {0, 0, 0}, rotSpeed[3] = {0, 0, 0};
    bool turning[3] = {false, false, false};
    bool operator==(const PieceState&) const = default;
};

// An owning pointer that copies what it points to, so the owner keeps a default copy.
template<class T> class CopiedPtr {
public:
    CopiedPtr()=default;
    CopiedPtr(std::unique_ptr<T> p):p_(std::move(p)) {}
    CopiedPtr(const CopiedPtr& o):p_(o.p_?std::make_unique<T>(*o.p_):nullptr) {}
    CopiedPtr(CopiedPtr&&)=default;
    CopiedPtr& operator=(const CopiedPtr& o) {p_=o.p_?std::make_unique<T>(*o.p_):nullptr;return *this;}
    CopiedPtr& operator=(CopiedPtr&&)=default;
    T* operator->() const {return p_.get();}
    T& operator*() const {return *p_;}
    T* get() const {return p_.get();}
    explicit operator bool() const {return bool(p_);}
private:
    std::unique_ptr<T> p_;
};

class Vm {
public:
    // The bytecode is immutable and shared: every unit of a type references ONE
    // parsed File (some are 60-140KB of code words) instead of owning a copy.
    explicit Vm(std::shared_ptr<const File> file);
    explicit Vm(File file) : Vm(std::make_shared<const File>(std::move(file))) {}

    ~Vm();
    // A copy of the state, the hooks included: a host that binds itself in a hook
    // sets them again on its copy.
    Vm(const Vm&);
    // Reseed RAND. Retail draws every unit script's RAND from one shared game
    // stream, so no two bodies replay the same rolls; a display VM that is never
    // hashed only needs a distinct stream per unit.
    void seedRandom(uint32_t seed);

    // Start a script by name with up to four integer args (more throw
    // std::invalid_argument); false if the script is unknown or no thread is free.
    bool start(const std::string& script, const std::vector<int32_t>& args = {});

    // Run a script SYNCHRONOUSLY as an engine query (QueryNanoPiece, QueryBlood,
    // Killed, ...): a straight-line script that answers through its argument
    // words, as retail's unit queries do. After the call lastLocals() holds the
    // four argument words as the script left them (as passed if it faulted;
    // empty if the script is absent). Client-side only (the animation VM is
    // never hashed), so this cannot affect lockstep.
    void call(const std::string& script, const std::vector<int32_t>& args = {});
    const std::vector<int32_t>& lastLocals() const { return lastLocals_; }

    // Engine hooks. Defaults: return 0 / ignore.
    std::function<int32_t(int32_t valId, const std::vector<int32_t>&)> onGet;
    std::function<void(int32_t valId, int32_t value)> onSetUnitValue;
    // emit-sfx (0x1000F000): spawn a visual effect (fire/smoke/...) at `piece`.
    // sfxType is the packed COB code (e.g. 256|6 = large flame, 256|1 = smoke).
    std::function<void(int piece, int32_t sfxType)> onEmitSfx;
    // play-sound (0x10072000): play the wav named by COB name-table index `nameIdx`
    // with its authored class/flags. Like onEmitSfx, the hook only STASHES on the (worker) VM thread;
    // the host drains it on the main thread.
    std::function<void(int32_t nameIdx, int32_t flags)> onPlaySound;
    // explode (0x10071000): piece flies off as debris (flags = COB explode type;
    // bit 0x20 = no debris entity, high bits add one-shot effects -- icd 0x50dd20).
    // The hook sees the pose before hiding, matching retail's copy-then-hide.
    // Return true only when debris creation is accepted. Rejection leaves the
    // source visible; subsequent script SHOW/HIDE instructions still take effect.
    std::function<bool(int piece, int32_t flags)> onExplode;
    // Model hierarchy is display-owned; indices refer to the COB piece table.
    void setExplosionDescendants(std::vector<std::vector<int>> descendants) {
        explosionDescendants_=std::move(descendants);
    }
    void setStatic(size_t i, int32_t v);
    void reset();   // stop all threads, keep piece poses

    // Advance time by dt seconds: run threads, progress animations.
    void tick(float dt);

    // Display gait pacing. `code` is the shared cob::gaitCode map. At a rate
    // below 1, threads playing a gait script, and the pieces they last set in
    // motion, step only on that fraction of the 30 Hz ticks, so the cycle plays
    // slower; every other thread (aim, fire, the controller polling GET 29)
    // keeps full time. Rate 1 is unchanged.
    void setGaitCode(std::span<const uint8_t> code);
    void setGaitRate(float rate);
    float gaitRate() const;

    const std::vector<PieceState>& pieces() const { return pieces_; }
    std::span<const RetailPiece> retailPieces() const;
    const File& file() const { return *file_; }
    std::vector<uint32_t> threadPcs() const;
    bool mayReachExplosion(std::span<const uint8_t> reachability) const;
    int32_t getStatic(size_t i) const;

private:
    struct Native;
    CopiedPtr<Native> native_;
    void exportNativePieces();
    void hideExplodedPiece(int piece,int32_t flags);
    std::vector<std::vector<int>> explosionDescendants_;
    std::shared_ptr<const File> file_;
    std::vector<int32_t> lastLocals_;     // the argument words after the last call()
    std::vector<PieceState> pieces_;
};

} // namespace ta::cob
