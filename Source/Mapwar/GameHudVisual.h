#pragma once

#include "MenuUI.h"
class FMapwarRoom;

namespace gamehud {
enum class ShotPhase { Ready, Drawing, Reloading, Cycling, Spooling, Cold, Cooling, Empty };
struct ShotStatus {
    ShotPhase phase;
    float progress;
};

ShotStatus shotStatus(const district::Runner& runner);
inline menu::Ink teamInk(int side) { return side==0 ? menu::Ink::RedTeam : menu::Ink::BlueTeam; }
inline menu::Glyph teamEmblem(int side) { return side==0 ? menu::Glyph::Sun : menu::Glyph::Moon; }
void drawTeamRoster(const FMapwarRoom& room,const menu::Canvas& ui);
void drawSabotageStatus(const menu::Canvas& ui,const district::Round& game,const FMapwarRoom& room);
void draw(const menu::Canvas& ui,const district::Round& game,const FMapwarBindings& keys,int local);
void drawRespawn(const menu::Canvas& ui,const district::Round& game);
}
