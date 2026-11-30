#pragma once
#include "PulseTrail.h"
#include "GrenadeBody.h"
#include "ShotgunPatterns.h"
#include <cstdint>

namespace district {
enum class Weapon { Spade, MachineGun, Shotgun, Rifle, Gatling, Bazooka, Grenade };
enum class WeaponVariant { Starter, Quick, Custom, Heavy };
using Loadout=std::array<WeaponVariant,7>;
constexpr float walkSpeed=4.7f, sprintSpeed=8.f, crouchSpeed=2.3f; // District metres per second.
struct WeaponMovement {
    float carryScale;
    float activeSpeedCap=sprintSpeed; // While scoped or spinning.
};
struct WeaponStats {
    const char *name, *categoryName;
    int damage;
    float interval, range;
    int drawFrames; // Wiki measurements use 60 fps.
    WeaponMovement movement;
    float radius=0;
    int headHit=0;
    int headDamage() const { return headHit ? headHit : damage; }
    constexpr float drawSeconds() const { return drawFrames/60.f; }
};
// Slots 1–7 follow Toy Wars.
constexpr float firingInterval(int rating) { return (1000-rating)*.002f; }
constexpr std::array<WeaponStats,7> weapons{{
    {"赤えんぴつ","近接武器",720,20.f/42.f,2.4f,12,{1.14f}}, // Wiki: 700 melee speed points, about +1% per 50.
    {"トイ・マシンガン","マシンガン",302,firingInterval(945),65.f,26,{1.f},0,421}, // 351 × 0.86 / 1.20.
    {"トイ・ショットガン","ショットガン",700,firingInterval(730),24.f,22,{1.f}}, // Effective close damage; 572 is its catalog rating.
    {"トイ・ライフル","ライフル",1000,firingInterval(5),145.f,31,{1.f,crouchSpeed},0,2000},
    {"トイ・ガトリング","ガトリング",700,firingInterval(940),48.f,30,{1.f,walkSpeed*188.f/290.f}},
    {"トイ・バズーカ","バズーカ",360,firingInterval(585),75.f,34,{1.f},3.5f},
    {"トイ・グレネード","グレネード",550,firingInterval(635),38.f,34,{1.f},5.5f}
}};
struct AmmoSpec { int capacity, reserve; float reloadSeconds; };
constexpr std::array<AmmoSpec,7> ammoSpecs{{
    {0,0,0}, {35,70,1.25f}, {4,8,1.25f}, {1,8,1.f}, {120,0,0}, {3,6,1.5f}, {3,6,1.f}
}};
struct Magazine { int loaded=0, reserve=0; float reloading=0; };
struct ProjectileSpec {
    float speed=0, gravity=0, aimLift=0, fuseSeconds=0;
    float restitution=0, staticFriction=0, dynamicFriction=0;
    float blastFalloffMetres=0;
    int directDamage=0;
    float lifetimeSeconds=0;
};
struct HeatSpec {
    float warmupSeconds=0, retainedSeconds=0, limit=0;
    float increasePerSecond=0, decreasePerSecond=0, penaltySeconds=0;
};
struct WeaponBehavior {
    int pellets=1;
    float hitLimitMetres=0;
    float falloffMetres=0, minimumPelletDamage=0;
    int randomPermille=0;
    float spreadDegrees=0;
    float burstStep=.008f, burstRecovery=.24f;
    int firstSpreadShot=2, burstLimit=4;
    float focusSeconds=21.5f/60.f, hipSpread=.12f, hipDamageScale=.1f, lowerBodyScale=1.f;
    float scopedSpreadDegrees=3.f, focusExponent=1.5f;
    float zoomFovDegrees=75.f, zoomLookScale=1.f;
    int heavyDamage=0;
    float heavyInterval=0, meleeHalfAngleDegrees=80.f;
    ProjectileSpec projectile;
    HeatSpec heat;
};
// The starter catalog retains the requested Japanese equipment values.
// Shared calculation rules and the previously unmeasured physics use Recharged 23873.4574.
// See Docs/WeaponBehavior.md for sources, units and adding another definition.
constexpr auto weaponBehaviors=[] {
    std::array<WeaponBehavior,weapons.size()> result{};
    result[int(Weapon::Spade)].heavyDamage=2160;
    result[int(Weapon::Spade)].heavyInterval=.95f;
    result[int(Weapon::MachineGun)].zoomLookScale=.75f;
    result[int(Weapon::Rifle)].zoomFovDegrees=38.f;
    result[int(Weapon::Rifle)].lowerBodyScale=.75f;
    auto& shotgun=result[int(Weapon::Shotgun)];
    shotgun.pellets=10;
    shotgun.hitLimitMetres=1000.f;
    shotgun.falloffMetres=22.f;
    shotgun.minimumPelletDamage=60.f;
    shotgun.randomPermille=100;
    shotgun.spreadDegrees=4.f;
    auto& gatling=result[int(Weapon::Gatling)];
    gatling.pellets=4;
    gatling.hitLimitMetres=1000.f;
    gatling.falloffMetres=60.f;
    gatling.minimumPelletDamage=60.f;
    gatling.randomPermille=100;
    gatling.spreadDegrees=8.f;
    gatling.heat={43.f/60.f,2.f,1000.f,150.f,200.f,5.f};
    auto& rocket=result[int(Weapon::Bazooka)].projectile;
    rocket.speed=walkSpeed*188.f/40.f;
    rocket.blastFalloffMetres=3.6f;
    rocket.directDamage=2000;
    rocket.lifetimeSeconds=20.f;
    result[int(Weapon::Grenade)].projectile={30.f,27.5f,.1f,1.f,.125f,1.15f,1.55f,5.f,1500};
    return result;
}();
struct WeaponDefinition {
    WeaponStats stats;
    AmmoSpec ammo;
    WeaponBehavior behavior;
};
using WeaponCatalog=std::array<std::array<WeaponDefinition,4>,weapons.size()>;
using WeaponAvailability=std::array<std::array<bool,4>,weapons.size()>;
struct WeaponCatalogData {
    WeaponCatalog definitions;
    WeaponAvailability available;
};
#include "ToyWeaponCatalog.h"
inline constexpr auto weaponCatalogData=[] {
    WeaponCatalogData data{};
    for (size_t slot=0;slot<weapons.size();++slot) {
        for (auto& variant:data.definitions[slot])
            variant={weapons[slot],ammoSpecs[slot],weaponBehaviors[slot]};
        data.available[slot][int(WeaponVariant::Starter)]=true;
    }
    configureWeaponCatalog(data.definitions,data.available);
    return data;
}();
constexpr bool weaponVariantAvailable(Weapon weapon,WeaponVariant variant) {
    const auto slot=static_cast<size_t>(weapon);
    const auto model=static_cast<size_t>(variant);
    return slot<weaponCatalogData.available.size() && model<weaponCatalogData.available[slot].size() &&
           weaponCatalogData.available[slot][model];
}
constexpr const WeaponDefinition& weaponDefinition(Weapon weapon,WeaponVariant variant=WeaponVariant::Starter) {
    return weaponCatalogData.definitions.at(static_cast<size_t>(weapon))
        [weaponVariantAvailable(weapon,variant) ? int(variant) : int(WeaponVariant::Starter)];
}
constexpr const WeaponBehavior& weaponBehavior(Weapon weapon,WeaponVariant variant=WeaponVariant::Starter) {
    return weaponDefinition(weapon,variant).behavior;
}
constexpr int heavySwingDamage=weaponBehavior(Weapon::Spade).heavyDamage;
constexpr float heavySwingInterval=weaponBehavior(Weapon::Spade).heavyInterval;
inline uint32_t weaponRandom(int sample) {
    uint32_t seed=uint32_t(sample+1)*2654435761u;
    seed^=seed>>16; seed*=2246822519u; seed^=seed>>13;
    return seed;
}
inline int pelletDamage(const WeaponStats& stats,const WeaponBehavior& behavior,float distance,
                        bool head,bool lower,bool scoped,int sample) {
    double amount=double(head ? stats.headDamage() : stats.damage)/behavior.pellets;
    if (lower) amount*=behavior.lowerBodyScale;
    if (!scoped) amount*=behavior.hipDamageScale;
    if (behavior.randomPermille>0) {
        const int random=int(weaponRandom(sample)>>17)*behavior.randomPermille/32768;
        const double sign=(weaponRandom(sample+1)>>17)<16384 ? 1. : -1.;
        amount*=1.+sign*random*.001;
    }
    if (behavior.falloffMetres>0) {
        const double squaredDistance=double(distance)*distance;
        const double squaredRange=double(behavior.falloffMetres)*behavior.falloffMetres;
        amount=std::max(double(behavior.minimumPelletDamage),amount-amount*squaredDistance/squaredRange);
    }
    return int(std::max(0.,amount));
}
using Inventory=std::array<Magazine,weapons.size()>;
constexpr Inventory spawnAmmo(const Loadout& loadout={}) {
    Inventory result{};
    for (size_t i=0;i<result.size();++i) {
        const auto& spec=weaponDefinition(static_cast<Weapon>(i),loadout[i]).ammo;
        result[i]={spec.capacity,spec.reserve,0};
    }
    return result;
}
constexpr int shotgunPellets=weaponBehavior(Weapon::Shotgun).pellets;
inline std::array<float,2> shotgunOffset(int pattern,int pellet,int pellets=shotgunPellets,float spreadDegrees=4.f) {
    for (const auto& set:shotgunPatterns) if (set.pellets==pellets) {
        const auto& point=set.patterns[pattern%6][pellet];
        const float angle=point.rollDegrees*.0174532925f;
        const float tangent=std::tan(spreadDegrees*point.radius*.0174532925f);
        return {tangent*std::cos(angle),tangent*std::sin(angle)};
    }
    return {};
}
// Dimension 5.2 starter, unupgraded. Player measurements and equipment sheet:
// https://wikiwiki.jp/toywars/TWの細かいこと and https://wikiwiki.jp/toywars/武器/トイ・ガトリング
constexpr int gatlingPellets=weaponBehavior(Weapon::Gatling).pellets;
constexpr float gatlingHeatLimit=weaponBehavior(Weapon::Gatling).heat.limit;
constexpr int tracesPerShot(Weapon weapon,WeaponVariant variant=WeaponVariant::Starter) {
    return weaponBehavior(weapon,variant).pellets;
}
constexpr float gatlingWarmup=weaponBehavior(Weapon::Gatling).heat.warmupSeconds;
constexpr float gatlingCoast=weaponBehavior(Weapon::Gatling).heat.retainedSeconds;
constexpr float gatlingCooling=weaponBehavior(Weapon::Gatling).heat.penaltySeconds;
struct GatlingState {
    float heat=0, warmRemaining=0;
    bool overheated=false;
};
inline std::array<float,2> spreadOffset(int sample,float maxTangent) {
    const uint32_t seed=weaponRandom(sample);
    const float angle=float(seed&0xffffu)*(6.2831853f/65536.f);
    const float radius=maxTangent*std::sqrt(float(seed>>16)/65535.f);
    return {radius*std::cos(angle),radius*std::sin(angle)};
}
constexpr float toyGravity=weaponBehavior(Weapon::Grenade).projectile.gravity;
constexpr float grenadeFuse=weaponBehavior(Weapon::Grenade).projectile.fuseSeconds;
// Same speed rating as Quick Bazooka: 40 frames over the 188-frame walking course.
constexpr float rocketSpeed=weaponBehavior(Weapon::Bazooka).projectile.speed;
constexpr float projectilePathLimit(Weapon weapon,WeaponVariant variant=WeaponVariant::Starter) {
    const auto& definition=weaponDefinition(weapon,variant);
    const auto& projectile=definition.behavior.projectile;
    return projectile.lifetimeSeconds>0 ? projectile.speed*projectile.lifetimeSeconds : definition.stats.range;
}
constexpr int rocketDirectDamage=weaponBehavior(Weapon::Bazooka).projectile.directDamage;
constexpr int grenadeDirectDamage=weaponBehavior(Weapon::Grenade).projectile.directDamage;
constexpr int directHitDamage(Weapon weapon,WeaponVariant variant=WeaponVariant::Starter) {
    const auto& definition=weaponDefinition(weapon,variant);
    const int direct=definition.behavior.projectile.directDamage;
    return direct ? direct : definition.stats.damage;
}
inline int blastDamage(const WeaponStats& stats,const ProjectileSpec& projectile,float distance) {
    if (distance>=stats.radius || projectile.blastFalloffMetres<=0) return 0;
    const double squaredDistance=double(distance)*distance;
    const double squaredRange=double(projectile.blastFalloffMetres)*projectile.blastFalloffMetres;
    return int(std::max(0.,stats.damage-stats.damage*squaredDistance/squaredRange));
}
constexpr float rifleFocusSeconds=weaponBehavior(Weapon::Rifle).focusSeconds;
struct GunAccuracy {
    float scopeTime=-1, burstRecovery=0;
    int burstShots=0;
};
struct RocketSmokePuff {
    static constexpr float duration=.62f, spacing=.32f; // Seconds, district metres.
    Point position, direction;
    float age;
    int sample, serial;
    Point muzzleOffset{};
};
inline Point rocketVisualPoint(Point position,Point muzzleOffset,float travel) {
    const float blend=std::clamp(1.f-travel/7.f,0.f,1.f);
    return along(position,muzzleOffset,blend*blend);
}
inline bool isLauncher(Weapon w) { return w==Weapon::Bazooka || w==Weapon::Grenade; }
struct ToyProjectile {
    int serial,owner;
    Weapon weapon;
    Point position,velocity;
    float remaining;
    float fuse=grenadeFuse;
    int bounces=0;
    bool resting=false;
    int ownerLife=0;
    Point muzzleOffset{};
    float age=0;
    WeaponVariant variant=WeaponVariant::Starter;
    GrenadeBody body{};
    bool fuseRunning() const { return bounces>0 || resting; }
};
inline ToyProjectile launchToy(int serial,int owner,Weapon weapon,Point origin,Point aim,WeaponVariant variant=WeaponVariant::Starter) {
    const auto& spec=weaponBehavior(weapon,variant).projectile;
    aim.z+=spec.aimLift;
    const float length=std::sqrt(dot(aim,aim));
    const auto velocity=along({},aim,spec.speed/std::max(length,.00001f));
    ToyProjectile result{serial,owner,weapon,origin,velocity,projectilePathLimit(weapon,variant)};
    result.variant=weaponVariantAvailable(weapon,variant) ? variant : WeaponVariant::Starter;
    result.fuse=spec.fuseSeconds;
    return result;
}
inline float blastDuration(Weapon weapon) { return weapon==Weapon::Grenade ? .52f : .42f; }
struct ToyBlast {
    int serial;
    Weapon weapon;
    Point position;
    float remaining=blastDuration(weapon);
    bool audioPending=true;
    WeaponVariant variant=WeaponVariant::Starter;
};
struct DamageImpact {
    static constexpr float duration=.42f;
    static constexpr float allDirections=4.f; // Outside the range of atan2.
    int serial, attacker, victim;
    Point position;
    float bearing; // From the victim towards the source, in district coordinates.
    float remaining=duration;
    bool headshot=false;
    bool audioPending=true;
};
}
