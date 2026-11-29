#include "MapwarRoom.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarLoadoutRoomTest,"Mapwar.Gameplay.EquipmentReplication",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarLoadoutRoomTest::RunTest(const FString&) {
    using namespace district;
    Round world;
    world.gridWidth=24; world.nav.assign(24*24,2); world.elev.assign(24*24,0);
    world.player={0,0,eyeHeight(0)}; world.screen=Screen::Map;
    auto local=world;
    FMapwarRoom host,guest;
    host.Master=true; host.LocalId=0; host.Stage=ERoomStage::Lobby;
    guest.LocalId=1; guest.Stage=ERoomStage::Lobby;
    host.DistrictStates.Add(0,ERoomDistrictState::Ready);
    host.DistrictStates.Add(1,ERoomDistrictState::Ready);
    host.LocalDistrictStatus=guest.LocalDistrictStatus=ERoomDistrictState::Ready;
    host.District={1,MapKind::City,0,0,TEXT("0123456789abcdef0123456789abcdef")};
    host.Runners.Add(0); host.Runners.Add(1);
    const Loadout chosen{WeaponVariant::Starter,WeaponVariant::Quick,WeaponVariant::Custom,
        WeaponVariant::Custom,WeaponVariant::Heavy,WeaponVariant::Quick,WeaponVariant::Heavy};
    host.SelectLoadout(chosen);
    guest.SelectLoadout(chosen);
    host.Line(TEXT("DATA 1 LOADOUT 0 1 2 2 3 1 3"),world);
    TestTrue(TEXT("The host validates and stores every selected variant"),host.SeatLoadouts[1]==chosen);
    TestEqual(TEXT("A guest quick magazine is not truncated to the starter capacity"),
        host.Runners[1].Sim.ammo[int(Weapon::MachineGun)].loaded,weaponDefinition(Weapon::MachineGun,WeaponVariant::Quick).ammo.capacity);
    host.Line(TEXT("DATA 1 LOADOUT 0 1 2 1 3 1 3"),world);
    TestTrue(TEXT("An unavailable rifle variant rejects the whole request"),host.SeatLoadouts[1]==chosen);
    host.Line(TEXT("DATA 1 LOADOUT 0 8 2 2 3 1 3"),world);
    TestTrue(TEXT("An invalid variant cannot partly change a loadout"),host.SeatLoadouts[1]==chosen);

    void *read=nullptr,*write=nullptr;
    if (!TestTrue(TEXT("Equipment messages use the normal peer stream"),FPlatformProcess::CreatePipe(read,write))) return false;
    auto deliver=[&](TFunction<void()> send) {
        host.WritePipe=write; send(); host.WritePipe=nullptr;
        TArray<FString> lines;
        FPlatformProcess::ReadPipe(read).ParseIntoArrayLines(lines);
        for (auto& line:lines) if (line.RemoveFromStart(TEXT("SEND 1 ")))
            guest.Line(TEXT("DATA 0 ")+line,local);
    };
    deliver([&]{host.BroadcastLoadouts();});
    TestTrue(TEXT("The guest has the same authoritative equipment before spawning"),
        guest.LoadoutFor(0)==chosen && guest.LoadoutFor(1)==chosen && local.loadout==chosen);
    host.Spawn(1,world);
    TestTrue(TEXT("Network spawn retains the selected definitions"),host.Runners[1].Sim.loadout==chosen);
    host.Stage=guest.Stage=ERoomStage::Playing;
    host.RoundId=guest.RoundId=1;
    host.Deadline=FPlatformTime::Seconds()+100;
    host.Line(TEXT("DATA 1 LOADOUT 0 0 0 0 0 0 0"),world);
    guest.SelectLoadout({});
    host.SelectLoadout({});
    TestTrue(TEXT("Neither peer changes an active life by submitting a new loadout"),
        host.SeatLoadouts[1]==chosen && guest.LocalLoadout()==chosen && host.LocalLoadout()==chosen);
    host.Runners[1].Sim.player={0,0,eyeHeight(0)};
    host.PredictingPeers.Add(1); host.GatlingStatePeers.Add(1); host.AccuracyPeers.Add(1);
    guest.Prediction=true;
    deliver([&]{host.Snapshot(world);});
    TestTrue(TEXT("The spawn snapshot and prediction correction agree on the variant"),
        local.loadout==chosen && local.ammo[int(Weapon::MachineGun)].loaded==weaponDefinition(Weapon::MachineGun,WeaponVariant::Quick).ammo.capacity);
    auto& runner=host.Runners[1];
    runner.Sim.accuracy.burstShots=10;
    runner.Sim.weapon=Weapon::MachineGun;
    // A selected custom gun permits its own, longer burst progression.
    auto custom=chosen; custom[int(Weapon::MachineGun)]=WeaponVariant::Custom;
    runner.Sim.setLoadout(custom);
    runner.Sim.accuracy.burstShots=std::min(10,runner.Sim.weaponBehavior(Weapon::MachineGun).burstLimit);
    local.setLoadout(custom);
    guest.SeatLoadouts[1]=custom;
    deliver([&]{host.SendCorrection(1,runner);});
    TestEqual(TEXT("Prediction accepts the selected gun's burst bound"),local.accuracy.burstShots,runner.Sim.accuracy.burstShots);

    for (auto variant:{WeaponVariant::Quick,WeaponVariant::Custom,WeaponVariant::Heavy}) {
        local.projectiles.clear(); local.trails.clear();
        const auto launch=launchToy(800+int(variant),0,Weapon::Grenade,{0,0,10},{1,0,0},variant);
        deliver([&]{host.SendProjectile(1,launch);});
        if (!TestTrue(TEXT("A variant projectile reaches the guest"),local.projectiles.size()==1)) {
            FPlatformProcess::ClosePipe(read,write); return false;
        }
        const auto& received=local.projectiles.front();
        TestTrue(TEXT("The wire event preserves the projectile definition"),received.variant==variant);
        TestEqual(TEXT("The initial fuse comes from the selected grenade"),received.fuse,weaponBehavior(Weapon::Grenade,variant).projectile.fuseSeconds);
        auto late=launch;
        late.bounces=1; late.age=.2f; late.fuse=launch.fuse*.4f;
        deliver([&]{host.SendProjectile(1,late);});
        TestTrue(TEXT("A late variant grenade preserves its armed state and remaining timer"),
            local.projectiles.front().variant==variant && local.projectiles.front().fuseRunning());
        TestEqual(TEXT("The guest does not restart the fuse"),local.projectiles.front().fuse,late.fuse,.0001f);
    }
    local.blasts.clear();
    guest.Line(TEXT("DATA 0 B 1 900 6 0 0 0 3"),local);
    TestTrue(TEXT("A replicated blast uses the selected radius"),
        !local.blasts.empty() && local.blasts.back().variant==WeaponVariant::Heavy);
    host.Stage=ERoomStage::Results;
    host.DistrictStates.Add(2,ERoomDistrictState::Ready);
    host.Line(TEXT("DATA 2 LOADOUT 0 1 2 2 3 1 3"),world);
    TestTrue(TEXT("A peer joining the results screen selects equipment for the next match"),host.SeatLoadouts[2]==chosen);
    host.ReturnToLobby(world);
    TestTrue(TEXT("Returning to the lobby keeps equipment for the next round"),
        host.Runners[1].Sim.loadout==chosen && host.Runners[2].Sim.loadout==chosen && host.LocalLoadout()==chosen);
    // The host may start before a guest's last lobby edit arrives. The guest
    // must keep its saved intent and submit it again on returning to the lobby.
    guest.SelectedLoadout=chosen;
    guest.Stage=ERoomStage::Results;
    guest.WritePipe=write;
    guest.Line(TEXT("DATA 0 S 1 0 0 0 10  0 0 0 1.4 0 0 0 0 0 2000 0 1 0  1 3 3 1.4 0 0 0 0 0 2000 0 1 0"),local);
    guest.WritePipe=nullptr;
    TestTrue(TEXT("Returning from a match resubmits a saved lobby edit"),
        FPlatformProcess::ReadPipe(read).Contains(TEXT("LOADOUT 0 1 2 2 3 1 3")));
    FPlatformProcess::ClosePipe(read,write);
    return true;
}
#endif
