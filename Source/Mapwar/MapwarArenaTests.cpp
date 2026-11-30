#include "District.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPickupTest,"Mapwar.Gameplay.EliminationPickups",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarPickupTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.gridWidth=12; game.nav.assign(144,2); game.elev.assign(144,0);
    auto& victim=game.bots[0];
    const Point death{3,5,7};
    const Participants players{&game,&victim};
    for (const auto mode:{Mode::FreeForAll,Mode::CaptureBattery}) {
        game.mode=mode;
        game.battery.join(0); game.battery.join(1);
        const auto initialSeed=game.randomState;
        int heals=0;
        for (int i=0;i<3000;++i) {
            victim={}; victim.player=death;
            game.hurt(game,&victim,maxHealth,players,Weapon::Rifle,death);
            if (!TestTrue(TEXT("One pickup per rival eliminated"),game.pickups.size()==1)) return false;
            const auto& item=game.pickups.begin()->second;
            if (item.position.x!=death.x || item.position.y!=death.y || std::abs(item.position.z)>.001f)
                { AddError(TEXT("Airborne victim's item missed the ground under the kill")); return false; }
            heals+=item.kind==PickupKind::Health;
            game.pickups.clear();
        }
        TestTrue(TEXT("Health accounts for two thirds of seeded kills"),heals>1900 && heals<2100);
        if (mode==Mode::CaptureBattery)
            TestEqual(TEXT("Rolling supplies leaves the pending respawn draw unchanged"),game.randomState,initialSeed);
    }
    game.health=maxHealth;
    game.hurt(game,&game,maxHealth,players,Weapon::Bazooka,game.player);
    TestTrue(TEXT("Self eliminations leave no item"),game.pickups.empty());
    game.mode=Mode::Explore;
    victim={}; game.hurt(game,&victim,maxHealth,players,Weapon::Rifle,death);
    TestTrue(TEXT("Exploration leaves no item"),game.pickups.empty());

    game.mode=Mode::FreeForAll;
    game.player=victim.player={3,5,eyeHeight(0)};
    game.pickups.emplace(1,Pickup{PickupKind::Health,{3,5,0}});
    game.health=0; victim.health=maxHealth;
    game.collectPickups(players);
    TestTrue(TEXT("Dead and full-health runners leave the kit available"),game.pickups.size()==1);
    game.health=victim.health=500;
    game.collectPickups(players);
    TestTrue(TEXT("Only one living runner receives 800 HP"),game.health==1300 && victim.health==500 && game.pickups.empty());
    game.pickups.emplace(2,Pickup{PickupKind::Health,{3,5,0}});
    game.collectPickups(players);
    TestEqual(TEXT("Healing stops at maximum HP"),game.health,maxHealth);
    game.pickups.emplace(3,Pickup{PickupKind::Ammo,{3,5,0}});
    game.collectPickups(players);
    TestTrue(TEXT("Full inventories leave ammunition available"),game.pickups.size()==1);
    for (size_t i=1;i<game.ammo.size();++i) game.ammo[i]={0,1,.75f};
    game.player.z+=4;
    game.collectPickups(players);
    TestTrue(TEXT("Runner on a higher floor cannot collect"),game.pickups.size()==1);
    game.player.z-=4;
    game.collectPickups(players);
    TestTrue(TEXT("Ammo is consumed"),game.pickups.empty());
    for (size_t i=1;i<game.ammo.size();++i) {
        const auto& mag=game.ammo[i];
        TestTrue(TEXT("Every gun has a full magazine and reserve immediately"),
            mag.loaded==ammoSpecs[i].capacity && mag.reserve==ammoSpecs[i].reserve && mag.reloading==0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarRocketSmokeTest,"Mapwar.Gameplay.RocketSmoke",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarRocketSmokeTest::RunTest(const FString&) {
    using namespace district;
    auto simulate=[](Weapon weapon,int steps,bool authority) {
        Round g;
        g.gridWidth=24; g.nav.assign(24*24,2); g.elev.assign(24*24,0);
        g.screen=Screen::Play;
        g.projectiles.push_back(launchToy(7,0,weapon,{0,0,3},{.8f,0,-.6f}));
        for (int i=0;i<steps;++i) {
            g.ageTrails(.25f/steps);
            g.advanceProjectiles(.25f/steps,{},authority);
        }
        return g;
    };
    auto host=simulate(Weapon::Bazooka,1,true);
    auto guest=simulate(Weapon::Bazooka,30,false);
    if (!TestTrue(TEXT("A floor hit leaves a trail on host and guest after the rocket is removed"),
                  host.projectiles.empty() && guest.projectiles.empty() && host.rocketSmoke.size()>5 &&
                  host.rocketSmoke.size()==guest.rocketSmoke.size())) return false;
    for (size_t i=0;i<host.rocketSmoke.size();++i) {
        const auto& a=host.rocketSmoke[i]; const auto& b=guest.rocketSmoke[i];
        TestEqual(TEXT("Puff position is independent of render rate"),a.position.x,b.position.x,.001f);
        TestEqual(TEXT("Puff age accounts for time after impact within a frame"),a.age,b.age,.001f);
        TestTrue(TEXT("The trail stops at the floor"),a.position.z>=0);
    }
    const auto first=guest.rocketSmoke.front();
    guest.ageTrails(.15f);
    TestTrue(TEXT("Smoke stays where the rocket passed"),
             !guest.rocketSmoke.empty() && guest.rocketSmoke.front().position.x==first.position.x);
    guest.ageTrails(RocketSmokePuff::duration);
    TestTrue(TEXT("The last puff dissipates"),guest.rocketSmoke.empty());
    host.clearEffects();
    TestTrue(TEXT("Starting a new round clears old smoke"),host.rocketSmoke.empty());
    auto rocket=launchToy(8,1,Weapon::Bazooka,{0,0,2},{1,0,0});
    host.projectiles.push_back(rocket);
    host.receiveBlast(8,Weapon::Bazooka,{4,0,2});
    if (!TestTrue(TEXT("Launch and impact delivered together still draw the traveled path"),
        host.projectiles.empty() && !host.rocketSmoke.empty() && host.rocketSmoke.back().position.x>3.6f)) return false;
    const auto firstCount=host.rocketSmoke.size();
    rocket.serial=9;
    host.projectiles.push_back(rocket);
    host.advanceProjectiles(.2f,{},false);
    if (!TestTrue(TEXT("The second rocket has passed the future impact point"),!host.projectiles.empty())) return false;
    host.bindRocketMuzzle(9,{.7f,.3f,-.2f});
    TestTrue(TEXT("Muzzle binding reaches smoke already emitted in the firing frame"),
        host.rocketSmoke.back().muzzleOffset.y==.3f && host.rocketSmoke.front().muzzleOffset.y==0);
    TestTrue(TEXT("The visual rocket converges on the simulated trajectory"),
        rocketVisualPoint(rocket.position,host.projectiles.back().muzzleOffset,8.f).y==rocket.position.y);
    host.receiveBlast(9,Weapon::Bazooka,{2,0,2});
    TestTrue(TEXT("A late impact trims only the overshooting rocket"),
        host.rocketSmoke.size()==firstCount+size_t(2.f/RocketSmokePuff::spacing) && host.rocketSmoke.back().position.x<=2.f);
    TestTrue(TEXT("Grenades leave no rocket smoke"),simulate(Weapon::Grenade,8,true).rocketSmoke.empty());
    host.clearEffects();
    host.weapon=Weapon::Bazooka;
    host.player={0,0,eyeHeight(0)};
    host.pitch=pi*.5f;
    Runner bystander;
    bystander.player={1.5f,0,host.player.z+20.f*rocketSpeed};
    Participants players{&host,&bystander};
    host.pulse(host,players);
    host.advanceProjectiles(19.95f,players);
    if (!TestTrue(TEXT("A vertical rocket stays in flight after passing the former range limit"),
                  host.projectiles.size()==1 && host.projectiles[0].position.z>host.player.z+75.f)) return false;
    TestEqual(TEXT("The unobstructed rocket reaches the height set by its speed"),host.projectiles[0].position.z,
              host.player.z+19.95f*rocketSpeed,.03f);
    host.advanceProjectiles(.1f,players);
    TestTrue(TEXT("At twenty seconds the rocket disappears without a blast or damage"),
             host.projectiles.empty() && host.blasts.empty() && bystander.health==maxHealth && host.hits==0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarWeaponMovementTest,"Mapwar.Gameplay.WeaponMovement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarWeaponMovementTest::RunTest(const FString&) {
    using namespace district;
    Round map;
    map.gridWidth=24; map.nav.assign(24*24,2); map.elev.assign(24*24,0);
    Runner runner;
    auto speed=[&](bool sprint=false,bool crouched=false,bool scoped=false) {
        runner.player={0,0,eyeHeight(runner.crouch)};
        runner.move(map,.05f,1,1,sprint,crouched,false,scoped);
        return std::hypot(runner.player.x,runner.player.y)/.05f;
    };
    for (size_t slot=0;slot<weapons.size();++slot) {
        runner.equip(static_cast<Weapon>(slot));
        const float scale=runner.weapon==Weapon::Spade ? 1.14f : 1.f;
        const FString name=UTF8_TO_TCHAR(runner.weaponStats().name);
        TestEqual(name+TEXT(" walk immediately after switch"),speed(),4.7f*scale,.001f);
        TestEqual(name+TEXT(" sprint"),speed(true),8.f*scale,.001f);
        TestEqual(name+TEXT(" crouch overrides sprint"),speed(true,true),2.3f,.001f);
    }
    runner.equip(Weapon::Rifle);
    TestEqual(TEXT("Scope caps sprint"),speed(true,false,true),2.3f,.001f);
    TestEqual(TEXT("Closing the scope restores walking speed"),speed(),4.7f,.001f);
    runner.equip(Weapon::Gatling);
    runner.setGatlingTrigger(true);
    TestEqual(TEXT("Holding fire during draw does not slow the runner"),speed(),4.7f,.001f);
    runner.advanceFireCooldown(1);
    runner.setGatlingTrigger(true);
    TestEqual(TEXT("Spin-up immediately caps sprint"),speed(true),4.7f*188.f/290.f,.001f);
    runner.advanceFireCooldown(gatlingWarmup);
    TestTrue(TEXT("The gatling finishes warming up"),runner.readyToFire());
    runner.startShot(runner.weapon);
    TestEqual(TEXT("Sustained fire uses the same walking cap"),speed(),4.7f*188.f/290.f,.001f);
    TestEqual(TEXT("Crouching while firing uses crouch speed"),speed(true,true),2.3f,.001f);
    runner.setGatlingTrigger(false);
    TestEqual(TEXT("Releasing fire restores sprint"),speed(true),8.f,.001f);
    runner.ammo[int(runner.weapon)].loaded=1;
    runner.setGatlingTrigger(true);
    runner.advanceFireCooldown(gatlingWarmup);
    TestTrue(TEXT("The final round can fire"),runner.readyToFire());
    runner.startShot(runner.weapon);
    runner.setGatlingTrigger(true);
    TestEqual(TEXT("Holding an empty gatling permits normal movement"),speed(),4.7f,.001f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarSelfBlastTest,"Mapwar.Gameplay.LauncherSelfDamage",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarSelfBlastTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.nav.assign(grid*grid,2);
    game.elev.assign(grid*grid,0);
    const Point origin{0,0,eyeHeight(0)};
    for (auto weapon : {Weapon::Bazooka,Weapon::Grenade}) {
        game.start(0,0);
        game.player=origin; game.weapon=weapon; game.pitch=-pi*.5f;
        Participants alone{&game};
        game.pulse(game,alone);
        game.advanceProjectiles(.02f,alone);
        if (!TestTrue(TEXT("The shot leaves the owner without a contact hit"),
                      game.health==maxHealth && game.projectiles.size()==1)) return false;
        game.advanceProjectiles(.7f,alone);
        if (weapon==Weapon::Grenade)
            TestTrue(TEXT("The owner's capsule bounces past them before the fuse"),
                     !game.projectiles.empty() && game.projectiles[0].bounces>0 && game.health==maxHealth);
        game.advanceProjectiles(1.1f,alone);
        TestTrue(TEXT("Own floor blast damages and lifts once, without an enemy hit"),
                 game.health<maxHealth && game.health>maxHealth-game.weaponStats().damage &&
                 game.airborne && game.verticalSpeed>0 && game.hits==0 && game.blasts.size()==1 &&
                 game.impacts.size()==1 && game.impacts[0].attacker==0 && game.impacts[0].victim==0);
        AddInfo(FString::Printf(TEXT("%s foot shot dealt %d self damage"),UTF8_TO_TCHAR(game.weaponStats().name),
                                maxHealth-game.health));

        // Move before detonation. Cover, shield and radius use the target's current position.
        for (int i=0;i<3;++i) {
            Runner owner;
            owner.player=origin; owner.weapon=weapon;
            auto shot=launchToy(11,0,weapon,{0,0,.02f},{0,0,-1});
            if (weapon==Weapon::Grenade) { shot.resting=true; shot.velocity={}; shot.fuse=.01f; }
            game.projectiles={shot};
            if (i==0) owner.player.x=8;
            if (i==1) owner.protection=1;
            if (i==2) {
                Mesh wall; wall.batch.resize(2);
                wall.batch[1]={{1,-3,0},{1,3,0},{1,3,4},{1,-3,0},{1,3,4},{1,-3,4}};
                game.collision.build(wall,2,{}); owner.player.x=2;
            }
            game.advanceProjectiles(.05f,{&owner});
            TestTrue(TEXT("Leaving the radius, spawn protection and a wall each prevent self damage"),
                     game.projectiles.empty() && owner.health==maxHealth && !owner.airborne);
        }
        game.collision={};
        // Resolve a trade even if the opponent is the winning kill, in either seat order.
        for (int ownerId : {0,1}) {
            Runner owner,rival;
            owner.player=origin; owner.weapon=weapon; owner.health=1; owner.score=game.killLimit-1;
            rival.player={2,0,eyeHeight(0)}; rival.health=1;
            game.screen=Screen::Play; game.clearEffects(); owner.pitch=-pi*.5f;
            Participants players{}; players[ownerId]=&owner; players[1-ownerId]=&rival;
            game.pulse(owner,players);
            game.advanceProjectiles(2.f,players);
            TestTrue(TEXT("One explosion can eliminate its owner and opponent on the winning hit"),
                     owner.respawns==1 && rival.respawns==1 && owner.score==game.killLimit && owner.hits==1 &&
                     owner.shots==1 && owner.health==maxHealth && owner.protection>0 && game.screen==Screen::Result);
            if (!TestEqual(TEXT("Both deaths appear in the feed"),int(game.eliminations.size()),2)) return false;
            const auto& last=game.eliminations.back();
            TestTrue(TEXT("The feed identifies the self-elimination and its weapon"),
                     last.killer==ownerId && last.victim==ownerId && last.weapon==weapon);
        }
        game.screen=Screen::Play; game.clearEffects();
        Runner owner;
        owner.player=origin; owner.weapon=weapon; owner.pitch=-pi*.5f; owner.health=1; owner.score=game.killLimit-1;
        game.pulse(owner,{&owner}); game.advanceProjectiles(2.f,{&owner});
        TestTrue(TEXT("Self-elimination costs a life without advancing the winning score or accuracy"),
                 owner.health==maxHealth && owner.protection>0 && owner.respawns==1 &&
                 owner.score==game.killLimit-1 && owner.shots==1 && owner.hits==0 && game.screen==Screen::Play);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarLauncherKnockbackTest,"Mapwar.Gameplay.LauncherKnockback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarLauncherKnockbackTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.nav.assign(grid*grid,2);
    game.elev.assign(grid*grid,0);
    game.screen=Screen::Play;
    const float eye=eyeHeight(0);
    for (Weapon weapon : {Weapon::Bazooka,Weapon::Grenade}) {
        const auto& stats=weapons[int(weapon)];
        const auto& projectile=weaponBehavior(weapon).projectile;
        const bool rocket=weapon==Weapon::Bazooka;
        TestEqual(TEXT("A blast at the target origin applies the full splash value"),
                  blastDamage(stats,projectile,0),rocket ? 360 : 550);
        TestEqual(TEXT("Half the falloff distance retains three quarters of splash damage"),
                  blastDamage(stats,projectile,rocket ? 1.8f : 2.5f),rocket ? 270 : 412);
        TestEqual(TEXT("The explosion stops at its search radius"),blastDamage(stats,projectile,rocket ? 3.5f : 5.5f),0);
        TestEqual(TEXT("The final inner band follows the falloff distance of its launcher"),
                  blastDamage(stats,projectile,rocket ? 3.49f : 5.f),rocket ? 21 : 0);
        if (!rocket) TestEqual(TEXT("A grenade blast at two metres deals exactly 462"),
                               blastDamage(stats,projectile,2.f),462);
        float referenceDistance=0,referenceHeight=0;
        for (int fps : {30,60,120}) {
            Runner shooter,edge,shield;
            static_cast<Runner&>(game)={};
            game.player={0,0,eye};
            const int direct=directHitDamage(weapon);
            game.health=maxHealth+direct; // Keep the directly hit runner alive for the motion measurement.
            shooter.player={-3,0,eye}; shooter.weapon=weapon;
            shooter.face({0,0,eye-.65f});
            edge.player={0,3,eye};
            shield.player={0,-1,eye}; shield.protection=2;
            Participants players{&game,&shooter,&edge,&shield};
            game.pulse(shooter,players);
            const float dt=1.f/fps;
            for (int i=0;i<fps && !game.projectiles.empty();++i) game.advanceProjectiles(dt,players);
            if (!TestEqual(TEXT("The travelling round directly hit the local player"),
                           game.health,maxHealth)) return false;
            TestTrue(TEXT("Exposed shooter and opponents are pushed, the shielded runner is spared"),
                     shooter.airborne && shooter.health<maxHealth && shooter.blastVelocity.x<0 &&
                     !shield.airborne && shield.health==maxHealth && edge.airborne);
            const float lift=game.verticalSpeed;
            game.weapon=Weapon::Spade;
            game.jump();
            TestTrue(TEXT("Immediate air-jump cannot replace the impact"),game.verticalSpeed==lift && !game.usedAirJump);
            Runner resisting=game;
            resisting.yaw=pi;
            float peak=eye;
            for (int i=0;i<fps;++i) {
                game.move(game,dt,0,0,false);
                edge.move(game,dt,0,0,false);
                resisting.move(game,dt,1,0,true);
                peak=std::max(peak,game.player.z);
                if (i==fps/10-1)
                    TestTrue(TEXT("A head-on sprint cannot cancel the initial hit"),resisting.player.x>.4f);
            }
            const float distance=game.player.x,height=peak-eye;
            TestTrue(TEXT("A full hit visibly launches, lands and restores steering"),
                     distance>1.8f && height>.85f && !game.airborne && !resisting.airborne &&
                     resisting.blastRecovery==0 && resisting.player.x<-2.f);
            TestTrue(TEXT("A grazing blast pushes outwards a shorter distance"),
                     edge.player.y>3.1f && edge.player.y-3<distance && maxHealth-edge.health<direct);
            if (fps==30) { referenceDistance=distance; referenceHeight=height; }
            else TestTrue(TEXT("Launch distance and apex agree at 30, 60 and 120 fps"),
                          std::abs(distance-referenceDistance)<.02f && std::abs(height-referenceHeight)<.02f);
        }
        // A floor impact below the target (or a capsule expiring there) has no sideways bias.
        Runner owner,target;
        owner.player={-9,0,eye}; target.player={0,0,eye+.20f};
        auto shot=launchToy(19,0,weapon,{0,0,.04f},{0,0,-1});
        if (weapon==Weapon::Grenade) { shot.resting=true; shot.velocity={}; shot.fuse=.01f; }
        game.projectiles={shot};
        game.advanceProjectiles(.05f,{&owner,&target});
        target.move(game,.1f,0,0,false);
        TestTrue(TEXT("A blast centred at the feet pops the target upwards"),
                 target.player.z>eye+.55f && target.health>maxHealth-weapons[int(weapon)].damage &&
                 target.health<maxHealth && std::hypot(target.player.x,target.player.y)<.01f);
        AddInfo(FString::Printf(TEXT("%s direct hit: %.2f m out in one second, %.2f m apex"),
                                UTF8_TO_TCHAR(weapons[int(weapon)].name),referenceDistance,referenceHeight));
    }
    Mesh room;
    room.batch.resize(2);
    room.batch[1]={{-6,-4,0},{4,-4,0},{4,4,0},{-6,-4,0},{4,4,0},{-6,4,0},
                   {1,-4,0},{1,4,0},{1,4,4},{1,-4,0},{1,4,4},{1,-4,4}};
    game.collision.build(room,2,{});
    Runner shooter,target,covered,exposed;
    shooter.weapon=Weapon::Bazooka; shooter.player={-4,0,eye};
    target.player={0,0,eye}; target.health=maxHealth+rocketDirectDamage; covered.player={1.5f,0,eye};
    exposed.player={0,1.5f,eye};
    Participants players{&shooter,&target,&covered,&exposed};
    game.pulse(shooter,players);
    game.advanceProjectiles(.2f,players);
    TestTrue(TEXT("Splash reaches an exposed runner standing on the collision mesh floor"),
             exposed.health<maxHealth && exposed.airborne);
    for (int frame=0;frame<60;++frame) target.move(game,1.f/60,0,0,false);
    TestTrue(TEXT("The displaced body stops at the wall and a sheltered rival stays put"),
             target.player.x>.3f && target.player.x<1.f && covered.health==maxHealth && !covered.airborne);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarArenaTest,"Mapwar.Gameplay.WholeDistrict",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarArenaTest::RunTest(const FString&) {
    using namespace district;
    Round G;
    G.nav.assign(grid*grid,0);
    G.elev.assign(grid*grid,0);
    // A road across the whole map, two short side streets and a disconnected island.
    for (int x=1; x<grid-1; ++x) G.nav[50*grid+x] = 2;
    for (int y=40; y<50; ++y) {
        G.nav[y*grid+40] = 2;
        G.nav[y*grid+60] = 2;
    }
    G.nav[210*grid+120] = 2;
    const auto west = G.standingAt(40*grid+40), east = G.standingAt(40*grid+60);
    G.start(east.x,east.y);
    TestEqual(TEXT("Only connected ground is eligible"),int(G.arenaCells.size()),grid-2+20);
    bool SawWestEnd=false, SawEastEnd=false;
    for (int i=0; i<256; ++i) {
        const auto p = G.arenaSpawn({&G});
        SawWestEnd |= p.x < -200;
        SawEastEnd |= p.x > 200;
        if (!TestTrue(TEXT("Spawns leave room between players"),std::hypot(p.x-east.x,p.y-east.y)>=60.f)) return false;
    }
    TestTrue(TEXT("Both ends of the district receive spawns"),SawWestEnd && SawEastEnd);
    G.bots[0].player = west;
    G.bots[1].protection = 100;
    G.nextBotShot = {61,61};
    TestFalse(TEXT("Buildings hide the rival across the block"),G.clear(west,east));
    for (int i=0; i<720; ++i) G.update(1.f/60,0,0,false);
    TestTrue(TEXT("CPU follows the road around the block"),G.bots[0].player.x > east.x-2.f &&
             G.bots[0].distanceWalked > 50.f);
    const auto island = G.standingAt(210*grid+120);
    G.start(island.x,island.y);
    TestTrue(TEXT("Single-cell spawns stay walkable and distinct"),G.arenaCells.size()==1 &&
             G.free(G.bots[0].player.x,G.bots[0].player.y) && G.bots[0].player.x!=G.player.x);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarWeaponZonesTest,"Mapwar.Gameplay.WeaponHitZones",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarWeaponZonesTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.nav.assign(grid*grid,2);
    game.elev.assign(grid*grid,0);
    game.start(0,0);
    game.player={0,0,eyeHeight(0)};
    Runner target;
    Participants players{&game,&target};
    game.weapon=Weapon::Shotgun;
    target.player={3.5f,0,eyeHeight(0)};
    game.face({3.5f,0,eyeHeight(0)-.5f});
    const int closeDamage=game.traceWeapon(0,game,players)[1].amount;
    TestTrue(TEXT("Ten close torso pellets roll their own damage"),closeDamage>=600 && closeDamage<=750);
    TestTrue(TEXT("One trigger pull makes ten trails and one sound"),game.trails.size()==10 &&
             std::count_if(game.trails.begin(),game.trails.end(),[](const auto& t){ return t.audioPending; })==1);
    for (int shot=0;shot<4 && target.respawns==0;++shot) {
        const int before=target.health;
        game.pulse(game,players);
        game.advanceFireCooldown(game.weaponStats().interval);
        if (!target.respawns) TestTrue(TEXT("Close volleys apply the rolled pellet total to HP"),
                                      before-target.health>=600 && before-target.health<=750);
    }
    TestTrue(TEXT("A full-health runner survives two volleys and the magazine eliminates once"),
             target.respawns==1 && game.score==1 && game.hits>=3 && game.hits<=4);
    target.protection=0;
    // Six cartridges select pattern 2. Pellet 5 sits at 12% of the four-degree cone.
    auto& shotgun=game.ammo[int(Weapon::Shotgun)];
    shotgun.loaded=2; shotgun.reserve=4;
    const auto innerPellet=game.shotOffset(5);
    const auto outerPellet=game.shotOffset(6);
    const float innerRadius=std::hypot(innerPellet[0],innerPellet[1]);
    const float outerRadius=std::hypot(outerPellet[0],outerPellet[1]);
    TestEqual(TEXT("The inner pellet uses the loaded pattern radius"),innerRadius,std::tan(.48f*pi/180.f),1.e-6f);
    TestEqual(TEXT("The next pellet uses its own angular displacement"),outerRadius,std::tan(.96f*pi/180.f),1.e-6f);
    TestEqual(TEXT("The loaded pellets preserve their 134 and 316 degree azimuths relative to each other"),
              innerPellet[0]*outerPellet[0]+innerPellet[1]*outerPellet[1],
              innerRadius*outerRadius*std::cos(182.f*pi/180.f),1.e-8f);
    for (int distance : {24,32}) {
        target.player={float(distance),0,eyeHeight(0)};
        game.face({float(distance),0,eyeHeight(0)-.5f});
        const int damage=game.traceWeapon(0,game,players)[1].amount;
        TestTrue(TEXT("Distant pellets still deal multiples of 60 beyond the visual trail"),damage>=60 && damage%60==0 && damage<600);
    }
    for (float crouch : {0.f,.5f,1.f}) for (float lift : {0.f,1.2f}) {
        target.crouch=crouch;
        target.player={5,0,eyeHeight(crouch)+lift};
        for (Weapon weapon : {Weapon::MachineGun,Weapon::Rifle}) {
            game.weapon=weapon;
            game.trackScope(weapon==Weapon::Rifle,rifleFocusSeconds);
            game.face(target.player);
            const auto head=game.traceWeapon(0,game,players)[1];
            TestTrue(TEXT("A head hit tracks pose and elevation"),head.headshot &&
                     head.amount==(weapon==Weapon::Rifle ? 2000 : 421));
            game.face(along(target.player,{0,0,-1},.45f));
            const auto torso=game.traceWeapon(0,game,players)[1];
            TestTrue(TEXT("A torso hit uses ordinary damage in the same pose"),!torso.headshot &&
                     torso.amount==(weapon==Weapon::Rifle ? 1000 : 302));
        }
    }
    game.weapon=Weapon::MachineGun;
    for (int shot=1;shot<=4;++shot) {
        game.startShot(Weapon::MachineGun);
        TestEqual(TEXT("Machine gun reaches full dispersion on the fourth shot"),game.accuracy.burstShots,shot);
        const auto spread=game.shotOffset(0);
        TestTrue(TEXT("Only the first shot of a burst is straight"),(spread[0]==0 && spread[1]==0)==(shot==1));
        game.advanceFireCooldown(game.weaponStats().interval);
    }
    game.advanceFireCooldown(.25f);
    TestEqual(TEXT("Pausing restores first-shot accuracy"),game.accuracy.burstShots,0);
    game.weapon=Weapon::Rifle;
    game.trackScope(false,0);
    game.face(target.player);
    const auto hip=game.traceWeapon(0,game,players)[1];
    TestTrue(TEXT("Unscoped rifle scatters and cannot score a full-power headshot"),
             game.shotOffset(0)[0]!=0 && !hip.headshot && hip.amount<=100);
    game.trackScope(true,rifleFocusSeconds);
    game.airborne=true;
    TestTrue(TEXT("Jumping scatters a focused rifle"),game.shotOffset(0)[0]!=0);
    game.padMotion.vx=4;
    TestEqual(TEXT("Jump pad preserves rifle focus"),game.shotOffset(0)[0],0.f);
    game.airborne=false; game.padMotion={};
    game.fireCooldown=0;
    game.pulse(game,players);
    TestTrue(TEXT("A rifle headshot from full health awards a confirmed headshot and a kill"),
             game.score==2 && target.respawns==2 && !game.impacts.empty() && game.impacts.back().headshot);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarWeaponVariantTest,"Mapwar.Gameplay.WeaponVariantLoadout",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarWeaponVariantTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.nav.assign(grid*grid,2); game.elev.assign(grid*grid,0);
    Loadout selection{};
    for (size_t i=0;i<selection.size();++i) {
        const auto slot=static_cast<Weapon>(i);
        for (auto model:{WeaponVariant::Starter,WeaponVariant::Quick,WeaponVariant::Custom,WeaponVariant::Heavy}) {
            const bool listed=model==WeaponVariant::Starter ||
                (slot!=Weapon::Spade && (slot!=Weapon::Rifle || model==WeaponVariant::Custom));
            if (!TestEqual(TEXT("Only documented slot and model combinations can be equipped"),
                           weaponVariantAvailable(slot,model),listed)) return false;
            if (!listed) continue;
            Runner user;
            Loadout choice{}; choice[i]=model;
            user.setLoadout(choice); user.equip(slot);
            const auto& definition=weaponDefinition(slot,model);
            TestTrue(TEXT("Every selectable model supplies its loadout and positive firing interval"),
                     user.loadout[i]==model && user.weaponStats().interval>0 && user.weaponStats().damage>0 &&
                     user.ammo[i].loaded==definition.ammo.capacity && user.ammo[i].reserve==definition.ammo.reserve);
            user.advanceFireCooldown(definition.stats.drawSeconds()+.01f);
            if (slot==Weapon::Gatling) {
                user.setGatlingTrigger(true);
                user.advanceFireCooldown(definition.behavior.heat.warmupSeconds+.01f);
            }
            TestTrue(TEXT("Each equipped variant can fire after its draw and spin-up"),user.readyToFire());
        }
    }
    selection[int(Weapon::Rifle)]=WeaponVariant::Quick;
    game.setLoadout(selection);
    TestTrue(TEXT("An unavailable rifle falls back to its starter"),
             !weaponVariantAvailable(Weapon::Rifle,WeaponVariant::Quick) &&
             game.loadout[int(Weapon::Rifle)]==WeaponVariant::Starter);
    selection[int(Weapon::MachineGun)]=WeaponVariant::Heavy;
    selection[int(Weapon::Shotgun)]=WeaponVariant::Quick;
    selection[int(Weapon::Rifle)]=WeaponVariant::Custom;
    selection[int(Weapon::Gatling)]=WeaponVariant::Heavy;
    selection[int(Weapon::Grenade)]=WeaponVariant::Heavy;
    game.setLoadout(selection);
    game.start(0,0);
    if (!TestTrue(TEXT("Starting a match preserves the selected weapon in each slot"),game.loadout==selection)) return false;
    auto& shells=game.ammo[int(Weapon::Shotgun)];
    TestTrue(TEXT("The quick shotgun starts with its own magazine and reserve"),shells.loaded==3 && shells.reserve==6);
    shells.loaded=1; game.reload(Weapon::Shotgun); game.advanceFireCooldown(game.ammoSpec(Weapon::Shotgun).reloadSeconds+.01f);
    TestTrue(TEXT("Reloading fills the chosen variant's capacity"),shells.loaded==3 && shells.reserve==4);
    game.setLoadout(selection,false);
    TestEqual(TEXT("Receiving a loadout preserves in-progress ammunition"),shells.reserve,4);
    Pickup ammoPickup{PickupKind::Ammo,{}};
    TestTrue(TEXT("An ammunition pickup restores the chosen reserve"),ammoPickup.apply(game) && shells.loaded==3 && shells.reserve==6);

    Runner shooter,target;
    shooter.setLoadout(selection);
    game.setLoadout({}); // Authority uses a different loadout from the firing runner.
    shooter.weapon=Weapon::MachineGun; shooter.player={0,0,eyeHeight(0)};
    target.player={2,0,eyeHeight(0)}; shooter.face(target.player);
    const int head=game.traceWeapon(0,shooter,{&shooter,&target})[1].amount;
    TestEqual(TEXT("The selected heavy machine gun applies its head damage"),head,shooter.weaponStats().headDamage());
    TestTrue(TEXT("The heavy machine gun has a different head result from the starter"),head!=weapons[int(Weapon::MachineGun)].headDamage());
    for (int shot=1;shot<=3;++shot) {
        shooter.startShot(shooter.weapon);
        const auto offset=shooter.shotOffset(0);
        TestTrue(TEXT("Blast machine gun dispersion starts on the third round"),(offset[0]!=0 || offset[1]!=0)==(shot==3));
    }
    shooter.equip(Weapon::Gatling); shooter.advanceFireCooldown(shooter.weaponStats().drawSeconds()+.01f);
    shooter.setGatlingTrigger(true);
    TestEqual(TEXT("Gatling spin-up uses the selected model"),shooter.fireCooldown,shooter.weaponBehavior(Weapon::Gatling).heat.warmupSeconds,.0001f);

    shooter.equip(Weapon::Grenade); shooter.advanceFireCooldown(shooter.weaponStats().drawSeconds()+.01f);
    game.pulse(shooter,{&shooter,&target});
    if (!TestTrue(TEXT("A launched projectile remembers its model"),game.projectiles.size()==1 &&
                  game.projectiles.front().variant==WeaponVariant::Heavy)) return false;
    const int direct=directHitDamage(Weapon::Grenade,WeaponVariant::Heavy);
    shooter.setLoadout({});
    game.advanceProjectiles(.12f,{&shooter,&target});
    TestTrue(TEXT("A grenade keeps its fired damage and blast model after a loadout change"),
             target.health==maxHealth-direct && game.blasts.size()==1 && game.blasts.front().variant==WeaponVariant::Heavy);
    game.receiveBlast(991,Weapon::Grenade,{},WeaponVariant::Custom);
    TestTrue(TEXT("A received explosion retains the host's model"),game.blasts.back().variant==WeaponVariant::Custom);

    for (Mode mode : {Mode::FreeForAll,Mode::CaptureBattery}) {
        game.mode=mode;
        game.battery.join(0); game.battery.join(1);
        target.setLoadout(selection);
        target.protection=0; target.ammo[int(Weapon::Shotgun)]={};
        const Participants players{&game,&target};
        game.hurt(game,&target,maxHealth,players,Weapon::Rifle,target.player);
        if (mode==Mode::CaptureBattery) game.advanceLifeTimers(batteryRespawnSeconds,players);
        const auto& replenished=target.ammo[int(Weapon::Shotgun)];
        TestTrue(TEXT("Respawning retains the selected models and refills their ammunition"),
                 target.health==maxHealth && target.loadout==selection && replenished.loaded==3 && replenished.reserve==6);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarMagazineTest,"Mapwar.Gameplay.MagazinesAndMelee",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarMagazineTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.nav.assign(grid*grid,2);
    game.elev.assign(grid*grid,0);
    game.start(0,0);
    const int loaded[]={0,35,4,1,120,3,3}, reserve[]={0,70,8,8,0,6,6};
    for (int i=0;i<int(game.ammo.size());++i)
        TestTrue(TEXT("Each toy starts with its listed magazine and reserve"),
            game.ammo[i].loaded==loaded[i] && game.ammo[i].reserve==reserve[i]);

    game.equip(Weapon::Shotgun);
    game.advanceFireCooldown(1.f);
    auto& shells=game.ammo[int(Weapon::Shotgun)];
    game.pulse(game,{&game});
    game.pulse(game,{&game});
    TestTrue(TEXT("A missed spread spends one shell and a cooldown click spends none"),
        shells.loaded==3 && shells.reserve==8 && game.shots==1 && game.trails.size()==shotgunPellets);
    game.reload(Weapon::Shotgun);
    game.advanceFireCooldown(.75f);
    game.reload(Weapon::Shotgun);
    game.pulse(game,{&game});
    TestTrue(TEXT("Repeated reload input preserves progress and blocks firing"),game.shots==1 && shells.reloading>0);
    game.equip(Weapon::Spade);
    game.advanceFireCooldown(.51f);
    TestTrue(TEXT("The holstered shotgun finishes and transfers only the missing shell"),shells.loaded==4 && shells.reserve==7);
    game.equip(Weapon::Shotgun);
    for (int n=0;n<12;++n) {
        game.advanceFireCooldown(2.f);
        game.pulse(game,{&game});
    }
    TestTrue(TEXT("Exactly twelve spreads per life, even with a partial last refill"),
        game.shots==12 && shells.loaded==0 && shells.reserve==0 && shells.reloading==0);
    auto& target=game.bots[0];
    target.player=along(game.player,{1,0,0},1.f);
    target.protection=0;
    game.yaw=game.pitch=0;
    game.equip(Weapon::Spade);
    game.advanceFireCooldown(1.f);
    Participants pair{&game,&target};
    game.pulse(game,pair);
    TestTrue(TEXT("One-handed hit deals 720"),target.health==maxHealth-720 && !game.heavySwing);
    game.pulse(game,pair,true);
    TestFalse(TEXT("Changing mouse buttons cannot bypass recovery"),game.heavySwing);
    game.advanceFireCooldown(1.f);
    target.health=maxHealth;
    const int life=target.respawns;
    game.pulse(game,pair,true);
    TestTrue(TEXT("A two-handed hit deals 2160, eliminates at full health and has its own recovery"),
        target.respawns==life+1 && game.heavySwing && game.fireCooldown==heavySwingInterval);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarWeaponsTest,"Mapwar.Gameplay.HealthAndWeapons",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarWeaponsTest::RunTest(const FString&) {
    using namespace district;
    Round G;
    G.nav.assign(grid*grid,2);
    G.elev.assign(grid*grid,0);
    G.start(0,0);
    TestEqual(TEXT("Full health at the start of a battle"),G.health,2000);
    G.bots[1].protection = 100;
    auto& rival = G.bots[0];
    TestEqual(TEXT("Seven selectable toy weapons"),int(weapons.size()),7);
    Round quickChange;
    quickChange.nav.assign(grid*grid,2);
    quickChange.elev.assign(grid*grid,0);
    quickChange.start(0,0);
    quickChange.equip(Weapon::Shotgun);
    const auto& shotgun=quickChange.weaponStats();
    quickChange.advanceFireCooldown(shotgun.drawSeconds()+.001f);
    const int shotsBefore=quickChange.shots;
    quickChange.shoot();
    if (!TestEqual(TEXT("Shotgun fires before a quick change"),quickChange.shots,shotsBefore+1)) return false;
    const float cooldownAfterShot=quickChange.fireCooldown;
    quickChange.equip(Weapon::Shotgun);
    quickChange.shoot();
    TestTrue(TEXT("Reselecting the shotgun keeps its shot interval"),
             quickChange.shots==shotsBefore+1 && quickChange.fireCooldown==cooldownAfterShot);
    quickChange.equip(Weapon::Spade);
    quickChange.equip(Weapon::Shotgun);
    quickChange.advanceFireCooldown(shotgun.drawSeconds()-.01f);
    quickChange.shoot();
    TestEqual(TEXT("Quick changing cannot fire during the shotgun draw"),quickChange.shots,shotsBefore+1);
    quickChange.advanceFireCooldown(.011f);
    quickChange.shoot();
    TestTrue(TEXT("Quick changing fires as soon as drawn, before the old shot interval"),
             quickChange.shots==shotsBefore+2 && shotgun.drawSeconds()+.001f<shotgun.interval);
    for (size_t slot=0;slot<weapons.size();++slot) {
        G.equip(static_cast<Weapon>(slot));
        const auto& stats=G.weaponStats();
        rival.protection=0;
        // Isolate the listed direct-hit damage from the shooter's own splash across repeated kills.
        const float range=isLauncher(G.weapon) ? 7.f : 1.5f;
        rival.player=along(G.player,{1,0,0},range);
        auto chest=rival.player;
        chest.z-=.5f;
        G.face(chest);
        rival.score=2;
        const int oldScore=G.score, oldLife=rival.respawns;
        const int previousImpact=G.lastImpact;
        const int direct=directHitDamage(G.weapon);
        const auto fire=[&] {
            G.trackScope(G.weapon==Weapon::Rifle,rifleFocusSeconds);
            G.shoot();
            if (isLauncher(G.weapon)) G.advanceProjectiles(.55f,G.soloPlayers());
        };
        const int beforeDraw=G.shots;
        G.shoot();
        G.advanceFireCooldown(stats.drawSeconds()-.005f);
        G.equip(G.weapon);
        G.shoot();
        TestTrue(TEXT("Neither attacks nor gatling spin-up start during a draw"),G.shots==beforeDraw && !G.spinning);
        G.advanceFireCooldown(.0051f);
        if (G.weapon==Weapon::Gatling) {
            const int before=G.shots;
            G.shoot();
            TestTrue(TEXT("Gatling starts with a spin-up"),G.spinning && before==G.shots);
            G.advanceFireCooldown(gatlingWarmup-.01f);
            G.equip(Weapon::Gatling);
            G.shoot();
            TestEqual(TEXT("Reselecting gatling preserves its warm-up"),G.shots,before);
            G.advanceFireCooldown(.011f);
        }
        fire();
        if (!TestEqual(TEXT("Each weapon confirms one impact per damaged opponent"),G.lastImpact,previousImpact+1)) return false;
        const auto& first=G.impacts.back();
        TestTrue(TEXT("Impact identifies the shooter and nearby victim contact"),
                 first.attacker==0 && first.victim==1 && std::hypot(first.position.x-chest.x,first.position.y-chest.y)<.6f);
        if (direct<maxHealth) {
            TestEqual(TEXT("Partial damage adds no kill-log entry"),G.lastElimination,oldScore);
            const auto& rules=weaponBehavior(G.weapon);
            const int loss=maxHealth-rival.health;
            if (rules.randomPermille>0)
                TestTrue(TEXT("Close pellets roll inside the configured damage variation"),
                         loss>=int(direct*.89f)-rules.pellets && loss<=int(direct*1.1f));
            else TestEqual(TEXT("A centered close hit applies direct damage once"),loss,direct);
            TestTrue(TEXT("A surviving opponent retains their life and score"),rival.respawns==oldLife && G.score==oldScore);
        } else TestEqual(TEXT("Direct bazooka eliminates on impact"),rival.respawns,oldLife+1);
        const int before=G.shots;
        G.equip(G.weapon);
        G.advanceFireCooldown(stats.interval-.01f);
        G.shoot();
        TestEqual(TEXT("Reselecting the current slot preserves its shot interval"),G.shots,before);
        G.advanceFireCooldown(.02f);
        for (int remainingShots=8;rival.respawns==oldLife && remainingShots>0;--remainingShots) {
            fire();
            G.advanceFireCooldown(std::max(stats.interval,G.ammo[slot].reloading));
        }
        TestTrue(TEXT("One elimination restores health and preserves the victim loadout"),G.score==oldScore+1 &&
                 rival.health==maxHealth && rival.respawns==oldLife+1 && rival.score==2 &&
                 rival.weapon==Weapon::Shotgun && rival.protection>0);
        TestTrue(TEXT("Kill log identifies the attacker, victim and weapon"),G.lastElimination==oldScore+1 &&
                 !G.eliminations.empty() && G.eliminations.back().killer==0 && G.eliminations.back().victim==1 &&
                 G.eliminations.back().weapon==G.weapon);
        const int lethalImpact=G.lastImpact;
        TestTrue(TEXT("The lethal impact stays at the contact before respawn"),
                 std::hypot(G.impacts.back().position.x-chest.x,G.impacts.back().position.y-chest.y)<.6f);
        rival.player=along(G.player,{1,0,0},1.5f);
        fire();
        TestEqual(TEXT("Spawn shield covers all seven weapon types"),rival.health,maxHealth);
        TestTrue(TEXT("Spawn shield produces no impact on the rival"),std::none_of(G.impacts.begin(),G.impacts.end(),
                 [lethalImpact](const DamageImpact& h){return h.serial>lethalImpact && h.victim==1;}));
    }
    // Finish the shots fired at the protected avatar before the independent flight cases.
    G.advanceProjectiles(2.f,{});
    G.ageTrails(5.01f);
    TestTrue(TEXT("Expired impact effects leave the scene"),G.impacts.empty());
    TestTrue(TEXT("Old kill-log entries expire"),G.eliminations.empty());
    G.equip(Weapon::MachineGun);
    G.advanceFireCooldown(G.weaponStats().drawSeconds());
    G.fireCooldown = rival.protection = 0;
    rival.player = along(G.player,{1,0,0},12.f);
    G.elev[G.index(G.player.x+6.f,G.player.y)] = 8.f;
    G.face(rival.player);
    TestFalse(TEXT("Raised terrain blocks damage before the target"),G.shoot());
    TestTrue(TEXT("Occluded shot produces no damage feedback"),G.impacts.empty());
    TestEqual(TEXT("Occluded rival keeps full health"),rival.health,maxHealth);

    G.elev.assign(grid*grid,0);
    G.equip(Weapon::Spade);
    G.advanceFireCooldown(G.weaponStats().drawSeconds());
    G.fireCooldown=0;
    G.yaw=G.pitch=0;
    rival.player=along(G.player,{.26f,.965f,0},1.8f);
    TestTrue(TEXT("Shovel reaches off-axis inside its forward arc"),G.shoot());
    G.fireCooldown=0;
    rival.player=along(G.player,{-1,0,0},1.f);
    TestFalse(TEXT("Shovel cannot reach behind the player"),G.shoot());
    G.fireCooldown=0;
    rival.player=along(G.player,{1,0,0},3.f);
    TestFalse(TEXT("Shovel cannot reach across the street"),G.shoot());

    G.equip(Weapon::Shotgun); G.fireCooldown=0; rival.health=maxHealth;
    G.advanceFireCooldown(G.weaponStats().drawSeconds());
    rival.player=along(G.player,{1,0,0},18.f);
    G.shoot();
    TestTrue(TEXT("Separated pellets deal partial damage at distance"),
             rival.health<maxHealth && rival.health>maxHealth-G.weaponStats().damage);
    G.equip(Weapon::Bazooka); G.fireCooldown=0; rival.health=maxHealth+rocketDirectDamage;
    G.advanceFireCooldown(G.weaponStats().drawSeconds());
    auto& second=G.bots[1];
    second.protection=0;
    second.player=along(rival.player,{0,1,0},2.f);
    G.face(rival.player);
    G.shoot();
    G.advanceProjectiles(.1f,G.soloPlayers());
    TestTrue(TEXT("Rocket travels before impact"),!G.projectiles.empty() && rival.health==maxHealth+rocketDirectDamage);
    G.advanceProjectiles(.8f,G.soloPlayers());
    TestTrue(TEXT("Direct and nearby targets take distinct explosion damage"),
             rival.health==maxHealth && second.health<maxHealth && maxHealth-second.health<G.weaponStats().damage);
    const float directKick=std::hypot(rival.blastVelocity.x,rival.blastVelocity.y);
    const float edgeKick=std::hypot(second.blastVelocity.x,second.blastVelocity.y);
    TestTrue(TEXT("Direct impact pushes harder than the outer blast"),directKick>edgeKick && edgeKick>0);
    const auto beforePush=rival.player;
    rival.move(G,1.f/30,0,0,false);
    TestTrue(TEXT("Blast displacement reaches the ordinary avatar controller"),
             rival.player.x>beforePush.x && rival.player.z>beforePush.z);
    G.equip(Weapon::Grenade); G.fireCooldown=0; G.yaw=G.pitch=0;
    G.advanceFireCooldown(G.weaponStats().drawSeconds());
    rival.protection=second.protection=3;
    G.shoot(); G.advanceProjectiles(.1f,G.soloPlayers());
    TestTrue(TEXT("Grenade initially rises above a level aim"),
             G.projectiles.size()==1 && G.projectiles[0].position.z>G.player.z);
    G.advanceProjectiles(.7f,G.soloPlayers());
    TestTrue(TEXT("Capsule rebounds from the street and continues until its fuse"),
             G.projectiles.size()==1 && G.projectiles.front().bounces>0 && G.projectiles.front().fuse>0);
    G.advanceProjectiles(1.f,G.soloPlayers());
    TestTrue(TEXT("Grenade discharges after its fuse"),G.projectiles.empty() && !G.blasts.empty() &&
             G.blasts.back().weapon==Weapon::Grenade && G.blasts.back().position.z<1.f);
    const Point origin{.2f,.2f,2.f};
    G.nav[G.index(3.f,.2f)]=0;
    auto testShot=launchToy(100,0,Weapon::Grenade,origin,{1,0,0});
    G.projectiles={testShot};
    G.advanceProjectiles(.14f,{},false);
    if (!TestTrue(TEXT("A remote capsule reflects off the wall before the blast packet arrives"),
                  G.projectiles.size()==1 && G.projectiles.front().bounces==1)) return false;
    const auto& reflected=G.projectiles.front();
    TestEqual(TEXT("A head-on wall hit reverses travel near the material rebound speed"),
              reflected.velocity.x,-.125f*testShot.velocity.x,.2f);
    TestTrue(TEXT("The off-centre wall contact also tumbles the convex capsule"),
             dot(reflected.body.spin,reflected.body.spin)>.1f);
    G.projectiles.clear();
    G.nav[G.index(3.f,.2f)]=2;
    rival.protection=0;

    auto resting=launchToy(101,0,Weapon::Grenade,rival.player,{});
    resting.position.z-=.4f; resting.velocity={}; resting.resting=true;
    G.projectiles={resting};
    G.advanceProjectiles(.01f,G.soloPlayers());
    TestTrue(TEXT("Touching a resting capsule triggers its discharge before the fuse"),
             G.projectiles.empty() && G.blasts.back().serial==101);

    // Sustained automatic fire must retain the configured rate across frame rates.
    for (auto weapon : {Weapon::MachineGun,Weapon::Gatling}) {
        for (int fps : {30,45,60,120}) {
            Runner shooter;
            shooter.weapon = weapon;
            shooter.spinning = weapon==Weapon::Gatling;
            shooter.player = G.player;
            const int elapsedSeconds = 3; // Inside one magazine, including the machine gun.
            for (int frame=0; frame<fps*elapsedSeconds; ++frame) {
                shooter.advanceFireCooldown(1.f/fps);
                G.pulse(shooter,{&shooter});
            }
            const int expected = FMath::CeilToInt(elapsedSeconds/shooter.weaponStats().interval);
            TestTrue(TEXT("Sustained fire matches the configured cadence to within one shot"),
                     FMath::Abs(shooter.shots-expected)<=1);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarGrenadeRollTest,"Mapwar.Gameplay.GrenadeRoll",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarGrenadeRollTest::RunTest(const FString&) {
    using namespace district;
    // See Docs/Reference/grenade-footage.md and grenade-code.json. The Japanese
    // side view gives ~11 m for one low shot. Check the envelope, not an exact
    // video distance: the shooter's equipment and the surface differ by game.
    struct Sample { int pitch; float minimum,maximum; };
    for (const Sample sample : {Sample{0,4.7f,12.f}, {-30,5.5f,10.f}, {-45,4.5f,10.f}, {89,-.5f,.7f}}) {
        float previousDistance=0;
        for (int fps : {30,60,120,128}) {
            Round game;
            game.nav.assign(grid*grid,2); game.elev.assign(grid*grid,0);
            game.screen=Screen::Play; game.player={0,0,eyeHeight(0)};
            game.weapon=Weapon::Grenade; game.pitch=sample.pitch*pi/180.f;
            game.pulse(game,{&game});
            if (!TestEqual(TEXT("One toy grenade launched"),int(game.projectiles.size()),1)) return false;
            const auto initial=game.projectiles.front();
            float contactX=0;
            bool armed=false;
            float earlyTravel=-1;
            for (int frame=0;frame<5*fps && !game.projectiles.empty();++frame) {
                const auto previous=game.projectiles.front();
                game.advanceProjectiles(1.f/fps,{});
                if (game.projectiles.empty()) continue;
                const auto& shot=game.projectiles.front();
                if (!armed && shot.fuseRunning()) {
                    // Locate contact inside the display frame using the fuse clock.
                    const float contactTime=shot.age-(initial.fuse-shot.fuse);
                    contactX=initial.position.x+initial.velocity.x*contactTime;
                    armed=true;
                }
                const float sampleFuse=initial.fuse-.30f;
                if (sample.pitch==0 && previous.fuse>sampleFuse && shot.fuse<=sampleFuse) {
                    const float t=(previous.fuse-sampleFuse)/(previous.fuse-shot.fuse);
                    earlyTravel=FMath::Lerp(previous.position.x,shot.position.x,t)-contactX;
                }
            }
            if (!TestTrue(TEXT("One burst follows contact"),armed && game.blasts.size()==1)) return false;
            const float distance=game.blasts[0].position.x-contactX;
            const FString label=FString::Printf(TEXT("%d degrees, %d fps, %.3f m from contact to burst"),sample.pitch,fps,distance);
            TestTrue(label,distance>=sample.minimum && distance<=sample.maximum);
            if (sample.pitch==0)
                TestEqual(TEXT("Travel in the first 0.30 s agrees with the Japanese side-view estimate"),
                          earlyTravel,5.9f,.7f);
            if (fps!=30) TestEqual(label+TEXT(" agrees across frame rates"),distance,previousDistance,.015f);
            previousDistance=distance;
        }
    }
    // A partly embedded capsule must consume time and leave room for other
    // projectiles even when a corner keeps reporting immediate contacts.
    Round corner;
    corner.screen=Screen::Play;
    corner.nav.assign(grid*grid,2); corner.elev.assign(grid*grid,0);
    Mesh walls; walls.batch.resize(2);
    walls.batch[1]={{1,-2,0},{1,2,0},{1,2,2},{1,-2,0},{1,2,2},{1,-2,2},
                    {-2,1,0},{2,1,2},{2,1,0},{-2,1,0},{-2,1,2},{2,1,2}};
    corner.collision.build(walls,2,{});
    corner.projectiles.push_back(launchToy(20,0,Weapon::Grenade,{.97f,.97f,.087f},{.52f,.56f,-.645f}));
    int contactCount=0;
    for (int frame=0;frame<65 && !corner.projectiles.empty();++frame) {
        corner.advanceProjectiles(1.f/60,{});
        if (corner.projectiles.empty()) break;
        const auto& shot=corner.projectiles.front();
        if (!TestTrue(TEXT("Simultaneous floor and wall overlaps have a bounded contact count"),
            shot.bounces-contactCount<=8)) return false;
        contactCount=shot.bounces;
    }
    TestTrue(TEXT("The wedged grenade still arms and bursts once"),
             contactCount>0 && corner.projectiles.empty() && corner.blasts.size()==1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarStarterWeaponsTest,"Mapwar.Gameplay.ToyStarterWeapons",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarStarterWeaponsTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.nav.assign(grid*grid,2); game.elev.assign(grid*grid,0);
    game.screen=Screen::Play; game.player={0,0,eyeHeight(0)};
    // Standing on a flat street. Solve the trajectory up to its first contact.
    for (int fps : {30,60,120}) {
        for (float pitch : {0.f,pi/4}) {
            game.clearEffects();
            game.weapon=Weapon::Grenade; game.fireCooldown=0; game.pitch=pitch;
            game.ammo=spawnAmmo(); game.pulse(game,{&game});
            if (!TestEqual(TEXT("One grenade leaves the launcher"),int(game.projectiles.size()),1)) return false;
            const auto initial=game.projectiles.front();
            const float scale=30.f/std::hypot(std::cos(pitch),std::sin(pitch)+.1f);
            const float vx=scale*std::cos(pitch), vz=scale*(std::sin(pitch)+.1f);
            TestEqual(TEXT("Launch speed includes the normalized upward aim offset"),initial.velocity.x,vx,.001f);
            TestEqual(TEXT("Launch vertical velocity includes the upward aim offset"),initial.velocity.z,vz,.001f);
            // The lower tip of the upright collision hull reaches the floor first.
            const float heightAboveFloor=initial.position.z-GrenadeBody::tip;
            const float contactTime=(vz+std::sqrt(vz*vz+2.f*27.5f*heightAboveFloor))/27.5f;
            float firstContact=-1,contactX=0,elapsed=0;
            for (int frame=0;!game.projectiles.empty() && frame<5*fps;++frame) {
                elapsed+=1.f/fps;
                game.advanceProjectiles(1.f/fps,{});
                if (!game.projectiles.empty()) {
                    const auto& shot=game.projectiles.front();
                    if (!shot.fuseRunning() && shot.fuse!=grenadeFuse) {
                        AddError(TEXT("Grenade consumed its fuse before hitting scenery")); return false;
                    }
                    if (shot.fuseRunning() && firstContact<0) {
                        firstContact=elapsed; contactX=shot.position.x;
                    }
                }
            }
            if (!TestTrue(TEXT("A bouncing grenade detonates once"),firstContact>0 && game.blasts.size()==1)) return false;
            TestEqual(TEXT("First contact follows gravity at 27.5 m/s squared"),firstContact,contactTime,1.1f/fps);
            TestEqual(TEXT("Horizontal displacement to contact follows the launch speed"),contactX,vx*contactTime,vx/fps+.03f);
            TestEqual(TEXT("The one-second fuse runs from the first bounce"),elapsed-firstContact,1.f,1.1f/fps);
            AddInfo(FString::Printf(TEXT("%d fps, %.0f degrees: first contact %.2f s, burst %.2f s at %.2f m"),
                fps,pitch*180/pi,firstContact,elapsed,game.blasts[0].position.x));
        }
    }
    game.weapon=Weapon::Gatling;
    // Steam 23873.4574 MicroGun, one confirmed body hit without equipment modifiers.
    // One cartridge has four 250-damage rays. The 1000 here is their pre-roll total.
    auto microGun=game.weaponStats();
    microGun.damage=1000;
    auto microGunRules=weaponBehavior(Weapon::Gatling);
    auto starterNoRoll=microGunRules;
    starterNoRoll.randomPermille=0;
    TestEqual(TEXT("One 175-damage starter ray at 36 metres truncates after subtraction"),
              pelletDamage(game.weaponStats(),starterNoRoll,36.f,false,false,true,0),112);
    struct RangeSample { float metres; int low,nominal,high; };
    for (const RangeSample reference : {RangeSample{0,245,250,254}, {15,229,234,238},
                                        {30,183,187,191}, {45,107,109,111}, {60,60,60,60}, {75,60,60,60}}) {
        microGunRules.randomPermille=0;
        TestEqual(TEXT("A neutral roll follows quadratic distance falloff and truncation"),
                  pelletDamage(microGun,microGunRules,reference.metres,false,false,true,0),reference.nominal);
        microGunRules.randomPermille=20;
        int low=1000,high=0;
        for (int sample=0;sample<1024;++sample) {
            const int hit=pelletDamage(microGun,microGunRules,reference.metres,false,false,true,sample);
            low=std::min(low,hit); high=std::max(high,hit);
        }
        TestEqual(TEXT("Steam MicroGun reaches its minimum signed roll"),low,reference.low);
        TestEqual(TEXT("Steam MicroGun reaches its maximum signed roll"),high,reference.high);
    }
    Runner target;
    float previousAverage=1000.f;
    for (int range : {3,15,30,45}) {
        target.player={float(range),0,eyeHeight(0)};
        auto torso=target.player; torso.z-=.45f; game.face(torso);
        game.ammo=spawnAmmo(); game.gatling={}; game.spinning=true; game.fireCooldown=0;
        int total=0;
        for (int shot=0;shot<50;++shot) {
            game.trails.clear(); game.startShot(game.weapon);
            total+=game.traceWeapon(0,game,{&game,&target})[1].amount;
            if (!TestTrue(TEXT("One cartridge emits four pellets and one audio cue"),game.trails.size()==4 &&
                std::count_if(game.trails.begin(),game.trails.end(),[](const auto& t){return t.audioPending;})==1)) return false;
        }
        const float average=total/50.f;
        AddInfo(FString::Printf(TEXT("Centered torso at %d m, mean over 50 cartridges: %.1f"),range,average));
        TestTrue(TEXT("The centered four-ray burst loses damage with distance"),average>0 && average<previousAverage);
        if (range==3) TestTrue(TEXT("Most of the close burst reaches the standing target"),average>400 && average<=768);
        if (range==45) TestTrue(TEXT("Only a fraction of the burst lands at 45 metres"),average<80);
        previousAverage=average;
    }
    Runner threshold;
    threshold.weapon=Weapon::Gatling;
    threshold.spinning=true; threshold.gatling.heat=925;
    threshold.advanceFireCooldown(.5f);
    TestTrue(TEXT("Exactly 1000 heat remains usable"),threshold.gatling.heat==1000 && !threshold.gatling.overheated);
    threshold.setGatlingTrigger(false);
    threshold.advanceFireCooldown(.25f);
    TestEqual(TEXT("Releasing the trigger cools 200 heat units per second"),threshold.gatling.heat,950.f,.001f);
    for (int fps : {30,60,120}) {
        Runner user;
        user.weapon=Weapon::Gatling; user.player=game.player;
        const auto fire=[&] {
            user.setGatlingTrigger(true);
            user.advanceFireCooldown(1.f/fps);
            game.pulse(user,{&user});
        };
        int frames=0;
        while (frames<8*fps && !user.gatling.overheated) { fire(); ++frames; }
        const int shotsAtLock=user.shots;
        if (!TestTrue(TEXT("Sustained fire overheats a partly loaded magazine"),user.gatling.overheated &&
            shotsAtLock>0 && user.ammo[int(user.weapon)].loaded==120-shotsAtLock)) return false;
        TestEqual(TEXT("Cold sustained fire crosses 1000 heat at 150 per second after spin-up"),
                  float(frames)/fps,gatlingWarmup+1000.f/150.f,2.f/fps);
        TestTrue(TEXT("The rounds fired before overheating follow the Japanese firing interval"),
                 std::abs(shotsAtLock-(1000.f/150.f)/user.weaponStats().interval)<=1);
        user.equip(Weapon::MachineGun); user.equip(Weapon::Gatling);
        for (int frame=0;frame<5*fps-1;++frame) fire();
        TestTrue(TEXT("Switching away and holding fire cannot skip the five-second penalty"),
                 user.shots==shotsAtLock && user.gatling.overheated && !user.spinning);
        for (int frame=0;frame<fps && user.shots==shotsAtLock;++frame) fire();
        TestTrue(TEXT("Cooling and a fresh spin-up restore fire"),user.shots==shotsAtLock+1 && user.spinning);
        user.setGatlingTrigger(false); user.advanceFireCooldown(.25f);
        game.pulse(user,{&user});
        TestEqual(TEXT("A brief release retains a completed spin-up"),user.shots,shotsAtLock+2);
        user.setGatlingTrigger(false); user.advanceFireCooldown(gatlingCoast+.01f);
        game.pulse(user,{&user});
        TestEqual(TEXT("A long pause requires a new spin-up"),user.shots,shotsAtLock+2);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarMeleeJumpTest,"Mapwar.Gameplay.MeleeDoubleJump",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarMeleeJumpTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.nav.assign(grid*grid,2);
    game.elev.assign(grid*grid,0);
    game.start(0,0);
    auto step=[&](float dt,bool jump=false) { game.update(dt,0,0,false,jump); };
    const float ground=game.player.z;
    step(.32f,true);
    const float singleHeight=game.player.z-ground;
    TestTrue(TEXT("Ground jump works with a gun"),singleHeight>1.f);
    const float ascent=game.verticalSpeed;
    for (int slot=1;slot<int(weapons.size());++slot) {
        game.equip(static_cast<Weapon>(slot));
        step(0,true);
        TestEqual(TEXT("Ranged weapons cannot boost in the air"),game.verticalSpeed,ascent);
    }
    game.equip(Weapon::Spade);
    step(.32f,true);
    TestTrue(TEXT("Switching to melee in the air adds a full second jump"),
        game.player.z-ground>singleHeight+1.f);
    const float secondAscent=game.verticalSpeed;
    game.equip(Weapon::Rifle);
    game.equip(Weapon::Spade);
    step(0,true);
    TestEqual(TEXT("Re-equipping melee cannot grant a third jump"),game.verticalSpeed,secondAscent);
    step(.8f);
    TestTrue(TEXT("Double jumper lands on the street"),!game.airborne && FMath::IsNearlyEqual(game.player.z,ground));
    step(.32f,true);
    step(.32f,true);
    TestTrue(TEXT("Landing restores the air jump"),game.player.z-ground>2.f);
    game.hurt(game.bots[0],&game,maxHealth,game.soloPlayers(),game.bots[0].weapon,game.player);
    const float spawn=game.player.z;
    step(.32f,true);
    step(.32f,true);
    TestTrue(TEXT("Respawn with melee restores both jumps"),game.respawns==1 && game.player.z-spawn>2.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarKillLimitTest,"Mapwar.Gameplay.KillLimit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarKillLimitTest::RunTest(const FString&) {
    using namespace district;
    Round G;
    G.nav.assign(grid*grid,2);
    G.elev.assign(grid*grid,0);
    for (int limit : killLimits) {
        G.killLimit=limit;
        G.start(0,0);
        auto& bot=G.bots[0];
        auto& other=G.bots[1];
        const bool cpuWins=limit==30;
        Runner& shooter=cpuWins ? bot : static_cast<Runner&>(G);
        Runner& target=cpuWins ? static_cast<Runner&>(G) : bot;
        shooter.player=G.roadSpawn(0,0);
        shooter.score=limit-2;
        shooter.equip(limit==20 ? Weapon::Bazooka : Weapon::Rifle);
        shooter.advanceFireCooldown(shooter.weaponStats().drawSeconds());
        for (int i=0;i<2;++i) {
            target.player=along(shooter.player,{1,0,0},3.f);
            shooter.advanceFireCooldown(shooter.weaponStats().interval);
            target.health=1;
            target.protection=shooter.fireCooldown=0;
            shooter.trackScope(shooter.weapon==Weapon::Rifle,rifleFocusSeconds);
            other.player=along(target.player,{0,1,0},1.f);
            other.health=i==0 ? maxHealth : 1;
            shooter.face(target.player);
            G.pulse(shooter,G.soloPlayers());
            G.advanceProjectiles(.4f,G.soloPlayers());
            TestEqual(TEXT("Only the first elimination at the goal counts"),shooter.score,limit-1+i);
            TestTrue(TEXT("Match ends exactly on the last required kill"),
                G.screen==(i==0 ? Screen::Play : Screen::Result) && G.seconds>0);
        }
        TestTrue(TEXT("Final death is recorded and the blast cannot overshoot the goal"),target.respawns==2 && other.respawns==0);
        const int shots=shooter.shots;
        shooter.fireCooldown=0;
        G.pulse(shooter,G.soloPlayers());
        TestEqual(TEXT("The result freezes combat"),shooter.shots,shots);
    }
    return true;
}
#endif
