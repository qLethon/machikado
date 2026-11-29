#pragma once
#include "District.h"

namespace gameaudio {
inline constexpr int takesPerWeapon = 4;
inline constexpr const char* shotBanks[] = {
    "weapon_spade", "weapon_machinegun", "weapon_shotgun", "weapon_rifle",
    "weapon_gatling", "weapon_bazooka", "weapon_grenade"};
static_assert(std::size(shotBanks) == district::weapons.size());
enum Effect { Impact, RocketBlast, GrenadeBlast, Hit1, Step1, Step2, Step3, Step4, Landing, Hit2, Hit3, Hit4, Hurt,
    FirstRun, FirstCrouch = FirstRun + 4, FirstDraw = FirstCrouch + 4,
    FirstReturn = FirstDraw + std::size(shotBanks), FirstShot = FirstReturn + std::size(shotBanks) - 1,
    FirstLightSwing = FirstShot + takesPerWeapon * std::size(shotBanks), FirstFeedback = FirstLightSwing + takesPerWeapon,
    UiSelect = FirstFeedback, UiConfirm, UiBack, UiReject, Connected, Disconnected, Ready,
    HealthPickup, AmmoPickup, ReloadStart, ReloadReady, EmptyTrigger, SpinUp, Overheat, WeaponReady,
    KillConfirm, Death, Respawn, BatteryTake, BatteryStolen, BatteryDrop, BatteryReturn, BatteryScore, EnemyScore,
    MatchStart, Victory, Defeat, Draw, SearchFound, TaskComplete, Jump, AirJump, JumpPad, KillResonance, Silent };
inline constexpr const char* names[] = {"weapon_surface_strike", "weapon_rocket_blast", "weapon_grenade_blast",
    "weapon_hit_confirm", "step_1", "step_2", "step_3", "step_4", "landing",
    "weapon_hit_confirm_2", "weapon_hit_confirm_3", "weapon_hit_confirm_4","weapon_damage_received"};
static_assert(std::size(names) == FirstRun);
inline constexpr const char* feedbackNames[] = {
    "feedback_ui_select", "feedback_ui_confirm", "feedback_ui_back", "feedback_ui_reject",
    "feedback_connected", "feedback_disconnected", "feedback_ready", "feedback_health_pickup", "feedback_ammo_pickup",
    "feedback_reload_start", "feedback_reload_ready", "feedback_empty_trigger", "feedback_spin_up", "feedback_overheat",
    "feedback_weapon_ready", "feedback_kill_confirm", "feedback_death", "feedback_respawn", "feedback_battery_take",
    "feedback_battery_stolen", "feedback_battery_drop", "feedback_battery_return", "feedback_battery_score", "feedback_enemy_score",
    "feedback_match_start", "feedback_victory", "feedback_defeat", "feedback_draw", "feedback_search_found", "feedback_task_complete",
    "feedback_jump", "feedback_air_jump", "feedback_jump_pad", "feedback_kill_resonance"
};
static_assert(std::size(feedbackNames)==Silent-FirstFeedback);

inline constexpr Effect draw(district::Weapon weapon) {
    return static_cast<Effect>(FirstDraw + static_cast<int>(weapon));
}

inline constexpr Effect reflection(district::Weapon weapon) {
    return weapon == district::Weapon::Spade ? Silent : static_cast<Effect>(FirstReturn + static_cast<int>(weapon) - 1);
}

inline constexpr Effect hit(int count) {
    constexpr Effect takes[] = {Hit1, Hit2, Hit3, Hit4};
    return count > 0 ? takes[(count - 1) % 4] : Silent;
}

inline constexpr Effect shot(district::Weapon weapon, int take) {
    return static_cast<Effect>(FirstShot + static_cast<int>(weapon)*takesPerWeapon + take);
}

inline constexpr Effect swing(bool heavy, int take) {
    return heavy ? shot(district::Weapon::Spade,take) : static_cast<Effect>(FirstLightSwing+take);
}

inline std::string assetName(Effect effect) {
    if (effect >= FirstFeedback) return effect < Silent ? feedbackNames[effect-FirstFeedback] : "";
    if (effect < FirstRun) return names[effect];
    if (effect < FirstCrouch) return "step_run_" + std::to_string(1 + effect - FirstRun);
    if (effect < FirstDraw) return "step_crouch_" + std::to_string(1 + effect - FirstCrouch);
    if (effect < FirstReturn) return std::string(shotBanks[effect - FirstDraw]) + "_draw";
    if (effect < FirstShot) return std::string(shotBanks[1 + effect - FirstReturn]) + "_return";
    if (effect >= FirstLightSwing) return "weapon_spade_light_" + std::to_string(1 + effect - FirstLightSwing);
    const int index = effect - FirstShot;
    return std::string(shotBanks[index / takesPerWeapon]) + "_" + std::to_string(1 + index % takesPerWeapon);
}

struct Cue {
    Effect effect = Silent;
    float gain = 1.f;
    float pitch = 1.f;
};

// A major scale climbs to one octave, then stays in a comfortable register.
// Use the confirmed life streak, never the match's total kill count.
inline float killPitch(int streak) {
    constexpr std::array<int,8> semitones{0,2,4,5,7,9,11,12};
    return std::exp2(float(semitones[std::clamp(streak,1,8)-1])/12.f);
}

class KillSequence {
    std::vector<Cue> pending;
    float remaining=0;
public:
    void push(int streak) {
        const Cue cue{KillConfirm,.95f,killPitch(streak)};
        if (pending.size()>=district::maxPlayers) pending.back()=cue;
        else pending.push_back(cue);
    }
    std::optional<Cue> update(float dt) {
        remaining=std::max(0.f,remaining-std::max(0.f,dt));
        if (remaining>0 || pending.empty()) return {};
        const auto next=pending.front();pending.erase(pending.begin());remaining=.12f;
        return next;
    }
    void reset() {pending.clear();remaining=0;}
};

inline float distance(district::Point a, district::Point b) {
    const auto d = district::difference(a,b);
    return std::sqrt(district::dot(d,d));
}

struct WallReturn {
    district::Point position{};
    float gain = 0, delay = 0;
};

inline WallReturn wallReturn(const district::Round& map, district::Point source, district::Point listener) {
    constexpr float diagonal = .7071068f;
    constexpr district::Point directions[] = {{1,0},{-1,0},{0,1},{0,-1},
        {diagonal,diagonal},{-diagonal,diagonal},{diagonal,-diagonal},{-diagonal,-diagonal}};
    WallReturn result;
    float shortest = 42.f;
    for (auto direction : directions) {
        auto previous = source;
        for (int metres=1; metres<=18; ++metres) {
            const auto p = district::along(source,direction,float(metres));
            const int cell = map.index(p.x,p.y);
            if (cell < 0) break;
            if (map.nav[cell] != 0) { previous = p; continue; }
            const float path = (metres-.5f) + distance(previous,listener);
            if (path < shortest && map.clear(previous,listener)) {
                shortest = path;
                result = {previous, .47f/(1.f+.043f*path), path/343.f};
            }
            break;
        }
    }
    return result;
}

// The trace ends on the open side of the boundary. Room events round to millimetres.
inline bool surfaceHit(const district::Round& map, const district::PulseTrail& trail) {
    const float length = distance(trail.start,trail.end);
    if (length < .001f) return false;
    const auto probe = district::along(trail.end,district::difference(trail.end,trail.start),.015f/length);
    return map.index(probe.x,probe.y)>=0 &&
        (!map.clear(trail.end,probe) || probe.z < map.floorZ(probe.x,probe.y));
}

class Footsteps {
    bool ready = false, wasAirborne = false;
    std::array<bool,2> lifted{};
    int nextStep = 0;

public:
    Cue track(const std::array<float,2>& sole, bool airborne, float crouch, float speed) {
        const bool landed = ready && wasAirborne && !airborne;
        wasAirborne = airborne;
        if (!ready || airborne || landed || speed<=.45f) {
            ready=true;
            lifted={};
            return {landed ? Landing : Silent, 1.f - .35f * crouch};
        }
        bool contact=false;
        for (int foot=0;foot<2;++foot) {
            if (sole[foot]>.033f) lifted[foot]=true;
            if (lifted[foot] && sole[foot]<=.009f) {
                lifted[foot]=false;
                contact=true;
            }
        }
        if (!contact) return {};
        const Effect bank = crouch > .5f ? FirstCrouch : speed > 6.5f ? FirstRun : Step1;
        const Effect step = static_cast<Effect>(bank + nextStep);
        nextStep = (nextStep + 1) % 4;
        const float gain = (.67f + .33f * std::clamp((speed - 4.7f) / 3.3f, 0.f, 1.f)) * (1.f - .50f * crouch);
        return {step, gain};
    }
};
}
