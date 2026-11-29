#pragma once
#include "ToyWeapons.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace district {
struct MatchDetail {
    std::array<int,weapons.size()> weaponKills{};
    int headshots=0, bestStreak=0, captures=0;
};
inline std::pair<int,int> placement(int kills,int deaths) { return {kills,-deaths}; }
struct MatchReward { int xp=0, tp=0; };
inline MatchReward combatReward(int kills,const MatchDetail& detail,bool win) {
    return {40+15*kills+5*detail.headshots+50*detail.captures+(win ? 25 : 0),
            12+8*kills+20*detail.captures+(win ? 10 : 0)};
}
inline MatchReward exploreReward(int seconds) {
    const int minutes=std::clamp(seconds/60,0,30);
    return {10*minutes,2*minutes};
}
constexpr int maxPlayerLevel=999;
constexpr int64_t levelStart(int level) { return 25LL*(level-1)*(level+2); }
inline int playerLevel(int64_t xp) {
    int lo=1,hi=maxPlayerLevel;
    while (lo<hi) {
        const int mid=(lo+hi+1)/2;
        if (levelStart(mid)<=xp) lo=mid;
        else hi=mid-1;
    }
    return lo;
}
}
