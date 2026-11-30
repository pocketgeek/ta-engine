#include "cob/vm.h"
#include "cob/retailstate.h"
#include "sim/retailrng.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>

namespace ta::cob {

namespace {

constexpr float kPi = 3.14159265358979f;
// COB angles: 65536 units per full circle. Linear: 65536 per world unit.
constexpr float kAngle = 2 * kPi / 65536.0f;
constexpr float kLinear = 1.0f / 65536.0f;

} // namespace

struct Vm::Native {
    RetailScriptState state;
    uint32_t seed=12345;
    double ticks=0;
    std::vector<uint8_t> dirty;
    std::vector<size_t> changed;
    // Gait pacing: the shared per-type map, the rate and its tick accumulator,
    // the pieces (0-63) whose motion a gait thread started last, and the slot
    // that is running now (-1 outside the thread loop, e.g. a query call).
    std::span<const uint8_t> gait;
    float gaitRate=1;
    double gaitTicks=0;
    uint64_t gaitPieces=0;
    int slot=-1;
    bool gaitThread(unsigned i) const {
        const uint32_t pc=state.vm.threads[i].words[1];
        return pc<gait.size() && gait[pc];
    }
    template<class Host> void tick(const File& file,int32_t elapsed,Host& host) {
        if(gait.empty()) {state.tick(file,elapsed,host);return;}
        bool full=true;
        if(elapsed && gaitRate<1) {
            gaitTicks+=gaitRate;
            full=gaitTicks>=1;
            if(full)gaitTicks-=1;
        }
        state.tickGated(file,elapsed,host,[&](unsigned i) {
            slot=int(i);
            return full || !gaitThread(i);
        },full ? 0 : gaitPieces);
        slot=-1;
    }
    explicit Native(const File& file):state(file),dirty(file.pieces.size(),1) {
        changed.reserve(file.pieces.size());
        for(size_t i=0;i<file.pieces.size();++i) changed.push_back(i);
    }
    void pieceChanged(size_t i) {
        if (!dirty[i]) {dirty[i]=1;changed.push_back(i);}
    }
    struct Host {
        Vm& vm;Native& native;
        uint32_t random(int32_t bound) { return ta::sim::retailRandom(native.seed,bound); }
        void pieceChanged(size_t i) { native.pieceChanged(i); }
        void pieceCommanded(size_t i) {
            if(native.gait.empty() || i>=64)return;
            const uint64_t bit=uint64_t(1)<<i;
            if(native.slot>=0 && native.gaitThread(unsigned(native.slot)))native.gaitPieces|=bit;
            else native.gaitPieces&=~bit;
        }
        uint32_t get(int id,const std::array<uint32_t,4>& args) {
            if (!vm.onGet) return 0;
            std::vector<int32_t> values;
            if (std::any_of(args.begin(),args.end(),[](uint32_t value){return value!=0;}))
                for(auto value:args) values.push_back(std::bit_cast<int32_t>(value));
            return uint32_t(vm.onGet(id,values));
        }
        void set(int id,int value) { if(vm.onSetUnitValue) vm.onSetUnitValue(id,value); }
        uint32_t sound(int name,int32_t priority) {
            if(vm.onPlaySound) vm.onPlaySound(name,priority);
            // Native unit sound host 50def0 always returns zero.
            return 0;
        }
        void effect(uint32_t op,int piece,int32_t value) {
            if(op==0x1000f000 && vm.onEmitSfx) vm.onEmitSfx(piece,value);
            if(op==0x10071000) {
                if(!vm.onExplode || vm.onExplode(piece,value))
                    vm.hideExplodedPiece(piece,value);
            }
        }
    };
};

Vm::~Vm()=default;
Vm::Vm(const Vm&)=default;
void Vm::hideExplodedPiece(int piece,int32_t flags) {
    if(flags&0x20)return;
    const auto hide=[&](int index) {
        if(index<0 || size_t(index)>=pieces_.size())return;
        pieces_[size_t(index)].visible=false;
        native_->state.pieces[size_t(index)].visible=false;
    };
    hide(piece);
    if((flags&64) && piece>=0 && size_t(piece)<explosionDescendants_.size())
        for(int child:explosionDescendants_[size_t(piece)])hide(child);
}
void Vm::seedRandom(uint32_t seed) {
    // The retail generator's domain is 1..2^31-2 (0 and 2^31-1 are fixed points).
    native_->seed=1+seed%0x7ffffffeu;
}
void Vm::setGaitCode(std::span<const uint8_t> code) { native_->gait=code; }
void Vm::setGaitRate(float rate) {
    rate=std::clamp(rate,0.0f,1.0f);
    if(rate>=1) native_->gaitTicks=0;
    native_->gaitRate=rate;
}
float Vm::gaitRate() const { return native_->gaitRate; }
void Vm::reset() { native_->state.vm.clearThreads(); }
std::span<const RetailPiece> Vm::retailPieces() const { return native_->state.pieces; }
int32_t Vm::getStatic(size_t i) const {
    return i<native_->state.vm.statics.size() ? int32_t(native_->state.vm.statics[i]) : 0;
}
std::vector<uint32_t> Vm::threadPcs() const {
    std::vector<uint32_t> out;
    for(uint32_t pending=native_->state.vm.activeThreadMask();pending;pending&=pending-1)
        out.push_back(native_->state.vm.threads[std::countr_zero(pending)].words[1]);
    return out;
}
bool Vm::mayReachExplosion(std::span<const uint8_t> reachability) const {
    const auto unsafe=[&](size_t pc) {return pc>=reachability.size() || reachability[pc];};
    for(uint32_t pending=native_->state.vm.activeThreadMask();pending;pending&=pending-1)
        if(unsafe(native_->state.vm.threads[std::countr_zero(pending)].words[1]))return true;
    return false;
}
void Vm::exportNativePieces() {
    const auto convert=[](const RetailPiece& source,PieceState& target) {
        target.visible=source.visible;
        target.cached=source.cached;
        target.shaded=source.shaded;
        target.rendered=source.rendered;
        for(int axis=0;axis<3;++axis) {
            target.move[axis]=float(source.move[axis])*kLinear;
            target.rot[axis]=float(source.turn[axis])*kAngle;
            target.moveTarget[axis]=float(source.moveTarget[axis])*kLinear;
            target.moveSpeed[axis]=std::abs(float(source.moveSpeed[axis]))*30*kLinear;
            target.moving[axis]=source.moveSpeed[axis]!=0;
            target.rotTarget[axis]=float(source.turnTarget[axis])*kAngle;
            target.rotSpeed[axis]=std::abs(float(source.turnSpeed[axis]))*30*kAngle;
            target.turning[axis]=source.turnTarget[axis]!=-1 && source.turnSpeed[axis]!=0;
            target.spin[axis]=source.turnTarget[axis]==-1 ? float(source.turnSpeed[axis])*30*kAngle : 0;
            target.spinTarget[axis]=float(source.spinTarget[axis])*30*kAngle;
            target.spinAccel[axis]=float(source.spinAcceleration[axis])*900*kAngle;
        }
    };
    // Preserve the old export boundaries: callbacks inside a script tick still
    // observe the preceding exported pose. Only the conversion work is sparse.
    for (size_t i:native_->changed) {
        convert(native_->state.pieces[i],pieces_[i]);
        native_->dirty[i]=0;
    }
    native_->changed.clear();
#ifndef NDEBUG
    static const bool verify=std::getenv("TA_VERIFY_NATIVE_EXPORT")!=nullptr;
    if (verify) for (size_t i=0;i<pieces_.size();++i) {
        PieceState expected;
        convert(native_->state.pieces[i],expected);
        if (!(expected==pieces_[i]))
            throw std::runtime_error("sparse native piece export differs from full conversion");
    }
#endif
}

Vm::Vm(std::shared_ptr<const File> file)
    : file_(std::move(file)) {
    pieces_.assign(file_->pieces.size(), PieceState{});
    native_=std::make_unique<Native>(*file_);
    exportNativePieces();
}

bool Vm::start(const std::string& script, const std::vector<int32_t>& args) {
    int idx = file_->scriptIndex(script);
    if (idx < 0) return false;
    if(args.size()>4) throw std::invalid_argument("too many animation callback arguments");
    std::array<uint32_t,4> values{};
    for(size_t i=0;i<args.size();++i) values[i]=uint32_t(args[i]);
    const bool started=native_->state.startArguments(*file_,idx,values,unsigned(args.size()));
    Native::Host host{*this,*native_};
    if(started) native_->tick(*file_,0,host);
    exportNativePieces();
    return started;
}

void Vm::call(const std::string& script, const std::vector<int32_t>& args) {
    lastLocals_.clear();
    int idx = file_->scriptIndex(script);
    if (idx < 0) return;
    std::array<uint32_t,4> values{};
    for(size_t i=0;i<std::min(args.size(),values.size());++i) values[i]=uint32_t(args[i]);
    Native::Host host{*this,*native_};
    native_->state.query(*file_,idx,values,host);   // retail unit queries answer through their argument words
    for(auto value:values) lastLocals_.push_back(std::bit_cast<int32_t>(value));
    exportNativePieces();
}

void Vm::setStatic(size_t i, int32_t v) {
    if(i<native_->state.vm.statics.size()) native_->state.vm.statics[i]=uint32_t(v);
}

void Vm::tick(float dt) {
    native_->ticks+=std::max(0.0,double(dt))*30.0;
    if(native_->ticks+1e-7<1) return;
    Native::Host host{*this,*native_};
    while(native_->ticks+1e-7>=1) {
        native_->tick(*file_,1,host);
        native_->ticks-=1;
    }
    exportNativePieces();
}

} // namespace ta::cob
