#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Audio.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "MapwarRunner.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"
#include "UnrealClient.h"

namespace {
AMapwarController* Controller() {
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.WorldType == EWorldType::Game && Context.World())
            return Cast<AMapwarController>(Context.World()->GetFirstPlayerController());
    return nullptr;
}
district::Point DuelPosition(const district::Round& G, district::Point Origin,float separation=.75f) {
    // The scoring fixture needs a clear shot and room for the sprint/jump that follows.
    float Angle = 0;
    for (int I=0; I<8; ++I) {
        Angle = I*district::pi/4.f;
        if (G.clear(Origin,{Origin.x+8.f*std::cos(Angle),Origin.y+8.f*std::sin(Angle),0})) break;
        if (I==7) separation=.75f;
    }
    Origin.x += separation*std::cos(Angle);
    Origin.y += separation*std::sin(Angle);
    Origin.z = G.floorZ(Origin.x,Origin.y)+district::eyeHeight(0);
    return Origin;
}
void Key(AMapwarController* PC,FKey key,EInputEvent event) {
    PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
        key,event,FPlatformTime::Cycles64()));
}
void Tap(AMapwarController* PC,FKey key) { Key(PC,key,IE_Pressed); Key(PC,key,IE_Released); }
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarRaceTest,"Mapwar.Online.ModeRules",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarRaceTest::RunTest(const FString&) {
    auto* PC = Controller();
    if (!PC || !PC->LoadError.IsEmpty()) return false;
    auto G = PC->Game;
    FMapwarRoom Room;
    Room.Master = true; Room.LocalId = 0; Room.Stage = ERoomStage::Lobby;
    Room.Runners.Add(0);
    const FString hash=TEXT("0123456789abcdef0123456789abcdef");
    void* readPipe=nullptr;
    void* writePipe=nullptr;
    if (!TestTrue(TEXT("Can capture what a peer would receive"),FPlatformProcess::CreatePipe(readPipe,writePipe))) return false;
    for (const int sign : {-1,1}) {
        Room.SetHostDistrict(district::MapKind::Pin,sign*84.8765432,sign*179.1234567,hash);
        Room.WritePipe=writePipe;
        Room.SendDistrict(1);
        Room.WritePipe=nullptr;
        const FString wire=FPlatformProcess::ReadPipe(readPipe).TrimStartAndEnd();
        const FString expected=FString::Printf(TEXT("SEND 1 MAP %d 1 %d %d %s"),Room.District.Revision,
            sign*848765432,sign*1791234567,*hash);
        TestEqual(TEXT("The full signed E7 coordinate reaches a peer near the dateline"),wire,expected);
    }
    FPlatformProcess::ClosePipe(readPipe,writePipe);
    Room.SetHostDistrict(district::MapKind::City,0,0,hash);
    auto report=[&](int id,int revision,const FString& status) {
        Room.Line(FString::Printf(TEXT("DATA %d MAPSTATUS %d %s"),id,revision,*status),G);
    };
    Room.Line(TEXT("UP 1"),G);
    G.mode = district::Mode::FreeForAll;
    const int originalRevision=Room.District.Revision;
    Room.SetHostDistrict(district::MapKind::Pin,35.450001,139.631234,hash);
    report(1,originalRevision,hash);
    Room.Start(G,0,0);
    TestTrue(TEXT("An acknowledgement for the previous map cannot start the match"),Room.Stage==ERoomStage::Lobby);
    report(1,Room.District.Revision,TEXT("ffffffffffffffffffffffffffffffff"));
    Room.Start(G,0,0);
    TestTrue(TEXT("Different collision data blocks start"),Room.Stage==ERoomStage::Lobby && !Room.DistrictsReady());
    report(1,Room.District.Revision,TEXT("FAILED"));
    Room.Start(G,0,0);
    TestTrue(TEXT("A failed district load blocks start"),Room.Stage==ERoomStage::Lobby);
    report(1,Room.District.Revision,hash);
    Room.Start(G,0,0);
    if (!TestTrue(TEXT("The same two districts can start"),Room.Stage==ERoomStage::Playing)) return false;
    TestTrue(TEXT("Online FFA starts with fifteen minutes"),G.seconds>899.f && G.seconds<=900.f);
    if (!TestTrue(TEXT("Can inspect the room's idle traffic"),FPlatformProcess::CreatePipe(readPipe,writePipe))) return false;
    const double originalDeadline=Room.Deadline;
    Room.Deadline=FPlatformTime::Seconds()+district::ffaSeconds+2.;
    Room.WritePipe=writePipe;
    Room.Snapshot(G,true);
    const FString initial=FPlatformProcess::ReadPipe(readPipe);
    Room.Snapshot(G,false,true);
    const FString idle=FPlatformProcess::ReadPipe(readPipe);
    Room.Deadline=originalDeadline-2.;
    Room.Snapshot(G,false,true);
    const FString clockUpdate=FPlatformProcess::ReadPipe(readPipe);
    Room.Deadline=originalDeadline;
    Room.WritePipe=nullptr;
    FPlatformProcess::ClosePipe(readPipe,writePipe);
    TestTrue(TEXT("New seats and clock ticks send full state, idle ticks leave the stream free for impacts"),
             initial.Contains(TEXT("SEND 1 S ")) && idle.IsEmpty() && clockUpdate.Contains(TEXT("SEND 1 S ")));
    auto& Master = Room.Runners[0].Sim;
    auto& Guest = Room.Runners[1].Sim;
    if (PC->DistrictFolder.IsEmpty()) {
        TestTrue(TEXT("Kannai opponents start in separate parts of the district"),
                 std::hypot(Master.player.x-Guest.player.x,Master.player.y-Guest.player.y)>=60.f);
    }
    Master.player = DuelPosition(G,Guest.player);
    const auto Previous = Guest.player;
    Master.face(Previous);
    Room.Fire(G,0,0,Master.yaw,Master.pitch);
    Room.Snapshot(G);
    TestEqual(TEXT("Host publishes partial health"),Room.Seats[1].Health,district::maxHealth-Master.weaponStats().headDamage());
    TestEqual(TEXT("A nonlethal hit gives no point"),Room.Seats[0].Score,0);
    const int hitsToEliminate = FMath::DivideAndRoundUp(district::maxHealth,Master.weaponStats().headDamage());
    for (int i=1; i<hitsToEliminate; ++i) {
        Master.move(G,Master.weaponStats().interval,0,0,false);
        Room.Fire(G,0,0,Master.yaw,Master.pitch);
    }
    Room.Fire(G,1,0,Guest.yaw,Guest.pitch);
    Room.Snapshot(G);
    TestEqual(TEXT("Elimination scores for the shooter"),Room.Seats[0].Score,1);
    TestEqual(TEXT("Respawn restores full health"),Room.Seats[1].Health,district::maxHealth);
    TestEqual(TEXT("Victim respawns"),Room.Seats[1].Respawns,1);
    TestEqual(TEXT("Shot from a previous life is ignored"),Room.Seats[1].Shots,0);
    TestTrue(TEXT("Victim returns on walkable ground"),G.free(Guest.player.x,Guest.player.y));
    Master.fireCooldown = 0;
    Master.player = DuelPosition(G,Guest.player);
    Master.face(Guest.player);
    Room.Fire(G,0,0,Master.yaw,Master.pitch);
    TestEqual(TEXT("Respawn protection prevents damage"),Master.hits,hitsToEliminate);

    for (int slot=0;slot<int(district::weapons.size());++slot) {
        Room.Line(FString::Printf(TEXT("DATA 1 W 1 %d %d"),Guest.respawns,slot),G);
        Room.Snapshot(G);
        TestEqual(TEXT("All seven guest slots propagate to room seats"),int(Room.Seats[1].Weapon),slot);
    }
    Room.Line(FString::Printf(TEXT("DATA 1 W 1 %d 7"),Guest.respawns),G);
    TestEqual(TEXT("An eighth slot is ignored"),int(Guest.weapon),6);
    Room.Controls(G,0,0,false,false,true,false,int(district::Weapon::Spade));
    const float Takeoff=Master.verticalSpeed;
    Room.TickHost(G,.25f);
    const float Ascent=Master.verticalSpeed;
    Room.Controls(G,0,0,false,false,true,false,int(district::Weapon::Rifle));
    TestEqual(TEXT("Switching away from melee immediately disables the host's air jump"),Master.verticalSpeed,Ascent);
    if (!TestTrue(TEXT("Host remembers the spade during the rifle draw"),G.previousWeapon==district::Weapon::Spade)) return false;
    Room.Controls(G,0,0,false,false,true,false,int(*G.previousWeapon));
    TestEqual(TEXT("Switching to melee and jumping together boosts the host"),Master.verticalSpeed,Takeoff);
    const int HostShots=Master.shots;
    Room.Controls(G,0,0,false,true,false,false,int(district::Weapon::Rifle));
    Room.TickHost(G,.2f);
    Room.Controls(G,0,0,false,true,false,false,int(district::Weapon::MachineGun));
    Room.TickHost(G,Master.weaponStats().drawSeconds()-.01f);
    Room.Controls(G,0,0,false,true,false,false,int(district::Weapon::MachineGun));
    TestEqual(TEXT("Changing mid-draw waits for the new weapon's full draw"),Master.shots,HostShots);
    Room.TickHost(G,.011f);
    Room.Controls(G,0,0,false,true,false,false);
    Room.Controls(G,0,0,false,true,false,false,int(district::Weapon::MachineGun));
    TestEqual(TEXT("Host fires after the draw, then observes the shot interval"),Master.shots,HostShots+1);

    const float HostAimPitch=G.pitch;
    G.pitch=1.48f; // Keep the timing shots away from the guest and the match score.
    const int HostShotgunShots=Master.shots;
    Room.Controls(G,0,0,false,true,false,false,int(district::Weapon::Shotgun));
    const float HostShotgunDraw=Master.weaponStats().drawSeconds();
    const float HostShotgunInterval=Master.weaponStats().interval;
    Room.TickHost(G,HostShotgunDraw+.01f);
    Room.Controls(G,0,0,false,true,false,false);
    TestEqual(TEXT("Host fires the first shotgun round after drawing"),Master.shots,HostShotgunShots+1);
    Room.Controls(G,0,0,false,true,false,false,int(district::Weapon::Spade));
    Room.Controls(G,0,0,false,true,false,false,int(district::Weapon::Shotgun));
    TestTrue(TEXT("Host and local display clear the old shotgun interval on a round-trip switch"),
             Master.fireCooldown==0 && G.fireCooldown==0 && Master.drawRemaining==HostShotgunDraw);
    Room.TickHost(G,HostShotgunDraw-.01f);
    Room.Controls(G,0,0,false,true,false,false);
    TestEqual(TEXT("Host cannot fire just before the shotgun is drawn again"),Master.shots,HostShotgunShots+1);
    Room.TickHost(G,.011f);
    Room.Controls(G,0,0,false,true,false,false);
    TestTrue(TEXT("Host fires after drawing again, before the original shotgun interval ends"),
             Master.shots==HostShotgunShots+2 && HostShotgunDraw+.001f<HostShotgunInterval);
    G.pitch=HostAimPitch;
    Room.Controls(G,0,0,false,false,false,false);

    const FString Held=FString::Printf(TEXT("DATA 1 I 1 %d 0 0 0 0 0 0 1"),Guest.respawns);
    const int GuestShots=Guest.shots;
    for (auto Weapon : {district::Weapon::Rifle,district::Weapon::Shotgun,district::Weapon::Shotgun}) {
        Room.Line(FString::Printf(TEXT("DATA 1 W 1 %d %d"),Guest.respawns,int(Weapon)),G);
        Room.Line(Held,G);
    }
    TestEqual(TEXT("Rapid slot changes cannot fire during the guest's draw"),Guest.shots,GuestShots);
    Room.TickHost(G,Guest.weaponStats().drawSeconds()-.01f);
    TestEqual(TEXT("Host waits for the guest's entire draw"),Guest.shots,GuestShots);
    Room.TickHost(G,.011f);
    TestEqual(TEXT("Guest holding fire shoots once the shotgun is drawn"),Guest.shots,GuestShots+1);
    Room.Line(FString::Printf(TEXT("DATA 1 I 1 %d 0 0 0 0 0 0 0"),Guest.respawns),G);
    auto& guestMag=Guest.ammo[int(district::Weapon::Shotgun)];
    TestTrue(TEXT("Host accounts for the guest's single spread"),guestMag.loaded==3 && guestMag.reserve==8);
    Room.Line(FString::Printf(TEXT("DATA 1 RELOAD 1 %d 2"),Guest.respawns),G);
    Room.TickHost(G,1.3f);
    TestTrue(TEXT("Guest reload transfers ammunition on the host"),guestMag.loaded==4 && guestMag.reserve==7);
    const FString HeldAway=FString::Printf(TEXT("DATA 1 I 1 %d 0 0 0 0 1.48 0 1"),Guest.respawns);
    const int GuestShotgunShots=Guest.shots;
    Room.Line(HeldAway,G);
    TestEqual(TEXT("Guest fires a shotgun round before switching"),Guest.shots,GuestShotgunShots+1);
    Room.Line(FString::Printf(TEXT("DATA 1 W 1 %d %d"),Guest.respawns,int(district::Weapon::Spade)),G);
    Room.Line(FString::Printf(TEXT("DATA 1 W 1 %d %d"),Guest.respawns,int(district::Weapon::Shotgun)),G);
    Room.Line(HeldAway,G);
    const float GuestShotgunDraw=Guest.weaponStats().drawSeconds();
    const float GuestShotgunInterval=Guest.weaponStats().interval;
    Room.TickHost(G,GuestShotgunDraw-.01f);
    TestEqual(TEXT("Guest cannot fire just before the shotgun is drawn again"),Guest.shots,GuestShotgunShots+1);
    Room.TickHost(G,.011f);
    TestTrue(TEXT("Guest fires after drawing again, before the original shotgun interval ends"),
             Guest.shots==GuestShotgunShots+2 && GuestShotgunDraw+.001f<GuestShotgunInterval);
    Room.Line(FString::Printf(TEXT("DATA 1 I 1 %d 0 0 0 0 0 0 0"),Guest.respawns),G);
    Room.Line(FString::Printf(TEXT("DATA 1 W 1 %d 0"),Guest.respawns),G);
    Room.TickHost(G,.3f);
    Room.Line(FString::Printf(TEXT("DATA 1 I 1 %d 0 0 0 0 0 0 2"),Guest.respawns),G);
    Room.Snapshot(G);
    TestTrue(TEXT("The room publishes the accepted two-handed swing"),Guest.heavySwing && (Room.Seats[1].PoseBits&256)!=0);
    Room.Stage = ERoomStage::Lobby;
    Room.SetLobbyRules(G,district::Mode::Explore,30);
    Room.Start(G,0,0);
    for (int id=2;id<district::maxPlayers;++id) {
        Room.Line(FString::Printf(TEXT("UP %d"),id),G);
        TestFalse(TEXT("A late arrival waits for the selected district before spawning"),Room.Runners.Contains(id));
        report(id,Room.District.Revision,hash);
    }
    TestEqual(TEXT("Explore accepts ten players including late arrivals"),Room.Seats.Num(),10);
    const auto& LastExplorer=Room.Seats[district::maxPlayers-1];
    TestTrue(TEXT("Tenth explorer starts on walkable ground"),G.free(LastExplorer.Position.x,LastExplorer.Position.y));
    Room.Line(TEXT("UP 10"),G);
    TestFalse(TEXT("An out-of-range peer cannot claim an eleventh seat"),Room.Seats.Contains(10));
    Room.Fire(G,0,0,0,0);
    Room.Line(TEXT("DATA 1 I 2 0 0 0 0 0 0 0 1"),G);
    Room.Snapshot(G);
    TestEqual(TEXT("Explorer can fire as host"),Room.Seats[0].Shots,1);
    TestEqual(TEXT("Guest fire reaches the explore host"),Room.Seats[1].Shots,1);
    TestTrue(TEXT("Explore fire has no damage or eliminations"),G.impacts.empty() && G.eliminations.empty());
    TestTrue(TEXT("Explore accepts a late arrival"),Room.Seats.Contains(2));
    Room.TickHost(G,1.f);
    TestTrue(TEXT("Explore ignores the round deadline"),Room.Stage == ERoomStage::Playing && G.seconds == 0);
    FMapwarRoom Client;
    Client.LocalId = 1;
    Client.Stage=ERoomStage::Connecting;
    auto ClientGame = G;
    ClientGame.mode = district::Mode::FreeForAll;
    Client.Line(TEXT("DATA 0 MAP 1 1 354500010 1396312340 0123456789abcdef0123456789abcdef"),ClientGame);
    Client.ReportDistrict(Client.District.Revision,hash);
    Client.Line(TEXT("DATA 0 S 2 1 1 0 30  0 0 0 1.7 0 0 0 0 0 2000 0 0 0  1 3 3 1.7 0 0 0 0 0 2000 0 0 0"),ClientGame);
    TestEqual(TEXT("Joining client receives full health"),ClientGame.health,2000);
    TestTrue(TEXT("Late client adopts the host mode and can play"),Client.Stage == ERoomStage::Playing &&
        ClientGame.mode == district::Mode::Explore && ClientGame.screen == district::Screen::Play);
    const FString BattleSnapshot=TEXT("DATA 0 S 3 1 0 900 10  0 0 0 1.7 0 0 0 0 0 2000 0 1 0  1 3 3 1.7 0 0 0 0 0 2000 0 1 0");
    Client.Line(BattleSnapshot,ClientGame);
    const FString ammoPayload=TEXT(" 0 25 55 0 3 6 0 1 8 0 120 0 0 3 6 0 3 6 0");
    Client.Line(TEXT("DATA 0 AMMO 3")+ammoPayload,ClientGame);
    Client.Line(TEXT("DATA 0 AMMO 2 0 9 9 0 4 8 0 1 8 0 120 0 0 3 6 0 3 6 0"),ClientGame);
    TestTrue(TEXT("The guest receives its authoritative magazine and rejects stale ammunition"),
             ClientGame.ammo[1].loaded==25 && ClientGame.ammo[1].reserve==55);
    Client.Line(TEXT("DATA 0 POSE 3 0 0 257 90 1 0 0 90"),ClientGame);
    TestTrue(TEXT("The observing guest receives the remote heavy swing"),(Client.Seats[0].PoseBits&256)!=0);
    Client.Controls(ClientGame,0,0,false,true,false,false,int(district::Weapon::Rifle));
    const float RifleInterval=district::weapons[int(district::Weapon::Rifle)].interval;
    const double RifleDraw=ClientGame.weaponStats().drawSeconds();
    TestTrue(TEXT("Guest starts drawing before predicting the shot"),ClientGame.drawRemaining==RifleDraw && ClientGame.trails.empty());
    ClientGame.advanceFireCooldown(.2f);
    Client.Line(BattleSnapshot,ClientGame);
    TestTrue(TEXT("An in-flight snapshot preserves draw progress and the selected slot"),
        ClientGame.weapon==district::Weapon::Rifle && FMath::IsNearlyEqual(ClientGame.drawRemaining,RifleDraw-.2,1.e-5));
    ClientGame.advanceFireCooldown(float(ClientGame.drawRemaining)+.0001f);
    Client.Controls(ClientGame,0,0,false,true,false,false);
    TestTrue(TEXT("Guest predicts the first shot after the draw"),ClientGame.fireCooldown==RifleInterval && ClientGame.trails.size()==1);
    TestTrue(TEXT("Guest prediction never confirms its own shot"),ClientGame.impacts.empty());
    Client.Line(TEXT("DATA 0 H 3 1 1 0 0.1 0.2 1.1 -1.2"),ClientGame);
    Client.Line(TEXT("DATA 0 H 3 1 1 0 0.1 0.2 1.1 -1.2"),ClientGame);
    Client.Line(TEXT("DATA 0 H 2 2 0 1 1 1 1 0"),ClientGame);
    Client.Line(TEXT("DATA 1 H 3 2 0 1 1 1 1 0"),ClientGame);
    TestTrue(TEXT("Only one current-round host confirmation reaches the guest HUD"),
             ClientGame.impacts.size()==1 && ClientGame.impacts[0].attacker==1 && ClientGame.impacts[0].victim==0 &&
             !ClientGame.impacts[0].headshot);
    Client.Line(TEXT("DATA 1 H 3 2 1 0 0.1 0.2 1.1 -1.2 1"),ClientGame);
    Client.Line(TEXT("DATA 0 H 3 2 1 0 0.1 0.2 1.1 -1.2 9"),ClientGame);
    TestEqual(TEXT("Guest rejects unconfirmed or malformed headshots"),int(ClientGame.impacts.size()),1);
    Client.Line(TEXT("DATA 0 H 3 2 1 0 0.1 0.2 1.1 -1.2 1"),ClientGame);
    TestTrue(TEXT("The host headshot flag reaches the guest hit marker"),
             ClientGame.impacts.size()==2 && ClientGame.impacts.back().headshot);
    if (PC->DistrictFolder.IsEmpty() && PC->Pin.atLoadedPin(35.4466,139.6345)) {
        // A road in Kannai where the old building-footprint mask barred a two-metre cell.
        FMapwarRoom WalkHost;
        WalkHost.Master=true; WalkHost.LocalId=0; WalkHost.Stage=ERoomStage::Playing;
        WalkHost.RoundId=Client.Generation();
        WalkHost.Runners.Add(0);
        auto& walker=WalkHost.Runners.Add(1).Sim;
        walker.player={197,47,G.floorZ(197,47)+district::eyeHeight(0)};
        walker.respawns=ClientGame.respawns;
        TestEqual(TEXT("The Kannai guest route crosses the former blocked cell"),int(G.nav[G.index(195,47)]),0);

        if (!TestTrue(TEXT("Can capture movement and snapshot packets"),FPlatformProcess::CreatePipe(readPipe,writePipe))) return false;
        ClientGame.yaw=district::pi;
        Client.LastSent=0;
        Client.WritePipe=writePipe;
        Client.Controls(ClientGame,1,0,true,false);
        Client.WritePipe=nullptr;
        FString input=FPlatformProcess::ReadPipe(readPipe).TrimStartAndEnd();
        TestTrue(TEXT("The guest sent its sprint to the host"),input.RemoveFromStart(TEXT("SEND 0 ")));
        WalkHost.Line(TEXT("DATA 1 ")+input,G);
        for (int step=0;step<3;++step) WalkHost.TickHost(G,.1f);

        WalkHost.WritePipe=writePipe;
        WalkHost.Snapshot(G);
        WalkHost.WritePipe=nullptr;
        FString snapshot=FPlatformProcess::ReadPipe(readPipe).TrimStartAndEnd();
        FPlatformProcess::ClosePipe(readPipe,writePipe);
        TArray<FString> packets;
        snapshot.ParseIntoArrayLines(packets);
        bool sawSnapshot=false;
        for (FString& packet:packets) if (packet.RemoveFromStart(TEXT("SEND 1 "))) {
            sawSnapshot|=packet.StartsWith(TEXT("S "));
            Client.Line(TEXT("DATA 0 ")+packet,ClientGame);
        }
        TestTrue(TEXT("The host emitted the guest's updated snapshot"),sawSnapshot);
        // 300 ms contains 38 complete 128 Hz movement ticks. The remaining time
        // carries into the next tick, including when rendering at a lower rate.
        const float expectedX=197.f-38.f/128.f*8.f;
        TestTrue(TEXT("The guest receives its authoritative position past the former invisible wall"),
                 FMath::IsNearlyEqual(ClientGame.player.x,expectedX,.01f) && FMath::IsNearlyEqual(ClientGame.player.y,47.f,.01f) &&
                 FMath::IsNearlyEqual(ClientGame.player.x,walker.player.x,.001f));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarExploreFlightRoomTest,"Mapwar.Gameplay.ExploreFlightRoom",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarExploreFlightRoomTest::RunTest(const FString&) {
    district::Round World;
    World.nav.assign(district::grid*district::grid,2);
    World.elev.assign(district::grid*district::grid,0.f);
    FMapwarRoom Host, Guest, Late;
    Host.Master=true; Host.LocalId=0; Host.Stage=ERoomStage::Lobby;
    Host.Runners.Add(0);
    const FString Hash=TEXT("0123456789abcdef0123456789abcdef");
    Host.SetHostDistrict(district::MapKind::City,0,0,Hash);
    Host.SetLobbyRules(World,district::Mode::Explore,10);
    auto join=[&](FMapwarRoom& Room,int Id,district::Round& Local) {
        Room.Stage=ERoomStage::Connecting; Room.LocalId=Id;
        Room.Line(TEXT("DATA 0 MAP 1 0 0 0 ")+Hash,Local);
        Room.ReportDistrict(1,Hash);
        Host.Line(FString::Printf(TEXT("UP %d"),Id),World);
        Host.Line(FString::Printf(TEXT("DATA %d MAPSTATUS 1 %s"),Id,*Hash),World);
    };
    auto Local=World;
    join(Guest,1,Local);
    Host.Start(World,World.mapStart.x,World.mapStart.y);

    void *Read=nullptr,*Write=nullptr;
    if (!TestTrue(TEXT("Open the room packet fixture"),FPlatformProcess::CreatePipe(Read,Write))) return false;
    auto deliver=[&](int From,FMapwarRoom& Receiver,district::Round& Game) {
        TArray<FString> Lines;
        FPlatformProcess::ReadPipe(Read).ParseIntoArrayLines(Lines);
        const FString Prefix=FString::Printf(TEXT("SEND %d "),Receiver.LocalId);
        for (auto& Line : Lines) if (Line.RemoveFromStart(Prefix))
            Receiver.Line(FString::Printf(TEXT("DATA %d %s"),From,*Line),Game);
    };
    auto snapshot=[&]() {
        Host.WritePipe=Write; Host.Snapshot(World); Host.WritePipe=nullptr;
        deliver(0,Guest,Local);
    };
    auto controls=[&](bool Toggle,bool Rise,bool Descend) {
        Guest.LastSent=0;
        Guest.WritePipe=Write;
        Guest.Controls(Local,0,0,false,false,false,Descend,INDEX_NONE,Toggle,Rise);
        Guest.WritePipe=nullptr;
        deliver(1,Host,World);
    };
    snapshot();
    TestTrue(TEXT("The guest begins exploring on foot"),Guest.Stage==ERoomStage::Playing && !Local.flying);
    Guest.WritePipe=Write;
    Guest.Controls(Local,0,0,false,false);
    FPlatformProcess::ReadPipe(Read);
    Guest.Controls(Local,0,0,false,false,false,true);
    const auto crouchEdge=FPlatformProcess::ReadPipe(Read);
    Guest.Controls(Local,0,0,false,false,false,true);
    const auto held=FPlatformProcess::ReadPipe(Read);
    Guest.Controls(Local,0,0,false,false);
    const auto releaseEdge=FPlatformProcess::ReadPipe(Read);
    Guest.WritePipe=nullptr;
    TestTrue(TEXT("Movement changes bypass the send timer; holding a key does not flood the pipe"),
        crouchEdge.Contains(TEXT("SEND 0 I ")) && held.IsEmpty() && releaseEdge.Contains(TEXT("SEND 0 I ")));
    Host.WritePipe=Write;
    Host.Snapshot(World,false,true);
    const auto idle=FPlatformProcess::ReadPipe(Read);
    Host.LastStateSent-=.26;
    Host.Snapshot(World,false,true);
    const auto heartbeat=FPlatformProcess::ReadPipe(Read);
    Host.WritePipe=nullptr;
    TestTrue(TEXT("Unchanged exploration state keeps a heartbeat without repeating every snapshot"),
        idle.IsEmpty() && heartbeat.Contains(TEXT("SEND 1 S ")));
    controls(true,true,false);
    TestTrue(TEXT("The host accepts the guest's requested flight"),Host.Runners[1].Sim.flying);
    controls(true,false,false);
    TestFalse(TEXT("A second press before the acknowledgement restores walking"),Host.Runners[1].Sim.flying);

    const float Ground=Host.Runners[1].Sim.player.z;
    controls(true,true,false);
    Host.WritePipe=Write; Host.TickHost(World,.1f); Host.WritePipe=nullptr;
    deliver(0,Guest,Local);
    TestTrue(TEXT("The client receives its authoritative ascent and flight mode"),
        Local.flying && Local.player.z>Ground+.1f && FMath::IsNearlyEqual(Local.player.z,Host.Runners[1].Sim.player.z,.001f));
    TestFalse(TEXT("The host stays on foot while its guest flies"),World.flying);
    controls(false,false,false);
    const float Peak=Host.Runners[1].Sim.player.z;
    Host.TickHost(World,.1f);
    snapshot();
    TestTrue(TEXT("Releasing ascent hovers and later snapshots preserve flight"),Local.flying && FMath::IsNearlyEqual(Local.player.z,Peak,.001f));
    controls(false,false,true);
    Host.TickHost(World,.1f);
    TestTrue(TEXT("The guest's crouch input descends in flight"),Host.Runners[1].Sim.player.z<Peak-.1f);

    auto LateWorld=World;
    Host.WritePipe=Write; join(Late,2,LateWorld); Host.WritePipe=nullptr;
    deliver(0,Late,LateWorld);
    const auto* Existing=Late.Seats.Find(1);
    TestTrue(TEXT("A late observer sees the flying guest and starts on foot"),
        Late.Stage==ERoomStage::Playing && Existing && Existing->Flying && !LateWorld.flying);
    Host.Controls(World,0,0,false,false,false,false,INDEX_NONE,true,true);
    Host.TickHost(World,.1f);
    TestTrue(TEXT("The host can also fly"),World.flying);
    Host.Line(TEXT("DATA 1 FLY 0 0 0 0"),World);
    Host.Line(TEXT("DATA 1 FLY 1 5 0 0"),World);
    TestTrue(TEXT("Controls from a stale round or life cannot change flight"),Host.Runners[1].Sim.flying);

    // Exercise both directions of the same ordered stream used by the relay.
    Guest.WritePipe=Write;
    Guest.Controls(Local,0,0,false,false,false,false,int(district::Weapon::Grenade));
    Guest.WritePipe=nullptr; deliver(1,Host,World);
    Host.TickHost(World,.65f); Local.advanceFireCooldown(.65f);
    Guest.WritePipe=Write;
    Guest.Controls(Local,0,0,false,true);
    Guest.WritePipe=nullptr;
    Host.WritePipe=Write; deliver(1,Host,World); Host.WritePipe=nullptr;
    deliver(0,Guest,Local);
    TestTrue(TEXT("Flying guest equips and launches an authoritative grenade"),Local.flying &&
        Host.Runners[1].Sim.weapon==district::Weapon::Grenade && World.projectiles.size()==1 && Local.projectiles.size()==1);
    Guest.Controls(Local,0,0,false,false);
    Host.Line(TEXT("DATA 1 I 1 0 0 0 0 0 0 0 0"),World);
    for (int n=0;n<150;++n) {
        Host.WritePipe=Write; Host.TickHost(World,1.f/60); Host.WritePipe=nullptr;
        deliver(0,Guest,Local);
    }
    TestTrue(TEXT("The explosion arrives at the exploring guest"),Local.projectiles.empty() && !Local.blasts.empty());

    Host.Runners[1].JoinedRoundAt-=125.;
    Host.WritePipe=Write; Host.EndExplore(World); Host.WritePipe=nullptr; deliver(0,Guest,Local);
    TestTrue(TEXT("Finishing an online walk opens both reports with the guest's participation time"),
        Host.Stage==ERoomStage::Results && Guest.Stage==ERoomStage::Results && Local.screen==district::Screen::Result &&
        Guest.FinalRows[1].Seconds>=125 && district::exploreReward(Guest.FinalRows[1].Seconds).xp>=20);
    Host.ReturnToLobby(World); snapshot();
    Host.SetLobbyRules(World,district::Mode::FreeForAll,10);
    Host.Start(World,World.mapStart.x,World.mapStart.y);
    Host.Line(TEXT("DATA 1 FLY 2 0 1 1"),World);
    Host.Controls(World,0,0,false,false,false,false,INDEX_NONE,true,true);
    snapshot();
    Guest.Line(TEXT("DATA 0 FLIGHT 1 3"),Local);
    TestTrue(TEXT("A combat round resets flight and ignores host, guest and stale requests"),
        !World.flying && !Local.flying && !Host.Runners[0].Sim.flying && !Host.Runners[1].Sim.flying);
    FPlatformProcess::ClosePipe(Read,Write);
    return true;
}

// Two packaged game processes exchange the private invite through a temporary
// directory supplied by Tools/test_room.ps1. All gameplay uses the P2P link.
class FMapwarLivePair final : public IAutomationLatentCommand {
public:
    FMapwarLivePair(FAutomationTestBase* InTest, bool InHost, FString InDir)
        : Test(InTest), Host(InHost), Dir(MoveTemp(InDir)) {}
    ~FMapwarLivePair() override {
        if (VoiceRecording) if (auto* pc=Controller()) if (auto device=pc->GetWorld()->GetAudioDevice();device.IsValid()) {
            float channels=0,rate=0;device->StopRecording(nullptr,channels,rate);
        }
    }
    bool Update() override {
        auto* PC = Controller();
        if (!PC || !PC->LoadError.IsEmpty()) return Fail(TEXT("City failed to load"));
        auto& R = PC->Room;
        auto& G = PC->Game;
        const double Now = FPlatformTime::Seconds();
        if (!Host && R.Stage==ERoomStage::Playing && R.ViewId>R.FullViewId) SawMotionDatagram=true;
        if (!Host && Step==6 && Now>Expires) {
            const FRoomSeat* Seat=R.Seats.Find(R.LocalId);
            return Fail(FString::Printf(TEXT("Restart jump timed out: phase=%d stage=%d "
                "local weapon=%d replicated weapon=%d peak=%.3fm ping=%dms position=(%.2f,%.2f,%.2f)"),
                int(JumpPhase),int(R.Stage),int(G.weapon),Seat ? int(Seat->Weapon) : -1,
                RestartPeak,R.PingMs(R.LocalId),G.player.x,G.player.y,G.player.z));
        }
        if (Now>Expires && R.Stage==ERoomStage::Playing && !DuelReady && Step==(Host ? 3 : 2)) {
            const int remote=Host ? 1 : 0;
            const auto* seat=R.Seats.Find(remote);
            const auto* avatar=PC->Avatars.FindRef(remote).Get();
            return Fail(FString::Printf(TEXT("Remote model sync timed out on %s waiting for %s: seat weapon=%d, "
                "avatar slot=%d variant=%d, local weapon=%d, guest equip requested=%d"),
                Host ? TEXT("host") : TEXT("guest"),Host ? TEXT("guest Quick Shotgun") : TEXT("host Custom Machine Gun"),
                seat ? int(seat->Weapon) : -1,avatar ? avatar->VisibleSlot() : -1,avatar ? int(avatar->VisibleVariant()) : -1,
                int(G.weapon),int(RequestedGuestShotgun)));
        }
        if (Now > Expires || (Step>0 && R.Stage == ERoomStage::Offline && Step!=5))
            return Fail(FString::Printf(TEXT("Room stopped in step %d: %s"),Step,*R.Notice));
        const FString Ticket = Dir / TEXT("invite");
        if (!SelectedEntry) {
            if (G.screen!=district::Screen::Start) return Fail(TEXT("Game did not open on the three-way start menu"));
            const FString name=Host ? TEXT("緑 のホスト") : TEXT("青 のゲスト");
            if (!PC->Profiles.SaveName(name,true)) return Fail(PC->Profiles.Notice);
            R.SetPlayerName(name);
            if (Host) PC->Profiles.Award({100,0});
            R.SetPlayerLevel(district::playerLevel(PC->Profiles.Experience));
            Tap(PC,Host ? EKeys::H : EKeys::J);
            SelectedEntry=true;
            return false;
        }
        const auto localOption=Host ? menu::GraphicsOption::CloudShadow : menu::GraphicsOption::AntiAliasing;
        const auto localQuality=Host ? menu::GraphicsQuality::Low : menu::GraphicsQuality::High;
        if (Step==1 && R.Stage==ERoomStage::Lobby && GraphicsStep<5) {
            if (G.screen!=district::Screen::Map) return false;
            switch (GraphicsStep++) {
            case 0: OriginalGraphics=PC->DisplaySettings.graphics;Tap(PC,EKeys::O);break;
            case 1:
                if (!PC->MouseSettings.opened) return Fail(TEXT("Room settings did not open"));
                Tap(PC,EKeys::G);break;
            case 2: {
                if (!PC->MouseSettings.graphicsOpen) return Fail(TEXT("Room graphics page did not open"));
                PC->PlayedFeedback.Reset();PC->PlayedFeedbackPitch.Reset();
                const auto button=menu::graphicsButton(localOption,localQuality);
                PC->GraphicsMenuInput(button.x+button.w*.5f,button.y+button.h*.5f,true);
                break;
            }
            case 3:
                if (PC->DisplaySettings.saveFailed || !PC->PlayedFeedback.Contains(gameaudio::UiConfirm))
                    return Fail(TEXT("Saving the room graphics selection did not play its confirmation"));
                Tap(PC,EKeys::Escape);break;
            case 4: Tap(PC,EKeys::Escape);break;
            }
            return false;
        }
        if (R.Stage==ERoomStage::Playing && GraphicsStep==5) {
            auto expected=OriginalGraphics;
            expected[int(localOption)]=localQuality;
            const TCHAR* cvar=Host ? TEXT("r.VolumetricCloud.ShadowMap.MaxResolution") : TEXT("r.TSR.History.ScreenPercentage");
            if (PC->DisplaySettings.graphics!=expected || IConsoleManager::Get().FindConsoleVariable(cvar)->GetInt()!=(Host ? 256 : 200))
                return Fail(TEXT("Room synchronization replaced the local graphics selection"));
            Test->AddInfo(Host ? TEXT("Host retained its local cloud-shadow setting after sync") :
                                  TEXT("Guest retained its local anti-aliasing setting after sync"));
            PC->DisplaySettings.setGraphics(localOption,OriginalGraphics[int(localOption)]);
            ++GraphicsStep;
        }
        if (Host) {
            if (Step==0 && R.Stage!=ERoomStage::Offline) { Step=1; }
            else if (Step==1 && R.Stage==ERoomStage::Lobby) {
                if (ChoiceStep==0) {
                    auto equipment=R.LocalLoadout();
                    equipment[int(district::Weapon::MachineGun)]=district::WeaponVariant::Custom;
                    G.setLoadout(equipment); R.SelectLoadout(equipment);
                    Tap(PC,EKeys::B); ++ChoiceStep; return false;
                }
                if (ChoiceStep==1) { Tap(PC,EKeys::Two); ++ChoiceStep; return false; }
                if (R.LocalCharacter()!=1) return Fail(TEXT("Host lobby did not select Lumen"));
                if (ChoiceStep==2) { Tap(PC,EKeys::R); ++ChoiceStep; return false; }
                if (ChoiceStep==3) { Tap(PC,EKeys::Four); ++ChoiceStep; return false; }
                if (ChoiceStep==4) {
                    FScreenshotRequest::RequestScreenshot(Dir/TEXT("LobbyRules.png"),true,false);
                    ++ChoiceStep; return false;
                }
                if (ChoiceStep==5) { Tap(PC,EKeys::Enter); ++ChoiceStep; return false; }
                if (G.killLimit!=20) return Fail(TEXT("Host did not apply the lobby rules"));
                if (!FFileHelper::SaveStringToFile(R.Invite,*Ticket)) return Fail(TEXT("Invite write failed"));
                Step=2;
            } else if (Step==2 && R.Seats.Num()==2 && FPaths::FileExists(Dir/TEXT("guest-ready"))) {
                if (R.CharacterFor(1)!=2) return false;
                if (R.LoadoutFor(1)[int(district::Weapon::Shotgun)]!=district::WeaponVariant::Quick ||
                    R.LoadoutFor(1)[int(district::Weapon::Gatling)]!=district::WeaponVariant::Heavy) return false;
                if (FString(UTF8_TO_TCHAR(R.PlayerName(1)))!=TEXT("青 のゲスト")) return Fail(TEXT("Host did not receive the guest profile name"));
                Tap(PC,EKeys::Enter); Step=3;
            } else if (Step==3 && !DuelReady && FPaths::FileExists(Dir/TEXT("guest-saw-spawn"))) {
                const auto* guestSeat=R.Seats.Find(1);
                const auto* guest=PC->Avatars.FindRef(1).Get();
                if (!guestSeat || guestSeat->Weapon!=district::Weapon::Shotgun || !guest
                    || guest->VisibleSlot()!=int(district::Weapon::Shotgun)) return false;
                if (guest->VisibleVariant()!=district::WeaponVariant::Quick)
                    return Fail(TEXT("Host rendered the guest shotgun with a model other than Quick"));
                auto& Shooter = R.Runners[0].Sim;
                auto& Target = R.Runners[1].Sim;
                Shooter.equip(district::Weapon::Bazooka);
                Shooter.player = Target.player;
                Target.player = DuelPosition(G,Shooter.player,3.5f);
                auto floorHit=district::along(Target.player,district::difference(Shooter.player,Target.player),.23f);
                floorHit.z=G.floorZ(floorHit.x,floorHit.y);
                Shooter.face(floorHit);
                G.yaw = Shooter.yaw; G.pitch = Shooter.pitch;
                R.Snapshot(G);
                DuelReady = true;
                if (auto audio=PC->GetWorld()->GetAudioDevice();audio.IsValid()) {
                    audio->StartRecording(nullptr,12.f);VoiceRecording=true;
                } else return Fail(TEXT("The room voice test requires the real audio mixer"));
                FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("voice-positioned")));
            } else if (Step==3 && DuelReady && R.Stage==ERoomStage::Playing && R.Runners[0].Sim.shots==0) {
                const int voiceCount=PC->PlayedNoxVoice.FilterByPredicate([](const auto& event) {
                    return event.seat==1 && noxvoice::bank[event.line].cue==noxvoice::Cue::Help;
                }).Num();
                if (!voiceCount) return false;
                if (!SawNetworkVoice) {
                    auto* component=PC->NoxVoiceComponents.FindRef(1).Get();
                    if (!component || !component->IsPlaying() || !component->bAllowSpatialization)
                        return Fail(TEXT("The confirmed guest callout did not start spatial audio on the host"));
                    Test->TestTrue(TEXT("Guest voice follows the guest's actual world position"),
                        FVector::Dist(component->GetComponentLocation(),FVector(R.Seats[1].Position.x,-R.Seats[1].Position.y,R.Seats[1].Position.z+.7f)*100)<30.f);
                    VoiceDoneAt=Now+noxvoice::bank[PC->PlayedNoxVoice.Last().line].seconds+.4;
                    SawNetworkVoice=true;
                }
                if (voiceCount!=1) return Fail(TEXT("The room replayed a confirmed Nox callout"));
                if (Now<VoiceDoneAt || !FPaths::FileExists(Dir/TEXT("voice-sent"))) return false;
                if (VoiceRecording) {
                    auto audio=PC->GetWorld()->GetAudioDevice();float channels=0,rate=0;
                    const auto& mix=audio->StopRecording(nullptr,channels,rate);VoiceRecording=false;
                    if (channels!=2 || rate<=0 || mix.IsEmpty()) return Fail(TEXT("No actual room master audio was recorded"));
                    TArray<int16> pcm;pcm.Reserve(mix.Num());
                    for (float sample:mix) pcm.Add(int16(FMath::RoundToInt(32767.f*FMath::Clamp(sample,-1.f,1.f))));
                    TArray<uint8> wav;SerializeWaveFile(wav,reinterpret_cast<const uint8*>(pcm.GetData()),pcm.Num()*2,2,int(rate));
                    if (!FFileHelper::SaveArrayToFile(wav,*(Dir/TEXT("NoxVoice-Room.wav")))) return Fail(TEXT("Could not save room voice review audio"));
                }
                auto& Shooter=R.Runners[0].Sim;
                if (!SawBlastSetup && Shooter.drawRemaining<.2f) {
                    FScreenshotRequest::RequestScreenshot(Dir/TEXT("Blast-Before.png"),true,false);
                    SawBlastSetup=true;
                }
                R.Fire(G,0,Shooter.respawns,Shooter.yaw,Shooter.pitch);
            } else if (Step==3 && DuelReady && R.Stage==ERoomStage::Playing && !SawBlastPeak &&
                       R.Runners[1].Sim.airborne && std::abs(R.Runners[1].Sim.verticalSpeed)<1.6f) {
                FScreenshotRequest::RequestScreenshot(Dir/TEXT("Blast-Airborne.png"),true,false);
                SawBlastPeak=true;
            } else if (Step==3 && SawBlastPeak && !SawBlastLanding && R.Stage==ERoomStage::Playing &&
                       !R.Runners[1].Sim.airborne) {
                FScreenshotRequest::RequestScreenshot(Dir/TEXT("Blast-Landed.png"),true,false);
                SawBlastLanding=true;
            } else if (Step==3 && R.Stage==ERoomStage::Results && FPaths::FileExists(Dir/TEXT("guest-result"))) {
                if (ChoiceStep==6) {
                    FScreenshotRequest::RequestScreenshot(Dir/TEXT("LumenResult.png"),true,false);
                    ++ChoiceStep;
                    return false;
                }
                if (R.Seats.Num()!=2 || R.Seats[1].Score!=1 || R.Seats[1].Hits!=2 || R.Seats[0].Health!=district::maxHealth)
                    return Fail(TEXT("Master health or scoreboard mismatch"));
                if (PC->Profiles.Weapons[int(district::Weapon::Bazooka)].Deaths!=1 || PC->Profiles.Total().Deaths!=1)
                    return Fail(TEXT("Host profile did not retain its equipped weapon at death"));
                if (!SawCrouch || !SawStandAgain) return Fail(TEXT("Master missed crouch or stand"));
                Tap(PC,EKeys::Enter); Step=11;
            } else if (Step==11 && R.Stage==ERoomStage::Lobby && G.screen==district::Screen::Map) {
                if (R.Seats.Num()!=2 || R.Generation()!=1 || !R.DistrictsReady())
                    return Fail(TEXT("Returning to the lobby lost the connected seats or map"));
                if (ChoiceStep==7) { Tap(PC,EKeys::R); ++ChoiceStep; return false; }
                if (ChoiceStep==8) { Tap(PC,EKeys::Five); ++ChoiceStep; return false; }
                if (ChoiceStep==9) { Tap(PC,EKeys::Enter); ++ChoiceStep; return false; }
                if (G.killLimit!=30) return Fail(TEXT("Host could not apply new rules between matches"));
                if (FPaths::FileExists(Dir/TEXT("guest-lobby-ready"))) { Tap(PC,EKeys::Enter); Step=4; }
            } else if (Step==4 && FPaths::FileExists(Dir/TEXT("guest-restarted"))) {
                R.Runners[1].Sim.health=1;
                R.Snapshot(G);
                Step=7;
            } else if (Step==7 && FPaths::FileExists(Dir/TEXT("guest-saw-self-blast"))) {
                const auto& seat=R.Seats[1];
                if (seat.Respawns!=1 || seat.Score!=0 || seat.Hits!=0 || seat.Shots!=1)
                    return Fail(TEXT("Host self-elimination totals differ from guest"));
                Tap(PC,G.screen==district::Screen::Pause ? EKeys::M : EKeys::Escape);
                if (G.screen==district::Screen::Pause) Step=5;
            } else if (Step==5 && R.Stage==ERoomStage::Offline && G.screen==district::Screen::Start) {
                return true;
            }
            if (Step==3 && R.Seats.Contains(1)) {
                const auto& Seat = R.Seats[1];
                const auto P = Seat.Position;
                const float Height = P.z-G.floorZ(P.x,P.y)-district::eyeHeight(Seat.Crouch);
                if (Seat.Crouch > .98f) SawCrouch = true;
                if (SawCrouch && Seat.Crouch == 0) SawStandAgain = true;
                if (SawMove && SawStandAgain && FPaths::FileExists(Dir/TEXT("guest-controls-done")))
                    R.Deadline=FMath::Min(R.Deadline,Now+1.);
                if (Height > .3f) SawJump = true;
                if (SawJump && Height < .06f) SawLanding = true;
                if (!SawSpawn) { Initial=P; SawSpawn=true; }
                if (SawLanding && std::hypot(P.x-Initial.x,P.y-Initial.y)>.4f && !SawMove) {
                    FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("master-saw-move")));
                    SawMove=true;
                }
            }
        } else {
            if (Step==0 && R.Stage==ERoomStage::JoinPrompt) {
                FString Code;
                if (FPaths::FileExists(Ticket) && FFileHelper::LoadFileToString(Code,*Ticket) && FMapwarRoom::IsInvite(Code)) {
                    // The guest uses a different local layout from the host.
                    PC->Bindings.Load(Dir / TEXT("guest-bindings.ini"));
                    if (!PC->Bindings.Assign(EPlayAction::Weapon4,EKeys::T) ||
                        !PC->Bindings.Assign(EPlayAction::PreviousWeapon,EKeys::Q) ||
                        !PC->Bindings.Assign(EPlayAction::Fire,EKeys::F) ||
                        !PC->Bindings.Assign(EPlayAction::Forward,EKeys::Up)) return Fail(TEXT("Guest rebind failed"));
                    R.Open(false,Code); Step=1;
                }
            } else if (Step==1 && R.Stage==ERoomStage::Lobby && R.Seats.Num()==2) {
                if (FString(UTF8_TO_TCHAR(R.PlayerName(0)))!=TEXT("緑 のホスト")) return false;
                if (ChoiceStep==0) {
                    auto equipment=R.LocalLoadout();
                    equipment[int(district::Weapon::Shotgun)]=district::WeaponVariant::Quick;
                    equipment[int(district::Weapon::Gatling)]=district::WeaponVariant::Heavy;
                    G.setLoadout(equipment); R.SelectLoadout(equipment);
                    Tap(PC,EKeys::B); ++ChoiceStep; return false;
                }
                if (ChoiceStep==1) { Tap(PC,EKeys::Three); ++ChoiceStep; return false; }
                if (R.LocalCharacter()!=2) return Fail(TEXT("Guest lobby did not select Nox"));
                if (R.CharacterFor(0)!=1) return false;
                if (G.killLimit!=20) return Fail(TEXT("Guest did not receive the lobby goal"));
                if (ChoiceStep==2) { Tap(PC,EKeys::R); ++ChoiceStep; return false; }
                if (ChoiceStep==3) { Tap(PC,EKeys::Five); ++ChoiceStep; return false; }
                FScreenshotRequest::RequestScreenshot(Dir/TEXT("Lobby.png"),true,false);
                FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("guest-ready"))); Step=2;
            } else if (Step==2 && R.Stage==ERoomStage::Playing) {
                const auto HostPosition = R.Seats[0].Position;
                const float Distance = std::hypot(G.player.x-HostPosition.x,G.player.y-HostPosition.y);
                SawRocket|=std::any_of(G.blasts.begin(),G.blasts.end(),
                    [](const district::ToyBlast& b) { return b.weapon==district::Weapon::Bazooka; });
                SawBlastLift|=G.health<district::maxHealth && G.airborne;
                if (!SawIncoming && std::any_of(G.impacts.begin(),G.impacts.end(),[&](const auto& hit) {
                    return hit.attacker==0 && hit.victim==R.LocalId;
                })) {
                    SawIncoming=true;
                    FScreenshotRequest::RequestScreenshot(Dir/TEXT("Damage-Received.png"),true,false);
                }
                if (!DuelReady) {
                    if (G.loadout!=R.LocalLoadout() ||
                        G.ammo[int(district::Weapon::Shotgun)].loaded!=district::weaponDefinition(
                            district::Weapon::Shotgun,district::WeaponVariant::Quick).ammo.capacity)
                        return Fail(TEXT("Guest spawned with different equipment or starter ammunition"));
                    if (PC->DistrictFolder.IsEmpty() && Distance < 59.99f) return Fail(TEXT("Guest spawned beside host"));
                    const auto* host=PC->Avatars.FindRef(0).Get();
                    if (R.LoadoutFor(0)[int(district::Weapon::MachineGun)]!=district::WeaponVariant::Custom
                        || !host || host->VisibleSlot()!=int(district::Weapon::MachineGun)) return false;
                    if (host->VisibleVariant()!=district::WeaponVariant::Custom)
                        return Fail(TEXT("Guest rendered the host machine gun with a model other than Custom"));
                    if (!RequestedGuestShotgun) {
                        Tap(PC,PC->Bindings.Key(PC->Bindings.Weapon(int(district::Weapon::Shotgun))));
                        RequestedGuestShotgun=true;
                        return false;
                    }
                    if (G.weapon!=district::Weapon::Shotgun) return false;
                    FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("guest-saw-spawn")));
                    DuelReady=true;
                } else if (!SentNetworkVoice && FPaths::FileExists(Dir/TEXT("voice-positioned"))) {
                    if (!RequestedNetworkVoice) RequestedNetworkVoice=PC->TriggerNoxVoice(noxvoice::Cue::Help);
                    const int count=PC->PlayedNoxVoice.FilterByPredicate([&](const auto& event) {
                        return event.seat==R.LocalId && noxvoice::bank[event.line].cue==noxvoice::Cue::Help;
                    }).Num();
                    if (count>1) return Fail(TEXT("The owner replayed its echoed Nox callout"));
                    if (count==1) {SentNetworkVoice=true;FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("voice-sent")));}
                // Wait for the blast, takeoff and landing to reach the guest before aiming back.
                } else if (SawRocket && SawBlastLift && !G.airborne &&
                           G.health<district::maxHealth && G.health>district::maxHealth-district::weapons[int(district::Weapon::Bazooka)].damage &&
                           G.clear(G.player,HostPosition)) {
                    HostHealthAfterBlast=R.Seats[0].Health;
                    if (!SawIncoming) return Fail(TEXT("Guest did not receive its directional damage event"));
                    if (HostHealthAfterBlast>=district::maxHealth || R.Seats[0].Hits!=1)
                        return Fail(TEXT("Guest did not see the shooter's own splash and single enemy hit"));
                    G.face(district::along(HostPosition,{0,0,-1},.55f));
                    Tap(PC,EKeys::T);
                    Step=14;
                }
            } else if (Step==14 && G.weapon==district::Weapon::Rifle) {
                Tap(PC,EKeys::RightMouseButton); Step=15;
            } else if (Step==15 && G.accuracy.scopeTime>=district::rifleFocusSeconds-.001f && G.drawRemaining<=0) {
                G.face(district::along(R.Seats[0].Position,{0,0,-1},.55f));
                Key(PC,EKeys::F,IE_Pressed); Step=3;
            } else if (Step==3 && G.score==0 && G.hits==1) {
                if (G.ammo[int(district::Weapon::Rifle)].reloading>0) {
                    if (G.rifleScoped()) return Fail(TEXT("Guest kept the rifle scope open during reload"));
                    SawRifleReload=true;
                }
                SawRifleRefocus|=G.rifleScoped() && G.timeToNextShot()>0;
                if (!SawDamage && std::any_of(G.impacts.begin(),G.impacts.end(),[&](const auto& hit) {
                    return hit.attacker==R.LocalId && hit.victim==0;
                }) && G.weapon==district::Weapon::Rifle && R.Seats[0].Health==HostHealthAfterBlast-G.weaponStats().damage &&
                    R.Seats[0].Respawns==0) {
                    SawDamage = true;
                    G.face(R.Seats[0].Position);
                    FScreenshotRequest::RequestScreenshot(Dir/TEXT("CombatHUD.png"),true,false);
                }
            } else if (Step==3 && G.score==1) {
                if (!SawDamage) return Fail(TEXT("Guest did not see partial rival health and equipped weapon"));
                if (!SawRifleReload || !SawRifleRefocus) return Fail(TEXT("Guest missed the rifle reload and return to scope"));
                SawHeadshot|=std::any_of(G.impacts.begin(),G.impacts.end(),[&](const auto& hit) {
                    return hit.headshot && hit.attacker==R.LocalId && hit.victim==0;
                });
                if (!G.eliminations.empty()) {
                    const auto& entry=G.eliminations.back();
                    if (entry.killer!=R.LocalId || entry.victim!=0 || entry.weapon!=district::Weapon::Rifle)
                        return Fail(TEXT("Incorrect replicated elimination"));
                    if (!SawKillFeed && !G.pickups.count(entry.serial))
                        return Fail(TEXT("Guest missed the free-for-all kill pickup"));
                    SawKillFeed=true;
                }
                if (G.player.z-G.floorZ(G.player.x,G.player.y)-district::eyeHeight(G.crouch) > .3f) SawJump = true;
                const float Eye = G.player.z-G.floorZ(G.player.x,G.player.y);
                if (R.Seats[R.LocalId].Crouch > .98f && FMath::IsNearlyEqual(Eye,district::eyeHeight(1),.06f)) SawCrouch = true;
                if (!Pressed) {
                    Pressed=true; MoveUntil=Now+.7;
                    Tap(PC,EKeys::RightMouseButton); // Leave the rifle scope before testing the chase camera and sprint jump.
                    Key(PC,EKeys::F,IE_Released);
                    Key(PC,EKeys::T,IE_Released);
                    Key(PC,EKeys::Up,IE_Pressed);
                    Key(PC,EKeys::RightShift,IE_Pressed);
                    Key(PC,EKeys::SpaceBar,IE_Pressed);
                }
                if (Pressed && !Released && Now>MoveUntil) {
                    Released=true;
                    Key(PC,EKeys::SpaceBar,IE_Released);
                    Key(PC,EKeys::RightShift,IE_Released);
                    Key(PC,EKeys::Up,IE_Released);
                    Key(PC,EKeys::RightControl,IE_Pressed);
                    FScreenshotRequest::RequestScreenshot(Dir/TEXT("InGame.png"),true,false);
                }
                if (Released && !ControlReleased && SawCrouch && Now>MoveUntil+1.) {
                    const FVector EyePosition(G.player.x*100,-G.player.y*100,G.player.z*100);
                    if (FVector::DistXY(PC->GetViewTarget()->GetActorLocation(),EyePosition)<55)
                        return Fail(TEXT("Nox did not start in third person"));
                    Key(PC,EKeys::V,IE_Pressed);
                    Key(PC,EKeys::RightControl,IE_Released);
                    ControlReleased=true;
                }
                if (ControlReleased && !SawStandAgain && R.Seats[R.LocalId].Crouch == 0 && FMath::IsNearlyEqual(Eye,district::eyeHeight(0),.06f)) {
                    const FVector EyePosition(G.player.x*100,-G.player.y*100,G.player.z*100);
                    if (FVector::DistXY(PC->GetViewTarget()->GetActorLocation(),EyePosition)>10.f)
                        return Fail(TEXT("V did not switch Nox to first person"));
                    Key(PC,EKeys::V,IE_Released);
                    SawStandAgain=true;
                }
                if (ControlReleased && SawStandAgain && !SentControlsDone) {
                    FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("guest-controls-done")));
                    SentControlsDone=true;
                }
                if (R.Stage==ERoomStage::Results && FPaths::FileExists(Dir/TEXT("master-saw-move"))) {
                    if (!PC->MatchResult || !PC->MatchResult->Local()) return Fail(TEXT("Guest missed its result report"));
                    const auto& summary=*PC->MatchResult;
                    const auto* hostRow=summary.Rows.FindByPredicate([](const auto& row){return row.Seat==0;});
                    const auto& local=*summary.Local();
                    if (!hostRow || hostRow->Level!=2 || local.Rank!=1 || local.Detail.weaponKills[int(district::Weapon::Rifle)]!=1 ||
                        local.Detail.headshots!=1 || local.Detail.bestStreak!=1 || local.Reward.xp!=85 ||
                        summary.TotalXP!=PC->Profiles.Experience)
                        return Fail(TEXT("Guest report disagrees with the host level, medals or match payout"));
                    FScreenshotRequest::RequestScreenshot(Dir/TEXT("NoxResult.png"),true,false);
                    if (!SawKillFeed || !SawHeadshot || R.PingMs(1)<0) return Fail(TEXT("Guest missed headshot, kill feed or measured round trip"));
                    if (!SawJump) return Fail(TEXT("Guest did not receive the sprint jump height"));
                    if (!SawStandAgain) return Fail(TEXT("Guest did not receive crouch and stand"));
                    if (!SawMotionDatagram) return Fail(TEXT("Guest did not display any intermediate movement datagrams"));
                    if (G.seconds!=0 || R.Seats[R.LocalId].Score!=1 || R.Seats[R.LocalId].Respawns!=0 ||
                        R.Seats[0].Respawns!=1) return Fail(TEXT("Guest result kills or deaths mismatch"));
                    FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("guest-result"))); Step=4;
                }
            } else if (Step==4 && R.Stage==ERoomStage::Lobby && G.screen==district::Screen::Map && G.killLimit==30) {
                if (R.Generation()!=1 || R.Seats.Num()!=2 || R.LocalCharacter()!=2 || R.CharacterFor(0)!=1)
                    return Fail(TEXT("Guest lost its room or character selections between matches"));
                Tap(PC,EKeys::O); Step=11;
            } else if (Step==11 && PC->MouseSettings.opened) {
                Tap(PC,EKeys::Escape); Step=12;
            } else if (Step==12 && !PC->MouseSettings.opened && R.Stage==ERoomStage::Lobby) {
                FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("guest-lobby-ready"))); Step=13;
            } else if (Step==13 && R.Stage==ERoomStage::Playing && R.Generation()==2) {
                if (G.killLimit!=30) return Fail(TEXT("Second match did not use the edited lobby rules"));
                if (G.hits!=0 || G.shots!=0 || G.score!=0 || G.respawns!=0 || R.Seats[0].Respawns!=0 ||
                    G.health!=district::maxHealth || G.weapon!=district::Weapon::MachineGun)
                    return Fail(TEXT("Restart did not reset health, weapon, kills and deaths"));
                if (!PC->Bindings.Assign(EPlayAction::Jump,EKeys::G)) return Fail(TEXT("Guest could not rebind jump"));
                Step=6;
            } else if (Step==6 && R.Stage==ERoomStage::Playing) {
                const float Height=G.player.z-G.floorZ(G.player.x,G.player.y)-district::eyeHeight(G.crouch);
                if (JumpPhase==ERestartJump::Takeoff || JumpPhase==ERestartJump::Peak)
                    RestartPeak=FMath::Max(RestartPeak,Height);
                if (ReleaseKey.IsValid()) {
                    Key(PC,ReleaseKey,IE_Released);
                    ReleaseKey=EKeys::Invalid;
                } else if (JumpPhase==ERestartJump::Spawn && G.screen==district::Screen::Play && R.PingMs(R.LocalId)>=0) {
                    Key(PC,EKeys::One,IE_Pressed);
                    ReleaseKey=EKeys::One;
                    JumpPhase=ERestartJump::RecallGun;
                } else if (JumpPhase==ERestartJump::RecallGun && R.Seats[R.LocalId].Weapon==district::Weapon::Spade) {
                    Tap(PC,EKeys::Q);
                    JumpPhase=ERestartJump::RecallMelee;
                } else if (JumpPhase==ERestartJump::RecallMelee && G.weapon==district::Weapon::MachineGun &&
                           R.Seats[R.LocalId].Weapon==district::Weapon::MachineGun) {
                    Tap(PC,EKeys::Q);
                    JumpPhase=ERestartJump::Equipment;
                } else if (JumpPhase==ERestartJump::Equipment && G.weapon==district::Weapon::Spade &&
                           R.Seats[R.LocalId].Weapon==district::Weapon::Spade && FMath::Abs(Height)<.08f) {
                    Key(PC,EKeys::G,IE_Pressed);
                    ReleaseKey=EKeys::G;
                    FirstJumpAt=Now;
                    JumpPhase=ERestartJump::Takeoff;
                } else if (JumpPhase==ERestartJump::Takeoff && Now-FirstJumpAt>=.22) {
                    // A player's second press occurs during ascent, independently of relay round-trip time.
                    Key(PC,EKeys::G,IE_Pressed);
                    ReleaseKey=EKeys::G;
                    JumpPhase=ERestartJump::Peak;
                } else if (JumpPhase==ERestartJump::Peak && G.weapon==district::Weapon::Spade && RestartPeak>1.35f) {
                    FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("guest-restarted")));
                    Step=7;
                }
            } else if (Step==7 && G.health==1 && !G.airborne) {
                G.pitch=-1.48f;
                Tap(PC,PC->Bindings.Key(EPlayAction::Weapon7));
                Step=8;
            } else if (Step==8 && G.weapon==district::Weapon::Grenade && R.Seats[R.LocalId].Weapon==G.weapon &&
                       G.drawRemaining<=0) {
                Key(PC,EKeys::F,IE_Pressed);
                Step=9;
            } else if (Step==9 && G.shots==1) {
                Key(PC,EKeys::F,IE_Released);
                Step=10;
            } else if (Step==10 && G.respawns==1 && !G.eliminations.empty()) {
                const auto& event=G.eliminations.back();
                if (event.killer!=R.LocalId || event.victim!=R.LocalId || event.weapon!=district::Weapon::Grenade ||
                    G.score!=0 || G.hits!=0 || G.shots!=1 || G.health!=district::maxHealth || !G.pickups.empty())
                    return Fail(TEXT("Guest did not receive the self-blast, respawn and matching statistics"));
                if (PC->Profiles.Weapons[int(district::Weapon::Rifle)].Kills!=1 ||
                    PC->Profiles.Weapons[int(district::Weapon::Grenade)].Deaths!=1 || PC->Profiles.Total().Kills!=1)
                    return Fail(TEXT("Guest profile did not retain the rifle kill and self-blast death across matches"));
                if (!FScreenshotRequest::IsScreenshotRequested()) {
                    FScreenshotRequest::RequestScreenshot(Dir/TEXT("SelfBlast.png"),true,false);
                    FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("guest-saw-self-blast")));
                    Step=5;
                }
            } else if (Step==5 && R.Stage==ERoomStage::Offline && G.screen==district::Screen::Start) return true;
        }
        return false;
    }
private:
    bool Fail(const FString& Why) { Test->AddError(Why); return true; }
    FAutomationTestBase* Test;
    bool Host, SelectedEntry=false, Pressed=false, Released=false, SawSpawn=false, SawMove=false, DuelReady=false;
    bool RequestedGuestShotgun=false;
    bool SawJump=false, SawLanding=false, SawDamage=false, SawHeadshot=false, SawKillFeed=false, SawRocket=false, SawBlastLift=false;
    bool SawBlastSetup=false, SawBlastPeak=false, SawBlastLanding=false, SawIncoming=false, SawMotionDatagram=false;
    bool SawRifleReload=false,SawRifleRefocus=false;
    bool RequestedNetworkVoice=false,SentNetworkVoice=false,SawNetworkVoice=false,VoiceRecording=false;
    double VoiceDoneAt=0;
    FScopedCVar<int32> KeepVoiceMix{TEXT("au.NeverDisableSubmixes"),1};
    FScopedCVar<int32> KeepUnfocusedVoice{TEXT("au.DisableAppVolume"),1};
    int HostHealthAfterBlast=0;
    bool SawCrouch=false, SawStandAgain=false, ControlReleased=false, SentControlsDone=false;
    FString Dir;
    int Step=0,ChoiceStep=0;
    int GraphicsStep=0;
    std::array<menu::GraphicsQuality,int(menu::GraphicsOption::Count)> OriginalGraphics{};
    enum class ERestartJump { Spawn, RecallGun, RecallMelee, Equipment, Takeoff, Peak };
    ERestartJump JumpPhase=ERestartJump::Spawn;
    FKey ReleaseKey;
    double FirstJumpAt=0;
    float RestartPeak=0;
    double Expires=FPlatformTime::Seconds()+120., MoveUntil=0;
    district::Point Initial;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarLivePairTest,"Mapwar.Online.TwoWindows",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarLivePairTest::RunTest(const FString&) {
    FString Dir;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPairDir="),Dir)) {
        AddInfo(TEXT("Run Tools/test_room.ps1 for the two-process integration test.")); return true;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FMapwarLivePair(this,FParse::Param(FCommandLine::Get(),TEXT("MapwarPairHost")),Dir));
    return true;
}

class FCheckWorldPinPair final : public IAutomationLatentCommand {
    enum class EStep { Enter, Join, Location, PickWorkshop, Workshop, PickScan, ScanRoom, PickApartment, Apartment, PickExpo, Expo, OpenMap, Pin, WaitDistrict, View, CloseView, Start, Playing, Leave, Rejoin, Finish };
public:
    FCheckWorldPinPair(FAutomationTestBase* InTest,bool InHost,FString InDir)
        : Test(InTest),Host(InHost),Dir(MoveTemp(InDir)) {}
    bool Update() override {
        auto* pc=Controller();
        if (!pc) return Fail(TEXT("Missing player controller"));
        auto& room=pc->Room;
        const auto state=room.DistrictState(room.LocalId);
        if (FPlatformTime::Seconds()>Deadline || !pc->LoadError.IsEmpty() ||
            state==ERoomDistrictState::Failed || state==ERoomDistrictState::Mismatch)
            return Fail(FString::Printf(TEXT("Room pin step %d, stage %d, revision %d, seat state %d. Room %.7f/%.7f %s, local %.7f/%.7f %s, folder '%s', notice '%s', error '%s'."),
                int(Step),int(room.Stage),room.District.Revision,int(state),room.District.Latitude,room.District.Longitude,
                *room.District.Fingerprint,pc->Pin.loadedLat,pc->Pin.loadedLon,*pc->DistrictFingerprint,*pc->DistrictFolder,
                *room.Notice,UTF8_TO_TCHAR(pc->Pin.error.c_str())));
        const FString ticket=Dir/TEXT("pin-invite");
        switch (Step) {
        case EStep::Enter: {
            if (pc->Game.screen!=district::Screen::Start || room.Stage!=ERoomStage::Offline)
                return Fail(TEXT("Room pin test expected the home screen"));
            const auto saved=pc->PinService.districts.library();
            if (saved.size()!=1) return Fail(TEXT("Expected a single offline fixture in the isolated pin library"));
            Latitude=saved[0].lat; Longitude=saved[0].lon;
            TArray<uint8> navigation;
            const auto navFile=saved[0].folder / "district.nav";
            if (!FFileHelper::LoadFileToArray(navigation,navFile.c_str()) || !Expected.load(navigation.GetData(),navigation.Num()) ||
                (Expected.nav==pc->Game.nav && Expected.elev==pc->Game.elev)) return Fail(TEXT("The test needs a distinct playable district"));
            Tap(pc, Host ? EKeys::H : EKeys::J);
            Step=EStep::Join;
            break;
        }
        case EStep::Join:
            if (Host && room.Stage==ERoomStage::Lobby && !room.Invite.IsEmpty()) {
                if (!FFileHelper::SaveStringToFile(room.Invite,*ticket)) return Fail(TEXT("Cannot share room pin invite"));
                Step=EStep::Location;
            } else if (!Host && room.Stage==ERoomStage::JoinPrompt) {
                FString invite;
                if (FPaths::FileExists(ticket) && FFileHelper::LoadFileToString(invite,*ticket) && FMapwarRoom::IsInvite(invite)) {
                    room.Open(false,invite);
                    Step=EStep::Workshop;
                }
            }
            break;
        case EStep::Location:
            if (room.Seats.Num()!=2 || !room.DistrictsReady()) break;
            Tap(pc,EKeys::M);
            Step=EStep::PickWorkshop;
            break;
        case EStep::PickWorkshop:
            Tap(pc,EKeys::N);
            Step=EStep::Workshop;
            break;
        case EStep::Workshop: {
            if (room.District.Kind!=district::MapKind::NightWorkshop || !room.LocalDistrictReady()) break;
            if (!pc->Game.nightWorkshop() || pc->GuestMap.opened || room.District.Fingerprint!=pc->DistrictFingerprint.ToLower())
                return Fail(TEXT("The observatory was acknowledged without installing the same geometry"));
            const FString receipt=Dir/TEXT("guest-observatory");
            if (!Host) {
                if (!FFileHelper::SaveStringToFile(TEXT("ready"),*receipt)) return Fail(TEXT("Could not confirm guest arena"));
                Step=EStep::ScanRoom;
                break;
            }
            if (!FPaths::FileExists(receipt) || !room.DistrictsReady()) break;
            Tap(pc,EKeys::M);
            Step=EStep::PickScan;
            break;
        }
        case EStep::PickScan:
            Tap(pc,EKeys::G);
            Step=EStep::ScanRoom;
            break;
        case EStep::ScanRoom: {
            if (room.District.Kind!=district::MapKind::ScanRoom || !room.LocalDistrictReady()) break;
            if (pc->Game.mapKind!=room.District.Kind || pc->Game.jumpPads.empty() ||
                room.District.Fingerprint!=pc->DistrictFingerprint.ToLower()) return Fail(TEXT("The scanned room or its jump pad differs"));
            const FString receipt=Dir/TEXT("guest-scan-room");
            if (!Host) {
                if (!FFileHelper::SaveStringToFile(TEXT("ready"),*receipt)) return Fail(TEXT("Could not confirm guest scan"));
                Step=EStep::Apartment;
                break;
            }
            if (!FPaths::FileExists(receipt) || !room.DistrictsReady()) break;
            Tap(pc,EKeys::M);
            Step=EStep::PickApartment;
            break;
        }
        case EStep::PickApartment:
            Tap(pc,EKeys::H);
            Step=EStep::Apartment;
            break;
        case EStep::Apartment: {
            if (room.District.Kind!=district::MapKind::Apartment || !room.LocalDistrictReady()) break;
            if (pc->Game.mapKind!=room.District.Kind || pc->Game.worldExtent()!=125 ||
                room.District.Fingerprint!=pc->DistrictFingerprint.ToLower()) return Fail(TEXT("Apartment geometry differs between peers"));
            const FString receipt=Dir/TEXT("guest-apartment");
            if (!Host) {
                if (!FFileHelper::SaveStringToFile(TEXT("ready"),*receipt)) return Fail(TEXT("Could not confirm guest apartment"));
                Step=EStep::Expo;
                break;
            }
            if (!FPaths::FileExists(receipt) || !room.DistrictsReady()) break;
            Tap(pc,EKeys::M);
            Step=EStep::PickExpo;
            break;
        }
        case EStep::PickExpo:
            Tap(pc,EKeys::E);
            Step=EStep::Expo;
            break;
        case EStep::Expo: {
            if (room.District.Kind!=district::MapKind::OsakaExpo || !room.LocalDistrictReady()) break;
            if (pc->Game.mapKind!=room.District.Kind || pc->Game.worldExtent()!=1000 ||
                room.District.Fingerprint!=pc->DistrictFingerprint.ToLower())
                return Fail(TEXT("The Osaka Expo did not install the same full-size geometry on both peers"));
            const FString receipt=Dir/TEXT("guest-osaka-expo");
            if (!Host) {
                if (!FFileHelper::SaveStringToFile(TEXT("ready"),*receipt)) return Fail(TEXT("Could not confirm guest Expo"));
                Step=EStep::WaitDistrict;
                break;
            }
            if (!FPaths::FileExists(receipt) || !room.DistrictsReady()) break;
            Tap(pc,EKeys::M);
            Step=EStep::OpenMap;
            break;
        }
        case EStep::OpenMap:
            Tap(pc,EKeys::P);
            Step=EStep::Pin;
            break;
        case EStep::Pin: {
            auto& map=pc->Pin;
            if (!map.opened) return Fail(TEXT("Host cannot open the world map from the online location panel"));
            map.centerOn(Latitude,Longitude); map.layout();
            const float x=pinmap::view.x+pinmap::view.w/2, y=pinmap::view.y+pinmap::view.h/2;
            map.input({x,y,0,true,true,false,false,false});
            map.input({x,y,0,false,false,true,false,false});
            map.input({x,y,0,true,true,false,false,false});
            map.input({x+64,y-32,0,false,false,true,false,false});
            map.input({x+64,y-32,1,false,false,false,false,false});
            const auto marker=map.marker();
            if (!map.pinned || !FMath::IsNearlyEqual(marker.first,x+64) || !FMath::IsNearlyEqual(marker.second,y-32))
                return Fail(TEXT("The host cannot pan and zoom around the selected pin"));
            Tap(pc,EKeys::Enter);
            Step=EStep::WaitDistrict;
            break;
        }
        case EStep::WaitDistrict:
            if (room.Stage==ERoomStage::Playing) return Fail(TEXT("Applying a pin started a match before the host pressed Start"));
            if (room.District.Kind!=district::MapKind::Pin || !room.LocalDistrictReady()) break;
            if (room.Stage!=ERoomStage::Lobby || !pc->Pin.atLoadedPin(Latitude,Longitude) || pc->DistrictFolder.IsEmpty() ||
                Expected.nav!=pc->Game.nav || Expected.elev!=pc->Game.elev)
                return Fail(TEXT("The selected district was acknowledged without installing its coordinates and collision"));
            if (Host) Step=EStep::Start;
            else { Tap(pc,EKeys::P); Step=EStep::View; }
            break;
        case EStep::View: {
            auto& map=pc->GuestMap;
            if (!map.opened || !map.pinned) break;
            if (pc->Pin.opened) return Fail(TEXT("The guest opened the host's editable map"));
            const auto [x,y]=map.marker();
            const float radius=map.halfWidth();
            map.input({x,y,0,true,true,false,false,false});
            map.input({x-45,y+36,0,false,false,true,false,false});
            map.input({x-45,y+36,1,false,false,false,false,false});
            map.input({x+70,y-30,0,true,true,false,false,false});
            map.input({x+70,y-30,0,false,false,true,false,false});
            const auto moved=map.marker();
            if (!FMath::IsNearlyEqual(moved.first,x-45) || !FMath::IsNearlyEqual(moved.second,y+36) ||
                !FMath::IsNearlyEqual(map.halfWidth(),2*radius) || !FMath::IsNearlyEqual(map.latitude(),Latitude,1.e-7) ||
                !FMath::IsNearlyEqual(map.longitude(),Longitude,1.e-7)) return Fail(TEXT("Guest exploration moved or replaced the host pin"));
            Tap(pc,EKeys::Enter);
            Step=EStep::CloseView;
            break;
        }
        case EStep::CloseView:
            if (!pc->GuestMap.opened || pc->Pin.busy || pc->Pin.opened || room.Stage!=ERoomStage::Lobby)
                return Fail(TEXT("Enter in the guest viewer started a new district or match"));
            Tap(pc,EKeys::Escape);
            Step=EStep::Start;
            break;
        case EStep::Start:
            if (Host) {
                if (!FPaths::FileExists(Dir/TEXT("pin-view-closed")) || !room.DistrictsReady()) break;
                Tap(pc,EKeys::Enter);
            } else {
                if (pc->GuestMap.opened) return Fail(TEXT("Escape did not close the guest's map"));
                if (!FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("pin-view-closed")))) return Fail(TEXT("Cannot signal guest viewer closed"));
            }
            Step=EStep::Playing;
            break;
        case EStep::Playing:
            if (room.Stage!=ERoomStage::Playing) break;
            if (pc->Game.screen!=district::Screen::Play || !room.LocalDistrictReady() || !pc->Pin.atLoadedPin(Latitude,Longitude) ||
                !pc->Game.free(pc->Game.player.x,pc->Game.player.y))
                return Fail(TEXT("A player entered the match on a different map"));
            if (!Host) {
                Tap(pc,EKeys::Escape);
                Step=EStep::Leave;
            } else Step=EStep::Finish;
            break;
        case EStep::Leave:
            if (pc->Game.screen!=district::Screen::Pause) break;
            Tap(pc,EKeys::M);
            Step=EStep::Rejoin;
            break;
        case EStep::Rejoin: {
            if (room.Stage==ERoomStage::Offline && pc->Game.screen==district::Screen::Start) {
                Tap(pc,EKeys::J);
                break;
            }
            if (room.Stage!=ERoomStage::JoinPrompt) break;
            FString invite;
            if (!FFileHelper::LoadFileToString(invite,*ticket)) return Fail(TEXT("Missing rejoin invite"));
            room.Open(false,invite);
            Step=EStep::Finish;
            break;
        }
        case EStep::Finish:
            if (Host) {
                if (!FPaths::FileExists(Dir/TEXT("pin-rejoined"))) break;
            } else {
                if (room.Stage!=ERoomStage::Playing) break;
                if (!room.LocalDistrictReady() || !pc->Pin.atLoadedPin(Latitude,Longitude) ||
                    Expected.nav!=pc->Game.nav || Expected.elev!=pc->Game.elev) return Fail(TEXT("Late join entered before matching the map"));
                if (!FFileHelper::SaveStringToFile(TEXT("ok"),*(Dir/TEXT("pin-rejoined")))) return Fail(TEXT("Could not signal late join"));
            }
            room.Leave(); pc->Game.screen=district::Screen::Start;
            return true;
        }
        return false;
    }
private:
    bool Fail(const FString& message) { Test->AddError(message); return true; }
    FAutomationTestBase* Test;
    bool Host;
    FString Dir;
    double Latitude=0, Longitude=0;
    district::Round Expected;
    EStep Step=EStep::Enter;
    double Deadline=FPlatformTime::Seconds()+65.;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarWorldPinPairTest,"Mapwar.Online.WorldPin",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarWorldPinPairTest::RunTest(const FString&) {
    FString dir;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPairDir="),dir)) {
        AddInfo(TEXT("Run Tools/Test/test_room.ps1 for the two-process pin test.")); return true;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FCheckWorldPinPair(this,FParse::Param(FCommandLine::Get(),TEXT("MapwarPairHost")),dir));
    return true;
}

// Each guest runs the same room protocol as a player, over its own peer process.
class FCheckTenSeats final : public IAutomationLatentCommand {
    struct FGuest { FMapwarRoom Room; district::Round Game; };
    enum class EStep { Open, Invite, Fill, OpenMembers, Members, Full, StartMatch, Vacancy, LateJoin, Scoreboard, ReleaseTab, Duel, Results, Finish };
public:
    FCheckTenSeats(AMapwarController* Controller,FAutomationTestBase* InTest,FString Folder)
        : PC(Controller),Test(InTest),Dir(MoveTemp(Folder)) {}
    bool Update() override {
        auto& Host=PC->Room;
        auto& Game=PC->Game;
        const double Now=FPlatformTime::Seconds();
        if (Now>Expires) {
            FString missing;
            if (Step==EStep::Scoreboard) for (int id=1;id<district::maxPlayers;++id)
                if (Host.PingMs(id)<0 || Extra.Room.PingMs(id)<0)
                    missing+=FString::Printf(TEXT(" %d(%d/%d)"),id,Host.PingMs(id),Extra.Room.PingMs(id));
            return Fail(FString::Printf(TEXT("Timed out in step %d, seats=%d, stages=%d/%d, round=%d/%d, screen=%d, mode=%d, probes=%d, Tab=%d, missing pings=[%s]: %s"),
                int(Step),Host.Seats.Num(),int(Host.Stage),int(Extra.Room.Stage),Host.Generation(),Extra.Room.Generation(),
                int(Game.screen),int(Game.mode),Host.ProbeSerial,PC->IsInputKeyDown(EKeys::Tab),*missing,*Host.Notice));
        }
        auto pumpGuest=[&](FGuest& guest) {
            guest.Room.Pump(guest.Game,0.f);
            if (guest.Room.District.Revision>0 && !guest.Room.LocalDistrictReady())
                guest.Room.ReportDistrict(guest.Room.District.Revision,Host.District.Fingerprint);
        };
        for (auto& Guest : Guests) pumpGuest(Guest);
        pumpGuest(Extra);
        switch (Step) {
        case EStep::Open:
            Game.screen=district::Screen::Map;
            Game.mode=district::Mode::FreeForAll;
            Host.Open(true); Step=EStep::Invite;
            break;
        case EStep::Invite:
            if (Host.Stage!=ERoomStage::Lobby) break;
            Host.SetLobbyRules(Game,district::Mode::FreeForAll,20);
            for (auto& Guest : Guests) Guest.Room.Open(false,Host.Invite);
            Step=EStep::Fill;
            break;
        case EStep::Fill: {
            if (Host.Seats.Num()!=district::maxPlayers || !Host.DistrictsReady()) break;
            TSet<int> Ids;
            for (int i=0;i<int(Guests.size());++i) {
                const auto& Room=Guests[i].Room;
                if (Room.Stage!=ERoomStage::Lobby || Room.Seats.Num()!=district::maxPlayers) return false;
                if (Guests[i].Game.killLimit!=20) return Fail(TEXT("Guest missed the host's kill limit"));
                Ids.Add(Room.LocalId);
                if (Room.LocalId==district::maxPlayers-1) LastGuest=i;
            }
            if (Ids.Num()!=int(Guests.size()) || Ids.Contains(0) || LastGuest==INDEX_NONE)
                return Fail(TEXT("Guests did not receive nine distinct seats"));
            Capture(TEXT("TenSeatLobby.png"));
            Step=EStep::OpenMembers;
            break;
        }
        case EStep::OpenMembers:
            Tap(PC,EKeys::T);
            Step=EStep::Members;
            break;
        case EStep::Members: {
            Capture(TEXT("TenSeatMembers.png"));
            Extra.Room.Open(false,Host.Invite);
            if (Extra.Room.Stage!=ERoomStage::Connecting) return Fail(TEXT("Overflow connection did not start"));
            Step=EStep::Full;
            break;
        }
        case EStep::Full:
            if (Extra.Room.LocalId>0 || Host.Seats.Num()!=district::maxPlayers) return Fail(TEXT("Full room admitted an eleventh player or lost a seat"));
            if (Extra.Room.Stage!=ERoomStage::Offline) break;
            Host.Start(Game,Game.mapStart.x,Game.mapStart.y);
            Step=EStep::StartMatch;
            break;
        case EStep::StartMatch:
            for (auto& Guest : Guests) if (Guest.Room.Stage!=ERoomStage::Playing || Guest.Room.Seats.Num()!=district::maxPlayers)
                return false;
            Guests[LastGuest].Room.Leave();
            Step=EStep::Vacancy;
            break;
        case EStep::Vacancy:
            if (Host.Seats.Num()!=district::maxPlayers-1 || Host.Seats.Contains(district::maxPlayers-1)) break;
            Extra.Game=Game;
            Extra.Room.Open(false,Host.Invite);
            Step=EStep::LateJoin;
            break;
        case EStep::LateJoin: {
            if (Extra.Room.Stage!=ERoomStage::Playing || Extra.Room.Seats.Num()!=district::maxPlayers) break;
            const int Id=Extra.Room.LocalId;
            if (Id!=district::maxPlayers-1) return Fail(TEXT("Late joiner did not receive the vacated seat"));
            auto& Target=Host.Runners[Id].Sim;
            if (Extra.Game.killLimit!=20) return Fail(TEXT("Late joiner missed the kill limit"));
            Target.score=Game.killLimit-1;
            auto& Master=Host.Runners[0].Sim;
            Target.player=DuelPosition(Game,Master.player);
            Master.face(Target.player);
            Host.Fire(Game,0,Master.respawns,Master.yaw,Master.pitch);
            Host.Snapshot(Game);
            if (Target.health!=district::maxHealth-Master.weaponStats().headDamage()) return Fail(TEXT("Tenth seat took no damage"));
            PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                EKeys::Tab,IE_Pressed,FPlatformTime::Cycles64()));
            Step=EStep::Scoreboard;
            break;
        }
        case EStep::Scoreboard: {
            if (!PC->IsInputKeyDown(EKeys::Tab)) break;
            for (int Id=1;Id<district::maxPlayers;++Id)
                if (Host.PingMs(Id)<0 || Extra.Room.PingMs(Id)<0) return false;
            if (Game.screen!=district::Screen::Play) return Fail(TEXT("Scoreboard interrupted the match"));
            Capture(TEXT("TenSeatScoreboard.png"));
            Step=EStep::ReleaseTab;
            break;
        }
        case EStep::ReleaseTab: {
            if (!FPaths::FileExists(Dir/TEXT("TenSeatScoreboard.png"))) break;
            PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                EKeys::Tab,IE_Released,FPlatformTime::Cycles64()));
            Step=EStep::Duel;
            break;
        }
        case EStep::Duel: {
            if (PC->IsInputKeyDown(EKeys::Tab)) break;
            if (Extra.Game.health==district::maxHealth) break;
            if (Extra.Game.score<Game.killLimit) {
                Extra.Game.face(Extra.Room.Seats[0].Position);
                const bool focused=Extra.Game.accuracy.scopeTime>=district::rifleFocusSeconds-.001f;
                Extra.Room.Controls(Extra.Game,0,0,false,focused,false,false,
                    Extra.Game.weapon==district::Weapon::Rifle ? INDEX_NONE : int(district::Weapon::Rifle),false,false,true);
                break;
            }
            for (int i=0;i<int(Guests.size());++i) if (i!=LastGuest) {
                const auto* Seat=Guests[i].Room.Seats.Find(Extra.Room.LocalId);
                if (!Seat || Seat->Score!=Game.killLimit || Seat->Weapon!=district::Weapon::Rifle ||
                    Guests[i].Room.Stage!=ERoomStage::Results) return false;
            }
            Step=EStep::Results;
            break;
        }
        case EStep::Results:
            if (Host.Stage!=ERoomStage::Results || Extra.Room.Stage!=ERoomStage::Results) break;
            if (Host.Seats.Num()!=district::maxPlayers || Extra.Room.Seats.Num()!=district::maxPlayers ||
                Extra.Game.score!=Game.killLimit || Extra.Game.seconds<=0 || Extra.Room.Seats[Extra.Room.LocalId].Respawns!=0 ||
                Extra.Room.Seats[0].Respawns!=1 || Host.Seats[0].Respawns!=1) return Fail(TEXT("Ten-player results were incomplete"));
            Capture(TEXT("TenSeatResults.png"));
            Step=EStep::Finish;
            break;
        case EStep::Finish:
            Host.Leave(); Game.screen=district::Screen::Start;
            return true;
        }
        return false;
    }
private:
    bool Fail(const FString& Reason) { Test->AddError(Reason); PC->Room.Leave(); return true; }
    void Capture(const TCHAR* Name) { FScreenshotRequest::RequestScreenshot(Dir/Name,true,false); }
    AMapwarController* PC;
    FAutomationTestBase* Test;
    FString Dir;
    EStep Step=EStep::Open;
    double Expires=FPlatformTime::Seconds()+80.;
    int LastGuest=INDEX_NONE;
    std::array<FGuest,district::maxPlayers-1> Guests;
    FGuest Extra;
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarCapacityTest,"Mapwar.Capacity.TenSeats",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarCapacityTest::RunTest(const FString&) {
    auto* PC=Controller();
    if (!PC || !PC->LoadError.IsEmpty()) return false;
    FString Dir;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPairDir="),Dir)) Dir=FPaths::ScreenShotDir();
    ADD_LATENT_AUTOMATION_COMMAND(FCheckTenSeats(PC,this,Dir));
    return true;
}
#endif
