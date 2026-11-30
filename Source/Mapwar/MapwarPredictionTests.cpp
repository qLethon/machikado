#include "MapwarRoom.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPredictionTest,"Mapwar.Gameplay.NetworkPrediction",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarPredictionTest::RunTest(const FString&) {
    district::Round world;
    world.mapKind=district::MapKind::Apartment;
    world.gridWidth=24; world.nav.assign(24*24,2); world.elev.assign(24*24,0);
    world.screen=district::Screen::Play;
    world.player={0,0,district::eyeHeight(0)};
    auto local=world;
    FMapwarRoom host,guest;
    host.Master=true; host.LocalId=0; guest.LocalId=1;
    host.RoundId=guest.RoundId=1; host.Stage=guest.Stage=ERoomStage::Playing;
    host.Deadline=FPlatformTime::Seconds()+100;
    host.Runners.Add(0); host.Runners.Add(1);
    auto& target=host.Runners[0].Sim;
    auto& player=host.Runners[1].Sim;
    target.player={5,0,world.player.z}; player.player=world.player;
    host.DistrictStates.Add(1,ERoomDistrictState::Ready);
    guest.LocalDistrictStatus=ERoomDistrictState::Ready;
    guest.Line(TEXT("DATA 0 PREDICT 1"),local);
    host.Line(TEXT("DATA 1 PREDICT 1"),world);
    host.Line(TEXT("DATA 1 GATSTATE 1"),world);
    host.Line(TEXT("DATA 1 AIMSTATE 1"),world);
    void *read=nullptr,*write=nullptr;
    if (!TestTrue(TEXT("Command stream opens"),FPlatformProcess::CreatePipe(read,write))) return false;
    auto take=[&](int peer) {
        TArray<FString> lines;
        FPlatformProcess::ReadPipe(read).ParseIntoArrayLines(lines);
        const FString prefix=FString::Printf(TEXT("SEND %d "),peer);
        lines.RemoveAll([&](FString& s){return !s.RemoveFromStart(prefix);});
        return lines;
    };
    auto controls=[&](float forward,bool shot,bool crouch=false,bool jump=false,int slot=INDEX_NONE,bool zoom=false) {
        guest.WritePipe=write;
        guest.Controls(local,forward,0,false,shot,jump,crouch,slot,false,false,zoom,false,false,1.f/128);
        guest.WritePipe=nullptr;
        return take(0);
    };
    auto deliver=[&](const TArray<FString>& lines) {
        for (const auto& line:lines) host.Line(TEXT("DATA 1 ")+line,world);
    };
    auto correct=[&] {
        host.WritePipe=write; host.Snapshot(world); host.WritePipe=nullptr;
        for (const auto& line:take(1)) guest.Line(TEXT("DATA 0 ")+line,local);
    };
    correct();
    player.weapon=district::Weapon::Gatling;
    player.gatling={41.5f,0,true}; correct();
    TestTrue(TEXT("Host correction restores overheat and blocks a guest shot"),local.gatling.overheated &&
        FMath::IsNearlyEqual(local.gatling.heat,41.5f) && !local.readyToFire());
    player.gatling={3.f,1.25f,false}; correct();
    TestTrue(TEXT("Guest resumes a retained spin after correction"),local.readyToFire() &&
        FMath::IsNearlyEqual(local.gatling.warmRemaining,1.25f));
    player.gatling={}; player.weapon=district::Weapon::MachineGun;
    player.accuracy={-1.f,.19f,3}; correct();
    TestTrue(TEXT("Correction restores machine gun burst spread"),local.accuracy.burstShots==3 &&
        FMath::IsNearlyEqual(local.accuracy.burstRecovery,.19f));
    player.accuracy={}; correct();
    auto capsule=district::launchToy(910,0,district::Weapon::Grenade,{0,0,10},{1,0,0});
    capsule.age=.3f;
    auto receiveProjectile=[&](const district::ToyProjectile& projectile) {
        host.WritePipe=write; host.SendProjectile(1,projectile); host.WritePipe=nullptr;
        for (const auto& line:take(1)) guest.Line(TEXT("DATA 0 ")+line,local);
    };
    receiveProjectile(capsule);
    if (!TestTrue(TEXT("A late observer receives an airborne, unarmed grenade without replaying the launch"),
        local.projectiles.size()==1 && !local.projectiles[0].fuseRunning() && local.trails.empty())) return false;
    capsule.bounces=1; receiveProjectile(capsule);
    TestTrue(TEXT("First contact arms the guest even at the instant the fuse is still full"),
        local.projectiles[0].fuseRunning() && local.projectiles[0].fuse==district::grenadeFuse);
    capsule.fuse=.2f; receiveProjectile(capsule);
    local.advanceProjectiles(.21f,{},false);
    TestTrue(TEXT("A guest continues the host's remaining fuse"),local.projectiles.empty());
    // Join while the grenade is tumbling, between two fixed simulation steps.
    auto rolling=world;
    rolling.projectiles={district::launchToy(912,0,district::Weapon::Grenade,
        {0,0,district::eyeHeight(0)},{.8660254f,0,-.5f})};
    rolling.advanceProjectiles(.173f,{});
    if (!TestTrue(TEXT("The authority has a live spinning grenade on the floor"),
        rolling.projectiles.size()==1 && rolling.projectiles[0].fuseRunning() &&
        district::dot(rolling.projectiles[0].body.spin,rolling.projectiles[0].body.spin)>.1f)) return false;
    const auto& snapshot=rolling.projectiles[0];
    receiveProjectile(snapshot);
    if (!TestEqual(TEXT("The late observer restores one tumbling grenade"),int(local.projectiles.size()),1)) return false;
    const auto& replica=local.projectiles[0];
    const auto spinError=district::difference(replica.body.spin,snapshot.body.spin);
    const float rotationDot=district::dot(replica.body.rotation.xyz,snapshot.body.rotation.xyz)
        +replica.body.rotation.w*snapshot.body.rotation.w;
    TestTrue(TEXT("The snapshot preserves spin, orientation and the partial physics step"),
        district::dot(spinError,spinError)<.000001f && FMath::Abs(rotationDot)>.99999f &&
        FMath::IsNearlyEqual(replica.body.remainder,snapshot.body.remainder,.000001f));
    for (int frame=0;frame<8;++frame) {
        rolling.advanceProjectiles(1.f/30,{},false);
        for (int substep=0;substep<4;++substep) local.advanceProjectiles(1.f/120,{},false);
    }
    if (!TestTrue(TEXT("Both simulations keep the armed grenade until its fuse ends"),
        rolling.projectiles.size()==1 && local.projectiles.size()==1)) return false;
    const auto offset=district::difference(rolling.projectiles[0].position,local.projectiles[0].position);
    TestTrue(TEXT("The late observer follows the host's post-contact path at a different frame rate"),
        district::dot(offset,offset)<.05f*.05f);
    local.advanceProjectiles(1.f,{},false);
    auto sky=world;
    sky.projectiles.push_back(district::launchToy(911,0,district::Weapon::Bazooka,{0,0,2},{0,0,1}));
    sky.advanceProjectiles(14.f,{});
    if (!TestTrue(TEXT("The late-join snapshot carries a rocket with more than 75 metres left"),
                  sky.projectiles.size()==1 && sky.projectiles.front().remaining>75.f)) return false;
    const auto& inFlight=sky.projectiles.front();
    receiveProjectile(inFlight);
    if (!TestTrue(TEXT("The guest receives the in-flight rocket without a second launch cue"),
                  local.projectiles.size()==1 && local.projectiles.front().serial==911 && local.trails.empty())) return false;
    TestEqual(TEXT("The guest restores the rocket's remaining distance"),local.projectiles.front().remaining,inFlight.remaining,.001f);
    TestEqual(TEXT("Remaining distance restores flight age on the guest"),local.projectiles.front().age,14.f,.005f);
    local.advanceProjectiles(5.95f,{},false);
    TestTrue(TEXT("The replicated rocket survives until its original lifetime elapses"),local.projectiles.size()==1);
    local.advanceProjectiles(.1f,{},false);
    TestTrue(TEXT("A late observer removes the rocket at the host deadline"),local.projectiles.empty() && local.blasts.empty());
    // Lose the first datagram, deliver the next two out of order, then cross a
    // reliable snapshot. A shot must reference exactly the pose the guest saw.
    host.Line(TEXT("DATA 1 MOTION 1"),world);
    auto motion=[&]() {
        host.WritePipe=write; host.PublishMovement(world); host.WritePipe=nullptr;
        FString packet=FPlatformProcess::ReadPipe(read).TrimStartAndEnd();
        packet.RemoveFromStart(TEXT("DGRAM 1 "));
        return TEXT("FASTDATA 0 ")+packet;
    };
    target.player.x+=1;
    const auto lost=motion();
    const auto beforeMove=player.player;
    player.player.y+=2;
    const auto newest=motion();
    const int newestView=host.ViewId;
    guest.Line(newest,local);
    guest.Line(lost,local);
    TestTrue(TEXT("Latest motion repairs a lost update and an older datagram cannot undo it"),
        guest.ViewId==newestView && guest.Seats[0].Position.x==target.player.x &&
        guest.Seats[1].Position.y==player.player.y && local.player.y==beforeMove.y);
    correct();
    guest.Line(newest,local);
    TestEqual(TEXT("A datagram from an earlier full view cannot rewind a newer snapshot"),guest.ViewId,host.FullViewId);
    const int stationary=host.ViewId;
    motion();
    TestEqual(TEXT("Stationary players generate no movement datagrams"),host.ViewId,stationary);
    host.WritePipe=write; host.Snapshot(world); host.WritePipe=nullptr;
    const auto baseline=take(1);
    target.player.x+=.25f;
    guest.Line(motion(),local);
    TestEqual(TEXT("A fast update waits for the full view it refers to"),guest.ViewId,stationary);
    for (const auto& line:baseline) guest.Line(TEXT("DATA 0 ")+line,local);
    TestTrue(TEXT("A datagram that overtakes its baseline is displayed as soon as the baseline arrives"),
        guest.ViewId==host.ViewId && guest.Seats[0].Position.x==target.player.x);
    target.player.x-=.25f;
    target.player.x-=1; player.player=beforeMove;
    correct();
    const auto walk=controls(1,false,true);
    TestTrue(TEXT("Walk and crouch respond before packets arrive"),local.player.x>0 && local.crouch>0 && player.player.x==0);
    deliver(walk);
    const float processed=player.player.x;
    deliver(walk);
    TestEqual(TEXT("Duplicate movement does not move the host twice"),player.player.x,processed);
    const auto jump=controls(1,false,false,true);
    TestTrue(TEXT("Jump predicts immediately"),local.airborne && local.verticalSpeed>0);
    player.player.y+=1;
    correct();
    TestTrue(TEXT("Correction keeps the pending jump and adopts the host offset"),
        guest.AckMove==1 && guest.Moves.Num()==1 && local.airborne && local.player.y==1);
    deliver(jump); correct();
    TestTrue(TEXT("Acknowledged movement converges and clears history"),
        guest.Moves.IsEmpty() && FMath::Abs(local.player.z-player.player.z)<.0001f);

    auto checkWeaponStep=[&](int slot,bool zoom,bool trigger,float expectedSpeed,bool airJump=false) {
        const float before=player.player.x;
        const auto input=controls(1,trigger,false,airJump,slot,zoom);
        TestEqual(TEXT("Guest predicts weapon speed before acknowledgement"),
            local.player.x-before,expectedSpeed/128.f,.0001f);
        host.Runners[1].BudgetTime-=.016; // Advance the host clock by this simulated frame.
        deliver(input);
        if (airJump) {
            const bool melee=slot==int(district::Weapon::Spade);
            TestEqual(TEXT("Guest uses the current weapon for an apartment air jump"),local.usedAirJump,melee);
            TestEqual(TEXT("Host enforces the same air jump on receipt"),player.usedAirJump,melee);
        }
        TestEqual(TEXT("Host simulates the same weapon speed"),player.player.x,local.player.x,.0001f);
        correct();
    };
    checkWeaponStep(int(district::Weapon::Rifle),true,false,2.3f,true);
    checkWeaponStep(int(district::Weapon::Spade),false,false,4.7f*1.14f,true);
    checkWeaponStep(int(district::Weapon::Gatling),false,false,4.7f);
    player.drawRemaining=0; correct();
    checkWeaponStep(INDEX_NONE,false,true,4.7f*188.f/290.f);
    checkWeaponStep(INDEX_NONE,false,false,4.7f);

    player.player={0,0,district::eyeHeight(0)}; player.airborne=player.usedAirJump=false; player.verticalSpeed=0;
    player.crouch=0; player.weapon=district::Weapon::Bazooka; player.fireCooldown=0; correct();
    const auto fire=controls(0,true);
    TestTrue(TEXT("Launcher flash, sound cue, ammo and projectile exist before the host receives the shot"),
        local.projectiles.size()==1 && local.projectiles.front().serial<0 && local.flash>0 &&
        local.trails.size()==1 && local.trails.front().audioPending && local.ammo[5].loaded==2 && world.projectiles.empty());
    host.WritePipe=write;
    for (const auto& line:fire) host.Line(TEXT("FASTDATA 1 ")+line,world);
    deliver(fire); host.WritePipe=nullptr;
    for (const auto& line:take(1)) guest.Line(TEXT("DATA 0 ")+line,local);
    correct();
    TestTrue(TEXT("Confirmed projectile adopts a server id without another flash or ammo charge"),
        world.projectiles.size()==1 && local.projectiles.size()==1 && local.projectiles.front().serial==world.projectiles.front().serial &&
        local.trails.size()==1 && local.ammo[5].loaded==2 && player.shots==1);
    const auto release=controls(0,false); deliver(release);
    player.fireCooldown=0; correct();
    const auto rejected=controls(0,true);
    player.fireCooldown=.5f;
    deliver(rejected); correct();
    TestTrue(TEXT("Host rejects an early second launch and restores ammo and projectile count"),
        world.projectiles.size()==1 && local.projectiles.size()==1 && local.ammo[5].loaded==2);

    player.weapon=district::Weapon::MachineGun; player.fireCooldown=0;
    target.player={5,0,world.player.z}; correct();
    const int view=host.ViewId; const int hp=target.health;
    target.player.y=4;
    host.Fire(world,1,0,0,0,view);
    TestTrue(TEXT("A recent visible target can be hit after moving sideways"),target.health<hp);
    const int hitHealth=target.health;
    player.fireCooldown=0; host.Views.Last().Time-=.3;
    host.Fire(world,1,0,0,0,view);
    TestEqual(TEXT("An expired view tests today's position"),target.health,hitHealth);
    host.Views.Last().Time=FPlatformTime::Seconds(); ++target.respawns; player.fireCooldown=0;
    host.Fire(world,1,0,0,0,view);
    TestEqual(TEXT("Rewind cannot hit the previous life"),target.health,hitHealth);
    --target.respawns; player.fireCooldown=0; target.protection=1;
    host.Fire(world,1,0,0,0,view);
    TestEqual(TEXT("Rewind respects current spawn protection"),target.health,hitHealth);
    for (auto weapon:{district::Weapon::Shotgun,district::Weapon::Spade,district::Weapon::Gatling}) {
        player.spinning=weapon==district::Weapon::Gatling;
        player.weapon=weapon; player.fireCooldown=0; correct();
        const auto oldShots=player.shots;
        const int trails=int(local.trails.size());
        const auto request=controls(0,true);
        TestEqual(TEXT("Pellets or swing appear before delivery"),int(local.trails.size())-trails,district::tracesPerShot(weapon));
        deliver(request); correct();
        TestEqual(TEXT("Host validates the predicted shot once"),player.shots,oldShots+1);
        TestEqual(TEXT("Reconciliation never replays visual effects"),int(local.trails.size())-trails,district::tracesPerShot(weapon));
    }
    target.protection=0; target.player.y=0; player.weapon=district::Weapon::MachineGun; player.fireCooldown=0; correct();
    const int blockedView=host.Views.Last().Id;
    world.nav[world.index(2,0)]=0; local.nav=world.nav;
    target.player.y=4;
    host.Fire(world,1,0,0,0,blockedView);
    TestEqual(TEXT("Static geometry stops a compensated hitscan"),target.health,hitHealth);
    player.player.x=1.99f; correct();
    const auto blocked=controls(1,false);
    deliver(blocked); correct();
    TestTrue(TEXT("Both simulations stop at the blocked cell"),local.player.x<2 && player.player.x<2);
    auto& runner=host.Runners[1]; runner.Budget=.04; runner.BudgetTime=FPlatformTime::Seconds();
    const int next=runner.MoveAck+1;
    const auto oldX=player.player.x;
    host.Line(FString::Printf(TEXT("DATA 1 MOVES 1 0 %d 100000 1 0 0 0 0 0 -100000"),next),world);
    TestTrue(TEXT("Host acknowledges but discards input exceeding elapsed server time"),runner.MoveAck==next+1 && oldX==player.player.x);
    host.Line(FString::Printf(TEXT("DATA 1 MOVES 1 4 %d 16000 1 0 0 0 0 0"),next+2),world);
    TestEqual(TEXT("Commands for another life are ignored"),runner.MoveAck,next+1);
    runner.Budget=.20; runner.BudgetTime=FPlatformTime::Seconds();
    player.fireCooldown=0;
    const int previousShots=player.shots;
    const int overlap=runner.MoveAck;
    const auto* beforeNetwork=host.PeerNetwork.Find(1);
    const uint64 quicLostBefore=beforeNetwork ? beforeNetwork->QuicLostPackets : 0;
    const int gapsBefore=beforeNetwork ? beforeNetwork->AppMoveGapEvents : 0;
    const int recoveredBefore=beforeNetwork ? beforeNetwork->AppMoveGapRecoveredEvents : 0;
    const int duplicatesBefore=beforeNetwork ? beforeNetwork->AppMoveDuplicateBatches : 0;
    // The later datagram may arrive before the command that it depends on.
    // This is an observed application gap, not proof of QUIC packet loss.
    const auto ahead=FString::Printf(TEXT("MOVES 1 0 %d 16000 4 576 0 0 0 0"),overlap+2);
    host.Line(TEXT("FASTDATA 1 ")+ahead,world);
    const auto* afterGap=host.PeerNetwork.Find(1);
    TestTrue(TEXT("An early movement datagram records a gap without advancing or firing"),
        afterGap && afterGap->AppMoveGapEvents==gapsBefore+1 &&
        afterGap->QuicLostPackets==quicLostBefore && runner.MoveAck==overlap && player.shots==previousShots);
    const auto recovery=FString::Printf(TEXT("MOVES 1 0 %d 16000 4 0 0 0 0 0 -16000 16000 4 576 0 0 0 0"),overlap);
    host.Line(TEXT("FASTDATA 1 ")+recovery,world);
    TestTrue(TEXT("Shot recovers a delayed preceding input without waiting for the stream"),
        runner.MoveAck==overlap+2 && player.shots==previousShots+1);
    const auto* afterRecovery=host.PeerNetwork.Find(1);
    TestTrue(TEXT("Accepting the missing command records gap recovery, not packet loss"),
        afterRecovery && afterRecovery->AppMoveGapRecoveredEvents==recoveredBefore+1 &&
        afterRecovery->QuicLostPackets==quicLostBefore);
    host.Line(TEXT("DATA 1 ")+recovery,world);
    TestEqual(TEXT("A restored reliable stream cannot fire that shot again"),player.shots,previousShots+1);
    const auto* afterDuplicate=host.PeerNetwork.Find(1);
    TestTrue(TEXT("A redundant reliable batch is recorded once as an application duplicate"),
        afterDuplicate && afterDuplicate->AppMoveDuplicateBatches==duplicatesBefore+1 &&
        afterDuplicate->QuicLostPackets==quicLostBefore);
    // Transport totals are cumulative for one connection. A reconnect may reset
    // them; a malformed helper report must not replace the last valid sample.
    host.Line(TEXT("NETSTAT 1 DIRECT 20000 100 2 10000 200 90 80 4 1"),world);
    host.Line(TEXT("NETSTAT 1 RELAY 40000 110 3 11000 300 100 90 5 2"),world);
    const auto* cumulative=host.PeerNetwork.Find(1);
    TestTrue(TEXT("A later transport sample carries cumulative packet loss and the current route RTT"),
        cumulative && cumulative->QuicSentPackets==110 && cumulative->QuicLostPackets==3 &&
        cumulative->RouteKind==TEXT("RELAY") && cumulative->TransportRttUs==40000);
    const int resetsBefore=cumulative ? cumulative->QuicCounterResets : 0;
    host.Line(TEXT("NETSTAT 1 DIRECT 25000 5 0 500 0 4 3 0 0"),world);
    const auto* reset=host.PeerNetwork.Find(1);
    TestTrue(TEXT("A restarted transport counter establishes a new baseline without negative loss"),
        reset && reset->QuicSentPackets==5 && reset->QuicLostPackets==0 &&
        reset->QuicCounterResets==resetsBefore+1);
    host.Line(TEXT("NETSTAT 1 RELAY 90000 5 6 500 600 4 3 0 0"),world);
    const auto* afterInvalid=host.PeerNetwork.Find(1);
    TestTrue(TEXT("An impossible transport loss report leaves the last valid counters and route intact"),
        afterInvalid && afterInvalid->QuicSentPackets==5 && afterInvalid->QuicLostPackets==0 &&
        afterInvalid->QuicCounterResets==resetsBefore+1 &&
        afterInvalid->RouteKind==TEXT("DIRECT") && afterInvalid->TransportRttUs==25000);
    const int serial=local.lastImpact+1;
    auto impact=[&](int id) { return FString::Printf(TEXT("H 1 %d 1 0 1 0 1 0"),id); };
    const auto count=local.impacts.size();
    guest.Line(TEXT("FASTDATA 0 ")+impact(serial+1),local);
    guest.Line(TEXT("FASTDATA 0 ")+impact(serial+1),local);
    TestTrue(TEXT("An early hit is visible once without advancing the ordered stream"),
        local.impacts.size()==count+1 && local.lastImpact==serial-1);
    guest.Line(TEXT("DATA 0 ")+impact(serial),local);
    guest.Line(TEXT("DATA 0 ")+impact(serial+1),local);
    guest.Line(TEXT("FASTDATA 0 ")+impact(serial),local);
    TestTrue(TEXT("An older missing impact and its later neighbour both survive reordering exactly once"),
        local.impacts.size()==count+2 && local.lastImpact==serial+1 && local.impacts.back().serial==serial+1);
    const int oldShots=local.shots;
    const auto receipt=FString::Printf(TEXT("FASTDATA 0 SHOT 1 0 %d %d %d"),guest.SentMove,oldShots+1,local.hits);
    guest.Line(receipt,local); guest.Line(receipt,local);
    correct();
    TestEqual(TEXT("A snapshot or duplicate cannot roll back or replay an acknowledged shot"),local.shots,oldShots+1);
    FMapwarRoom tap;
    auto tapping=world;
    tapping.weapon=district::Weapon::MachineGun;
    tapping.fireCooldown=tapping.drawRemaining=0;
    const auto ammo=tapping.ammo[int(tapping.weapon)].loaded;
    tap.Predict(tapping,1.f/240,0,0,64,0);
    tap.Predict(tapping,1.f/240,0,0,0,0);
    TestTrue(TEXT("A 240 FPS press and release spanning a tick preserves the exact shot time"),
        tap.LocalShots==1 && tapping.ammo[int(tapping.weapon)].loaded==ammo-1 && tap.Moves.Num()==3 &&
        tap.Moves[0].Micros==4166 && tap.Moves[1].Micros==3646 && tap.Moves[2].Micros==521);
    FMapwarRoom quickChange;
    quickChange.LocalId=1;
    auto quickShotgun=world;
    quickShotgun.player={0,0,district::eyeHeight(0)};
    quickShotgun.weapon=district::Weapon::Shotgun;
    quickShotgun.ammo=district::spawnAmmo();
    quickShotgun.drawRemaining=quickShotgun.fireCooldown=0;
    constexpr float quickTick=1.f/128;
    const float shotgunInterval=quickShotgun.weaponStats().interval;
    quickChange.Predict(quickShotgun,quickTick,0,0,64,0);
    TestTrue(TEXT("Predicted shotgun fire starts the original shot interval"),
        quickChange.LocalShots==1 && quickShotgun.fireCooldown>shotgunInterval-quickTick &&
        quickShotgun.ammo[int(district::Weapon::Shotgun)].loaded==3);
    quickChange.Predict(quickShotgun,quickTick,0,0,64,3);
    TestTrue(TEXT("Reselecting the shotgun cannot clear its predicted shot interval"),
        quickChange.LocalShots==1 && quickShotgun.fireCooldown>shotgunInterval-2*quickTick);
    quickChange.Predict(quickShotgun,quickTick,0,0,64,1);
    quickChange.Predict(quickShotgun,quickTick,0,0,64,3);
    TestTrue(TEXT("A predicted switch away and back clears cycling but starts the shotgun draw"),
        quickChange.LocalShots==1 && quickShotgun.weapon==district::Weapon::Shotgun &&
        quickShotgun.fireCooldown<=0 && quickShotgun.drawRemaining>0);
    for (int frame=0;frame<44;++frame) quickChange.Predict(quickShotgun,quickTick,0,0,64,0);
    TestTrue(TEXT("Holding fire cannot shoot before the predicted shotgun draw completes"),
        quickChange.LocalShots==1 && quickShotgun.drawRemaining>0);
    for (int frame=0;frame<3;++frame) quickChange.Predict(quickShotgun,quickTick,0,0,64,0);
    TestTrue(TEXT("Predicted quick change fires before the original shotgun interval expires"),
        quickChange.LocalShots==2 && quickShotgun.ammo[int(district::Weapon::Shotgun)].loaded==2 &&
        50*quickTick<shotgunInterval);
    for (int fps : {30,60,144,240}) {
        FMapwarRoom fixed;
        auto simulation=world;
        for (int frame=0;frame<fps;++frame)
            fixed.Predict(simulation,1.f/fps,1,0,0,0);
        TestEqual(TEXT("A second of movement produces 128 steps at every render rate"),fixed.NextMove,128);
        int micros=0;
        for (const auto& move:fixed.Moves) micros+=move.Micros;
        TestEqual(TEXT("Integer command durations preserve exactly one second"),micros,1000000);
    }
    FPlatformProcess::ClosePipe(read,write);
    return true;
}
#endif
