#include "District.h"
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
using namespace district;
constexpr int ticksPerSecond=6000;

struct FiringSchedule {
    Weapon weapon;
    WeaponVariant variant;
    float interval;
    std::vector<int> shotTicks;
    double loadoutSeconds;
};

FiringSchedule firingSchedule(Weapon weapon,WeaponVariant variant,bool heavy=false) {
    Runner runner;
    Loadout loadout{};
    loadout[int(weapon)]=variant;
    runner.setLoadout(loadout);
    runner.weapon=weapon; // Equipped at the start; the gatling starts cold.
    const float interval=heavy ? runner.weaponBehavior(weapon).heavyInterval : runner.weaponStats().interval;
    FiringSchedule schedule{weapon,variant,interval,{},0};
    const auto& mag=runner.ammo[int(weapon)];
    const bool melee=weapon==Weapon::Spade;
    for (int tick=0;;++tick) {
        if (melee && tick>=60*ticksPerSecond) break;
        if (tick>=3600*ticksPerSecond) throw std::runtime_error("Loadout failed to finish in one hour");
        if (runner.readyToFire()) {
            runner.startShot(weapon,heavy);
            schedule.shotTicks.push_back(tick);
            if (!melee && mag.loaded==0 && mag.reserve==0) break;
        }
        runner.advanceFireCooldown(1.f/ticksPerSecond);
    }
    // Finish the last shot's nominal interval, so even one-shot bursts have a defined rate.
    schedule.loadoutSeconds=double(schedule.shotTicks.back())/ticksPerSecond+interval;
    return schedule;
}

void writeWeaponName(const char* name) {
    std::cout << '"';
    for (;*name;++name) {
        if (*name=='"') std::cout << '"';
        std::cout << *name;
    }
    std::cout << '"';
}

void writeRow(const FiringSchedule& schedule,const char* attack,const char* zone,
              std::optional<float> distance,std::optional<float> blastDistance,
              int pellets,int hits,int hitDamage) {
    const auto& times=schedule.shotTicks;
    const auto& stats=weaponDefinition(schedule.weapon,schedule.variant).stats;
    const int damage=hits*hitDamage;
    std::cout << int(schedule.weapon)+1 << ',' << int(schedule.variant) << ',';
    writeWeaponName(stats.name);
    std::cout << ',' << attack << ',' << zone << ',';
    if (distance) std::cout << *distance;
    std::cout << ',';
    if (blastDistance) std::cout << *blastDistance;
    std::cout << ',' << pellets << ',' << hits << ',' << 100.*hits/pellets << ',' << hitDamage << ',' << damage
              << ',' << schedule.interval << ',' << damage/double(schedule.interval)
              << ',' << times.size() << ',' << schedule.loadoutSeconds
              << ',' << damage*double(times.size())/schedule.loadoutSeconds
              << ',' << double(times.front())/ticksPerSecond << ',' << maxHealth << ',';
    if (damage>0) {
        const int requiredHits=(maxHealth+hitDamage-1)/hitDamage;
        const int requiredShots=(maxHealth+damage-1)/damage;
        std::cout << requiredHits << ',' << requiredShots << ',';
        if (size_t(requiredShots)<=times.size()) {
            const int finalTick=times[requiredShots-1];
            std::cout << double(finalTick-times.front())/ticksPerSecond << ',' << double(finalTick)/ticksPerSecond;
        } else std::cout << ',';
    } else std::cout << ",,,";
    std::cout << '\n';
}

void writeHitscan(const FiringSchedule& schedule,bool scoped) {
    const auto& stats=weaponDefinition(schedule.weapon,schedule.variant).stats;
    auto rules=weaponBehavior(schedule.weapon,schedule.variant);
    rules.randomPermille=0; // Nominal rolls. Retain integer truncation and the per-pellet floor.
    std::vector<int> landed{rules.pellets};
    if (rules.pellets>1) landed={std::max(1,rules.pellets/4),rules.pellets/2,rules.pellets};
    const char* attack="hitscan";
    if (schedule.weapon==Weapon::Rifle) attack=scoped ? "scoped" : "hip";
    for (float distance : {0.f,10.f,20.f,30.f,45.f,60.f}) {
        for (const std::string zone : {"torso","head","legs"}) {
            // A hip-fired rifle head contact counts as a torso hit in Round::traceWeapon.
            const bool head=scoped && stats.headHit && zone=="head";
            const int hit=pelletDamage(stats,rules,distance,head,zone=="legs",scoped,0);
            for (int hits : landed)
                writeRow(schedule,attack,zone.c_str(),distance,std::nullopt,rules.pellets,hits,hit);
        }
    }
}
}

int main() {
    using namespace district;
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "slot,variant,weapon,attack,zone,distance_m,blast_offset_m,pellets_fired,pellets_hit,hit_percent,"
                 "damage_per_hit,damage_per_shot,interval_s,nominal_dps,loadout_shots,loadout_window_s,"
                 "loadout_dps,first_shot_delay_s,target_hp,hits_to_kill,shots_to_kill,ttk_from_first_shot_s,"
                 "ttk_from_trigger_s\n";
    for (size_t slot=0;slot<weapons.size();++slot) {
        const auto weapon=static_cast<Weapon>(slot);
        for (int model=0;model<4;++model) {
        const auto variant=static_cast<WeaponVariant>(model);
        if (!weaponVariantAvailable(weapon,variant)) continue;
        const auto schedule=firingSchedule(weapon,variant);
        const auto& stats=weaponDefinition(weapon,variant).stats;
        if (weapon==Weapon::Spade) {
            writeRow(schedule,"light","body",std::nullopt,std::nullopt,1,1,stats.damage);
            writeRow(firingSchedule(weapon,variant,true),"heavy","body",std::nullopt,std::nullopt,1,1,weaponBehavior(weapon,variant).heavyDamage);
        } else if (isLauncher(weapon)) {
            writeRow(schedule,"direct","body",std::nullopt,std::nullopt,1,1,directHitDamage(weapon,variant));
            for (float offset : {0.f,1.f,2.f,3.f}) {
                const int hit=blastDamage(stats,weaponBehavior(weapon,variant).projectile,offset);
                writeRow(schedule,"splash","body",std::nullopt,offset,1,1,hit);
            }
        } else {
            writeHitscan(schedule,true);
            if (weapon==Weapon::Rifle) writeHitscan(schedule,false);
        }
        }
    }
    return std::cout ? 0 : 1;
}
