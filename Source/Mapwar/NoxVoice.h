#pragma once
#include "NoxVoiceData.h"
#include "District.h"
#include <algorithm>

namespace noxvoice {
inline bool valid(int line) { return line>=0 && line<int(bank.size()); }
inline Cue family(Cue cue) { return cue==Cue::Carry ? Cue::Take : cue; }
inline bool manual(Cue cue) {
    return (cue>=Cue::Quiet && cue<=Cue::Sorry) || cue==Cue::ShyLaugh || cue==Cue::Laugh;
}
inline bool reaction(Cue cue) {
    return cue==Cue::Attack || cue==Cue::Jump || cue==Cue::Land || cue==Cue::Hurt || cue==Cue::HeavyHurt;
}
inline bool result(Cue cue) { return cue==Cue::Win || cue==Cue::TeamWin || cue==Cue::Lose || cue==Cue::Draw; }
inline bool relay(Cue cue) {
    return cue!=Cue::Select && cue!=Cue::Ready && cue!=Cue::Start && cue!=Cue::Death && !result(cue);
}
inline int priority(Cue cue) {
    if (result(cue)) return 110;
    if (cue==Cue::Death) return 100;
    if (cue==Cue::LowHealth) return 85;
    if (manual(cue)) return 75;
    if (cue>=Cue::Take && cue<=Cue::EnemyScore) return 70;
    if (cue==Cue::Select || cue==Cue::Ready || cue==Cue::Start || cue==Cue::Respawn) return 60;
    if (cue==Cue::HeavyHurt || cue==Cue::Hurt) return 35;
    if (cue==Cue::Attack || cue==Cue::Jump || cue==Cue::Land) return 15;
    return 45;
}
inline double cooldown(Cue cue) {
    if (cue==Cue::Death || result(cue) || cue==Cue::Start) return 0;
    if (cue==Cue::LowHealth || cue==Cue::Streak) return 12;
    if (cue==Cue::Hurt || cue==Cue::HeavyHurt) return 1.4;
    if (cue==Cue::Jump || cue==Cue::Land) return 5;
    if (cue==Cue::Attack) return 3;
    if (manual(cue)) return 3.5;
    if (cue==Cue::Kill || cue==Cue::Health || cue==Cue::Ammo) return 8;
    return 6;
}

// Gate actual audio starts, rather than per-frame state observations or button presses.
class Gate {
    struct Slot {
        int life=-1,priority=0;
        double until=0;
        std::array<double,int(Cue::Count)> next{};
        std::array<unsigned,int(Cue::Count)> variation{};
    };
    std::array<Slot,district::maxPlayers> slots{};
public:
    void reset() {slots={};}
    void life(int seat,int value) {
        if (seat>=0 && seat<int(slots.size()) && slots[seat].life!=value) {
            const auto variation=slots[seat].variation;
            slots[seat]={};slots[seat].life=value;slots[seat].variation=variation;
        }
    }
    bool ready(int seat,Cue cue,double now) const {
        if (seat<0 || seat>=int(slots.size()) || cue==Cue::Count) return false;
        const auto& s=slots[seat];
        if (now<s.next[int(family(cue))]) return false;
        // Death/results interrupt. Other messages wait for the current utterance to finish.
        return now>=s.until || (priority(cue)>=100 && priority(cue)>s.priority);
    }
    int choose(int seat,Cue cue) const {
        if (seat<0 || seat>=int(slots.size())) return -1;
        int count=0;
        for (const auto& row:bank) count+=family(row.cue)==family(cue);
        if (!count) return -1;
        const unsigned selected=slots[seat].variation[int(family(cue))]%count;
        unsigned current=0;
        for (int i=0;i<int(bank.size());++i) if (family(bank[i].cue)==family(cue) && current++==selected) return i;
        return -1;
    }
    bool begin(int seat,int line,double now,float seconds) {
        if (!valid(line) || !ready(seat,bank[line].cue,now)) return false;
        auto& s=slots[seat];const auto cue=bank[line].cue;
        s.priority=priority(cue);s.until=now+std::max(.08f,seconds)+.2;
        s.next[int(family(cue))]=now+cooldown(cue);
        ++s.variation[int(family(cue))];
        return true;
    }
};
}
