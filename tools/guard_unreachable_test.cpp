// guard_unreachable_test -- a guarding builder that cannot get to its ward's
// job says so once and waits.
//
// Reported (2026-12-02): "I had an instance of a construction vehicle guarding
// another and it kept saying 'can't get there' ... over and over. It should just
// stop until the thing it's guarding starts doing something else, then it can
// try again." Retail's Follow_Ground (0x407f90) puts a HelpBuild on its ward's
// site ahead of the guard at every look; HelpBuild's failed approach says "I
// can't get there" and ends (0x404069..0x40408b), and the next look puts the
// same help back. In the user's replay the guard (an ARMCV) stood boxed in by
// buildings: every route it asked for came back empty, the help failed on the
// tick it was put in and the guard asked 1327 times in 50 s. The engine's guard
// remembers the help it could not reach (Unit::guardStallSite) and takes it
// again only once the ward has moved or its job changed (World::tickGuardHelp).
//
// A Construction Vehicle (ARMCV) guards another that builds a slow Light Laser
// Tower (2x2) penned in by Dragon's Teeth: the ward reaches it over the wall
// (MobileBuild's reach, 0x4057ec), the guard's HelpBuild ring (builddistance
// past half the site's diagonal, 0x403fd9) lies wholly inside the pen. Exactly
// one "I can't get there" over 3000 ticks, and the guard keeps its guard order.
// The ward then moves off and builds a slow Solar Collector on open ground: the
// guard tries again, helps it (works on that site) and says nothing more.
//
// Review (2026-12-02): a hit on the ward is not new work. Mid-stall the ward is
// damaged three times (the guard walks over and repairs it, or it heals on its
// own): still the one notice, and the stall holds. A guard order the player
// gives again, even queued (Shift), forgets the stall: the guard tries the job
// once more, says it once more (two in all) and waits again.
#include "sim/matchsetup.h"
#include "hpi/hpi.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
namespace {
using namespace ta::sim;
constexpr int kCells=256;
}
int main(int argc,char** argv) {
    if(argc<2)return 2;
    auto vfs=ta::hpi::mountRetailRoot(argv[1]);
    TypeRegistry registry;setupRegistry(registry,vfs);
    const UnitType* cv=registry.find("armcv");const UnitType* drag=registry.find("armdrag");
    const UnitType* lltT=registry.find("armllt");const UnitType* solarT=registry.find("armsolar");
    if(!cv || !drag || !lltT || !solarT) {std::printf("FAIL: no armcv/armdrag/armllt/armsolar\n");return 1;}
    UnitType llt=*lltT;llt.buildTime=std::max(llt.buildTime,200000.0f);         // still building at the end
    UnitType solar=*solarT;solar.buildTime=std::max(solar.buildTime,200000.0f);
    World world;
    world.setTerrain(std::vector<uint8_t>(size_t(kCells)*kCells,100),kCells,kCells,20);
    world.setMapPlacementFeatures(std::vector<uint16_t>(size_t(kCells)*kCells,0xffff),{});
    world.buildNavClasses(registry);world.setPathService(true);
    // The pen: Dragon's Teeth (2x2) on cells 118..123 round the inside cells 120..121.
    for(int x=118;x<=122;x+=2)for(int z=118;z<=122;z+=2)
        if(x!=120 || z!=120)world.spawn(drag,float((x+1)*16),float((z+1)*16),0.f,0);
    const float siteX=121*16,siteZ=121*16;
    const int ward=world.spawn(cv,127*16,121*16,0.f,0);
    const int guard=world.spawn(cv,140*16,128*16,0.f,0);
    world.tick(1.f/30);
    world.queueBuild(ward,&llt,siteX,siteZ,false);
    world.guard(guard,ward,false);
    int cant=0,firstCant=-1;
    auto countSpeech=[&](int t) {
        for(const auto& s:world.unitSpeech())
            if(s.unitId==guard && s.text && std::strcmp(s.text,"I can't get there")==0) {++cant;if(firstCant<0)firstCant=t;}
    };
    int t=0;
    for(;t<3000;++t) {world.tick(1.f/30);countSpeech(t);}
    const Unit* w=world.unit(ward);const Unit* g=world.unit(guard);
    const Unit* site=w ? world.unit(w->buildSiteId) : nullptr;
    const bool wardBuilding=site && site->type && site->type->id=="armllt" && site->buildBegun;
    const int cantStalled=cant;
    const bool stalled=g && g->guardStallSite!=0 && !g->orders.empty() && g->orders.front().guard;
    // Hit and heal, three times over: the same situation, no new notice.
    bool healed=true;
    for(int hit=0;hit<3;++hit) {
        if(Unit* wd=world.unit(ward))wd->hp=Fixed::fromFloat(wd->type->maxHp*0.5f);
        int until=t+900;
        for(;t<until;++t) {world.tick(1.f/30);countSpeech(t);}
        const Unit* wd=world.unit(ward);
        if(!wd || wd->hp<Fixed::fromFloat(wd->type->maxHp))healed=false;
    }
    const int cantHit=cant;
    g=world.unit(guard);
    const bool stalledHit=g && g->guardStallSite!=0;
    // A queued guard on the same ward: the job is tried (and refused) once more.
    world.guard(guard,ward,true);
    const bool clearedQueued=g && g->guardStallSite==0;
    for(int until=t+1500;t<until;++t) {world.tick(1.f/30);countSpeech(t);}
    const int cantQueued=cant;
    g=world.unit(guard);
    const bool stalledQueued=g && g->guardStallSite!=0;
    // The ward moves off and builds on open ground: the guard tries again and helps.
    world.queueBuild(ward,&solar,150*16,140*16,false);
    int helped=-1;
    for(const int stop=t+6000;t<stop && helped<0;++t) {
        world.tick(1.f/30);countSpeech(t);
        const Unit* gu=world.unit(guard);const Unit* wd=world.unit(ward);
        if(!gu || !wd)break;
        const Unit* s=world.unit(wd->buildSiteId);
        if(s && s->type && s->type->id=="armsolar" && gu->buildSiteId==s->id && gu->workScriptWorking)helped=t;
    }
    const bool pass=wardBuilding && cantStalled==1 && stalled && healed && cantHit==1 && stalledHit &&
                    clearedQueued && cantQueued==2 && stalledQueued && helped>=0 && cant==2;
    std::printf("%s: guard_unreachable wardBuilding=%d cant(3000 ticks)=%d first=%d stalled=%d healed=%d "
                "cant(hits)=%d stalled(hits)=%d queued(cleared=%d cant=%d stalled=%d) helped=%d cant(total)=%d "
                "hash=%016llx\n",pass?"PASS":"FAIL",int(wardBuilding),cantStalled,firstCant,int(stalled),int(healed),
                cantHit,int(stalledHit),int(clearedQueued),cantQueued,int(stalledQueued),helped,cant,
                (unsigned long long)world.stateHash());
    return pass?0:1;
}
