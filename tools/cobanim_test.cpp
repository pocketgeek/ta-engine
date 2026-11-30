// Script-driven animation contracts, run on the real shipped COBs.
//
// Retail's engine barely drives animation: it calls Create, and the SCRIPT
// starts control threads that poll GET_UNIT_VALUE and pick the animation. So
// what has to be right is the engine's ANSWERS. Each case here pins one answer
// by running the real script and observing what it does with it.
//
// A factory opens its yard through a BLOCKING protocol (see armlab's
// OpenYard): it sets unit value 18 (YARD_OPEN), then loops -- reading 18 and
// leaving only when the engine answers NONZERO, setting 19 (BUGGER_OFF) and
// sleeping 1.5s each time round. Answer 0 and the thread spins for ever; and
// since Go CALLs startbuild and then OpenYard, the state machine never reaches
// Stop/stopbuild, so the yard doors open and never close.
//
// This pins the engine's side of that contract: with the answer the engine
// gives, the build sequence must terminate.
#include "cob/cob.h"
#include "cob/vm.h"
#include "cob/retailstate.h"
#include "client/renderframe.h"
#include "client/threadpool.h"
#include "hpi/hpi.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace ta;

static int fails = 0;
static int ran = 0;   // units actually exercised; 0 means the run proved nothing
static void check(bool ok, const std::string& what, const std::string& detail = "") {
    std::printf("  [%s] %s%s\n", ok ? "PASS" : "FAIL", what.c_str(),
                detail.empty() ? "" : (" -- " + detail).c_str());
    if (!ok) ++fails;
    ++ran;
}

// How many times the unit re-issues BUGGER_OFF (unit value 19) over ~40s of
// simulated time, having primed it the way the engine does and then activated
// it.
//
// This reads the protocol directly rather than counting threads. Thread counts
// prove nothing here: a factory legitimately holds some open while it is active,
// and the close path has a handshake of its own. But BUGGER_OFF is unambiguous -- it is
// the "get out of my yard" retry, and it is issued ONLY by the refused branch
// of the OpenYard loop, once every 1.5s, for ever.
static int buggerOffs(const std::shared_ptr<const cob::File>& file, int32_t yardGrant) {
    cob::Vm vm(file, true);
    vm.enableRetailAnimation();
    int count = 0;
    vm.onGet = [&](int32_t id, const std::vector<int32_t>&) -> int32_t {
        return id == 18 ? (yardGrant > 0 ? 1 : 0) : 0;
    };
    vm.onSetUnitValue = [&](int32_t id, int32_t v) { if (id == 19 && v) ++count; };
    vm.start("Create");
    for (int i = 0; i < 30; ++i) vm.tick(1.0f / 30.0f);
    vm.start("InitState");
    for (int i = 0; i < 5; ++i) vm.tick(1.0f / 30.0f);
    vm.start("Activate");
    for (int i = 0; i < 1200; ++i) vm.tick(1.0f / 30.0f);   // 40s
    return count;
}

int main(int argc, char** argv) {
    if(argc==3 && std::string(argv[1])=="--schedule-bench") {
        const auto file=std::make_shared<const cob::File>(cob::load(argv[2]));
        ThreadPool pool;
        uint64_t expected=0;
        const auto reachability=cob::explosionReachability(*file);
        for(int trial=0;trial<6;++trial) {
            const int mode=trial%3;
            std::vector<std::unique_ptr<cob::Vm>> units;
            units.reserve(16000);
            for(int i=0;i<16000;++i) {
                auto vm=std::make_unique<cob::Vm>(file,true);vm->enableRetailAnimation();
                vm->onGet=[](int32_t id,const std::vector<int32_t>&) {
                    return id==4 || id==29 || id==33 ? 100 : (id==34 ? 1 : 0);
                };
                vm->start("Create");vm->start("StartMoving");
                units.push_back(std::move(vm));
            }
            std::vector<double> times;
            std::vector<cob::Vm*> parallelUnits,serialUnits;
            parallelUnits.reserve(16000);serialUnits.reserve(16000);
            for(int frame=0;frame<120;++frame) {
                const auto begin=std::chrono::steady_clock::now();
                const auto tick=[&](size_t b,size_t e) {
                    for(size_t i=b;i<e;++i)units[i]->tick(1.f/30.f);
                };
                if(mode==2) {
                    parallelUnits.clear();serialUnits.clear();
                    for(const auto& vm:units)
                        (vm->mayReachExplosion(reachability)?serialUnits:parallelUnits).push_back(vm.get());
                    pool.parallelFor(parallelUnits.size(),[&](size_t b,size_t e) {
                        for(size_t i=b;i<e;++i)parallelUnits[i]->tick(1.f/30.f);
                    },1500);
                    for(auto* vm:serialUnits)vm->tick(1.f/30.f);
                } else if(mode==1)pool.parallelFor(units.size(),tick,1500);
                else tick(0,units.size());
                const double ms=std::chrono::duration<double,std::milli>(
                    std::chrono::steady_clock::now()-begin).count();
                if(frame>=30)times.push_back(ms);
            }
            uint64_t hash=1469598103934665603ull;
            const auto mix=[&](uint32_t value){hash=(hash^value)*1099511628211ull;};
            for(const auto& vm:units) {
                for(const auto& piece:vm->retailPieces()) {
                    mix(piece.visible);
                    for(int axis=0;axis<3;++axis) {mix(piece.move[axis]);mix(piece.turn[axis]);}
                }
                for(auto pc:vm->threadPcs())mix(pc);
            }
            if(trial==0)expected=hash;
            check(hash==expected,"serial/parallel animation benchmark final-state agreement");
            std::sort(times.begin(),times.end());
            std::printf("16000 VMs %s trial=%d p50=%.3fms p95=%.3fms max=%.3fms hash=%016llx\n",
                mode==2?"selective":mode==1?"parallel":"serial",trial,times[times.size()/2],
                times[times.size()*95/100],times.back(),static_cast<unsigned long long>(hash));
            std::fflush(stdout);
        }
        return fails?1:0;
    }
    if(argc==3 && std::string(argv[1])=="--blood-query") {
        cob::Vm vm(cob::load(argv[2]),true);vm.enableRetailAnimation();
        for(int i=0;i<64;++i) {
            vm.call("QueryBlood",{-1});
            const auto& locals=vm.lastLocals();
            check(!locals.empty() && locals[0]>=2 && locals[0]<=6,
                  "Hunter QueryBlood replaces the minus-one argument sentinel");
        }
        return fails?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--explode-capture") {
        {
            cob::File f;f.scripts={{"Idle",0},{"Killed",2},{"Caller",6}};
            f.code={0x10064000,0,0x10021001,0,0x10071000,0,
                    0x10062000,1,0,0x10065000};
            auto reachable=cob::explosionReachability(f);
            check(!reachable[0] && reachable[2] && reachable[6],
                  "dormant death script does not serialize an idle loop; CALL reaches explosion");
            f.code[6]=0x10061000;
            check(cob::explosionReachability(f)[6],"START_SCRIPT follows explosion reachability");
            f.code={0x10066000,4,0x10064000,0,0x10071000,0};
            reachable=cob::explosionReachability(f);
            check(reachable[0] && reachable[2],"conditional explosion propagates through cyclic paths");
            f.code={0x10021001,0x10071000,0x10065000};
            check(!cob::explosionReachability(f)[0],"opcode-shaped constant does not serialize safe code");
            f.code={0x10064000,999};
            check(cob::explosionReachability(f)[0],"invalid branch conservatively requires serial execution");
            f.code={0xdeadbeef};
            check(cob::explosionReachability(f)[0],"unknown opcode conservatively requires serial execution");
        }
        {   // cob::load takes nothing on the header's word.
            // 13 header words, one script ("Create" -> RETURN) and one piece.
            const auto build=[](uint32_t scripts,uint32_t pieces,uint32_t codeWords,uint32_t statics) {
                std::vector<uint8_t> d;
                const auto u32=[&](uint32_t v){for(int i=0;i<4;++i)d.push_back(uint8_t(v>>(8*i)));};
                // code at 0x34 (2 words), script index 0x3c, script names 0x40, piece names 0x44, strings 0x48
                for(uint32_t v:{4u,scripts,pieces,codeWords,statics,0u,0x3cu,0x40u,0x44u,0x34u,0u,0u,0u})u32(v);
                u32(0x10021001);u32(0x10065000);u32(0);u32(0x48);u32(0x4f);
                for(char c:std::string("Create"))d.push_back(uint8_t(c));
                d.push_back(0);
                for(char c:std::string("base"))d.push_back(uint8_t(c));
                d.push_back(0);
                return d;
            };
            const auto refused=[&](const std::vector<uint8_t>& d) {
                try { cob::load(d); } catch(const std::runtime_error&) { return true; } catch(...) {}
                return false;
            };
            const auto good=cob::load(build(1,1,2,3));
            check(good.scripts.size()==1 && good.scripts[0].name=="Create" && good.pieces==std::vector<std::string>{"base"} &&
                  good.code.size()==2 && good.numStatics==3,"a well-formed COB loads");
            check(refused(build(1,1,0xffffffffu,3)),"a code size past the file is refused before it is allocated");
            check(refused(build(1,1,0x40000001u,3)),"a code size that wraps in 32 bits is refused");
            check(refused(build(1,1,2,0x10000000u)),"a static count that would cost 1 GiB per unit is refused");
            check(refused(build(0x40000000u,1,2,3)),"a script count past the file is refused");
            check(refused(build(1,5000,2,3)),"a piece count over the ceiling is refused");
            check(refused(std::vector<uint8_t>(20,0)),"a truncated header is refused");
            // A Create that cannot return and whose last word is a JUMP_IF_FALSE cut
            // off by the next script: its "target" is not Create's to read.
            cob::File f;f.scripts={{"Create",0},{"Other",4}};
            f.code={0x10021001,17,0x10042000,0x10066000,2,0x10065000};
            const auto hold=cob::createHold(f);
            check(hold.begin==0 && hold.end==0,"a truncated build-wait jump gives no Create hold");
        }
        {   // The float display interpreter survives what a malformed script asks of it.
            constexpr uint32_t PUSH=0x10021001,POPS=0x10023004,RET=0x10065000;
            const auto run=[](std::vector<uint32_t> code,size_t pieces=0) {
                cob::File file;file.scripts={{"Test",0}};file.code=std::move(code);file.numStatics=2;
                file.pieces.assign(pieces,"p");
                auto vm=std::make_unique<cob::Vm>(std::move(file),true);
                vm->start("Test");
                for(int i=0;i<4;++i)vm->tick(1.0f/30.0f);
                return vm;
            };
            check(run({PUSH})->threadPcs().empty(),"an operand cut off by the end of the code stops the thread");
            check(run({0x10011000,5,0,PUSH,0,RET})->threadPcs().empty(),"a wait on a piece the model lacks stops the thread");
            check(run({0x10012000,0,7,PUSH,0,RET},1)->threadPcs().empty(),"a wait on a fourth axis stops the thread");
            auto vm=run({PUSH,0x80000000u,PUSH,0xffffffffu,0x10034000,POPS,0,
                         PUSH,0x80000000u,PUSH,0xffffffffu,0x1003b000,POPS,1,PUSH,0,RET});
            check(vm->threadPcs().empty() && vm->getStatic(0)==0 && vm->getStatic(1)==0,"INT_MIN / -1 and INT_MIN % -1 give 0");
            vm=run({PUSH,0x80000000u,PUSH,0x7fffffffu,0x10041000,POPS,0,PUSH,1,POPS,1,PUSH,0,RET});
            check(vm->threadPcs().empty() && vm->getStatic(1)==1,"RAND over the whole int range draws");
            vm=run({PUSH,1,PUSH,33,0x10039000,POPS,0,PUSH,0x7fffffffu,PUSH,1,0x10031000,POPS,1,PUSH,0,RET});
            check(vm->getStatic(0)==2 && vm->getStatic(1)==INT32_MIN,"shift counts are taken mod 32 and sums wrap");
            vm=run({PUSH,7,POPS,0x7fffffffu,PUSH,0,RET});
            check(vm->threadPcs().empty() && vm->getStatic(0x7fffffffu)==0,"a static index past the ceiling stops the thread");
            check(run({PUSH,7,0x10023002,0xffffffffu,PUSH,0,RET})->threadPcs().empty(),"a negative local index stops the thread");
            check(run({0x10061000,0,0x7fffffffu,PUSH,0,RET})->threadPcs().empty(),"START_SCRIPT with 2^31 parameters stops the thread");
            check(run({0x10062000,0,0xffffffffu,PUSH,0,RET})->threadPcs().empty(),"CALL_SCRIPT with a negative parameter count stops the thread");
            check(run({PUSH,1,0x10064000,0})->threadPcs().empty(),"a push loop stops at the stack ceiling");
            check(run({0x10061000,0,0,0x10064000,0})->threadPcs().size()<=4096,"a START_SCRIPT loop stops at the thread ceiling");
        }
        {   // SCRIPT FAULTS (cob/retailvm.h): a fault ends its thread, nothing is thrown
            // out of the tick, and the unit's other threads run on.
            constexpr uint32_t PUSH=0x10021001,POPS=0x10023004,RET=0x10065000;
            struct QuietHost {
                uint32_t random(int32_t) { return 0; }
                uint32_t get(int,const std::array<uint32_t,4>&) { return 0; }
                void set(int,int) {}
                uint32_t sound(int,int32_t) { return 0; }
                void effect(uint32_t,int,int32_t) {}
            } host;
            // "Bad" holds the faulting code; "Good" then stores 7 in static 0 and
            // sleeps; "Caller" CALLs Bad and stores 5 in static 1 when it comes back.
            const auto fileWith=[&](std::vector<uint32_t> bad) {
                cob::File file;file.numStatics=2;file.pieces={"base"};file.origin="fault-test";
                const uint32_t good=uint32_t(bad.size());
                file.code=std::move(bad);
                file.code.insert(file.code.end(),{PUSH,7,POPS,0,PUSH,100000,0x10013000,PUSH,0,RET});
                const uint32_t caller=uint32_t(file.code.size());
                file.code.insert(file.code.end(),{0x10062000,0,0,PUSH,5,POPS,1,PUSH,0,RET});
                file.scripts={{"Bad",0},{"Good",good},{"Caller",caller}};
                return file;
            };
            // `asked`: the fault also shows when the script is run as a query (which
            // starts with four stack words and does not come back to a wait).
            const struct { const char* what; std::vector<uint32_t> code; bool asked=true; } faults[]={
                {"a zero divisor",{PUSH,1,PUSH,0,0x10034000,RET}},
                {"INT_MIN / -1",{PUSH,0x80000000u,PUSH,0xffffffffu,0x10034000,RET}},
                {"a loop that never yields",{0x10064000,0}},
                {"an opcode the interpreter lacks",{0x10099000}},
                {"a pop from an empty stack",{0x10024000,RET},false},
                {"a 33rd stack word",{PUSH,1,0x10064000,0}},
                {"a static that does not exist",{PUSH,1,POPS,9,RET}},
                {"a piece that does not exist",{0x10006000,9,PUSH,0,RET}},
                {"a fourth axis",{PUSH,1,0x1000b000,0,3,PUSH,0,RET}},
                {"a wait on a piece that does not exist",{0x10011000,9,0,PUSH,0,RET},false},
                {"a jump past the end of the code",{0x10064000,0x7fffffffu}},
            };
            for(const auto& f:faults) {
                const auto file=fileWith(f.code);
                const uint64_t before=cob::scriptFaults();
                cob::RetailScriptState state(file);
                bool threw=false;
                try {
                    state.vm.start(file,0);state.vm.start(file,1);state.vm.start(file,2);
                    for(int i=0;i<3;++i)state.tick(file,1,host);
                } catch(...) { threw=true; }
                check(!threw && cob::scriptFaults()>before,std::string("fault contained: ")+f.what);
                // Bad ran twice (started, and CALLed): both ended. Good sleeps on.
                check(state.vm.active==1 && state.vm.statics[0]==7 && state.vm.statics[1]==5,
                      std::string("the other threads ran on after ")+f.what);
                cob::RetailScriptState asked(file);
                std::array<uint32_t,4> args{};
                if(f.asked)check(!asked.query(file,0,args,host) && asked.vm.active==0,std::string("a query has no answer after ")+f.what);
                check(asked.query(file,1,args,host),"a sound query still answers");
                // The display VM (pool workers: nothing may be thrown there either).
                cob::Vm vm(file,true);vm.enableRetailAnimation();
                threw=false;
                try { vm.start("Bad");vm.start("Good");for(int i=0;i<3;++i)vm.tick(1.0f/30.0f);vm.call("Bad"); } catch(...) { threw=true; }
                check(!threw && vm.getStatic(0)==7,std::string("display VM contained: ")+f.what);
            }
            {   // Only the interpreter's own faults are script faults. What a host
                // callback throws (an engine invariant, a TA_VERIFY_* check) leaves
                // the tick as it is, is not counted, and ends no thread.
                struct ThrowingHost : QuietHost {
                    uint32_t get(int,const std::array<uint32_t,4>&) { throw std::runtime_error("host invariant"); }
                } thrower;
                cob::File file;file.pieces={"base"};file.origin="fault-test";
                file.code={PUSH,4,0x10042000,RET};file.scripts={{"Asks",0}};
                cob::RetailScriptState state(file);
                state.vm.start(file,0);
                const uint64_t before=cob::scriptFaults();
                std::string what;
                try { state.tick(file,1,thrower); } catch(const std::runtime_error& e) { what=e.what(); }
                check(what=="host invariant" && cob::scriptFaults()==before && state.vm.active==1,
                      "a host callback's exception is not a script fault");
                std::array<uint32_t,4> args{};
                what.clear();
                try { state.query(file,0,args,thrower); } catch(const std::runtime_error& e) { what=e.what(); }
                check(what=="host invariant" && cob::scriptFaults()==before,"nor is it one under a query");
            }
            // EMIT_SFX / EXPLODE as the last code word, their piece operand cut off by
            // the end of the code, with a word on the stack: the value is popped, then
            // the operand read faults. The ended thread's record is hashed, so the
            // order is one fixed order (not the compiler's argument order).
            for(const uint32_t op:{0x1000f000u,0x10071000u}) {
                cob::File file;file.pieces={"base"};file.origin="fault-test";
                file.code={PUSH,3,op};file.scripts={{"Cut",0}};
                cob::RetailScriptState state(file);
                const int slot=state.vm.start(file,0);
                const uint64_t before=cob::scriptFaults();
                state.tick(file,1,host);
                const auto& t=state.vm.threads[size_t(slot)];
                check(cob::scriptFaults()==before+1 && state.vm.active==0 && t.words[0]==0,"a cut-off effect operand ends the thread");
                check(t.words[1]==2 && t.words[2]==0xffffffffu && t.words[9]==3,"the effect's value is popped before its operand faults");
            }
        }
        // Flags must survive the integer VM's sparse pose export. RENDER_OFF
        // gates shadows only; DONT_CACHE moves body rendering to the other pass.
        for(bool retail:{false,true})for(unsigned flags=0;flags<16;++flags) {
            cob::File file;file.pieces={"body"};file.scripts={{"Flags",0},{"Reset",11}};
            file.code={flags&1?0x10005000u:0x10006000u,0,
                       flags&2?0x10007000u:0x10008000u,0,
                       flags&4?0x1000d000u:0x1000e000u,0,
                       flags&8?0x10009000u:0x1000a000u,0,
                       0x10021001,0,0x10065000,
                       0x10005000,0,0x10007000,0,0x1000d000,0,0x10009000,0,
                       0x10021001,0,0x10065000};
            cob::Vm vm(std::move(file),true);if(retail)vm.enableRetailAnimation();
            vm.start("Flags");vm.tick(1.0f/30.0f);
            const auto& piece=vm.pieces()[0];
            check(piece.visible==bool(flags&1) && piece.cached==bool(flags&2) &&
                  piece.shaded==bool(flags&4) && piece.rendered==bool(flags&8),
                  "authored piece flags reach display pose");
            check(piece.castsShadow()==((flags&11)==11),"native per-piece shadow admission");
            vm.start("Reset");vm.tick(1.0f/30.0f);
            check(piece.visible && piece.cached && piece.shaded && piece.rendered,
                  "piece flags can be restored after sparse export");
        }
        for(bool retail:{false,true})for(bool accepted:{false,true})
        for(unsigned later:{0u,0x10005000u,0x10006000u})
        for(unsigned flags:{0u,0x20u,0x40u,0x60u}) {
            cob::File file;file.pieces={"body","child","sibling"};file.scripts={{"Test",0}};
            file.code={0x10021001,flags,0x10071000,0};
            if(later)file.code.insert(file.code.end(),{later,0});
            file.code.insert(file.code.end(),{0x10021001,0,0x10065000});
            cob::Vm vm(std::move(file),true);
            if(retail)vm.enableRetailAnimation();
            vm.setExplosionDescendants({{1},{},{}});
            int calls=0;
            vm.onExplode=[&](int piece,int32_t value) {
                ++calls;
                check(piece==0 && unsigned(value)==flags,"EXPLODE callback arguments");
                check(retail?vm.retailPieces()[0].visible:vm.pieces()[0].visible,
                      "detached snapshot sees source visibility before hiding");
                return accepted;
            };
            vm.start("Test");vm.tick(1.0f/30.0f);
            check(calls==1,"EXPLODE callback delivered once");
            const bool visible=later ? later==0x10005000 : (!accepted || bool(flags&0x20));
            check(vm.pieces()[0].visible==visible,"EXPLODE admission preserves later SHOW/HIDE ordering");
            check(vm.pieces()[1].visible==(!accepted || !(flags&64) || bool(flags&32)),
                  "subtree detachment hides descendants only when debris is requested");
            check(vm.pieces()[2].visible,"subtree detachment leaves root siblings attached");
        }
        for(bool retail:{false,true}) {
            cob::File file;file.pieces={"body"};
            file.scripts={{"Idle",0},{"Killed",5}};
            file.code={0x10021001,100,0x10013000,0x10064000,0,
                       0x10021001,100,0x10013000,0x10021001,0,
                       0x10071000,0,0x10021001,0,0x10065000};
            const auto reachability=cob::explosionReachability(file);
            cob::Vm vm(std::move(file),true);if(retail)vm.enableRetailAnimation();
            vm.start("Idle");vm.tick(1.f/30);
            check(!vm.mayReachExplosion(reachability),"active idle loop retains parallel scheduling");
            vm.start("Killed");
            check(vm.mayReachExplosion(reachability),"active death thread requires serial scheduling");
            bool admitted=false;int explosions=0;
            vm.onExplode=[&](int,int32_t) {
                check(admitted,"every executed explosion was classified before the VM tick");
                ++explosions;return true;
            };
            for(int i=0;i<10;++i) {
                admitted=vm.mayReachExplosion(reachability);vm.tick(1.f/30);
            }
            check(explosions==1 && !vm.mayReachExplosion(reachability),
                  "completed death thread restores parallel scheduling for remaining idle loop");
        }
        for(bool retail:{false,true}) {
            cob::File file;file.pieces={"body"};file.scripts={{"Test",0}};
            file.code={0x10021001,0,0x10071000,0, // accepted explosion
                       0x10005000,0,             // SHOW before the next attempt
                       0x10021001,0,0x10071000,0, // rejected explosion
                       0x10021001,0,0x10065000};
            file.scripts.push_back({"QueryBlood",uint32_t(file.code.size())});
            file.code.insert(file.code.end(),{0x10021001,7,0x10023002,0,
                                             0x10021001,0,0x10065000});
            cob::Vm vm(std::move(file),true);
            if(retail)vm.enableRetailAnimation();
            int calls=0;
            vm.onExplode=[&](int,int32_t) {
                ++calls;
                check(retail?vm.retailPieces()[0].visible:vm.pieces()[0].visible,
                      "synchronous creation sees SHOW before the second explosion");
                if(calls!=1)return false;
                vm.call("QueryBlood",{-1});
                check(!vm.lastLocals().empty() && vm.lastLocals()[0]==7,
                      "QueryBlood can reenter the VM from accepted EXPLODE");
                return true;
            };
            vm.start("Test");vm.tick(1.0f/30.0f);
            check(calls==2 && vm.pieces()[0].visible,
                  "nested query preserves the outer script and rejected source visibility");
        }
        {
            cob::File file;file.pieces.resize(70,"piece");file.scripts={{"Test",0}};
            file.code={0x10021001,30*65536,0x10021001,30*65536,
                       0x10001000,69,0,0x10021001,777,0x1000f000,69,
                       0x10021001,0,0x10065000};
            file.scripts.push_back({"Immediate",uint32_t(file.code.size())});
            file.code.insert(file.code.end(),{0x10021001,7*65536,0x1000b000,69,0,
                0x10006000,69,0x10021001,778,0x1000f000,69,
                0x10021001,0,0x10065000});
            cob::Vm vm(std::move(file),true);vm.enableRetailAnimation();
            int callbacks=0;
            vm.onEmitSfx=[&](int piece,int32_t code) {
                ++callbacks;
                check(piece==69,"high-index piece callback preserved");
                check(code==777 ? vm.pieces()[69].moveTarget[0]==0 :
                      vm.pieces()[69].move[0]==30 && vm.pieces()[69].visible,
                      "callbacks retain pose from previous export boundary");
            };
            vm.start("Test");
            for(int i=0;i<31;++i)vm.tick(1.f/30);
            check(vm.pieces()[69].move[0]==30 && !vm.pieces()[69].moving[0] &&
                  vm.pieces()[69].moveSpeed[0]==0,
                  "high-index motion exports its final settling state");
            vm.call("Immediate");
            check(callbacks==2 && vm.pieces()[69].move[0]==7 && !vm.pieces()[69].visible,
                  "query exports immediate movement and visibility before returning");
        }
        return fails?1:0;
    }
    if (argc==3 && std::string(argv[1])=="--hunter-movement") {
        sim::UnitType type;type.maxVel=sim::Fixed::fromInt(5);
        sim::Unit unit;unit.type=&type;unit.baseSpeed=type.maxVel;unit.speed=sim::Fixed::fromInt(1);
        UnitR frame;frame.type=&type;
        cob::Vm vm(cob::load(argv[2]),true);
        vm.enableRetailAnimation();
        vm.onGet=[&](int32_t id,const std::vector<int32_t>&) {
            return id==29 ? frame.animationSpeedPercent() : 0;
        };
        if (!vm.start("MoveWatcher")) return 2;
        for (int blocked : {0,1,2,2,0}) {
            unit.bodyBlockStreak=blocked;frame.captureMovement(unit);
            for (int tick=0;tick<12;++tick) vm.tick(1.0f/30.0f);
            check(vm.getStatic(0)==(blocked<2),
                  "Hunter walk gate follows collision refusal and resumes without restarting its script");
        }
        return fails ? 1 : 0;
    }
    if (argc < 2) { std::printf("usage: cobanim_test <retail-install-dir>\n"); return 2; }
    // Yard units of both sides and of each kind (Kbot lab, vehicle plant, shipyard,
    // aircraft plant), so one script template cannot make this pass by accident.
    const hpi::Vfs vfs = hpi::mountRetailRoot(argv[1]);
    const char* units[] = {"armlab", "armvp", "armsy", "corlab", "coravp", "corap"};

    std::printf("[build yard: the engine must grant YARD_OPEN (unit value 18)]\n");
    for (const char* u : units) {
        const auto bytes = vfs.tryRead(std::string("scripts/") + u + ".cob");
        if (!bytes) { std::printf("  [SKIP] %s (not in this install)\n", u); continue; }
        const auto file = std::make_shared<const cob::File>(cob::load(*bytes, u));

        const int granted = buggerOffs(file, 1);
        const int refused = buggerOffs(file, 0);
        check(granted <= 1,
              std::string(u) + ": granting the yard settles the handshake",
              "BUGGER_OFF issued " + std::to_string(granted) + "x in 40s");
        // The counter-case: what the bug looked like, and what regressing the
        // engine's answer to 0 would look like again.
        check(refused > 10,
              std::string(u) + ": refusing it retries for ever (counter-case)",
              "BUGGER_OFF issued " + std::to_string(refused) + "x in 40s");
    }

    // A run that skipped everything must NOT report success. The first wiring of
    // this test pointed at a path with no COBs in it, every unit was skipped, and
    // it printed ALL PASS -- a green test that proved nothing is worse than none.
    if (!ran) {
        std::printf("\nFAILED -- no factory COBs in \"%s\"; nothing was tested\n",
                    argv[1]);
        return 2;
    }
    std::printf("\n%s (%d checks)\n", fails ? "FAILED" : "ALL PASS", ran);
    return fails ? 1 : 0;
}
