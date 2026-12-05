// Engine rule (World::factoryOutputOf): a unit still being built in a factory is no
// target of its own. The target picker (fire at will, standby scans) passes it over
// and takes the factory, and an attack order on it is an attack on the factory.
//
//   factory_target_test <retail-install-dir>
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include "sim/sim.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

using namespace ta::sim;

namespace {
int failures=0;
void check(bool ok,const std::string& what) {
    std::printf("[%s] %s\n",ok?"PASS":"FAIL",what.c_str());
    if (!ok) ++failures;
}
}  // namespace

int main(int argc,char** argv) {
    if (argc!=2) return 2;
    auto vfs=ta::hpi::mountRetailRoot(argv[1]);
    TypeRegistry registry;setupRegistry(registry,vfs);
    const UnitType* plant=registry.find("armvp");
    const UnitType* tank=registry.find("armstump");
    const UnitType* pw=registry.find("armpw");
    if (!plant || !tank || !pw) { std::printf("FAIL missing types\n");return 1; }

    World w;
    w.setSerialThreads(true);w.setPlayerCount(2);
    w.setTerrain(std::vector<uint8_t>(256*256,60),256,256,20);
    w.buildNavClasses(registry);
    w.setStartResources(0,1e6f,1e6f);w.setStartResources(1,1e6f,1e6f);
    const int f=w.spawn(plant,1600,1600,0.f,0);
    for (int t=0;t<5;++t) w.tick(1.f/30);
    w.train(f,tank,5);
    int out=0;
    for (int t=0;t<300 && !out;++t) {
        w.tick(1.f/30);
        if (const Unit* fu=w.unit(f); fu && fu->productionSiteId) out=fu->productionSiteId;
    }
    check(out!=0 && w.unit(out) && w.unit(out)->underConstruction,"the plant has an output under construction");
    check(out && w.factoryOutputOf(*w.unit(out))==w.unit(f),"factoryOutputOf names its plant");

    // An enemy Peewee on Fire At Will beside the plant: it never takes the output.
    const int e=w.spawn(pw,1600,1740,0.f,1);   // inside its 180 px gun range, centre to centre
    w.unit(e)->fireState=2;
    bool tookOutput=false,tookPlant=false;
    for (int t=0;t<450;++t) {
        w.tick(1.f/30);
        const Unit* eu=w.unit(e);
        if (!eu) break;
        for (int s=0;s<3;++s) {
            const int held=eu->slotTarget[size_t(s)];
            if (!held) continue;
            const Unit* h=w.unit(held);
            if (h && h->underConstruction && w.factoryOutputOf(*h)) tookOutput=true;
            if (held==f) tookPlant=true;
        }
        if (!eu->orders.empty()) {
            const int o=eu->orders.front().targetId;
            if (const Unit* h=o?w.unit(o):nullptr; h && h->underConstruction && w.factoryOutputOf(*h)) tookOutput=true;
            if (o==f) tookPlant=true;
        }
    }
    check(!tookOutput,"the enemy never targets a unit being built in the plant");
    check(tookPlant,"it targets the plant instead");

    // An explicit attack order on the output is an attack on the plant.
    int cur=0;
    if (const Unit* fu=w.unit(f)) cur=fu->productionSiteId;
    if (cur && w.unit(cur) && w.unit(cur)->underConstruction) {
        const int e2=w.spawn(pw,1400,1900,0.f,1);
        w.attack(e2,cur,false);
        const Unit* eu=w.unit(e2);
        check(eu && !eu->orders.empty() && eu->orders.front().targetId==f,"an attack order on the output goes to the plant");
    } else check(false,"an output to order an attack on");

    // A shipyard on the water: the boat it is building is no target either.
    {
        const UnitType* yard=registry.find("armsy");
        const UnitType* boat=registry.find("armpt");
        const UnitType* enemy=registry.find("corroy");
        World w;
        w.setSerialThreads(true);w.setPlayerCount(2);
        w.setTerrain(std::vector<uint8_t>(256*256,10),256,256,64);   // 54 deep everywhere
        w.buildNavClasses(registry);
        w.setStartResources(0,1e6f,1e6f);w.setStartResources(1,1e6f,1e6f);
        const int y=w.spawn(yard,1600,1600,0.f,0);
        for (int t=0;t<5;++t) w.tick(1.f/30);
        w.train(y,boat,10);
        int out=0;
        for (int t=0;t<300 && !out;++t) {
            w.tick(1.f/30);
            if (const Unit* yu=w.unit(y); yu && yu->productionSiteId) out=yu->productionSiteId;
        }
        check(out && w.unit(out) && w.factoryOutputOf(*w.unit(out))==w.unit(y),"the shipyard's boat under construction counts as its output");
        const int e=w.spawn(enemy,1600,1900,0.f,1);
        w.unit(e)->fireState=2;
        const float yardHp0=w.unit(y)->hp.toFloat();
        bool tookOutput=false,tookYard=false;int outputsDied=0;
        std::vector<int> seenOut;
        for (int t=0;t<600;++t) {
            w.tick(1.f/30);
            const Unit* eu=w.unit(e);
            if (const Unit* yu=w.unit(y); yu && yu->productionSiteId &&
                std::find(seenOut.begin(),seenOut.end(),yu->productionSiteId)==seenOut.end())
                seenOut.push_back(yu->productionSiteId);
            if (!eu) break;
            for (int s2=0;s2<3;++s2) {
                const int held=eu->slotTarget[size_t(s2)];
                const Unit* h=held?w.unit(held):nullptr;
                if (h && h->underConstruction && w.factoryOutputOf(*h)) tookOutput=true;
                if (held==y) tookYard=true;
            }
        }
        for (int id:seenOut) if (const Unit* o=w.unit(id); !o || !o->alive()) {
            const Unit* yu=w.unit(y);
            if (!yu || !yu->alive() || yu->productionSiteId!=id) ++outputsDied;
        }
        std::printf("  shipyard: outputs seen %zu, gone %d, took output %d, took yard %d\n",seenOut.size(),outputsDied,int(tookOutput),int(tookYard));
        check(!tookOutput,"an enemy ship never targets a boat being built in the shipyard");
        check(tookYard,"it targets the shipyard instead");
        check(outputsDied==0,"and the boats on its pad take no hits of their own (none die while it stands)");
        const Unit* yu=w.unit(y);
        const float yardHp=yu && yu->alive() ? yu->hp.toFloat() : 0.f;
        std::printf("  shipyard hp %.0f -> %.0f\n",yardHp0,yardHp);
        check(yardHp<yardHp0-500.f,"the hits that strike the boat on its pad hurt the shipyard");
    }

    std::printf("factory_target: %d failures\n",failures);
    return failures?1:0;
}
