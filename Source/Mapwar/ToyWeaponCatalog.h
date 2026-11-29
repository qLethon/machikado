#pragma once

// Included inside namespace district, after every variant has a copy of its starter.
// Docs/WeaponVariants.md records the Japanese Lv0 measurements and cross-version inputs.
constexpr void configureWeaponCatalog(WeaponCatalog& catalog,WeaponAvailability& available) {
    using V=WeaponVariant;
    auto equip=[&](Weapon slot,V variant,const char* name,int damage,int drawFrames) -> WeaponDefinition& {
        available[int(slot)][int(variant)]=true;
        auto& gun=catalog[int(slot)][int(variant)];
        gun.stats.name=name;
        gun.stats.damage=damage;
        gun.stats.drawFrames=drawFrames;
        return gun;
    };

    auto machineGun=[&](V variant,const char* name,int body,int head,int draw,int rate,AmmoSpec ammo,
                        float legs,int firstSpread,int fullSpread,float tangentStep,float recovery) {
        auto& gun=equip(Weapon::MachineGun,variant,name,body,draw);
        gun.stats.headHit=head;
        gun.stats.interval=firingInterval(rate);
        gun.ammo=ammo;
        gun.behavior.lowerBodyScale=legs;
        gun.behavior.firstSpreadShot=firstSpread;
        gun.behavior.burstLimit=fullSpread;
        gun.behavior.burstStep=tangentStep;
        gun.behavior.burstRecovery=recovery;
    };
    machineGun(V::Quick,"クイック・マシンガン",284,0,26,950,{40,80,1.f},
               1.f,2,4,.00814649f,.35f);
    machineGun(V::Custom,"カスタム・マシンガン",305,421,28,945,{35,70,1.25f},
               1.f,4,14,.00301577f,1.9f/6.f);
    machineGun(V::Heavy,"ブラスト・マシンガン",328,554,31,945,{30,60,1.5f},
               .77f/.84f,3,10,.00480202f,.4f);

    auto shotgun=[&](V variant,const char* name,int contactDamage,int draw,int rate,AmmoSpec ammo,
                     float spread,float falloff) {
        auto& gun=equip(Weapon::Shotgun,variant,name,contactDamage,draw);
        gun.stats.interval=firingInterval(rate);
        gun.ammo=ammo;
        gun.behavior.spreadDegrees=spread;
        gun.behavior.falloffMetres=falloff;
    };
    shotgun(V::Quick,"クイック・ショットガン",2842,22,700,{3,6,90.f/60},5.2f,22.f);
    shotgun(V::Custom,"カスタム・ショットガン",3042,27,640,{3,6,70.f/60},4.5f,22.f);
    shotgun(V::Heavy,"ブラスト・ショットガン",3540,32,580,{2,8,100.f/60},3.8f,21.f);

    auto& rifle=equip(Weapon::Rifle,V::Custom,"カスタム・ライフル",1300,31);
    rifle.stats.headHit=3000;

    const float lightWalk=walkSpeed*188.f/239.f, heavyWalk=walkSpeed*188.f/290.f;
    const float customWalk=heavyWalk+(lightWalk-heavyWalk)*(540.f-500.f)/(570.f-500.f);
    auto gatling=[&](V variant,const char* name,int damage,int draw,int warmupFrames,int roundsPerHeat,
                     float movingSpeed,float spread) {
        auto& gun=equip(Weapon::Gatling,variant,name,damage,draw);
        gun.stats.movement.activeSpeedCap=movingSpeed;
        gun.behavior.spreadDegrees=spread;
        gun.behavior.falloffMetres=40.f;
        auto& heat=gun.behavior.heat;
        heat.warmupSeconds=warmupFrames/60.f;
        // Cross the threshold between the last permitted round and the next shot.
        heat.increasePerSecond=heat.limit/((roundsPerHeat-.5f)*gun.stats.interval);
    };
    gatling(V::Quick,"ライト・ガトリング",724,36,54,84,lightWalk,3.f);
    gatling(V::Custom,"カスタム・ガトリング",828,45,73,84,customWalk,4.f);
    gatling(V::Heavy,"ヘビー・ガトリング",972,54,91,40,heavyWalk,5.f);

    auto launcher=[&](Weapon slot,V variant,const char* name,int splash,int direct,int draw,int rate,
                      AmmoSpec ammo,float radius,float falloff) -> ProjectileSpec& {
        auto& gun=equip(slot,variant,name,splash,draw);
        gun.stats.interval=firingInterval(rate);
        gun.ammo=ammo;
        gun.stats.radius=radius;
        auto& shot=gun.behavior.projectile;
        shot.directDamage=direct;
        shot.blastFalloffMetres=falloff;
        return shot;
    };
    launcher(Weapon::Bazooka,V::Quick,"クイック・バズーカ",400,2000,34,585,{3,6,1.55f},2.8f,3.6f)
        .speed=walkSpeed*188.f/40.f;
    launcher(Weapon::Bazooka,V::Custom,"カスタム・バズーカ",440,2300,39,500,{3,6,1.80f},3.3f,4.f)
        .speed=walkSpeed*188.f/34.f;
    launcher(Weapon::Bazooka,V::Heavy,"バースト・バズーカ",480,2600,44,420,{2,8,2.05f},3.8f,4.1f)
        .speed=walkSpeed*188.f/29.f;
    launcher(Weapon::Grenade,V::Quick,"クイック・グレネード",600,1500,29,635,{3,6,1.f},3.85f,4.15f)
        .fuseSeconds=.7f;
    launcher(Weapon::Grenade,V::Custom,"カスタム・グレネード",700,1550,34,570,{3,6,1.25f},4.5f,4.8f)
        .fuseSeconds=1.f;
    launcher(Weapon::Grenade,V::Heavy,"バースト・グレネード",800,1600,39,500,{2,8,1.5f},4.85f,4.93f)
        .fuseSeconds=1.3f;
}
