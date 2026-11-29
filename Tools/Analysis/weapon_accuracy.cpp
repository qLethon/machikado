#include "../../Source/Mapwar/District.h"

#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using district::Weapon;

constexpr int ticksPerSecond = 6000;
constexpr float tickSeconds = 1.f / ticksPerSecond;
constexpr float aimBelowEyesMetres = .45f;

struct TrialWeapon {
    Weapon weapon;
    const char* name;
};

// Open, flat ground. Both players stand still. The target neither retaliates
// nor loses health or moves from knockback; all recorded damage comes from traceWeapon.
void measure(const TrialWeapon& trial, district::WeaponVariant variant, int distanceMetres) {
    district::Round arena{};
    const int cells = arena.gridWidth * arena.gridWidth;
    arena.nav.assign(cells, 1);
    arena.elev.assign(cells, 0.f);

    district::Runner shooter{}, target{};
    district::Loadout loadout{};
    loadout[int(trial.weapon)]=variant;
    shooter.setLoadout(loadout);
    shooter.weapon = trial.weapon; // Draw complete. Gatling still starts cold.
    const float eye = district::eyeHeight(0);
    shooter.player = {0, 0, eye};
    target.player = {float(distanceMetres), 0, eye};
    shooter.pitch = std::atan2(-aimBelowEyesMetres, float(distanceMetres));
    const bool scoped = trial.weapon == Weapon::Rifle;
    shooter.trackScope(scoped, shooter.weaponBehavior(trial.weapon).focusSeconds);
    const district::Participants players{&shooter, &target};
    const auto& magazine = shooter.ammo[int(trial.weapon)];
    const int initialLoaded = magazine.loaded;
    const int initialReserve = magazine.reserve;

    int damageTotal = 0;
    int zeroDamageShots = 0;
    int firstKillShots = 0;
    int firstKillTick = 0;
    for (int tick = 0; magazine.loaded || magazine.reserve; ++tick) {
        if (tick >= 3600 * ticksPerSecond)
            throw std::runtime_error(std::string(trial.name) + " did not exhaust its ammunition in one hour");
        if (shooter.readyToFire()) {
            // Match Round::pulse. The outgoing cartridge seeds the pattern and
            // variance using the ammunition state after startShot consumes it.
            shooter.startShot(trial.weapon);
            ++shooter.shots;
            const int damage = arena.traceWeapon(0, shooter, players)[1].amount;
            damageTotal += damage;
            if (damage == 0) ++zeroDamageShots;
            if (!firstKillShots && damageTotal >= district::maxHealth) {
                firstKillShots = shooter.shots;
                firstKillTick = tick;
            }
        }
        shooter.advanceFireCooldown(tickSeconds);
        shooter.trackScope(scoped, tickSeconds);
    }

    const double meanDamage = double(damageTotal) / shooter.shots;
    std::cout << trial.name << ',' << int(variant) << ',' << distanceMetres << ',' << initialLoaded << ',' << initialReserve
              << ',' << shooter.shots << ',' << meanDamage
              << ',' << zeroDamageShots << ',' << 100. * zeroDamageShots / shooter.shots << ',';
    if (firstKillShots) std::cout << firstKillShots;
    std::cout << ',';
    if (firstKillShots) std::cout << double(firstKillTick) / ticksPerSecond;
    std::cout << ',' << damageTotal << ',' << meanDamage / shooter.weaponStats().interval << '\n';
}
}

int main() {
    constexpr std::array<TrialWeapon, 4> trials{{
        {Weapon::MachineGun, "MachineGun"}, {Weapon::Shotgun, "Shotgun"},
        {Weapon::Rifle, "Rifle"}, {Weapon::Gatling, "Gatling"}
    }};
    constexpr std::array<int, 6> distances{3, 10, 20, 30, 45, 60};
    std::cout << "weapon,variant,horizontal_distance_m,initial_loaded,initial_reserve,shots_fired,"
                 "mean_damage_per_shot,zero_damage_shots,zero_damage_shots_pct,"
                 "shots_to_first_2000_hp,seconds_from_trigger_to_first_2000_hp,total_damage,mean_dps_excluding_waits\n"
              << std::fixed << std::setprecision(6);
    for (const auto& trial : trials) {
        for (int model=0;model<4;++model) {
            const auto variant=static_cast<district::WeaponVariant>(model);
            if (!district::weaponVariantAvailable(trial.weapon,variant)) continue;
            for (int distance : distances) measure(trial,variant,distance);
        }
    }
}
