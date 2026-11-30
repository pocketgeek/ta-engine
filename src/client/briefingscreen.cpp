#include "client/briefingscreen.h"

#include <algorithm>
#include <cstring>
#include <sstream>
#include <vector>

#include "campaign/campaign.h"
#include "client/appquit.h"
#include "client/uitext.h"
#include "client/hidpi.h"
#include "client/cursors.h"
#include "client/dev.h"
#include "client/guiart.h"
#include "client/menumusic.h"
#include "client/hotkeys.h"
#include "client/settings.h"
#include "util/png.h"

namespace ta {
bool BriefingScreen::run(SDL_Renderer* ren,const hpi::Vfs& vfs,const std::string& stem,
                        const std::string& title,Settings* settings,MenuMusic* music,
                        SDL_Texture* background,std::function<bool()> idle,int chapter,
                        const std::string& note) {
    std::vector<std::string> objectives;
    if(!note.empty()){objectives.push_back("");objectives.push_back(note);}
    CursorSet cursors;cursors.load(ren,vfs,settings);
    SDL_PumpEvents();SDL_FlushEvents(SDL_MOUSEBUTTONDOWN,SDL_MOUSEBUTTONUP);
    int scroll=0;
    for(;;) {
        if(termRequested() || (idle && !idle()))return false;
        int w=0,h=0;SDL_GetRendererOutputSize(ren,&w,&h);
        const GuiLayout screen(w,h);
        // A 510x339 text panel centred on the in-game desktop, in the UI face
        // (client/uitext.h): a heading, the chapter and title lines, then nine text rows.
        // Text only: no BEGIN/BACK buttons or replacement backdrop.
        GuiLayout lay=screen;lay.ox+=65*screen.scale;lay.oy+=70.5f*screen.scale;
        auto rect=[&](SDL_FRect r) {return lay.rect(r.x,r.y,r.w,r.h);};
        const auto textRect=rect({35,135,440,20});
        std::vector<std::string> lines;
        for(const auto& objective:objectives) {
            std::istringstream words(objective);std::string line,word;
            while(words>>word) {
                const auto next=line.empty()?word:line+" "+word;
                const float width=uiTextWidth(next,lay.scale);
                if(!line.empty() && width>textRect.w){lines.push_back(line);line=word;}else line=next;
            }
            if(!line.empty() || objective.empty())lines.push_back(line);
        }
        scroll=std::clamp(scroll,0,std::max(0,int(lines.size())-9));
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type==SDL_QUIT)continue; // consistent with the game's WM-close policy
            if(settings && toggleFullscreenKey(e,settings->hotkeys,settings->fullscreen)) {saveSettings(*settings);continue;}
            if(e.type==SDL_KEYDOWN) {
                const auto key=e.key.keysym.sym;
                if(key==SDLK_ESCAPE || key==SDLK_RETURN || key==SDLK_KP_ENTER || key==SDLK_SPACE)return true;
                if(key==SDLK_DOWN || key==SDLK_PAGEDOWN)++scroll;
                if(key==SDLK_UP || key==SDLK_PAGEUP)--scroll;
            }
            if(e.type==SDL_MOUSEWHEEL)scroll-=e.wheel.y;
            if(e.type==SDL_MOUSEBUTTONDOWN && e.button.button==SDL_BUTTON_LEFT)return true;
        }
        scroll=std::clamp(scroll,0,std::max(0,int(lines.size())-9));
        if(music)music->poll();
        SDL_SetRenderDrawColor(ren,0,0,0,255);SDL_RenderClear(ren);
        if(background)SDL_RenderCopy(ren,background,nullptr,nullptr);
        SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren,0,0,0,170);SDL_RenderFillRect(ren,nullptr);
        auto text=[&](const std::string& value,SDL_FRect r,bool center=false) {
            float scale=lay.scale;
            float width=uiTextWidth(value,scale);
            if(width>r.w && width>0){scale*=r.w/width;width=r.w;}
            const float x=r.x+(center?(r.w-width)*.5f:0),y=r.y+(r.h-7*scale)*.5f;
            uiText(ren,value,x,y,scale,{255,255,255,255});
        };
        text("Paused",rect({0,0,510,63}),true);
        text(chapter>0?"Chapter "+std::to_string(chapter):"",rect({35,79,440,20}));
        text(title,rect({35,99,440,20}));
        for(int i=0;i<9 && i+scroll<int(lines.size());++i)
            text(lines[size_t(i+scroll)],rect({35,float(135+i*23),440,20}));
        if(cursors.ok()) {
            const int scale=settings?settings->cursorScale:1;
            if(settings && settings->hardwareCursor && cursors.applyHardware(CursorId::Normal,scale))SDL_ShowCursor(SDL_ENABLE);
            else {SDL_ShowCursor(SDL_DISABLE);int mx=0,my=0;hidpi::mousePixels(ren,mx,my);cursors.draw(ren,CursorId::Normal,mx,my,scale);}
        }else SDL_ShowCursor(SDL_ENABLE);
        if(const char* path=devEnv("TA_SHOT_BRIEFING")) {
            std::vector<uint8_t> pixels(size_t(w)*size_t(h)*4);
            if(SDL_RenderReadPixels(ren,nullptr,SDL_PIXELFORMAT_ABGR8888,pixels.data(),w*4)==0)png::write(path,w,h,pixels);
            return true;
        }
        if(const char* driver=SDL_GetCurrentVideoDriver();driver && !std::strcmp(driver,"dummy"))return true;
        SDL_RenderPresent(ren);SDL_Delay(8);
    }
}
}
