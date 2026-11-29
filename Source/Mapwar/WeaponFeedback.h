#pragma once
#include "MenuUI.h"

namespace weaponfeedback {
enum class Event { ReloadStart, ReloadReady, Empty, Full, Spooling, Overheat, Cooled, Ready, Jump, AirJump, JumpPad, Flight, Walking };
class Tracker {
    struct Sample {
        district::Weapon weapon=district::Weapon::MachineGun;
        int life=0,shots=0,loaded=0,round=0;
        float reload=0;
        bool active=false,spinning=false,overheated=false,airborne=false,airJump=false,pad=false,flying=false;
    } last;
    bool initialized=false,waitingReload=false,waitingCycle=false;
    float remaining=0,emptyCooldown=0;
    Event visible=Event::Ready;
public:
    std::vector<Event> update(const district::Round& game,int round,float dt,bool triggerPressed=false,bool reloadPressed=false,bool jumpPressed=false);
    void draw(const menu::Canvas& ui) const;
    void reset() { *this={}; }
};
}
