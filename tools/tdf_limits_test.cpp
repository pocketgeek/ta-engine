#include "sim/fixed.h"
#include "sim/retailballistic.h"
#include "sim/taweapons.h"
#include "tdf/tdf.h"
#include <cstdint>
#include <cstdio>
#include <stdexcept>
using namespace ta::tdf;
static void check(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
template<class F> void rejects(F fn) {bool rejected=false;try{fn();}catch(const ParseLimitError&){rejected=true;}check(rejected,"limit not enforced");}
int main() try {
    auto root=parseText("[MiXeD]{\n Value=first;\n}\n[other]{}\n[mixed]{\nVALUE=last;\n}");
    // TA (CLAUDE.md, src/tdf): the first definition of a section wins.
    check(root.child("MIXED")->valueOr("value","")=="first","case/first definition");
    auto ordered=root.orderedChildren();
    check(ordered.size()==3 && ordered[0].second->valueOr("VALUE","")=="first" && ordered[2].first=="mixed","duplicate order/history");
    check(root.childOrder.size()==2,"unique first-seen order");
    std::string adversarial;
    for(int pass=0;pass<2;++pass)for(int i=0;i<16000;++i)adversarial+="[section"+std::to_string(i)+"]{}\n";
    auto many=parseText(adversarial);
    check(many.children.size()==16000 && many.orderedChildren().size()==32000,"wide duplicate sections");
    rejects([]{parseText("[a]{}[b]{}","sections",{1,20,100000});});
    rejects([]{parseText("[a]{\nx=1;\ny=2;\n}","nodes",{10,2,100000});});
    rejects([]{parseText("[a]{}","memory",{10,20,10});});
    ParseUsage usage;
    parseText("[a]{}","shared",{1,20,100000,{},&usage});
    rejects([&]{parseText("[b]{}","shared",{1,20,100000,{},&usage});});
    ta::StopSource stop;stop.request_stop();
    rejects([&]{parseText("[a]{}","cancel",{10,20,100000,stop.get_token()});});
    auto strings=parseText("// comment\n[TEXT]{\na=French; sentence;\n}");
    // TA: a value ends at the first ';'.
    check(strings.child("text")->valueOr("a","")=="French","retail string syntax");
    // Numbers outside int range, infinities and NaN convert the same on every CPU
    // (int(numberOr()) is undefined there: INT32_MIN on x86, saturated on ARM).
    auto numbers=parseText("[N]{\nbig=1e99;\nsmall=-1e99;\ninf=inf;\nninf=-inf;\nnan=nan;\nup=7.9;\ndown=-7.9;\n"
                           "edge=2147483647;\nover=2147483648;\nunder=-2147483649;\nword=abc;\n}");
    const auto* n=numbers.child("n");
    check(n->intOr("big",1)==INT32_MAX && n->intOr("small",1)==INT32_MIN,"out-of-range numbers saturate");
    check(n->intOr("inf",1)==INT32_MAX && n->intOr("ninf",1)==INT32_MIN && n->intOr("nan",1)==0,"infinities saturate, NaN is 0");
    check(n->intOr("up",1)==7 && n->intOr("down",1)==-7,"in range it truncates toward zero");
    check(n->intOr("edge",1)==INT32_MAX && n->intOr("over",1)==INT32_MAX && n->intOr("under",1)==INT32_MIN,"the int32 limits");
    check(n->intOr("word",5)==5 && n->intOr("absent",-3)==-3 && n->intOr("absent",1e30)==INT32_MAX,"the default, saturated like a value");
    // The weapon reader has its own number reader (trunc(atof * k), sim/taweapons.cpp
    // scaled()): the same rule, so a weapons/*.tdf number past int range loads alike
    // on every CPU, and in range it is the truncation it always was.
    auto weapons=parseText("[BIG]{\nweaponvelocity=1e99;\nstartvelocity=-1e99;\nweaponacceleration=nan;\n"
                           "reloadtime=1e99;\nturnrate=inf;\nshakeduration=-inf;\n}\n"
                           "[PLAIN]{\nweaponvelocity=300;\nreloadtime=1.25;\nshakeduration=-0.99;\n}");
    const auto big=ta::sim::parseTaWeapon(*weapons.child("big"),"BIG");
    check(big.velocityFx==INT32_MAX && big.startVelocityFx==INT32_MIN && big.accelerationFx==0,
          "out-of-range weapon velocities saturate, NaN is 0");
    check(big.reloadTicks==0xffff && big.turnRatePerTick==0xffff && big.shakeTicks==INT32_MIN,
          "out-of-range weapon times saturate before their word is taken");
    const auto plain=ta::sim::parseTaWeapon(*weapons.child("plain"),"PLAIN");
    check(plain.velocityFx==655360 && plain.reloadTicks==37 && plain.shakeTicks==-29,
          "in range a weapon number is trunc(atof * k)");
    // The map's gravity integer: setupMatch converts the number it read as a double
    // (truncSat32), setupTaMission reads it with intOr. One rule, so both agree; the
    // ballistic 16.16 word falls back to the default 112's (retailBallisticGravityRaw).
    for(const char* text:{"1e99","-1e99","nan","112.9","-3.5"}) {
        const auto ota=parseText(std::string("[GlobalHeader]{\ngravity=")+text+";\n}");
        const auto* gh=ota.child("globalheader");
        const double gravity=gh->numberOr("gravity",112.0);
        check(ta::sim::truncSat32(gravity)==gh->intOr("gravity",112.0),"both setups read one gravity integer");
    }
    check(ta::sim::truncSat32(1e99)==INT32_MAX && ta::sim::truncSat32(112.9)==112 &&
          ta::sim::retailBallisticGravityRaw(1e99)==8155 && ta::sim::retailBallisticGravityRaw(112.0)==8155,
          "an out-of-range gravity is a defined integer and the default ballistic word");
    std::puts("TDF compatibility and resource limits passed");return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
