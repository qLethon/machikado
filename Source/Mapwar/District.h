#pragma once
#include "StreetRoutes.h"
#include "MatchProgress.h"
#include "WorldCollision.h"
#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <optional>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace district {
constexpr float extent = 250.f, pi = 3.14159265359f;
constexpr int panelX = 574, panelY = 72, panelSize = 584;
constexpr const char *materials[] = {"street", "roof",  "limestone", "glass", "brick",
                                     "shop",   "metal", "leaves",    "bark"};
constexpr int materialCount = sizeof(materials) / sizeof(materials[0]);
inline std::string materialName(size_t index) {
    return index < materialCount ? materials[index] : "Kannai_" + std::to_string(index - materialCount);
}
struct Vertex {
    float x, y, z, u, v, nx, ny, nz;
};
static_assert(sizeof(Vertex) == 32, "Unexpected vertex layout");
struct Mesh {
    std::vector<std::vector<Vertex>> batch;
};
// Use the same triangles for rendering and contact. An XY grid limits each
// walking query to nearby faces while preserving narrow kerbs and ramps.
struct StreetFloor {
    struct Face { Point a, b, c; double det; };
    int across = 64;
    float halfWidth = extent;
    std::vector<Face> faces;
    std::vector<std::vector<uint32_t>> bins;
    int bin(float v) const {
        return int(std::clamp((v+halfWidth)*(across/(2*halfWidth)),0.f,float(across-1)));
    }
    void build(const std::vector<Vertex>& street, float radius=extent) {
        halfWidth=radius;
        across=int(std::ceil(radius*64.f/extent));
        faces.clear();
        bins.assign(across*across, {});
        for (size_t i=0; i+2<street.size(); i+=3) {
            const auto &a=street[i], &b=street[i+1], &c=street[i+2];
            const double det=(double(b.x)-a.x)*(double(c.y)-a.y)-(double(b.y)-a.y)*(double(c.x)-a.x);
            if (det<=1e-9 || !std::isfinite(det) || !std::isfinite(a.z+b.z+c.z)) continue;
            const uint32_t id=uint32_t(faces.size());
            faces.push_back({{a.x,a.y,a.z},{b.x,b.y,b.z},{c.x,c.y,c.z},det});
            const int x0=bin(std::min({a.x,b.x,c.x})), x1=bin(std::max({a.x,b.x,c.x}));
            const int y0=bin(std::min({a.y,b.y,c.y})), y1=bin(std::max({a.y,b.y,c.y}));
            for (int y=y0;y<=y1;++y)
                for (int x=x0;x<=x1;++x) bins[y*across+x].push_back(id);
        }
    }
    // Editor stages may have several storeys and open drop-offs. They use
    // maxZ to prevent a floor above the runner from snapping them back up.
    float height(float x, float y, float fallback, float level,
                 float maxZ=std::numeric_limits<float>::infinity()) const {
        if (bins.empty()) return fallback;
        double nearest=std::numeric_limits<double>::infinity();
        float result=fallback;
        for (uint32_t id : bins[bin(y)*across+bin(x)]) {
            const auto& f=faces[id];
            const double dx=double(x)-f.a.x, dy=double(y)-f.a.y;
            const double u=(dx*(f.c.y-f.a.y)-dy*(f.c.x-f.a.x))/f.det;
            const double v=(dy*(f.b.x-f.a.x)-dx*(f.b.y-f.a.y))/f.det;
            if (u < -1e-7 || v < -1e-7 || u+v > 1.0000001) continue;
            const float z=float(f.a.z+u*(f.b.z-f.a.z)+v*(f.c.z-f.a.z));
            if (z>maxZ) continue;
            const double distance=std::abs(z-level);
            if (distance<nearest) { nearest=distance; result=z; }
        }
        return result;
    }
    template<class Emit>
    void rayFaces(Point a,Point b,Emit emit) const {
        if (bins.empty()) return;
        const float x0=std::min(a.x,b.x),y0=std::min(a.y,b.y),x1=std::max(a.x,b.x),y1=std::max(a.y,b.y);
        const int left=bin(x0),bottom=bin(y0);
        for (int y=bottom;y<=bin(y1);++y) for (int x=left;x<=bin(x1);++x)
            for (const auto index:bins[y*across+x]) {
                const auto& f=faces[index];
                if (x!=std::max(left,bin(std::min({f.a.x,f.b.x,f.c.x}))) ||
                    y!=std::max(bottom,bin(std::min({f.a.y,f.b.y,f.c.y})))) continue;
                emit(WorldCollision::Face{f.a,f.b,f.c});
            }
    }
    bool intersectsSegment(Point from,Point to,Point* normal=nullptr) const {
        float nearest=2.f;
        rayFaces(from,to,[&](const WorldCollision::Face& f) {
            const float hit=WorldCollision::segmentFraction(f,from,to);
            if (hit<0 || hit>=nearest) return;
            nearest=hit;
            if (normal) {
                const Point n=cross(difference(f.b,f.a),difference(f.c,f.a));
                const float len=std::sqrt(dot(n,n));
                *normal=along({},n,(dot(n,difference(to,from))>0 ? -1.f : 1.f)/len);
            }
        });
        return nearest<=1.f;
    }
};
inline bool readMesh(const uint8_t *p, size_t size, Mesh &mesh) {
    if (!p || size < 8)
        return false;
    const bool legacy = std::memcmp(p, "MW03", 4) == 0;
    if (!legacy && std::memcmp(p, "MW04", 4)) return false;
    uint32_t count;
    std::memcpy(&count, p + 4, 4);
    if ((legacy && count != materialCount) || count < materialCount || count > 1024)
        return false;
    mesh.batch.resize(count);
    size_t pos = 8;
    for (auto &batch : mesh.batch) {
        if (size - pos < 4)
            return false;
        uint32_t n;
        std::memcpy(&n, p + pos, 4);
        pos += 4;
        if (n % 3 || n > 1000000 || n * sizeof(Vertex) > size - pos)
            return false;
        batch.resize(n);
        if (n) std::memcpy(batch.data(), p + pos, n * sizeof(Vertex));
        pos += n * sizeof(Vertex);
    }
    return pos == size;
}
enum class Screen { Map, Play, Pause, Result, Start };
constexpr float pulseDuration = .12f;
struct PulseBurst {
    static constexpr float maxDiameter = .42f; // metres
    float diameter, opacity;
};
inline PulseBurst pulseBurst(float remaining) {
    const float life = std::clamp(remaining / pulseDuration, 0.f, 1.f);
    const float expansion = std::min(1.f, (1.f-life)*3.f);
    return {PulseBurst::maxDiameter*(.64f+.36f*expansion), life*life};
}
constexpr float standingHeight = 1.55f, crouchedHeight = 1.06f, hitRadius = .36f;
constexpr float eyeToCrown = .15f;
inline float bodyHeight(float crouch) {
    // The bent knees lower the crown slowly at first, then faster through the crouch.
    return crouchedHeight + (standingHeight - crouchedHeight) * std::cos(.5f * pi * crouch);
}
inline float eyeHeight(float crouch) { return bodyHeight(crouch) - eyeToCrown; }
// Map messages use these values. Keep existing district IDs stable.
// Cast is a Mapwar Builder export (Content/District/Cast) played with its authored spawns and antenna.
enum class MapKind { City = 0, Pin = 1, NightWorkshop = 2, ScanRoom = 3, OsakaExpo = 4, Apartment = 5, Factory = 6, FountainGarden = 7, Cast = 8,
                     PrintShop = 9, RecordRoom = 10, BlockStation = 11, Bindery = 12, RadioBench = 13 };
inline constexpr std::array fixedRooms{MapKind::NightWorkshop, MapKind::ScanRoom, MapKind::OsakaExpo,
                                      MapKind::Apartment, MapKind::Factory, MapKind::FountainGarden, MapKind::Cast,
                                      MapKind::PrintShop, MapKind::RecordRoom, MapKind::BlockStation, MapKind::Bindery, MapKind::RadioBench};
inline bool isHandmadeArena(MapKind kind) { return kind>=MapKind::PrintShop && kind<=MapKind::RadioBench; }
inline bool isFixedRoom(MapKind kind) { return std::find(fixedRooms.begin(),fixedRooms.end(),kind)!=fixedRooms.end(); }
enum class Mode { FreeForAll, Explore, CaptureBattery, Sabotage };
inline bool teamMode(Mode mode) { return mode==Mode::CaptureBattery || mode==Mode::Sabotage; }
inline bool supportsTeamMode(MapKind kind,Mode mode) {
    if (kind==MapKind::FountainGarden || isHandmadeArena(kind)) return teamMode(mode);
    if (mode==Mode::CaptureBattery) return kind==MapKind::Apartment || kind==MapKind::NightWorkshop;
    if (mode==Mode::Sabotage) return kind==MapKind::Factory || kind==MapKind::NightWorkshop || kind==MapKind::Cast;
    return false;
}
inline MapKind teamArena(MapKind selected,Mode requested) {
    if (!teamMode(requested) || supportsTeamMode(selected,requested)) return selected;
    return requested==Mode::CaptureBattery ? MapKind::Apartment : MapKind::Factory;
}
inline Mode mapMode(MapKind kind, Mode preferred) {
    if (supportsTeamMode(kind,preferred)) return preferred;
    if (kind==MapKind::Factory || kind==MapKind::Cast) return preferred==Mode::Explore ? Mode::Explore : Mode::Sabotage;
    if (kind==MapKind::Apartment) return Mode::Explore;
    return teamMode(preferred) ? Mode::FreeForAll : preferred;
}
constexpr int ffaSeconds = 15*60;
constexpr std::array<int,3> killLimits{10,20,30};
inline bool validKillLimit(int value) {
    return std::find(killLimits.begin(),killLimits.end(),value)!=killLimits.end();
}
inline const char* modeName(Mode mode) {
    if (mode==Mode::Sabotage) return "サボタージュ";
    return mode==Mode::CaptureBattery ? "キャプチャーザバッテリー" : mode==Mode::Explore ? "散策" : "フリーフォーオール";
}

inline Point viewDirection(float yaw,float pitch) {
    const float c = std::cos(pitch);
    return {std::cos(yaw)*c,std::sin(yaw)*c,std::sin(pitch)};
}
constexpr int maxHealth = 2000;
constexpr float blastRecoverySeconds = .28f, blastDrag = 3.9f;
constexpr float gravity = 18.f;
struct JumpPad {
    Point center, landing;
    float radius;
};
// A box that eliminates any body touching it, such as the room floor below a
// tabletop stage. Mapwar's adjustment value: lethal regardless of health.
struct Hazard {
    static constexpr int lethalDamage=9999;
    Point min, max;
    int damage=lethalDamage;
};
constexpr double batteryRespawnSeconds=7.;
constexpr float spawnProtectionSeconds=1.5f;
struct Runner {
    double respawnRemaining=0;
    int deathCameraSeat=-1;
    bool waitingToRespawn() const { return health==0; }
    bool canTakeDamage() const { return !waitingToRespawn() && protection<=0; }
    Point player;
    Point blastVelocity{};
    struct { float vx=0, vy=0, steering=1; } padMotion;
    float blastRecovery = 0;
    float yaw = 0, pitch = 0, flash = 0, distanceWalked = 0;
    float verticalSpeed = 0, crouch = 0, protection = 0;
    bool airborne = false, usedAirJump = false, flying = false;
    Point lastWalkableEye{};
    float lastWalkableCrouch = 0;
    int health = maxHealth, score = 0, hits = 0, shots = 0, respawns = 0;
    int lifeKills = 0;
    int hitSide = 0; // Front, back, left, right in the victim's facing frame.
    Weapon weapon = Weapon::MachineGun;
    std::optional<Weapon> previousWeapon;
    Loadout loadout{};
    Inventory ammo=spawnAmmo();
    bool heavySwing=false;
    bool spinning = false;
    GatlingState gatling;
    GunAccuracy accuracy;
    const WeaponDefinition& equippedDefinition(Weapon slot) const {
        return weaponDefinition(slot,loadout[int(slot)]);
    }
    const WeaponStats& weaponStats(Weapon slot) const { return equippedDefinition(slot).stats; }
    const WeaponStats& weaponStats() const { return weaponStats(weapon); }
    const WeaponBehavior& weaponBehavior(Weapon slot) const { return equippedDefinition(slot).behavior; }
    const AmmoSpec& ammoSpec(Weapon slot) const { return equippedDefinition(slot).ammo; }
    void setLoadout(const Loadout& selection,bool refill=true) {
        for (size_t i=0;i<loadout.size();++i)
            loadout[i]=weaponVariantAvailable(static_cast<Weapon>(i),selection[i]) ? selection[i] : WeaponVariant::Starter;
        if (refill) ammo=spawnAmmo(loadout);
    }
    void resetForSpawn() {
        const auto selection=loadout;
        *this={};
        setLoadout(selection);
    }
    Weapon availableWeapon(Weapon preferred) const {
        if (preferred==Weapon::Spade || ammo[int(preferred)].loaded || ammo[int(preferred)].reserve) return preferred;
        for (size_t i=1;i<ammo.size();++i) if (ammo[i].loaded || ammo[i].reserve) return static_cast<Weapon>(i);
        return Weapon::Spade;
    }
    void reload(Weapon w) {
        auto& mag=ammo[int(w)];
        const auto& spec=ammoSpec(w);
        if (!waitingToRespawn() && mag.reloading<=0 && mag.loaded<spec.capacity && mag.reserve>0)
            mag.reloading=spec.reloadSeconds;
    }
    float fireCooldown = 0;
    double drawRemaining = 0;
    void equip(Weapon next) {
        if (waitingToRespawn() || next == weapon) return;
        reload(weapon);
        previousWeapon = weapon;
        weapon = next;
        auto& mag=ammo[int(next)];
        if (mag.loaded>0) mag.reloading=0; // Draw a partly loaded toy immediately.
        else reload(next);
        drawRemaining = weaponStats().drawSeconds();
        fireCooldown = 0;
        spinning = false;
        gatling.warmRemaining=0;
        accuracy={};
    }
    bool readyToFire() {
        if (waitingToRespawn() || drawRemaining > 0) return false;
        const auto& mag=ammo[int(weapon)];
        if (weapon!=Weapon::Spade && (mag.loaded<=0 || mag.reloading>0)) return false;
        if (weapon == Weapon::Gatling) {
            if (gatling.overheated) return false;
            if (!spinning) {
                spinning=true;
                if (gatling.warmRemaining<=0) fireCooldown=std::max(fireCooldown,weaponBehavior(weapon).heat.warmupSeconds);
            }
        }
        return fireCooldown <= 0;
    }
    float timeToNextShot() const {
        return std::max({0.f,fireCooldown,float(drawRemaining),ammo[int(weapon)].reloading});
    }
    float rifleFocusLimit() const {
        const auto& mag=ammo[int(Weapon::Rifle)];
        const float focus=weaponBehavior(Weapon::Rifle).focusSeconds;
        if (weapon!=Weapon::Rifle || !mag.loaded || mag.reloading>0 || (fireCooldown>0 && fireCooldown>=focus)) return -1.f;
        // Raise the sight during the final part of the firing interval. Full focus means a round can fire.
        return std::max(0.f,focus-timeToNextShot());
    }
    bool rifleScoped() const { return accuracy.scopeTime>=0 && rifleFocusLimit()>=0; }
    void trackScope(bool requested,float dt) {
        accuracy.scopeTime=requested ? std::min(rifleFocusLimit(),std::max(0.f,accuracy.scopeTime)+std::max(0.f,dt)) : -1.f;
    }
    std::array<float,2> shotOffset(int pellet) const {
        const auto& mag=ammo[int(weapon)];
        const auto& behavior=weaponBehavior(weapon);
        const int cartridge=mag.loaded+mag.reserve; // Same seed during client prediction and host validation.
        switch (weapon) {
        case Weapon::MachineGun:
            return spreadOffset(cartridge,behavior.burstStep*std::max(0,accuracy.burstShots-behavior.firstSpreadShot+1));
        case Weapon::Shotgun: {
            const int pattern=int((weaponRandom(cartridge)>>17)*6/32768);
            return shotgunOffset(pattern,pellet,behavior.pellets,behavior.spreadDegrees);
        }
        case Weapon::Rifle: {
            const bool ordinaryJump=airborne && padMotion.vx==0 && padMotion.vy==0;
            const float focus=behavior.focusSeconds>0 ? std::max(0.f,accuracy.scopeTime)/behavior.focusSeconds : 1.f;
            const float spread=ordinaryJump || accuracy.scopeTime<0 ? behavior.hipSpread :
                std::tan(behavior.scopedSpreadDegrees*.0174532925f)*
                std::pow(std::max(0.f,1.f-focus),behavior.focusExponent);
            return spreadOffset(cartridge,spread);
        }
        case Weapon::Gatling: {
            const uint32_t rotation=weaponRandom(cartridge*behavior.pellets+pellet);
            const uint32_t radius=weaponRandom(cartridge*behavior.pellets+pellet+1);
            const float angle=float((rotation>>17)*360/32768)*(3.14159265f/180.f);
            const float deviation=behavior.spreadDegrees*float((radius>>17)*100/32768)*.000174532925f;
            const float tangent=std::tan(deviation);
            return {tangent*std::cos(angle),tangent*std::sin(angle)};
        }
        default: return {};
        }
    }
    void setGatlingTrigger(bool held) {
        if (!held) spinning=false;
        else if (weapon==Weapon::Gatling && !spinning) readyToFire();
    }
    float movementSpeed(bool sprint,bool crouched,bool scoped=false) const {
        const auto& movement=weaponStats().movement;
        const float speed=crouched ? crouchSpeed : (sprint ? sprintSpeed : walkSpeed)*movement.carryScale;
        return spinning || (scoped && weapon==Weapon::Rifle) ? std::min(speed,movement.activeSpeedCap) : speed;
    }
    void advanceFireCooldown(float dt) {
        for (size_t i=0;i<ammo.size();++i) {
            auto& mag=ammo[i];
            if (mag.reloading<=0) continue;
            mag.reloading=std::max(0.f,mag.reloading-dt);
            if (mag.reloading<=.00001f) {
                mag.reloading=0;
                const int missing=std::max(0,ammoSpec(static_cast<Weapon>(i)).capacity-mag.loaded);
                const int transfer=std::min(missing,mag.reserve);
                mag.loaded+=transfer;
                mag.reserve-=transfer;
            }
        }
        drawRemaining = std::max(0.,drawRemaining-dt);
        accuracy.burstRecovery=std::max(0.f,accuracy.burstRecovery-dt);
        if (accuracy.burstRecovery==0) accuracy.burstShots=0;
        // Keep the fractional frame when the next shot becomes due. Idle frames accrue no credit.
        fireCooldown = fireCooldown > 0 ? fireCooldown-dt : 0.f;
        const auto& heat=weaponBehavior(Weapon::Gatling).heat;
        if (gatling.overheated) {
            spinning=false;
            gatling.warmRemaining=0;
            gatling.heat=std::max(0.f,gatling.heat-dt*heat.limit/heat.penaltySeconds);
            if (gatling.heat<=0) gatling.overheated=false;
        } else if (spinning) {
            if (fireCooldown<=0) gatling.warmRemaining=heat.retainedSeconds;
            if (gatling.warmRemaining>0) {
                gatling.heat+=dt*heat.increasePerSecond;
                if (gatling.heat>heat.limit) {
                    gatling.heat=heat.limit;
                    gatling.overheated=true;
                    spinning=false;
                    gatling.warmRemaining=0;
                }
            }
        } else {
            gatling.warmRemaining=std::max(0.f,gatling.warmRemaining-dt);
            gatling.heat=std::max(0.f,gatling.heat-dt*heat.decreasePerSecond);
        }
    }
    void startShot(Weapon equipped,bool heavy=false) {
        heavySwing=heavy && equipped==Weapon::Spade;
        if (equipped==Weapon::MachineGun) {
            const auto& behavior=weaponBehavior(equipped);
            accuracy.burstShots=std::min(behavior.burstLimit,accuracy.burstShots+1);
            accuracy.burstRecovery=behavior.burstRecovery;
        }
        if (equipped==Weapon::Gatling) {
            gatling.warmRemaining=weaponBehavior(equipped).heat.retainedSeconds;
        }
        if (equipped!=Weapon::Spade && --ammo[int(equipped)].loaded==0) {
            spinning=false;
            reload(equipped);
        }
        const float interval=heavySwing ? weaponBehavior(equipped).heavyInterval : weaponStats(equipped).interval;
        fireCooldown = interval + (fireCooldown > -interval*.5f ? fireCooldown : 0.f);
        flash = pulseDuration;
    }
    Point aim() const {
        return viewDirection(yaw,pitch);
    }
    void look(float dx, float dy) {
        if (waitingToRespawn()) return;
        yaw += dx;
        pitch = std::clamp(pitch + dy, -1.48f, 1.48f);
    }
    void jump() {
        if (waitingToRespawn() || flying || blastRecovery>0) return;
        if (airborne) {
            if (usedAirJump || weapon!=Weapon::Spade) return;
            usedAirJump = true;
        }
        airborne = true;
        verticalSpeed = 6.2f;
    }
    void face(Point target) {
        const float dx = target.x-player.x, dy = target.y-player.y;
        yaw = std::atan2(dy,dx);
        pitch = std::atan2(target.z-player.z,std::hypot(dx,dy));
    }
    void knockBack(const ToyProjectile& shot,int damage) {
        const bool grenade=shot.weapon==Weapon::Grenade;
        const auto& source=weaponDefinition(shot.weapon,shot.variant);
        const float weight=std::min(1.f,float(damage)/source.stats.damage);
        // A blast alongside the torso pushes outwards; one beneath the feet mostly lifts.
        Point away=difference(player,shot.position);
        away.z=std::max(0.f,away.z-.5f);
        if (dot(away,away)<.0001f) away={shot.velocity.x,shot.velocity.y,0};
        const float length=std::max(.01f,std::sqrt(dot(away,away)));
        const float kick=(grenade ? 10.f : 9.f)*weight/length;
        blastVelocity.x+=away.x*kick;
        blastVelocity.y+=away.y*kick;
        const float speed=std::hypot(blastVelocity.x,blastVelocity.y);
        if (speed>10.f) blastVelocity=along({},blastVelocity,10.f/speed);
        const float lift=(grenade ? 6.1f : 5.8f)+1.8f*away.z/length;
        verticalSpeed=std::max(verticalSpeed,lift*weight);
        blastRecovery=std::max(blastRecovery,blastRecoverySeconds*weight);
        airborne=true;
    }
    void setFlight(const struct Round& map, bool enabled);
    void move(const struct Round& map, float dt, float forward, float right, bool sprint, bool crouchHeld = false,
              bool ascendHeld = false, bool scoped = false, bool tickWeapon = true);
};
inline constexpr int maxPlayers = 10;
using Participants = std::array<Runner*,maxPlayers>;

enum class PickupKind { Health, Ammo };
struct Pickup {
    PickupKind kind;
    Point position;

    bool apply(Runner& runner) const {
        if (kind==PickupKind::Health) {
            if (runner.health>=maxHealth) return false;
            runner.health=std::min(maxHealth,runner.health+800);
            return true;
        }
        const auto full=spawnAmmo(runner.loadout);
        for (size_t i=1;i<full.size();++i) {
            const auto& mag=runner.ammo[i];
            if (mag.loaded!=full[i].loaded || mag.reserve!=full[i].reserve || mag.reloading>0) {
                runner.ammo=full;
                return true;
            }
        }
        return false;
    }
};

struct Elimination {
    static constexpr float duration=5.f;
    int serial, killer, victim;
    Weapon weapon;
    float remaining = duration;
    bool headshot=false;
    int lifeKills=0;
    int victimWeapon=-1;
    bool hazard=false; // Eliminated by touching a hazard, such as falling to the floor.
};

enum class BatteryPlace { Home, Carried, Dropped };
struct Battery {
    BatteryPlace place=BatteryPlace::Home;
    int carrier=-1;
    Point drop{};
    float unattended=0;
};
struct BatteryMatch {
    static constexpr int target=3;
    // Feet coordinates on the clear floor of the window bedroom and the study.
    static constexpr std::array<Point,2> bases{{{-29,-53,0},{-8,79,0}}};
    // Probe down onto the actual bedding, desktop or cabinet. Each group has
    // a clear walk-off route to a floor waypoint in the same room.
    struct Platform { Point exit; std::array<Point,5> probes; };
    static constexpr Platform platforms[2][2]{
        {{{-38,-54,0}, {{{-60,-48,18},{-51,-47,18},{-51,-55,18},{-50,-62,18},{-55,-72,18}}}},
         {{-18,-42,0}, {{{-22,-34,17},{-12,-34,17},{-12,-30,17},{-23,-30,17},{-17,-34,17}}}}},
        {{{0,78,0}, {{{12,67,16},{15,67,16},{17,73,16},{20,72,16},{27,72,16}}}},
         {{-14,98,0}, {{{-19,105,26},{-16,105,26},{-13,105,26},{-10,105,26},{-9,110,26}}}}}
    };
    std::array<Battery,2> cells{};
    std::array<int,2> captures{};
    std::array<int,maxPlayers> teams;
    std::array<int,maxPlayers> lastRespawn;
    BatteryMatch() { teams.fill(-1); lastRespawn.fill(-1); }
    void join(int seat) {
        if (teams[seat]>=0) return;
        teams[seat]=std::count(teams.begin(),teams.end(),0)<=std::count(teams.begin(),teams.end(),1) ? 0 : 1;
    }
    bool allies(int a,int b) const {
        return a>=0 && a<maxPlayers && b>=0 && b<maxPlayers && teams[a]>=0 && teams[a]==teams[b];
    }
};

struct SabotageMatch {
    // ToyWars SuperTournament rules, 2015-02-18 (Cast Factory): five round wins, two minutes.
    static constexpr int target=5, roundSeconds=120, intermissionSeconds=3;
    static constexpr int undecided=-2, draw=-1;
    static constexpr float gateX=39.f;
    static constexpr int scannerPending=-2, scannerAvailable=-1, scannerSeconds=60;
    int scanner=scannerPending; // Once claimed, the owning team keeps the scan for this round.
    int round=0, winner=undecided;
    std::array<int,2> wins{};
    bool playing() const { return winner==undecided; }
};

struct Round : Runner {
    BatteryMatch battery;
    SabotageMatch sabotage;
    std::map<int,Pickup> pickups; // Keyed by the kill that created the item.
    std::array<std::array<int,2>,maxPlayers> pickupCounts{};
    static constexpr float captureEffectDuration=2.f;
    std::array<float,2> captureEffect{};
    bool battle() const { return mode!=Mode::Explore; }
    bool indoorAccess() const { return mode!=Mode::FreeForAll; }
    int soloBotCount() const { return mode==Mode::Explore ? 0 : teamMode(mode) ? 1 : int(bots.size()); }
    Mode mode = Mode::FreeForAll;
    std::vector<uint8_t> nav;
    std::vector<float> elev;
    Screen screen = Screen::Map;
    int gridWidth=grid;
    float worldExtent() const { return float(gridWidth); }
    Point mapStart{};
    StreetFloor floor;
    WorldCollision collision;
    bool meshFloor = false;
    MapKind mapKind = MapKind::City;
    bool nightWorkshop() const { return mapKind==MapKind::NightWorkshop; }
    bool builderStage = false;
    std::optional<Point> authoredScanner; // "scanner_spot" from a builder export.
    struct AuthoredSpawn { Point feet; float yaw; };
    std::array<std::vector<AuthoredSpawn>,2> authoredSpawns; // red, blue "authored_spawns" from a builder export
    bool authoredShotFloors = false;
    bool useShotFloorMesh() const { return (builderStage || authoredShotFloors) && !floor.bins.empty() && collision.active(); }
    bool hasOutdoorSteps() const { return builderStage || nightWorkshop() || mapKind==MapKind::OsakaExpo || mapKind==MapKind::Factory || mapKind==MapKind::FountainGarden; }
    std::vector<JumpPad> jumpPads;
    std::vector<Hazard> hazards;
    // Builder exports draw chart.png and selector.png over their playable square ("chart" in district.json).
    struct AuthoredChart { Point center; float extent; };
    std::optional<AuthoredChart> authoredChart;
    Point chartCenter() const {
        if (authoredChart) return authoredChart->center;
        return mapKind==MapKind::ScanRoom ? Point{17,-27,0} : Point{};
    }
    float chartExtent() const {
        if (authoredChart) return authoredChart->extent;
        return mapKind==MapKind::ScanRoom || nightWorkshop() ? 50.f : worldExtent();
    }
    int killLimit = killLimits.front();
    float seconds = ffaSeconds, elapsed = 0;
    std::array<Runner,2> bots{};
    std::array<float,2> nextBotShot{};
    std::vector<PulseTrail> trails;
    std::vector<ToyProjectile> projectiles;
    std::vector<RocketSmokePuff> rocketSmoke;
    std::vector<ToyBlast> blasts;
    std::vector<DamageImpact> impacts;
    int lastImpact=0;
    void recordImpact(const DamageImpact& impact) {
        if (impact.serial<=lastImpact) return;
        lastImpact=impact.serial;
        displayImpact(impact);
    }
    // A confirmed hit can arrive ahead of an older event on the ordered stream.
    void displayImpact(const DamageImpact& impact) {
        if (impacts.size()>=128) impacts.erase(impacts.begin());
        auto pos=std::upper_bound(impacts.begin(),impacts.end(),impact.serial,
            [](int serial,const DamageImpact& h){return serial<h.serial;});
        impacts.insert(pos,impact);
    }
    std::vector<Elimination> eliminations;
    std::array<MatchDetail,maxPlayers> matchDetails{};
    int lastElimination = 0;
    std::function<void(const Round&,const Elimination&)> onElimination;
    void recordElimination(int serial,int killer,int victim,Weapon cause,bool headshot=false,int streak=0,int held=-1,
                           bool hazard=false) {
        if (serial<=lastElimination) return;
        lastElimination=serial;
        if (battle() && killer!=victim && killer>=0 && killer<maxPlayers) {
            auto& detail=matchDetails[killer];
            ++detail.weaponKills[int(cause)];
            detail.headshots+=int(headshot);
            detail.bestStreak=std::max(detail.bestStreak,streak);
        }
        if (eliminations.size()>=32) eliminations.erase(eliminations.begin());
        eliminations.push_back({serial,killer,victim,cause,Elimination::duration,headshot,streak,held,hazard});
        if (onElimination && battle()) onElimination(*this,eliminations.back());
    }
    int nextProjectile = 0;
    void clearEffects() {
        pickups.clear();
        pickupCounts={};
        pickupRandomState=randomState;
        trails.clear();
        projectiles.clear();
        rocketSmoke.clear();
        blasts.clear();
        impacts.clear();
        lastImpact=0;
        eliminations.clear();
        captureEffect={};
        matchDetails={};
        lastElimination = 0;
        nextProjectile = 0;
    }
    void addTrail(int shooter, Point eye, Point end, Weapon fired,int projectile=0) {
        if (trails.size() >= 64) trails.erase(trails.begin());
        trails.push_back({eye,end,shooter,PulseTrail::duration,fired,true,projectile});
    }
    void ageTrails(float dt) {
        for (auto& puff:rocketSmoke) puff.age+=dt;
        rocketSmoke.erase(std::remove_if(rocketSmoke.begin(),rocketSmoke.end(),
            [](const RocketSmokePuff& puff){return puff.age>=RocketSmokePuff::duration;}),rocketSmoke.end());
        for (auto& time:captureEffect) time=std::max(0.f,time-dt);
        for (auto& impact : impacts) impact.remaining-=dt;
        impacts.erase(std::remove_if(impacts.begin(),impacts.end(),
            [](const DamageImpact& impact) { return impact.remaining<=0; }),impacts.end());
        for (auto& entry : eliminations) entry.remaining -= dt;
        eliminations.erase(std::remove_if(eliminations.begin(),eliminations.end(),
            [](const Elimination& e) { return e.remaining<=0; }),eliminations.end());
        for (auto& blast : blasts) blast.remaining -= dt;
        blasts.erase(std::remove_if(blasts.begin(),blasts.end(),[](const ToyBlast& b) { return b.remaining<=0; }),blasts.end());
        for (auto& trail : trails) trail.remaining -= dt;
        trails.erase(std::remove_if(trails.begin(),trails.end(),[](const PulseTrail& t) { return t.remaining<=0; }),trails.end());
    }
    struct BotRoute {
        std::vector<int> steps;
        float replanAt = 0;
        int life = -1;
        int destination = -1;
        int scannerSide=0, scannerStep=0;
    };
    std::array<BotRoute,2> botRoutes;
    std::vector<uint8_t> batteryWalkEdges;
    std::vector<int> arenaCells;
    uint32_t randomState = 1, pickupRandomState = 1;
    bool load(const uint8_t *bytes, size_t size) {
        if (!bytes || size<8) return false;
        const bool sized=std::memcmp(bytes,"MWN3",4)==0;
        const bool measured=sized || std::memcmp(bytes,"MWN2",4)==0;
        if (!measured && std::memcmp(bytes,"MWN1",4)) return false;
        uint32_t n;
        std::memcpy(&n, bytes+4, 4);
        if ((sized && (n<1 || n>2048)) || (!sized && n!=grid)) return false;
        const size_t cells=size_t(n)*n;
        if (size!=8+cells*5) return false;
        gridWidth=int(n);
        meshFloor=measured;
        floor={};
        collision={};
        batteryWalkEdges.clear();
        nav.assign(bytes + 8, bytes + 8 + cells);
        elev.resize(cells);
        std::memcpy(elev.data(), bytes + 8 + cells, cells * 4);
        return std::find(nav.begin(), nav.end(), 2) != nav.end();
    }
    int index(float x, float y) const {
        int j = int(std::floor((x + worldExtent()) / 2)), i = int(std::floor((worldExtent() - y) / 2));
        return i < 0 || i >= gridWidth || j < 0 || j >= gridWidth ? -1 : i * gridWidth + j;
    }
    bool bodyFits(float x,float y,float feetZ,float height) const {
        if (nightWorkshop() && (std::max(std::abs(x),std::abs(y))+hitRadius>48.f || feetZ+height>22.7f)) return false;
        if (collision.active()) return collision.fits(x,y,feetZ,feetZ+height,hitRadius,indoorAccess());
        int i = index(x, y);
        return i >= 0 && nav[i] != 0;
    }
    bool inFallVolume(float x,float y,float bottom,float top) const {
        return std::any_of(collision.builderVolumes.begin(),collision.builderVolumes.end(),[&](const auto& entry) {
            const auto& v=entry.second;
            return v.kind==VolumeKind::FallBox && touchesVolume(v,x,y,bottom,top,hitRadius);
        });
    }
    bool free(float x,float y) const {
        const float z=collision.active() ? floorZ(x,y) : 0.f;
        return bodyFits(x,y,z,standingHeight) && !inFallVolume(x,y,z,z+standingHeight);
    }
    float floorZ(float x, float y, float level=std::numeric_limits<float>::quiet_NaN()) const {
        if (builderStage && std::isfinite(level))
            return floor.height(x,y,-1000.f,level,level+WorldCollision::stepHeight);
        const float last=float(gridWidth-1);
        float fx = std::clamp((x+last)/2, 0.f, last), fy = std::clamp((last-y)/2, 0.f, last);
        int j = int(fx), i = int(fy);
        int jj = std::min(j + 1, (gridWidth-1)), ii = std::min(i + 1, (gridWidth-1));
        float a = fx - j, b = fy - i;
        const float terrain = (1 - b) * ((1 - a) * elev[i * gridWidth + j] + a * elev[i * gridWidth + jj]) +
               b * ((1 - a) * elev[ii * gridWidth + j] + a * elev[ii * gridWidth + jj]);
        const float street=floor.height(x,y,terrain,std::isfinite(level) ? level : terrain);
        return indoorAccess() && std::isfinite(level) ? collision.roomGround(x,y,level,street) : street;
    }
    bool poseAirborne(Point eye,float crouchAmount,float renderedFeetZ) const {
        // Eye snapshots include up to 3.5 cm of head bob. Test their actual contact
        // before network interpolation shifts a displayed avatar between stair treads.
        constexpr float tolerance=.045f;
        if (hasOutdoorSteps() && collision.active() &&
            collision.moveVertical({eye.x,eye.y,eye.z-eyeHeight(crouchAmount)},bodyHeight(crouchAmount),
                                   hitRadius,-tolerance)>-tolerance) return false;
        if (indoorAccess() &&
            collision.hasIndoorFooting({eye.x,eye.y,eye.z-eyeHeight(crouchAmount)},hitRadius,tolerance)) return false;
        return renderedFeetZ>floorZ(eye.x,eye.y,renderedFeetZ)+tolerance;
    }
    static float nextRandom(uint32_t& state) {
        state = 1664525u * state + 1013904223u;
        return (state >> 8) / 16777216.f;
    }
    float random() { return nextRandom(randomState); }
    bool clear(Point from, Point to) const {
        const bool precise=collision.active();
        const int start=index(from.x,from.y),end=index(to.x,to.y);
        if (start<0 || end<0) return false;
        if (precise) {
            if (!collision.clearSegment(from,to,indoorAccess())) return false;
            if (std::min(from.z,to.z)>collision.waterCeiling) return true;
            if (collision.blocked[start] || collision.blocked[end]) return false;
        } else if (!nav[start] || !nav[end]) return false;
        const float dx = to.x-from.x, dy = from.y-to.y;
        const float gx = (from.x+worldExtent())/2.f, gy = (worldExtent()-from.y)/2.f;
        int col = start%gridWidth, row = start/gridWidth;
        const int endCol = end%gridWidth, endRow = end/gridWidth;
        const int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
        const float inf = std::numeric_limits<float>::infinity();
        const float stepX = dx == 0 ? inf : 2.f/std::abs(dx);
        const float stepY = dy == 0 ? inf : 2.f/std::abs(dy);
        float crossX = dx == 0 ? inf : (dx < 0 ? gx-col : col+1-gx)*stepX;
        float crossY = dy == 0 ? inf : (dy < 0 ? gy-row : row+1-gy)*stepY;
        while (col != endCol || row != endRow) {
            if (row == endRow || (col != endCol && crossX < crossY)) { col += sx; crossX += stepX; }
            else { row += sy; crossY += stepY; }
            if (precise ? collision.blocked[row*gridWidth+col]!=0 : !nav[row*gridWidth+col]) return false;
        }
        return true;
    }
    Point cellCenter(int cell) const {
        return {float(cell%gridWidth*2 - (gridWidth-1)),float((gridWidth-1) - cell/gridWidth*2),0};
    }
    Point standingAt(int cell) const {
        Point p = cellCenter(cell);
        p.z = floorZ(p.x,p.y)+eyeHeight(0);
        return p;
    }
    void prepareArena(Point start) {
        const int cell = index(start.x,start.y);
        const bool authored=isHandmadeArena(mapKind);
        if (authored) prepareBatteryRoutes();
        arenaCells = StreetSearch(nav,cell,-1,gridWidth,authored ? &batteryWalkEdges : nullptr).cells;
        randomState += uint32_t(cell)+11;
    }
    Point arenaSpawn(const Participants& occupied) {
        // Start anywhere in the connected district. On a small island use the most space available.
        const size_t count = arenaCells.size();
        const size_t first = size_t(random()*count);
        int best = -1;
        float farthest = -1;
        const bool preferCover=isHandmadeArena(mapKind);
        bool bestCovered=false;
        const auto clearance = [&](Point p) {
            float nearest = std::numeric_limits<float>::infinity();
            for (auto* other : occupied) if (other) {
                const float dx = p.x-other->player.x, dy = p.y-other->player.y;
                nearest = std::min(nearest,dx*dx+dy*dy);
            }
            return nearest;
        };
        for (size_t offset = 0; offset < count; ++offset) {
            const int cell = arenaCells[(first+offset)%count];
            const auto p=cellCenter(cell);
            const float nearest = clearance(p);
            if ((nearest<=farthest && (!preferCover || bestCovered)) ||
                (collision.active() && !free(p.x,p.y))) continue;
            const auto candidate=standingAt(cell);
            const bool covered=preferCover && nearest>1.f &&
                std::none_of(occupied.begin(),occupied.end(),[&](const Runner* other) {
                    return other && !other->waitingToRespawn() && clear(other->player,candidate);
                });
            if (bestCovered && !covered) continue;
            if (nearest>=60.f*60.f && (!preferCover || covered)) return candidate;
            if (covered!=bestCovered || nearest>farthest) {
                best=cell;
                farthest=nearest;
                bestCovered=covered;
            }
        }
        Point spawn = best>=0 ? standingAt(best) : roadSpawn(0,0);
        if (farthest < 1.f) {
            const Point center = spawn;
            for (float dx : {-.7f,.7f}) for (float dy : {-.7f,.7f}) {
                Point p{center.x+dx,center.y+dy,0};
                const float space = clearance(p);
                if (space > farthest && (!collision.active() || free(p.x,p.y))) { spawn = p; farthest = space; }
            }
            spawn.z = floorZ(spawn.x,spawn.y)+eyeHeight(0);
        }
        return spawn;
    }
    Point roadSpawn(float east, float north) const {
        const int requested=index(east,north);
        if (requested>=0 && nav[requested]==2) {
            const Point p=cellCenter(requested);
            if (p.x==east && p.y==north && (!collision.active() || free(p.x,p.y))) return standingAt(requested);
        }
        int best = -1;
        float minD = 1e30f;
        for (int i = 0; i < gridWidth * gridWidth; i++)
            if (nav[i] == 2) {
                float dx = (i % gridWidth) * 2 - (gridWidth-1) - east, dy = (gridWidth-1) - (i / gridWidth) * 2 - north;
                float d = dx * dx + dy * dy;
                if (d < minD && (!collision.active() || free(dx+east,dy+north))) {
                    minD = d;
                    best = i;
                }
            }
        if (best<0) {
            for (int i=0;i<int(nav.size());++i) {
                const auto p=cellCenter(i);
                if (nav[i] && free(p.x,p.y)) return standingAt(i);
            }
            return standingAt(0);
        }
        return standingAt(best);
    }
    Point batteryBase(int team) const {
        if (mapKind==MapKind::FountainGarden || isHandmadeArena(mapKind)) return sabotageGate(team);
        if (!nightWorkshop()) return BatteryMatch::bases[team];
        const float side=team==0 ? -1.f : 1.f;
        return {side,side*35.f,0}; // Clear floor beneath each writing desk.
    }
    Point sabotageGate(int team) const {
        if (team>=0 && team<2 && !authoredSpawns[team].empty()) return authoredSpawns[team].front().feet;
        const float side=team==0 ? -1.f : 1.f;
        if (mapKind==MapKind::FountainGarden) return {side*39.f,1,0};
        return nightWorkshop() ? Point{side,side*41.f,0} : Point{side*SabotageMatch::gateX,0,0};
    }
    float sabotageYaw(int team) const {
        if (nightWorkshop()) return team==0 ? .5f*pi : -.5f*pi;
        return team==0 ? 0.f : pi;
    }
    Point teamGateSpawn(int team,int slot) const {
        constexpr float offsets[]{0,-4,4,-8,8};
        const float side=team==0 ? -1.f : 1.f;
        if (!authoredSpawns[team].empty()) {
            const auto feet=authoredSpawns[team][slot%authoredSpawns[team].size()].feet;
            return {feet.x,feet.y,feet.z+eyeHeight(0)};
        }
        const auto gate=sabotageGate(team);
        // The garden gates face east/west. Use the back row first, behind the dock.
        if (mapKind==MapKind::FountainGarden)
            return roadSpawn(gate.x+side*4.f*(1-slot/5),gate.y+offsets[slot%5]);
        return roadSpawn(gate.x+side*offsets[slot%5],gate.y+side*4.f*(slot/5));
    }
    int teamSlot(int id) const {
        return int(std::count(battery.teams.begin(),battery.teams.begin()+id,battery.teams[id]));
    }
    Point batterySpawn(int id) const {
        const int member=teamSlot(id);
        if (nightWorkshop() || mapKind==MapKind::FountainGarden || isHandmadeArena(mapKind))
            return teamGateSpawn(battery.teams[id],member);
        const auto base=batteryBase(battery.teams[id]);
        const float offset=battery.teams[id]==0 ? 1.f : -1.f;
        return roadSpawn(base.x+offset*(2.f+2.f*(member%3)),base.y+2.f*(1+member/3));
    }
    const AuthoredSpawn* authoredSpawn(int seat) const {
        const int side=seat>=0 && seat<maxPlayers ? battery.teams[seat] : -1;
        if (side<0 || authoredSpawns[side].empty()) return nullptr;
        return &authoredSpawns[side][teamSlot(seat)%authoredSpawns[side].size()];
    }
    float sabotageSeatYaw(int seat) const {
        if (const auto* spawn=authoredSpawn(seat)) return spawn->yaw;
        return sabotageYaw(battery.teams[seat]);
    }
    Point sabotageSpawn(int seat) const {
        if (const auto* spawn=authoredSpawn(seat)) return {spawn->feet.x,spawn->feet.y,spawn->feet.z+eyeHeight(0)};
        const int side=battery.teams[seat];
        const int rank=teamSlot(seat);
        if (nightWorkshop() || mapKind==MapKind::FountainGarden) return teamGateSpawn(side,rank);
        constexpr float rows[]{1,5,-3,9,-7};
        return roadSpawn((side==0 ? -1 : 1)*(SabotageMatch::gateX-4.f*(rank/5)),rows[rank%5]);
    }
    void beginSabotageRound(const Participants& players) {
        ++sabotage.round;
        sabotage.winner=SabotageMatch::undecided;
        sabotage.scanner=SabotageMatch::scannerPending;
        seconds=SabotageMatch::roundSeconds;
        botRoutes={};
        nextBotShot.fill(elapsed+1.f);
        // Event serials and match totals span rounds; transient effects must not.
        projectiles.clear(); rocketSmoke.clear(); blasts.clear(); trails.clear(); impacts.clear(); eliminations.clear();
        pickups.clear();
        for (int id=0;id<maxPlayers;++id) {
            Runner* p=players[id];
            if (!p || battery.teams[id]<0) continue;
            const int kills=p->score, deaths=p->respawns, attempts=p->shots, landed=p->hits;
            const Weapon equipped=p->weapon;
            const auto previous=p->previousWeapon;
            p->resetForSpawn();
            p->score=kills; p->respawns=deaths; p->shots=attempts; p->hits=landed;
            p->weapon=equipped; p->previousWeapon=previous;
            p->player=sabotageSpawn(id);
            p->yaw=sabotageSeatYaw(id);
        }
    }
    Point scannerSpot() const {
        if (authoredScanner) return *authoredScanner;
        if (mapKind==MapKind::FountainGarden) return {0,-3,2.7f};
        if (nightWorkshop()) return {0,5.5f,6.5f};
        if (!builderStage) return {0,0,4.8f};
        // Builder stages without a placed antenna use the highest ground at the map centre.
        const auto c=chartCenter();
        return {c.x,c.y,floor.height(c.x,c.y,floorZ(c.x,c.y),1.e6f)};
    }
    bool scannerOnFloor() const {
        return mode==Mode::Sabotage && sabotage.playing() && sabotage.scanner==SabotageMatch::scannerAvailable;
    }
    bool scannerShowsEnemies(int seat) const {
        return mode==Mode::Sabotage && sabotage.playing() && sabotage.scanner>=0 &&
            seat>=0 && seat<maxPlayers && battery.teams[seat]==sabotage.scanner;
    }
    void updateScanner(const Participants& players) {
        if (seconds>SabotageMatch::scannerSeconds || sabotage.scanner>=0) return;
        sabotage.scanner=SabotageMatch::scannerAvailable;
        const auto spot=scannerSpot();
        std::array<float,2> closest{std::numeric_limits<float>::infinity(),std::numeric_limits<float>::infinity()};
        for (int id=0;id<maxPlayers;++id) {
            const int team=battery.teams[id];
            if (team<0 || !players[id] || !touchingItem(*players[id],spot)) continue;
            const auto& p=players[id]->player;
            const float distance=std::hypot(p.x-spot.x,p.y-spot.y);
            closest[team]=std::min(closest[team],distance);
        }
        // Equal opposing contacts keep it contested until one team is closer.
        if (closest[0]<closest[1]) sabotage.scanner=0;
        if (closest[1]<closest[0]) sabotage.scanner=1;
    }
    void updateSabotage(float dt,const Participants& players) {
        if (mode!=Mode::Sabotage || screen==Screen::Result) return;
        seconds=std::max(0.f,seconds-dt);
        std::array<int,2> present{},alive{},observer{-1,-1};
        for (int id=0;id<maxPlayers;++id) if (players[id] && battery.teams[id]>=0) {
            const int team=battery.teams[id];
            ++present[team];
            if (!players[id]->waitingToRespawn()) {
                ++alive[team];
                if (observer[team]<0) observer[team]=id;
            }
        }
        for (int id=0;id<maxPlayers;++id) if (players[id] && battery.teams[id]>=0 && players[id]->waitingToRespawn()) {
            players[id]->deathCameraSeat=observer[battery.teams[id]];
        }
        if (!present[0] || !present[1]) {
            // Keep points for completed rounds when an entire side leaves the match.
            sabotage.winner=present[0] ? 0 : present[1] ? 1 : SabotageMatch::draw;
            seconds=0;
            screen=Screen::Result;
            return;
        }
        if (!sabotage.playing()) {
            if (seconds==0) beginSabotageRound(players);
            return;
        }
        if (alive[0] && alive[1] && seconds>0) {
            updateScanner(players);
            return;
        }
        const int winner=alive[0] && !alive[1] ? 0 : alive[1] && !alive[0] ? 1 : SabotageMatch::draw;
        sabotage.winner=winner;
        if (winner!=SabotageMatch::draw) ++sabotage.wins[winner];
        if (winner>=0 && sabotage.wins[winner]>=SabotageMatch::target) {
            seconds=0;
            screen=Screen::Result;
        } else seconds=SabotageMatch::intermissionSeconds;
    }
    Point batteryRespawn(int id,const Participants& players) {
        const auto occupied=[&](Point eye) {
            return std::any_of(players.begin(),players.end(),[&](const Runner* other) {
                if (!other || other==players[id] || other->waitingToRespawn()) return false;
                return std::abs(other->player.z-eye.z)<standingHeight &&
                       std::hypot(other->player.x-eye.x,other->player.y-eye.y)<2*hitRadius+1.f;
            });
        };
        if (nightWorkshop() || mapKind==MapKind::FountainGarden || isHandmadeArena(mapKind)) {
            const int previous=battery.lastRespawn[id],team=battery.teams[id];
            const int first=previous<0 ? teamSlot(id) : (previous+1)%maxPlayers;
            for (int i=0;i<maxPlayers;++i) {
                const int slot=(first+i)%maxPlayers;
                const Point eye=teamGateSpawn(team,slot);
                if (!occupied(eye)) { battery.lastRespawn[id]=slot; return eye; }
            }
            return batterySpawn(id);
        }
        const auto& platforms=BatteryMatch::platforms[battery.teams[id]];
        const int perPlatform=int(platforms[0].probes.size()),count=int(std::size(platforms))*perPlatform;
        const int previous=battery.lastRespawn[id];
        const int first=previous<0 ? int(random()*count) : (previous+1+int(random()*(count-1)))%count;
        for (int i=0;collision.active() && i<count;++i) {
            const int spot=(first+i)%count;
            auto feet=platforms[spot/perPlatform].probes[spot%perPlatform];
            feet.z+=collision.moveVertical(feet,standingHeight,hitRadius,-feet.z,true);
            if (feet.z<2.f || !bodyFits(feet.x,feet.y,feet.z,standingHeight)) continue;
            feet.z+=eyeHeight(0);
            if (!occupied(feet)) { battery.lastRespawn[id]=spot; return feet; }
        }
        battery.lastRespawn[id]=-1;
        const auto exit=platforms[first/perPlatform].exit;
        return roadSpawn(exit.x,exit.y);
    }
    void advanceLifeTimers(float dt,const Participants& players) {
        for (int id=0;id<maxPlayers;++id) {
            auto* runner=players[id];
            if (!runner) continue;
            if (!runner->waitingToRespawn()) {
                runner->protection=std::max(0.f,runner->protection-dt);
                continue;
            }
            if (mode!=Mode::CaptureBattery) continue;
            runner->respawnRemaining-=dt;
            if (runner->respawnRemaining>1.e-6) continue;
            runner->protection=std::clamp(spawnProtectionSeconds+float(runner->respawnRemaining),0.f,spawnProtectionSeconds);
            runner->respawnRemaining=0;
            runner->deathCameraSeat=-1;
            runner->health=maxHealth;
            runner->ammo=spawnAmmo(runner->loadout);
            runner->heavySwing=false;
            runner->crouch=0;
            runner->player=batteryRespawn(id,players);
            runner->face(batteryBase(battery.teams[id]));
        }
    }
    Point dropPosition(const Runner& runner) const {
        Point feet=runner.player;
        feet.z-=eyeHeight(runner.crouch);
        // Sweep down from this level so furniture can catch an airborne drop.
        const float fall=std::min(0.f,floorZ(feet.x,feet.y,feet.z)-feet.z);
        feet.z+=collision.active() ? collision.moveVertical(feet,.25f,.12f,fall,indoorAccess(),false) : fall;
        return feet;
    }
    bool touchingItem(const Runner& runner,Point spot) const {
        const Point eye=runner.player;
        return !runner.waitingToRespawn() && std::hypot(eye.x-spot.x,eye.y-spot.y)<=1.55f &&
            std::abs(eye.z-eyeHeight(runner.crouch)-spot.z)<=1.15f &&
            clear(eye,{spot.x,spot.y,spot.z+.65f});
    }
    void collectPickups(const Participants& players) {
        for (auto it=pickups.begin();it!=pickups.end();) {
            const auto& item=it->second;
            const auto taker=std::find_if(players.begin(),players.end(),[&](Runner* runner) {
                return runner && touchingItem(*runner,item.position) && item.apply(*runner);
            });
            if (taker!=players.end()) {
                ++pickupCounts[taker-players.begin()][int(item.kind)];
                it=pickups.erase(it);
            }
            else ++it;
        }
    }
    // The body is a vertical capsule; a box it touches eliminates it at once,
    // spawn protection included, and the feed records the fall, not a weapon.
    static bool touchesHazard(const Runner& runner,const Hazard& box) {
        const float feet=runner.player.z-eyeHeight(runner.crouch), top=feet+bodyHeight(runner.crouch);
        const float nearX=std::clamp(runner.player.x,box.min.x,box.max.x), nearY=std::clamp(runner.player.y,box.min.y,box.max.y);
        return feet<=box.max.z && top>=box.min.z &&
               std::hypot(runner.player.x-nearX,runner.player.y-nearY)<=hitRadius;
    }
    void touchHazards(const Participants& players) {
        if (hazards.empty() && collision.builderVolumes.empty()) return;
        for (auto* runner:players) {
            if (!runner || runner->waitingToRespawn()) continue;
            for (const auto& box:hazards) {
                if (!touchesHazard(*runner,box)) continue;
                runner->protection=0;
                hurt(*runner,runner,box.damage,players,runner->weapon,runner->player,nullptr,false,true);
                break;
            }
            if (runner->waitingToRespawn()) continue;
            const float feet=runner->player.z-eyeHeight(runner->crouch);
            if (inFallVolume(runner->player.x,runner->player.y,feet,feet+bodyHeight(runner->crouch))) {
                runner->protection=0;
                hurt(*runner,runner,Hazard::lethalDamage,players,runner->weapon,runner->player,nullptr,false,true);
            }
        }
    }
    void dropBattery(int seat,const Runner& runner) {
        for (auto& cell:battery.cells) if (cell.carrier==seat && cell.place==BatteryPlace::Carried)
            cell={BatteryPlace::Dropped,-1,dropPosition(runner),0};
    }
    void updateBatteries(float dt,const Participants& players) {
        auto touching=[&](int id,Point spot) { return touchingItem(*players[id],spot); };
        for (int side=0;side<2;++side) {
            auto& cell=battery.cells[side];
            if (cell.place!=BatteryPlace::Dropped) continue;
            cell.unattended+=dt;
            bool recovered=cell.unattended>=30.f;
            for (int id=0;id<maxPlayers && !recovered;++id)
                recovered=players[id] && battery.teams[id]==side && touching(id,cell.drop);
            if (recovered) cell={};
        }
        for (int side=0;side<2;++side) {
            auto& cell=battery.cells[side];
            if (cell.place==BatteryPlace::Carried) continue;
            const Point spot=cell.place==BatteryPlace::Home ? batteryBase(side) : cell.drop;
            for (int id=0;id<maxPlayers;++id) if (players[id] && battery.teams[id]==1-side && touching(id,spot)) {
                cell={BatteryPlace::Carried,id}; break;
            }
        }
        for (int side=0;side<2;++side) {
            auto& enemy=battery.cells[1-side];
            if (enemy.place!=BatteryPlace::Carried || !players[enemy.carrier] ||
                battery.cells[side].place!=BatteryPlace::Home || !touching(enemy.carrier,batteryBase(side))) continue;
            ++matchDetails[enemy.carrier].captures;
            enemy={};
            captureEffect[side]=captureEffectDuration;
            if (++battery.captures[side]>=BatteryMatch::target) screen=Screen::Result;
        }
    }
    void start(float east, float north) {
        if (nav.empty()) return;
        mode=mapMode(mapKind,mode);
        resetForSpawn();
        player = roadSpawn(east,north);
        yaw = random()*2*pi;
        if ((mapKind==MapKind::Cast || (isHandmadeArena(mapKind) && mode!=Mode::FreeForAll)) && !authoredSpawns[0].empty()) {
            const auto& red=authoredSpawns[0].front();
            player={red.feet.x,red.feet.y,red.feet.z+eyeHeight(0)};
            yaw=red.yaw;
        }
        elapsed = 0;
        seconds = battle() ? float(ffaSeconds) : 0.f;
        screen = Screen::Play;
        for (auto& bot:bots) bot.resetForSpawn();
        clearEffects();
        botRoutes = {};
        battery={};
        sabotage={};
        if (mode==Mode::Sabotage) {
            battery.join(0); battery.join(1);
            beginSabotageRound(soloPlayers());
        }
        if (mode==Mode::CaptureBattery) {
            prepareBatteryRoutes();
            battery.join(0); battery.join(1);
            player=batterySpawn(0);
            bots[0].player=batterySpawn(1);
            face(batteryBase(0));
            bots[0].face(batteryBase(1));
        }
        if (mode == Mode::FreeForAll) {
            prepareArena(player);
            bots[0].player = arenaSpawn({this});
            bots[1].player = arenaSpawn({this,&bots[0]});
            bots[0].weapon = Weapon::Shotgun;
            bots[1].weapon = Weapon::Rifle;
            for (auto& bot : bots) bot.face(player);
            face(bots[0].player);
            nextBotShot = {2.4f,3.1f};
        }
        if (nightWorkshop() && !teamMode(mode) && std::hypot(player.x,player.y)>8.f) face({0,0,6.5f});
        if (mapKind==MapKind::FountainGarden && mode==Mode::Explore) face({0,3,4.7f});
        if (mapKind==MapKind::OsakaExpo && std::hypot(player.x-mapStart.x,player.y-mapStart.y)<8.f)
            face({325,-25,16});
        if (mapKind==MapKind::ScanRoom && !jumpPads.empty()) {
            const Point pad=jumpPads.front().center;
            yaw=std::atan2(pad.y-player.y,pad.x-player.x);
        }
        if (mapKind==MapKind::Apartment && std::hypot(player.x-mapStart.x,player.y-mapStart.y)<5.f)
            face({23.6f,-75.4f,19});
    }
    bool mapPoint(float u,float v,Point& point) const {
        if (u < panelX || v < panelY || u >= panelX + panelSize || v >= panelY + panelSize)
            return false;
        const float radius=chartExtent();
        const auto center=chartCenter();
        float east = center.x + (u - panelX) / panelSize * (2*radius) - radius;
        float north = center.y + radius - (v - panelY) / panelSize * (2*radius);
        point = std::hypot(east-mapStart.x,north-mapStart.y)<(mapKind==MapKind::ScanRoom ? 4.f : 8.f) ? mapStart : Point{east,north,0};
        return true;
    }
    bool clickMap(float u, float v) {
        Point point;
        if (!mapPoint(u,v,point)) return false;
        start(point.x,point.y);
        return screen == Screen::Play;
    }
    // The target is a vertical capsule extending from the soles to the top of the head.
    static float hitDistance(Point eye, Point dir, const Runner& target) {
        constexpr float radius = hitRadius;
        const auto p = target.player;
        const float x = eye.x-p.x, y = eye.y-p.y;
        const float top = p.z+eyeToCrown-radius, bottom = p.z-eyeHeight(target.crouch)+radius;
        const float dzInside=eye.z-std::clamp(eye.z,bottom,top);
        if (x*x+y*y+dzInside*dzInside<=radius*radius) return 0;
        float nearest = std::numeric_limits<float>::infinity();
        const float a = dir.x*dir.x+dir.y*dir.y, b = x*dir.x+y*dir.y;
        const float disc = b*b-a*(x*x+y*y-radius*radius);
        if (a > .00001f && disc >= 0) {
            const float t = (-b-std::sqrt(disc))/a;
            const float z = eye.z+t*dir.z;
            if (t >= 0 && z >= bottom && z <= top) nearest = t;
        }
        for (float z : {bottom,top}) {
            const float dz = eye.z-z, along = b+dz*dir.z;
            const float d = along*along-(x*x+y*y+dz*dz-radius*radius);
            if (d >= 0) {
                const float t = -along-std::sqrt(d);
                if (t >= 0) nearest = std::min(nearest,t);
            }
        }
        return nearest;
    }
    struct Contact { Point end; Runner* target; bool surface; };
    Contact cast(int owner, Point eye, Point aim, float range, const Participants& players,float hitLimit=0) const {
        Runner* victim = nullptr;
        float nearest = hitLimit>0 ? hitLimit : range;
        bool surface = false;
        for (int slot=0;slot<int(players.size());++slot) {
            auto* other=players[slot];
            if (teamMode(mode) && battery.allies(owner,slot)) continue;
            if (!other || (owner >= 0 && owner < int(players.size()) && other == players[owner]) || !other->canTakeDamage()) continue;
            const float distance = hitDistance(eye,aim,*other);
            if (distance <= nearest && clear(eye,other->player)) {
                nearest = distance;
                victim = other;
            }
        }
        // Check distant pellet contacts against cover. A miss only needs a short visual trace.
        const float limit = victim ? nearest : range;
        const bool exactFloor=useShotFloorMesh();
        float distance = 0;
        Point end = eye;
        while (distance < limit) {
            const float next = std::min(limit,distance+1.f);
            // Authored stages have stacked decks and holes. The navigation
            // height map still describes the old tabletop and is not solid.
            auto open = [&](Point p) {
                return clear(end,p) && (exactFloor ? !floor.intersectsSegment(end,p) : p.z>=floorZ(p.x,p.y));
            };
            const Point p = along(eye,aim,next);
            if (!open(p)) {
                float lo=distance, hi=next;
                for (int i=0;i<8;++i) {
                    const float mid=(lo+hi)*.5f;
                    if (open(along(eye,aim,mid))) lo=mid; else hi=mid;
                }
                end=along(eye,aim,lo);
                victim=nullptr;
                surface=true;
                break;
            }
            end=p;
            distance=next;
        }
        return {end,victim,surface};
    }
    Runner* tracePulse(int id, const Runner& shooter, const Participants& players) {
        const auto hit = cast(id,shooter.player,shooter.aim(),shooter.weaponStats().range,players);
        addTrail(id,shooter.player,hit.end,shooter.weapon);
        return hit.target;
    }
    struct TargetDamage { int amount=0; Point contact{}; bool headshot=false; };
    using Damage = std::array<TargetDamage,maxPlayers>;
    Damage traceWeapon(int id,const Runner& shooter,const Participants& players) {
        Damage damage{};
        const auto& stats = shooter.weaponStats();
        if (shooter.weapon == Weapon::Spade) {
            const auto& melee=shooter.weaponBehavior(shooter.weapon);
            const float arcCosine=std::cos(melee.meleeHalfAngleDegrees*pi/180.f);
            // Sweep the front arc at the target's body height; walls interrupt the swing.
            auto aim = shooter.aim();
            for (size_t i=0;i<players.size();++i) {
                auto* target=players[i];
                if (!target || int(i)==id || !target->canTakeDamage()) continue;
                auto center=target->player;
                center.z-=.35f;
                const auto delta=difference(center,shooter.player);
                const float distance=std::sqrt(dot(delta,delta));
                if (distance<=stats.range && distance>.001f && dot(delta,aim)>=distance*arcCosine) {
                    const auto contact=cast(id,shooter.player,along({},delta,1.f/distance),distance,players);
                    if (contact.target==target) damage[i]={shooter.heavySwing ? melee.heavyDamage : stats.damage,contact.end};
                }
            }
            addTrail(id,shooter.player,cast(id,shooter.player,aim,stats.range,players).end,shooter.weapon);
            return damage;
        }
        const auto& behavior=shooter.weaponBehavior(shooter.weapon);
        const int pellets=behavior.pellets;
        const auto aim=shooter.aim();
        const Point side{-std::sin(shooter.yaw),std::cos(shooter.yaw),0};
        const auto up=cross(aim,side);
        for (int i=0;i<pellets;++i) {
            Point direction=aim;
            const auto offset=shooter.shotOffset(i);
            if (offset[0]!=0 || offset[1]!=0) {
                direction=along(along(aim,side,offset[0]),up,offset[1]);
                direction=along({},direction,1.f/std::sqrt(dot(direction,direction)));
            }
            const auto hit=cast(id,shooter.player,direction,stats.range,players,behavior.hitLimitMetres);
            addTrail(id,shooter.player,hit.end,shooter.weapon);
            trails.back().audioPending=i==0;
            if (hit.target) {
                const auto slot=std::find(players.begin(),players.end(),hit.target)-players.begin();
                if (!damage[slot].amount) damage[slot].contact=hit.end;
                constexpr float headHeight=.30f;
                const float belowCrown=hit.target->player.z+eyeToCrown-hit.end.z;
                const bool rifle=shooter.weapon==Weapon::Rifle;
                const bool hipFire=rifle && shooter.accuracy.scopeTime<0;
                const bool head=stats.headHit && !hipFire && belowCrown<=headHeight;
                const bool lower=belowCrown>bodyHeight(hit.target->crouch)*.62f;
                auto targetOrigin=hit.target->player;
                targetOrigin.z-=eyeHeight(hit.target->crouch);
                const auto path=difference(targetOrigin,shooter.player);
                const auto& magazine=shooter.ammo[int(shooter.weapon)];
                const int sample=2*((magazine.loaded+magazine.reserve)*pellets+i);
                damage[slot].amount+=pelletDamage(stats,behavior,
                    std::sqrt(dot(path,path)),head,lower,!hipFire,sample);
                damage[slot].headshot|=head;
            }
        }
        return damage;
    }
    bool hurt(Runner& shooter,Runner* victim,int amount,const Participants& players,Weapon cause,
              Point contact,const ToyProjectile* blast=nullptr,bool headshot=false,bool hazard=false) {
        if (!victim->canTakeDamage()) return false;
        const auto killer=std::find(players.begin(),players.end(),&shooter);
        const auto killed=std::find(players.begin(),players.end(),victim);
        if (killer!=players.end() && killed!=players.end()) {
            const auto from=difference(blast ? blast->position : shooter.player,victim->player);
            const float bearing=std::hypot(from.x,from.y)<.15f ? DamageImpact::allDirections : std::atan2(from.y,from.x);
            recordImpact({lastImpact+1,int(killer-players.begin()),int(killed-players.begin()),contact,bearing,DamageImpact::duration,headshot});
        }
        const Point origin=blast && victim==&shooter ? blast->position : shooter.player;
        const auto source=difference(origin,victim->player);
        const float c=std::cos(victim->yaw),s=std::sin(victim->yaw);
        const float front=source.x*c+source.y*s,left=source.y*c-source.x*s;
        victim->hitSide=std::abs(front)>=std::abs(left) ? int(front<0) : (left>0 ? 2 : 3);
        victim->health = std::max(0,victim->health-amount);
        if (victim->health > 0) {
            if (blast) victim->knockBack(*blast,amount);
            return true;
        }
        int streak=0;
        if (victim!=&shooter) {
            ++shooter.score;
            if (battle() && mode!=Mode::Sabotage && killer!=players.end() && killed!=players.end()) {
                const auto kind=nextRandom(pickupRandomState)<2.f/3.f ? PickupKind::Health : PickupKind::Ammo;
                pickups.emplace(lastElimination+1,Pickup{kind,dropPosition(*victim)});
            }
            if (!blast || blast->ownerLife==shooter.respawns) streak=++shooter.lifeKills;
            if (mode==Mode::FreeForAll && shooter.score>=killLimit) screen=Screen::Result;
        }
        if (killer!=players.end() && killed!=players.end())
            recordElimination(lastElimination+1,int(killer-players.begin()),int(killed-players.begin()),cause,headshot,streak,
                              int(victim->weapon),hazard);
        const int victimId=int(killed-players.begin());
        if (teamMode(mode) && victimId<maxPlayers && battery.teams[victimId]>=0) {
            if (mode==Mode::CaptureBattery) dropBattery(victimId,*victim);
            for (auto* other:players)
                if (other && other->deathCameraSeat==victimId) other->deathCameraSeat=-1;
            victim->respawnRemaining=mode==Mode::CaptureBattery ? batteryRespawnSeconds : 0.;
            victim->deathCameraSeat=mode==Mode::CaptureBattery && killer!=players.end() && victim!=&shooter && !shooter.waitingToRespawn() ? int(killer-players.begin()) : -1;
            ++victim->respawns;
            victim->lifeKills=0;
            victim->flash=victim->fireCooldown=victim->blastRecovery=victim->verticalSpeed=0;
            victim->drawRemaining=0;
            victim->spinning=victim->airborne=victim->usedAirJump=false;
            victim->gatling={};
            victim->accuracy={};
            victim->blastVelocity={};
            victim->padMotion={};
            return true;
        }
        const auto spawn=builderStage && !isHandmadeArena(mapKind) ? roadSpawn(mapStart.x,mapStart.y) : arenaSpawn(players);
        const int points = victim->score, hitsLanded = victim->hits, shotsTaken = victim->shots, deaths = victim->respawns;
        const Weapon equipped = victim->weapon;
        const auto lastEquipped = victim->previousWeapon;
        victim->resetForSpawn();
        victim->weapon = equipped;
        victim->previousWeapon = lastEquipped;
        victim->score = points;
        victim->hits = hitsLanded;
        victim->shots = shotsTaken;
        victim->respawns = deaths+1;
        victim->protection = spawnProtectionSeconds;
        victim->player = spawn;
        victim->face(origin);
        return true;
    }
    bool applyDamage(Runner& shooter,const Damage& damage,const Participants& players,Weapon cause,
                     const ToyProjectile* blast=nullptr) {
        if (!battle() || (mode==Mode::Sabotage && !sabotage.playing())) return false;
        bool hit=false;
        TargetDamage ownDamage;
        for (size_t i=0;i<players.size();++i) if (players[i] && damage[i].amount>0) {
            if (players[i]==&shooter) { ownDamage=damage[i]; continue; }
            if (screen==Screen::Result || (teamMode(mode) &&
                battery.allies(int(std::find(players.begin(),players.end(),&shooter)-players.begin()),int(i)))) continue;
            hit |= hurt(shooter,players[i],damage[i].amount,players,cause,damage[i].contact,blast,damage[i].headshot);
        }
        if (hit) ++shooter.hits;
        // Finish this explosion even if an opponent gave the shooter the winning kill.
        // A self-respawn must not change who was hit or award an extra hit marker.
        if (ownDamage.amount>0) hurt(shooter,&shooter,ownDamage.amount,players,cause,ownDamage.contact,blast);
        return hit;
    }
    bool pulse(Runner& shooter,const Participants& players,bool heavy=false,const Participants* seen=nullptr) {
        if (screen==Screen::Result || (mode==Mode::Sabotage && !sabotage.playing()) || !shooter.readyToFire()) return false;
        shooter.startShot(shooter.weapon,heavy);
        ++shooter.shots;
        const int id=int(std::find(players.begin(),players.end(),&shooter)-players.begin());
        if (!isLauncher(shooter.weapon)) return applyDamage(shooter,traceWeapon(id,shooter,seen ? *seen : players),players,shooter.weapon);
        auto shot=launchToy(++nextProjectile,id,shooter.weapon,shooter.player,shooter.aim(),shooter.loadout[int(shooter.weapon)]);
        shot.ownerLife=shooter.respawns;
        projectiles.push_back(shot);
        addTrail(id,shot.position,along(shot.position,shooter.aim(),.55f),shot.weapon,shot.serial);
        return false;
    }
    Point bounceNormal(Point contact,Point direction) const {
        const Point beyond=along(contact,direction,.025f);
        const Point before=along(contact,direction,-.012f);
        auto face=collision.contactNormal(before,beyond);
        if (dot(face,face)>.5f) return face;
        const bool exactFloor=useShotFloorMesh();
        if (exactFloor && floor.intersectsSegment(before,beyond,&face)) return face;
        if (!exactFloor && beyond.z<floorZ(beyond.x,beyond.y)) {
            constexpr float h=.04f;
            Point n{floorZ(contact.x-h,contact.y)-floorZ(contact.x+h,contact.y),
                    floorZ(contact.x,contact.y-h)-floorZ(contact.x,contact.y+h),2*h};
            return along({},n,1.f/std::sqrt(dot(n,n)));
        }
        Point n{};
        if (!clear(contact,{beyond.x,contact.y,contact.z})) n.x=direction.x>0 ? -1.f : 1.f;
        if (!clear(contact,{contact.x,beyond.y,contact.z})) n.y=direction.y>0 ? -1.f : 1.f;
        const float length=std::sqrt(dot(n,n));
        return length>.01f ? along({},n,1.f/length) : along({},direction,-1.f);
    }
    Contact castGrenade(const ToyProjectile& shot,Point delta,float stepSeconds,const Participants& players,
                        Point& contactNormal,Point& planePoint,float& fraction) const {
        const float distance=std::sqrt(dot(delta,delta));
        const auto aim=along({},delta,1.f/std::max(.000001f,distance));
        auto hit=cast(shot.owner,shot.position,aim,distance,players);
        fraction=1.f;
        if (hit.surface || hit.target) {
            fraction=distance>0 ? std::clamp(dot(difference(hit.end,shot.position),aim)/distance,0.f,1.f) : 0.f;
            if (hit.surface) {
                contactNormal=bounceNormal(hit.end,aim);
                planePoint=hit.end;
            }
        }
        if (shot.resting) return hit;
        auto next=shot.body.rotation;
        next.advance(shot.body.spin,stepSeconds);
        for (const auto& vertex:GrenadeBody::hull) {
            const auto lever=shot.body.rotation.rotate(vertex);
            const auto start=along(shot.position,lever,1.f);
            const auto path=along(delta,difference(next.rotate(vertex),lever),1.f);
            const float length=std::sqrt(dot(path,path));
            if (length<.000001f) continue;
            const auto direction=along({},path,1.f/length);
            const auto edge=cast(shot.owner,start,direction,length*fraction,{});
            if (!edge.surface) continue;
            fraction=std::clamp(dot(difference(edge.end,start),direction)/length,0.f,fraction);
            contactNormal=bounceNormal(edge.end,direction);
            planePoint=edge.end;
            hit={along(shot.position,delta,fraction),nullptr,true};
        }
        return hit;
    }
    void bindRocketMuzzle(int serial,Point offset) {
        if (dot(offset,offset)>=4.f) return;
        for (auto& shot:projectiles) if (shot.serial==serial) shot.muzzleOffset=offset;
        for (auto& puff:rocketSmoke) if (puff.serial==serial) puff.muzzleOffset=offset;
    }
    void emitRocketSmoke(const ToyProjectile& start,float remaining,float ageAtEnd) {
        const float range=projectilePathLimit(start.weapon,start.variant);
        const float speed=district::weaponBehavior(start.weapon,start.variant).projectile.speed;
        const float from=range-start.remaining, to=range-remaining;
        const Point direction=along({},start.velocity,1.f/speed);
        // Sample the distance from launch, so every frame rate paints the same world positions.
        const int first=int(std::floor(from/RocketSmokePuff::spacing))+1;
        const int last=int(std::floor(to/RocketSmokePuff::spacing));
        for (int i=first;i<=last;++i) {
            const float distance=i*RocketSmokePuff::spacing;
            const float age=ageAtEnd+(to-distance)/speed;
            if (age<RocketSmokePuff::duration)
                rocketSmoke.push_back({along(start.position,direction,distance-from),direction,age,i,start.serial,start.muzzleOffset});
        }
    }
    void receiveBlast(int serial,Weapon fired,Point impact,WeaponVariant variant=WeaponVariant::Starter) {
        auto shot=std::find_if(projectiles.begin(),projectiles.end(),
            [serial](const ToyProjectile& item){return item.serial==serial;});
        if (fired==Weapon::Bazooka) {
            // A guest can already have flown past a moving player that the host hit.
            rocketSmoke.erase(std::remove_if(rocketSmoke.begin(),rocketSmoke.end(),[&](const RocketSmokePuff& puff){
                return puff.serial==serial && dot(difference(puff.position,impact),puff.direction)>0;
            }),rocketSmoke.end());
            if (shot!=projectiles.end()) {
                const float speed=district::weaponBehavior(shot->weapon,shot->variant).projectile.speed;
                const float ahead=dot(difference(impact,shot->position),shot->velocity)/speed;
                emitRocketSmoke(*shot,shot->remaining-std::clamp(ahead,0.f,shot->remaining),0.f);
            }
        }
        if (shot!=projectiles.end()) projectiles.erase(shot);
        blasts.push_back({serial,fired,impact,blastDuration(fired),true,variant});
    }
    void advanceProjectiles(float dt,const Participants& players,bool authority=true) {
        for (auto it=projectiles.begin();it!=projectiles.end() && screen!=Screen::Result;) {
            auto& shot=*it;
            const auto start=shot;
            const auto& definition=weaponDefinition(shot.weapon,shot.variant);
            const auto& physics=definition.behavior.projectile;
            const bool capsule=shot.weapon==Weapon::Grenade;
            bool done=false;
            int ticks=1;
            if (capsule) {
                shot.body.remainder+=dt;
                ticks=int((shot.body.remainder+1.e-7f)/GrenadeBody::tick);
                shot.body.remainder=std::max(0.f,shot.body.remainder-ticks*GrenadeBody::tick);
            }
            float left=0;
            std::array<Point,4> contactPlanes{};
            size_t contactsThisTick=0;
            for (int tick=0;!done && (tick<ticks || left>.00001f);) {
                if (left<=.00001f) {
                    left=capsule ? GrenadeBody::tick : dt;
                    ++tick;
                    contactsThisTick=0;
                    if (left<=.00001f) break;
                }
                // Recharged starts the fuse at the first terrain contact.
                const bool timed=capsule && shot.fuseRunning();
                const float lifetimeLeft=physics.lifetimeSeconds>0 ? std::max(0.f,physics.lifetimeSeconds-shot.age) : left;
                const float step=std::min({left,1.f/120.f,timed ? shot.fuse : left,lifetimeLeft});
                auto delta=along({},shot.velocity,step);
                if (!shot.resting) delta.z-=.5f*physics.gravity*step*step;
                const float length=std::sqrt(dot(delta,delta));
                const float travel=capsule ? length : std::min(length,shot.remaining);
                auto dir=along({},delta,1.f/std::max(length,.00001f));
                Point contactNormal{},planePoint{};
                float contactFraction=1.f;
                auto hit=capsule ? castGrenade(shot,delta,step,players,contactNormal,planePoint,contactFraction)
                                 : cast(shot.owner,shot.position,dir,travel,players);
                const auto moved=difference(hit.end,shot.position);
                const float actual=std::sqrt(dot(moved,moved));
                const bool rebound=capsule && hit.surface && !hit.target;
                const bool interrupted=hit.surface || hit.target || travel<length;
                const float travelTime=capsule ? std::max(std::min(.00001f,step),step*contactFraction) : interrupted && length>0
                    ? std::clamp(step*actual/length,std::min(.00001f,step),step) : step;
                left-=travelTime;
                shot.position=hit.end;
                shot.age+=travelTime;
                if (capsule) {
                    if (timed) shot.fuse-=travelTime;
                    if (!shot.resting) {
                        shot.velocity.z-=physics.gravity*travelTime;
                        shot.body.rotation.advance(shot.body.spin,travelTime);
                    }
                    if (rebound) {
                        shot.body.rebound(shot.velocity,contactNormal,physics.restitution,physics.staticFriction,physics.dynamicFriction);
                        float separation=dot(difference(shot.position,planePoint),contactNormal);
                        float support=0;
                        for (Point vertex:GrenadeBody::hull)
                            support=std::max(support,-dot(shot.body.rotation.rotate(vertex),contactNormal));
                        shot.position=along(shot.position,contactNormal,std::max(0.f,support-separation)+.0005f);
                        ++shot.bounces;
                        contactPlanes[contactsThisTick++]=contactNormal;
                        if (contactsThisTick==contactPlanes.size()) {
                            // A wedged hull can hit the same faces without moving. Keep this
                            // resolved pose for the remainder of the tick and carry its spin
                            // and free tangent velocity into the next sweep.
                            for (Point plane:contactPlanes)
                                shot.velocity=along(shot.velocity,plane,-std::min(0.f,dot(shot.velocity,plane)));
                            const float held=std::min(left,std::max(0.f,shot.fuse));
                            shot.age+=held;
                            shot.fuse-=held;
                            left=0;
                            hit.end=shot.position;
                        }
                        if (contactNormal.z>.999f && dot(shot.velocity,shot.velocity)<.0004f &&
                            dot(shot.body.spin,shot.body.spin)<.01f) {
                            shot.resting=true;
                            shot.velocity={};
                            shot.body.spin={};
                        }
                    }
                } else shot.remaining-=actual;
                const bool detonate=hit.target || (capsule ? shot.fuse<=.00001f : hit.surface);
                const bool expired=physics.lifetimeSeconds>0 && shot.age>=physics.lifetimeSeconds-.00001f;
                done=detonate || expired || (!capsule && shot.remaining<=.0001f);
                if (detonate && authority) {
                    const auto& stats=definition.stats;
                    Damage damage{};
                    for (size_t i=0;i<players.size();++i) {
                        auto* target=players[i];
                        if (!target || !target->canTakeDamage()) continue;
                        if (target==hit.target) {
                            damage[i]={directHitDamage(shot.weapon,shot.variant),hit.end};
                            continue;
                        }
                        Point targetOrigin=target->player;
                        targetOrigin.z-=eyeHeight(target->crouch);
                        const auto offset=difference(targetOrigin,hit.end);
                        const float distance=std::sqrt(dot(offset,offset));
                        const int amount=blastDamage(stats,physics,distance);
                        auto visibilityEnd=targetOrigin;
                        visibilityEnd.z+=.001f;
                        if (amount<=0 || !clear(hit.end,visibilityEnd)) continue;
                        const auto sightOffset=difference(visibilityEnd,hit.end);
                        const float sightDistance=std::sqrt(dot(sightOffset,sightOffset));
                        const auto sight=cast(-1,hit.end,along({},sightOffset,1.f/std::max(.001f,sightDistance)),sightDistance,{});
                        if (!sight.surface) damage[i]={amount,targetOrigin};
                    }
                    if (shot.owner>=0 && shot.owner<int(players.size()) && players[shot.owner])
                        applyDamage(*players[shot.owner],damage,players,shot.weapon,&shot);
                    blasts.push_back({shot.serial,shot.weapon,hit.end,blastDuration(shot.weapon),true,shot.variant});
                }
            }
            if (shot.weapon==Weapon::Bazooka) {
                const float flightTime=(start.remaining-shot.remaining)/physics.speed;
                emitRocketSmoke(start,shot.remaining,std::max(0.f,dt-flightTime));
            }
            if (done) it=projectiles.erase(it); else ++it;
        }
    }
    Participants soloPlayers() {
        Participants players{this};
        for (int i=0;i<soloBotCount();++i) players[i+1]=&bots[i];
        return players;
    }
    bool shoot(bool heavy=false) { return screen == Screen::Play && pulse(*this,soloPlayers(),heavy); }

    bool floorPath(Point from,Point to) const {
        if (!collision.active()) return clear(from,to);
        from.z=floorZ(from.x,from.y);
        const auto moved=collision.moveHorizontal(from,standingHeight,hitRadius,to.x-from.x,to.y-from.y,true);
        return std::hypot(moved.x-to.x,moved.y-to.y)<.035f;
    }
    void prepareBatteryRoutes() {
        if (batteryWalkEdges.size()==nav.size()) return;
        batteryWalkEdges.assign(nav.size(),0);
        // Adjacent open samples may straddle a thin partition. Check the entire body sweep.
        for (int i=0;i<int(nav.size());++i) if (nav[i]) {
            auto edge=[&](int j,int out,int back) {
                if (nav[j] && floorPath(cellCenter(i),cellCenter(j))) {
                    batteryWalkEdges[i]|=out;
                    batteryWalkEdges[j]|=back;
                }
            };
            if (i%gridWidth+1<gridWidth) edge(i+1,2,1);
            if (i+gridWidth<int(nav.size())) edge(i+gridWidth,8,4);
        }
    }
    bool walkTowards(Runner& bot,Point goal,float dt) const {
        const float dx=goal.x-bot.player.x,dy=goal.y-bot.player.y;
        const float distance=std::hypot(dx,dy);
        if (distance<=.08f) return false;
        bot.yaw=std::atan2(dy,dx);
        bot.pitch=0;
        const float step=bot.movementSpeed(true,false)*std::clamp(dt,.001f,.10f);
        bot.move(*this,dt,std::min(1.f,distance/step),0,true);
        return true;
    }
    void followStreets(Runner& bot, BotRoute& route, Point goal, float dt) {
        const int end=index(goal.x,goal.y);
        const bool batteryRoute=mode==Mode::CaptureBattery;
        const bool sweptRoute=batteryRoute || mode==Mode::Sabotage || isHandmadeArena(mapKind);
        if (sweptRoute) prepareBatteryRoutes();
        if (route.life!=bot.respawns || (batteryRoute ? route.destination!=end : elapsed>=route.replanAt)) {
            Point entry=bot.player;
            // The solo battery opponent must walk off the furniture before
            // following the floor graph. Some desk cells are walkable underneath.
            if (batteryRoute && mapKind==MapKind::Apartment && route.life!=bot.respawns && battery.lastRespawn[1]>=0) {
                const auto& platforms=BatteryMatch::platforms[battery.teams[1]];
                entry=platforms[battery.lastRespawn[1]/platforms[0].probes.size()].exit;
            }
            const int start=index(entry.x,entry.y);
            StreetSearch search(nav,start,end,gridWidth,sweptRoute ? &batteryWalkEdges : nullptr);
            route.steps = search.routeTo(end);
            if (sweptRoute && start>=0 && start!=end && !route.steps.empty()) route.steps.push_back(start);
            route.destination=end;
            route.replanAt = elapsed+2.f;
            route.life = bot.respawns;
        }
        while (!route.steps.empty()) {
            // Cross open squares directly and keep waypoints at obstructed corners.
            while (!sweptRoute && route.steps.size()>1) {
                const auto shortcut=cellCenter(route.steps[route.steps.size()-2]);
                if (!clear(bot.player,shortcut)) break;
                route.steps.pop_back();
            }
            const auto next = cellCenter(route.steps.back());
            if (walkTowards(bot,next,dt)) return;
            route.steps.pop_back();
        }
        bot.move(*this,dt,0,0,false);
    }
    void approachScanner(Runner& bot,BotRoute& route,float dt) {
        if (!route.scannerSide) {
            route.scannerSide=(nightWorkshop() ? bot.player.y : bot.player.x)<0 ? -1 : 1;
            route.replanAt=0;
        }
        const float side=float(route.scannerSide);
        const auto spot=scannerSpot();
        // Builder maps have no hand-made approach; follow the walk graph to the antenna.
        if (mapKind==MapKind::Cast) {
            if (std::hypot(spot.x-bot.player.x,spot.y-bot.player.y)>2.f) followStreets(bot,route,spot,dt);
            else walkTowards(bot,spot,dt);
            return;
        }
        auto feet=bot.player;
        feet.z-=eyeHeight(bot.crouch);
        if (std::abs(feet.z-spot.z)<.25f && collision.active()) {
            const auto moved=collision.moveHorizontal(feet,standingHeight,hitRadius,spot.x-feet.x,spot.y-feet.y,true);
            if (std::hypot(moved.x-spot.x,moved.y-spot.y)<.035f) {
                walkTowards(bot,spot,dt);
                return;
            }
        }
        if (mapKind==MapKind::RadioBench) {
            // Let the pad complete its arc without steering into the deck edge.
            if (bot.airborne) bot.move(*this,dt,0,0,false);
            else {
                const auto pad=std::find_if(jumpPads.begin(),jumpPads.end(),[side](const JumpPad& p) {
                    return p.center.x*side>0;
                });
                if (pad!=jumpPads.end()) {
                    const Point entry{pad->center.x+side*(pad->radius+1.5f),pad->center.y,0};
                    if (std::hypot(entry.x-bot.player.x,entry.y-bot.player.y)>1.4f &&
                        std::hypot(pad->center.x-bot.player.x,pad->center.y-bot.player.y)>pad->radius+1.f)
                        followStreets(bot,route,entry,dt);
                    else if (!walkTowards(bot,pad->center,dt)) bot.move(*this,dt,0,0,false);
                }
            }
            return;
        }
        // The floor graph also runs under each platform. Follow the actual stairs
        // and steer around the telescope pedestal or the factory railings on top.
        const std::array<Point,5> path=mapKind==MapKind::PrintShop ? std::array<Point,5>{{
            {33*side,2*side,0},{29.6f*side,2*side,.3f},{11*side,2*side,spot.z},{0,2*side,spot.z},spot}} :
            mapKind==MapKind::Bindery ? std::array<Point,5>{{
            {2*side,23*side,0},{2*side,21*side,.3f},{2*side,2*side,spot.z},{2*side,0,spot.z},spot}} :
            mapKind==MapKind::RecordRoom ? std::array<Point,5>{{
            {25*side,spot.y,0},{23.3f*side,spot.y,.3f},{6*side,spot.y,spot.z},{3*side,spot.y,spot.z},spot}} :
            mapKind==MapKind::BlockStation ? std::array<Point,5>{{
            {31*side,spot.y,0},{27.6f*side,spot.y,.3f},{8*side,spot.y,spot.z},{3*side,spot.y,spot.z},spot}} :
            mapKind==MapKind::FountainGarden ? std::array<Point,5>{{
            {19*side,-3,0},{16*side,-3,0},{7*side,-3,2.7f},{3*side,-3,2.7f},spot}} :
            nightWorkshop() ? std::array<Point,5>{{
            {4*side,27*side,0},{4*side,8.5f*side,6.5f},{5.7f*side,8*side,6.5f},
            {5.7f*side,5.5f,6.5f},spot}} : std::array<Point,5>{{
            {19*side,3.6f,0},{5.4f*side,3.6f,4.8f},{3*side,3.6f,4.8f},{0,3.6f,4.8f},spot}};
        if (route.scannerStep==0 && std::hypot(path[0].x-bot.player.x,path[0].y-bot.player.y)>2.f) {
            followStreets(bot,route,path[0],dt);
            return;
        }
        if (route.scannerStep>=int(path.size())) route.scannerStep=0;
        if (!walkTowards(bot,path[route.scannerStep],dt)) ++route.scannerStep;
    }

    void update(float dt, float forward, float right, bool sprint, bool jumpPressed = false, bool crouchHeld = false,
                bool ascendHeld = false, bool scoped = false) {
        if (screen != Screen::Play) return;
        ageTrails(dt);
        elapsed += dt;
        auto players=soloPlayers();
        if (mode==Mode::Sabotage && (!sabotage.playing() || dt>=seconds)) {
            updateSabotage(dt,players);
            return;
        }
        if (battle() && mode!=Mode::Sabotage) {
            seconds = std::max(0.f,seconds-dt);
            if (seconds <= 0) { screen = Screen::Result; return; }
        }
        advanceLifeTimers(dt,players);
        if (jumpPressed) jump();
        move(*this,dt,forward,right,sprint,crouchHeld,ascendHeld,scoped);
        advanceProjectiles(dt,players);
        touchHazards(players);
        if (mode == Mode::Explore) return;
        collectPickups(players);
        if (mode==Mode::CaptureBattery) {
            auto& bot=bots[0];
            const int side=battery.teams[1];
            const auto& ours=battery.cells[side];
            const auto& theirs=battery.cells[1-side];
            Point goal=batteryBase(theirs.carrier==1 ? side : 1-side);
            if (ours.place==BatteryPlace::Dropped) goal=ours.drop;
            else if (ours.carrier==0) goal=player;
            else if (theirs.place==BatteryPlace::Dropped) goal=theirs.drop;
            if (!bot.waitingToRespawn()) {
                bot.equip(bot.availableWeapon(Weapon::MachineGun));
                followStreets(bot,botRoutes[0],goal,dt);
            }
            if (!bot.waitingToRespawn() && !waitingToRespawn() && protection<=0 && clear(bot.player,player)) {
                bot.face(player);
                if (elapsed>=nextBotShot[0]) {
                    pulse(bot,players);
                    nextBotShot[0]=elapsed+.45f;
                }
            }
            updateBatteries(dt,players);
            return;
        }
        for (int i=0;i<soloBotCount() && screen==Screen::Play;++i) {
            auto& bot = bots[i];
            if (bot.waitingToRespawn()) continue;
            Runner* target = nullptr;
            Runner* nearestRival = nullptr;
            float nearest = std::numeric_limits<float>::infinity();
            float closest = std::numeric_limits<float>::infinity();
            for (auto* candidate : players) {
                if (!candidate || candidate == &bot || !candidate->canTakeDamage()) continue;
                const float d = std::hypot(candidate->player.x-bot.player.x,candidate->player.y-bot.player.y);
                if (d < nearest) { nearest = d; nearestRival = candidate; }
                if (d < closest && clear(bot.player,candidate->player)) { closest = d; target = candidate; }
            }
            if (scannerOnFloor() && (!target || closest>12.f)) {
                bot.spinning=false;
                approachScanner(bot,botRoutes[i],dt);
                continue;
            }
            if (!target) {
                bot.spinning=false;
                if (nearestRival) followStreets(bot,botRoutes[i],nearestRival->player,dt);
                else bot.move(*this,dt,0,0,false);
                continue;
            }
            botRoutes[i].replanAt = 0;
            Weapon choice;
            if (closest<2.1f) choice=Weapon::Spade;
            else if (i==0) choice=closest<12 ? Weapon::Shotgun : closest<30 ? Weapon::Grenade : Weapon::MachineGun;
            else choice=closest<18 ? Weapon::Gatling : closest<60 ? Weapon::Bazooka : Weapon::Rifle;
            choice=bot.availableWeapon(choice);
            bot.equip(choice);
            auto chest = target->player;
            chest.z -= .45f;
            bot.face(chest);
            const bool closing = closest > std::min(30.f,bot.weaponStats().range);
            const float strafe = closing ? 0.f : .65f*std::sin(elapsed*1.2f+float(i)*pi);
            bot.move(*this,dt,closing ? 1.f : (closest > 9 ? .7f : 0.f),strafe,closing,false,false,choice==Weapon::Rifle);
            if (closest <= bot.weaponStats().range && elapsed >= nextBotShot[i] && bot.drawRemaining==0) {
                bot.yaw += (random()-.5f)*.17f;
                bot.pitch += (random()-.5f)*.09f;
                pulse(bot,players);
                nextBotShot[i] = elapsed+(choice==Weapon::Gatling ? std::max(.01f,bot.fireCooldown) :
                    bot.weaponStats().interval+.20f+random()*.45f);
            }
        }
        if (mode==Mode::Sabotage) updateSabotage(dt,players);
    }
};

inline void Runner::setFlight(const Round& map, bool enabled) {
    enabled = enabled && map.mode == Mode::Explore;
    if (flying == enabled) return;
    flying = enabled;
    verticalSpeed = 0;
    padMotion = {};
    blastVelocity = {};
    blastRecovery = 0;
    usedAirJump = false;
    if (flying) {
        lastWalkableEye = player;
        lastWalkableCrouch = crouch;
        player.z += eyeHeight(0) - eyeHeight(crouch);
        crouch = 0;
        airborne = true;
    } else {
        player = lastWalkableEye;
        crouch = lastWalkableCrouch;
        const Point feet{player.x,player.y,player.z-eyeHeight(crouch)};
        constexpr float contact = .005f;
        airborne = feet.z > map.floorZ(feet.x,feet.y,feet.z) + contact &&
            (!map.collision.active() ||
             map.collision.moveVertical(feet,bodyHeight(crouch),hitRadius,-contact,map.mode==Mode::Explore) == -contact);
    }
}

inline void Runner::move(const Round& map, float dt, float forward, float right, bool sprint, bool crouchHeld,
                         bool ascendHeld, bool scoped,bool tickWeapon) {
    if (waitingToRespawn() || dt <= 0)
        return;
    if (tickWeapon) {
        flash = std::max(0.f,flash-dt);
        advanceFireCooldown(dt);
        trackScope(scoped,dt);
    }
    if (flying && map.mode != Mode::Explore) setFlight(map,false);
    if (flying) {
        const float up = float(ascendHeld) - float(crouchHeld);
        const float magnitude = std::sqrt(forward*forward + right*right + up*up);
        if (magnitude == 0) return;
        const float step = std::min(dt,.10f) * (sprint ? 40.f : 12.f) / std::max(1.f,magnitude);
        const float limit = map.worldExtent() - hitRadius;
        player.x = std::clamp(player.x + (forward*std::cos(yaw) + right*std::sin(yaw))*step,-limit,limit);
        player.y = std::clamp(player.y + (forward*std::sin(yaw) - right*std::cos(yaw))*step,-limit,limit);
        // Room snapshots support eye heights up to 1000 district metres in either direction.
        player.z = std::clamp(player.z + up*step,-1000.f,1000.f);
        // Preserve the most recent space that can hold a walking body, even when crossing a wall or terrain.
        const float feet = player.z - eyeHeight(0);
        if (feet >= map.floorZ(player.x,player.y,feet) - WorldCollision::skin &&
            map.bodyFits(player.x,player.y,feet,standingHeight)) {
            lastWalkableEye = player;
            lastWalkableCrouch = 0;
        }
        return;
    }
    const float oldEye = eyeHeight(crouch);
    Point feet{player.x,player.y,player.z-oldEye};
    const float oldHeight=bodyHeight(crouch);
    const bool explore=map.indoorAccess();
    if (map.nightWorkshop() && feet.z>=-.02f && feet.z<=.12f && verticalSpeed<=6.2f &&
        std::hypot(std::abs(feet.x)-15.5f,feet.y)<1.65f) {
        airborne=true;
        verticalSpeed=18.9f;
        padMotion={feet.x<0 ? 5.5f : -5.5f,0,1};
    }
    if (!airborne) for (const auto& pad : map.jumpPads) {
        if (std::abs(feet.z-pad.center.z)>.20f ||
            std::hypot(feet.x-pad.center.x,feet.y-pad.center.y)>pad.radius) continue;
        // Aim from the actual contact point, including an entry at the rim.
        const float apex=std::max(feet.z,pad.landing.z)+1.8f;
        verticalSpeed=std::sqrt(2.f*gravity*(apex-feet.z));
        const float duration=verticalSpeed/gravity+std::sqrt(2.f*(apex-pad.landing.z)/gravity);
        padMotion={(pad.landing.x-feet.x)/duration,(pad.landing.y-feet.y)/duration,.10f};
        airborne=true;
        break;
    }
    crouch = std::clamp(crouch + (crouchHeld ? 7.f : -7.f) * dt, 0.f, 1.f);
    if (map.collision.active() && bodyHeight(crouch)>oldHeight) {
        const float rise=bodyHeight(crouch)-oldHeight;
        const float allowed=map.collision.moveVertical(feet,oldHeight,hitRadius,rise,explore);
        if (allowed<rise) {
            const float ratio=std::clamp((oldHeight+allowed-crouchedHeight)/(standingHeight-crouchedHeight),0.f,1.f);
            crouch=std::acos(ratio)*(2.f/pi);
        }
    }
    const float speed = movementSpeed(sprint,crouchHeld || crouch>.45f,rifleScoped());
    const float step=std::min(dt,.10f);
    const float recovering=std::min(step,blastRecovery);
    // Integrate the linear return of steering, including frames that cross its end.
    const float steerTime=step-recovering*(blastRecovery-.5f*recovering)/blastRecoverySeconds;
    blastRecovery=std::max(0.f,blastRecovery-dt);
    const float scale=padMotion.steering*steerTime*speed/std::max(1.f,std::hypot(forward,right));
    float dx = (forward * std::cos(yaw) + right * std::sin(yaw)) * scale;
    dx+=padMotion.vx*step;
    float dy = (forward * std::sin(yaw) - right * std::cos(yaw)) * scale;
    dy+=padMotion.vy*step;
    if (blastVelocity.x!=0 || blastVelocity.y!=0) {
        // Integrate a short ease-out through the same wall sweep as the player's input.
        const float retained=std::exp(-blastDrag*step);
        dx+=blastVelocity.x*(1-retained)/blastDrag;
        dy+=blastVelocity.y*(1-retained)/blastDrag;
        blastVelocity=along({},blastVelocity,retained);
        if (dot(blastVelocity,blastVelocity)<.0001f) blastVelocity={};
    }
    Point previous = player;
    if (map.collision.active()) {
        Point moved=map.collision.moveHorizontal(feet,bodyHeight(crouch),hitRadius,dx,dy,explore);
        if (!airborne && (explore || map.hasOutdoorSteps()))
            moved=map.collision.walkIndoorStep(feet,moved,bodyHeight(crouch),hitRadius,dx,dy,map.hasOutdoorSteps());
        const float rise=std::max(0.f,map.floorZ(moved.x,moved.y,moved.z)-moved.z);
        if (!rise || map.collision.moveVertical(moved,bodyHeight(crouch),hitRadius,rise,explore)>=rise) {
            player.x=moved.x; player.y=moved.y;
            feet.z=moved.z;
        }
    } else {
        if (map.free(player.x + dx, player.y)) player.x += dx;
        if (map.free(player.x, player.y + dy)) player.y += dy;
    }
    float distance = std::hypot(player.x - previous.x, player.y - previous.y);
    distanceWalked += distance;
    const float eye = eyeHeight(crouch);
    const float groundEye = map.floorZ(player.x, player.y, feet.z) + eye;
    if (map.collision.active()) {
        feet.x=player.x; feet.y=player.y;
        float ground=groundEye-eye;
        const float aboveStreet=feet.z-ground;
        if (!airborne && aboveStreet>.001f) {
            // A roof or landing can support a character above the ordinary street floor.
            const float follow=map.hasOutdoorSteps() || (explore && map.collision.nearIndoor(feet.x,feet.y,hitRadius)) ? WorldCollision::stepHeight : .06f;
            const float probe=-std::min(aboveStreet,follow);
            const float allowed=map.collision.moveVertical(feet,bodyHeight(crouch),hitRadius,probe,explore);
            if (allowed>probe) ground=feet.z+allowed;
            else if (aboveStreet>.25f) { airborne=true; verticalSpeed=0; }
        }
        if (airborne) {
            const float dz=(verticalSpeed-.5f*gravity*dt)*dt;
            const float allowed=map.collision.moveVertical(feet,bodyHeight(crouch),hitRadius,dz,explore);
            feet.z+=allowed;
            verticalSpeed=allowed<dz ? 0.f : verticalSpeed-gravity*dt;
            if (allowed>dz) ground=std::max(ground,feet.z);
            if (feet.z>ground+.0005f) { player.z=feet.z+eye; return; }
            airborne=false; usedAirJump=false; verticalSpeed=0;
            padMotion={};
        }
        player.z=ground+eye;
        return;
    }
    if (airborne) {
        player.z += (eye - oldEye) + (verticalSpeed - .5f * gravity * dt) * dt;
        verticalSpeed -= gravity * dt;
        if (player.z > groundEye)
            return;
        airborne = false;
        usedAirJump = false;
        verticalSpeed = 0;
        padMotion = {};
    }
    player.z = groundEye;
}
// Retract the over-the-shoulder camera at walls along its current view axis.
inline Point chaseEye(const Round& game,const Runner& subject,float viewYaw,Point direction) {
    const Point offset{-2.75f*direction.x+.43f*std::sin(viewYaw),
                       -2.75f*direction.y-.43f*std::cos(viewYaw),.48f-2.75f*direction.z};
    if (subject.flying && game.mode==Mode::Explore) return along(subject.player,offset,1.f);
    Point eye=subject.player;
    const bool explore=game.indoorAccess();
    const float floorLevel=explore && game.collision.nearIndoor(eye.x,eye.y,3.f)
        ? eye.z-eyeHeight(subject.crouch) : std::numeric_limits<float>::quiet_NaN();
    for (int i=1;i<=20;++i) {
        const Point p=along(subject.player,offset,i/20.f);
        if (p.z<game.floorZ(p.x,p.y,floorLevel)+.23f) break;
        if (game.collision.active()) {
            if (!game.collision.fits(p.x,p.y,p.z-.06f,p.z+.06f,.06f,explore,false) ||
                !game.collision.clearSegment(eye,p,explore)) break;
        } else if (!game.free(p.x,p.y)) break;
        eye=p;
    }
    return eye;
}
inline Point chaseEye(const Round& game,float viewYaw,Point direction) {
    return chaseEye(game,game,viewYaw,direction);
}
} // namespace district
