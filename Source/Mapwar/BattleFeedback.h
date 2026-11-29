#pragma once

#include "District.h"

struct FMatchResult;
namespace menu { struct Canvas; }

namespace battlefeedback {
enum class Kind { BatteryTake,BatteryStolen,BatteryDrop,BatteryReturn,BatteryScore,EnemyScore,
                  HealthPickup,AmmoPickup,Kill,Death,Respawn,MatchStart,Victory,Defeat,Draw,
                  RoundStart,RoundWon,RoundLost,RoundDrawn,ScannerAvailable,ScannerTaken,ScannerLost };
struct Event {
    Kind kind;
    int team=-1,actor=-1,count=1,streak=0;
};

class Tracker {
public:
    std::vector<Event> update(const district::Round& game,int local,int roundId,float dt,const FMatchResult* result=nullptr);
    void reset();
private:
    friend void draw(const menu::Canvas&,const Tracker&);
    struct Notice { Event event; float remaining; };
    std::vector<Notice> notices;
    std::array<district::Battery,2> cells{};
    std::array<int,2> scores{},supplies{};
    int seat=-1,generation=-1,team=-1,deaths=0,lastKill=0;
    int sabotageRound=0,sabotageWinner=district::SabotageMatch::undecided;
    int scanner=district::SabotageMatch::scannerPending;
    district::Screen screen=district::Screen::Start;
    district::Mode mode=district::Mode::FreeForAll;
    bool sawLobby=false,waiting=false,finished=false;
};
void draw(const menu::Canvas& ui,const Tracker& tracker);
}
