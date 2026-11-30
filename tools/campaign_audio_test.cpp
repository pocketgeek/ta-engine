#include "sim/mission.h"
#include "sim/sim.h"
#include "hpi/hpi.h"
#include "client/retailsound.h"
#include <SDL.h>
#include <cstring>
#include <iostream>
#include <set>

int main(int argc,char**argv) {
    if(argc==2 && std::string(argv[1])=="--routes") {
        int flags,free;
        while(std::cin>>flags>>free) {
            const int priority=ta::retailSoundPriority(flags);
            std::cout<<(priority>1 || free ? priority : -1)<<'\n';
        }
        return 0;
    }
    int failures=0;
    auto check=[&](bool good,const char* why){if(!good){++failures;std::cerr<<"FAIL "<<why<<'\n';}};
    ta::sim::TypeRegistry registry;
    ta::sim::World world;
    auto sounds=world.takeSoundRequests();
    // Two requests in one tick keep their names, flags and order.
    world.requestSound("line_a.wav",10);world.requestSound("line_b",7);
    const auto hash=world.stateHash();
    sounds=world.takeSoundRequests();
    check(sounds.size()==2,"same-tick lines survive independently");
    if(sounds.size()==2) {
        check(sounds[0].name=="line_a.wav" && sounds[0].flags==10,"first name and flags retained");
        check(sounds[1].name=="line_b" && sounds[1].flags==7,"second name and flags retained");
        check(sounds[0].seq+1==sounds[1].seq && sounds[0].tick==sounds[1].tick,"event order and tick retained");
    }
    check(world.takeSoundRequests().empty(),"consumed sounds do not replay");
    check(world.stateHash()==hash,"audio consumption cannot change authoritative state");
    for(int i=0;i<300;++i)world.requestSound(std::to_string(i));
    sounds=world.takeSoundRequests();
    check(sounds.size()==256 && sounds.front().name=="44" && sounds.back().name=="299",
          "headless audio storage remains bounded with latest requests in order");
    world.requestSound("stale.wav",4);
    world.resetForReplay();
    check(world.takeSoundRequests().empty() && world.soundRequest().seq==0,
          "replay reset discards previous mission audio and sequence");
    world.requestSound("new.wav",2);
    sounds=world.takeSoundRequests();
    check(sounds.size()==1 && sounds.front().seq==1 && sounds.front().tick==0 && sounds.front().name=="new.wav",
          "new replay starts a clean sound timeline");
    // The conditions are polled once a second (30 steps).
    auto poll=[](ta::sim::MissionScript& m,ta::sim::World& w){for(int i=0;i<30;++i)m.step(w);};
    // Objective soundplayed is independent of completion: the polling rule can
    // become false again, whereas its sound must remain once-only.
    {
        ta::sim::World w;ta::sim::UnitType type;type.id="fixture";
        const int enemy=w.spawn(&type,100,100,0,1);
        ta::tdf::Node rules;rules.values={{"destroyallunits","1"},{"victorytimerrunsout","100"},{"deathtimerrunsout","100"}};
        ta::sim::MissionScript m(rules,registry);m.start(w);
        poll(m,w);check(w.takeSoundRequests().empty(),"incomplete objective is silent");
        w.unit(enemy)->deadFor=0;poll(m,w);
        auto cues=w.takeSoundRequests();
        check(cues.size()==1 && cues[0].name=="Victory Condition" && cues[0].flags==7,
              "completed non-timer objective requests native cue");
        w.unit(enemy)->deadFor=-1;poll(m,w);
        w.unit(enemy)->deadFor=0;poll(m,w);
        check(w.takeSoundRequests().empty(),"objective sound does not repeat after false/true transition");
    }
    {
        ta::sim::World w;ta::sim::UnitType type;type.id="commander";
        const int enemy=w.spawn(&type,100,100,0,1);
        ta::tdf::Node rules;rules.values={{"killenemycommander","1"},{"victorytimerrunsout","100"},{"deathtimerrunsout","100"}};
        ta::sim::MissionScript m(rules,registry);m.setPlayerCommanders({&type,&type});m.start(w);
        w.unit(enemy)->deadFor=0;m.unitDied(w,enemy);
        check(w.takeSoundRequests().size()==1,"death objective emits at event before next poll");
        m.unitDied(w,enemy);poll(m,w);
        check(w.takeSoundRequests().empty(),"event plus poll cannot duplicate objective cue");
    }
    {
        ta::sim::World w;ta::tdf::Node rules;
        rules.values={{"victorytimerrunsout","1"},{"deathtimerrunsout","1"}};
        ta::sim::MissionScript m(rules,registry);m.start(w);
        poll(m,w);
        check(w.takeSoundRequests().empty(),"timer victory and defeat have no invented success cue");
    }
    if(argc==2) {
        SDL_SetMainReady();auto vfs=ta::hpi::mountRetailRoot(argv[1]);
        // TA missions have no script and so no authored lines: the one mission
        // clip is the native objective cue.
        const std::string path="sounds/victory condition.wav";
        if(!vfs.has(path))std::cout<<"Absent mission WAV "<<path<<'\n';
        else {
            const auto bytes=vfs.read(path);SDL_AudioSpec spec{};Uint8* pcm=nullptr;Uint32 length=0;
            check(SDL_LoadWAV_RW(SDL_RWFromConstMem(bytes.data(),int(bytes.size())),1,&spec,&pcm,&length) && length,
                  "present mission WAV decodes");
            if(pcm)SDL_FreeWAV(pcm);
        }
    }
    std::cout<<(failures?"FAIL":"PASS")<<": campaign audio events ("<<failures<<" failures)\n";
    return failures?1:0;
}
