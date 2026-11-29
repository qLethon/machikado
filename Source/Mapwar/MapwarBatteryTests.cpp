#include "MapwarGame.h"
#include "DistrictOverlay.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace {
bool OnRespawnFurniture(district::Point eye,int side) {
    const auto dock=district::BatteryMatch::bases[side];
    return eye.z>10.f+district::eyeHeight(0) && std::hypot(eye.x-dock.x,eye.y-dock.y)>=20.f;
}

void CheckRoomRespawns(district::Round& game,FAutomationTestBase& test) {
    const auto saved=game.battery;
    for (int side=0;side<2;++side) {
        game.battery.teams.fill(side);
        std::array<district::Runner,district::maxPlayers> runners{};
        district::Participants players{};
        for (int id=0;id<district::maxPlayers;++id) {
            players[id]=&runners[id];
            runners[id].health=0;
            runners[id].respawnRemaining=.01;
        }
        game.advanceLifeTimers(.02f,players);
        for (int id=0;id<district::maxPlayers;++id) {
            auto& r=runners[id];
            const auto p=r.player;
            for (int other=0;other<id;++other)
                test.TestTrue(TEXT("Simultaneous returns take separate spots"),std::hypot(p.x-runners[other].player.x,p.y-runners[other].player.y)>2*district::hitRadius);
            for (int i=0;i<30;++i) r.move(game,1.f/60,0,0,false);
            test.TestTrue(TEXT("Every perch is away from the dock with stable footing and headroom"),
                OnRespawnFurniture(p,side) && std::abs(p.z-r.player.z)<.02f && !r.airborne &&
                game.bodyFits(p.x,p.y,p.z-district::eyeHeight(0),district::standingHeight));
        }
        players.fill(nullptr);
        const int last=game.battery.lastRespawn[0];
        game.batteryRespawn(0,players);
        test.TestTrue(TEXT("Returning alone can switch perches on the next life"),last!=game.battery.lastRespawn[0]);
    }
    game.battery=saved;
}

class FBatteryPhotos final : public IAutomationLatentCommand {
    TFunction<void(int)> frame;
    TFunction<void()> restore;
    int stage=0;
    double ready=0;
public:
    FBatteryPhotos(TFunction<void(int)> pose,TFunction<void()> done):frame(MoveTemp(pose)),restore(MoveTemp(done)) {}
    bool Update() override {
        if (FPlatformTime::Seconds()<ready || FScreenshotRequest::IsScreenshotRequested()) return false;
        static const TCHAR* const names[]={TEXT("Battery-Bedroom.png"),TEXT("Battery-Study.png"),
            TEXT("Battle-Headshot-Streak.png"),TEXT("Battle-Battery-Capture.png"),
            TEXT("Respawn-Protected.png"),TEXT("Respawn-Expired.png"),TEXT("Damage-Received.png"),
            TEXT("Marker-VisibleEnemy.png"),TEXT("Marker-CoveredAlly.png"),TEXT("Marker-CoveredEnemy.png")};
        if (stage==2*UE_ARRAY_COUNT(names)) { restore(); return true; }
        if (stage%2==0) {
            frame(stage/2);
            ready=FPlatformTime::Seconds()+(stage<4 ? .7 : stage<8 ? .25 : .07);
        } else FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/names[stage/2],true,false);
        ++stage;
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarBatteryTest,"Mapwar.Gameplay.CaptureBattery",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarBatteryTest::RunTest(const FString&) {
    AMapwarController* pc=nullptr;
    for (const auto& ctx:GEngine->GetWorldContexts())
        if (ctx.World()) if (auto* p=Cast<AMapwarController>(ctx.World()->GetFirstPlayerController())) { pc=p; break; }
    if (!TestNotNull(TEXT("Local controller"),pc)) return false;
    auto& game=pc->Game;
    const auto oldFolder=pc->DistrictFolder;
    const auto oldMode=game.mode;
    const auto oldScreen=game.screen;
    game.screen=district::Screen::Map;
    pc->LobbyInput(menu::changeRules.x+10,menu::changeRules.y+10,true);
    const auto button=menu::modeButton(district::Mode::CaptureBattery);
    pc->LobbyInput(button.x+10,button.y+10,true);
    pc->LobbyInput(menu::applyRules.x+10,menu::applyRules.y+10,true);
    if (!TestTrue(TEXT("Choosing the mode installs the furnished 2LDK"),
        game.mode==district::Mode::CaptureBattery && game.mapKind==district::MapKind::Apartment)) return false;
    game.start(0,0);
    CheckRoomRespawns(game,*this);
    {
        using district::overlay::PlayerMarker;
        const auto base=district::BatteryMatch::bases[0];
        const auto camera=game.roadSpawn(base.x+4,base.y+2);
        auto marker=[&](int target,district::Point feet,bool inView=true) {
            return district::overlay::playerMarker(game,0,target,camera,feet,0,[&](auto){return inView;});
        };
        const auto otherRoom=district::BatteryMatch::bases[1];
        TestTrue(TEXT("A visible opponent has a triangle"),marker(1,{base.x+1,base.y+1,base.z})==PlayerMarker::EnemyTriangle);
        TestTrue(TEXT("The other bedroom's walls hide an enemy"),marker(1,otherRoom)==PlayerMarker::None);
        game.battery.teams[1]=game.battery.teams[0];
        TestTrue(TEXT("A teammate behind the same walls has a nameplate"),marker(1,otherRoom)==PlayerMarker::AllyName);
        TestTrue(TEXT("An offscreen ally and the local player have no marker"),
            marker(1,otherRoom,false)==PlayerMarker::None && marker(0,base)==PlayerMarker::None);
        game.battery.teams[1]=1;
        TestTrue(TEXT("An offscreen opponent has no marker"),marker(1,base,false)==PlayerMarker::None);
    }
    pc->UpdateBatteryProps();
    TestTrue(TEXT("Two visible batteries and two docks are rendered"),pc->BatteryProps.Num()==4 &&
        pc->BatteryProps[3]->IsVisible() && pc->BatteryProps[3]->GetNumSections()>0);
    game.player=game.roadSpawn(24,4);
    game.protection=999;
    for (int frame=0;frame<60*90 && game.battery.captures[1]==0;++frame)
        game.update(1.f/60,0,0,false);
    TestEqual(TEXT("Solo opponent carries the bedroom battery back through the hall"),game.battery.captures[1],1);
    TestTrue(TEXT("Only the scoring side celebrates"),game.captureEffect[1]>0 && game.captureEffect[0]==0);
    game.battery.cells[0]={district::BatteryPlace::Carried,1};
    pc->UpdateBatteryProps();
    TestTrue(TEXT("The runner's battery is compact and the dock stays full size"),
        FMath::IsNearlyEqual(pc->BatteryProps[2]->GetComponentScale().X,.44) && pc->BatteryProps[0]->GetComponentScale().X==1.);
    game.dropBattery(1,game.bots[0]); pc->UpdateBatteryProps();
    TestEqual(TEXT("Dropped battery regains its full size"),pc->BatteryProps[2]->GetComponentScale().X,1.);

    for (int fps : {30,60,120}) {
        game.start(0,0);
        auto participants=game.soloPlayers();
        auto& killer=game.bots[0];
        game.hurt(killer,&game,district::maxHealth,participants,district::Weapon::Rifle,game.player);
        const auto death=game.player;
        for (int frame=1;frame<fps*7;++frame) {
            game.update(1.f/fps,1,1,true,true);
            game.shoot();
        }
        TestTrue(TEXT("Solo stays at the death position without firing until the last frame"),
                 game.health==0 && game.deathCameraSeat==1 && game.shots==0 &&
                 game.player.x==death.x && game.player.y==death.y && game.respawns==1);
        game.update(1.f/fps,0,0,false);
        TestTrue(TEXT("Solo returns to the team base exactly seven seconds later"),
                 game.health==district::maxHealth && game.deathCameraSeat==-1 && game.protection>0 && game.respawns==1);
        TestTrue(TEXT("Respawning starts a full protection window"),FMath::IsNearlyEqual(game.protection,district::spawnProtectionSeconds,.0001f));
        const int before=game.lastImpact;
        district::Round::Damage incoming{};
        incoming[0]={600,game.player,true};
        TestFalse(TEXT("Damage already in flight cannot hit a newly protected runner"),
            game.applyDamage(killer,incoming,participants,district::Weapon::Rifle));
        game.advanceLifeTimers(district::spawnProtectionSeconds-.01f,participants);
        TestFalse(TEXT("Protection persists through its last blink"),
            game.hurt(killer,&game,600,participants,district::Weapon::Rifle,game.player));
        TestEqual(TEXT("Blocked damage emits no received-hit event"),game.lastImpact,before);
        game.advanceLifeTimers(.011f,participants);
        TestTrue(TEXT("Normal damage resumes after the window"),game.hurt(killer,&game,600,participants,district::Weapon::Rifle,game.player)
                 && game.health==district::maxHealth-600 && game.lastImpact==before+1);
    }

    FMapwarRoom host,guest;
    host.Master=true; host.LocalId=0; host.Stage=ERoomStage::Lobby;
    host.Runners.Add(0);
    const FString hash=TEXT("0123456789abcdef0123456789abcdef");
    host.SetHostDistrict(district::MapKind::Apartment,0,0,hash);
    auto join=[&](int id) {
        host.Line(FString::Printf(TEXT("UP %d"),id),game);
        host.Line(FString::Printf(TEXT("DATA %d MAPSTATUS 1 %s"),id,*hash),game);
    };
    join(1);
    host.SelectTeam(game,ERoomTeam::Red);
    host.Line(TEXT("DATA 1 TEAM 0 1"),game);
    host.Start(game,0,0);
    TestTrue(TEXT("Explicit picks stay on red until someone changes sides"),
        host.Stage==ERoomStage::Lobby && host.Generation()==0 && host.LobbyTeams().teams[1]==0);
    host.Line(TEXT("DATA 1 TEAM 0 0"),game);
    host.Start(game,0,0);
    host.Line(TEXT("DATA 1 TEAM 1 1"),game);
    TestTrue(TEXT("Teams are locked during play"),host.TeamChoice(1)==ERoomTeam::Auto && game.battery.teams[1]==1);
    auto local=game;
    guest.Stage=ERoomStage::Connecting; guest.LocalId=1;
    guest.Line(TEXT("DATA 0 MAP 1 5 0 0 ")+hash,local);
    guest.ReportDistrict(1,hash);
    void *read=nullptr,*write=nullptr;
    if (!TestTrue(TEXT("Open guest packet stream"),FPlatformProcess::CreatePipe(read,write))) return false;
    auto snapshot=[&]() {
        host.WritePipe=write;
        host.Snapshot(game);
        host.WritePipe=nullptr;
        TArray<FString> lines;
        FPlatformProcess::ReadPipe(read).ParseIntoArrayLines(lines);
        for (auto& line:lines) if (line.RemoveFromStart(TEXT("SEND 1 "))) guest.Line(TEXT("DATA 0 ")+line,local);
    };
    snapshot();
    TestTrue(TEXT("Guest enters the blue team in the study"),guest.Stage==ERoomStage::Playing &&
        local.battery.teams[1]==1 && local.battery.teams[0]==0 && local.player.y>60);
    join(4);
    TestEqual(TEXT("Late join balances teams with sparse seat IDs"),game.battery.teams[4],0);
    auto stand=[&](int id,district::Point p) {
        p.z+=district::eyeHeight(0);
        host.Runners[id].Sim.player=p;
    };
    const auto red=district::BatteryMatch::bases[0],blue=district::BatteryMatch::bases[1];
    stand(1,red); stand(0,blue);
    host.TickHost(game,.016f); snapshot();
    TestTrue(TEXT("Both steals reach the guest together"),local.battery.cells[0].carrier==1 && local.battery.cells[1].carrier==0);
    stand(1,blue); stand(0,red); host.TickHost(game,.016f);
    TestTrue(TEXT("Missing home batteries block both captures"),game.battery.captures[0]==0 && game.battery.captures[1]==0);
    district::Participants players{};
    for (auto& pair:host.Runners) players[pair.Key]=&pair.Value.Sim;
    stand(1,{-35,32,0});
    game.hurt(*players[0],players[1],district::maxHealth,players,district::Weapon::MachineGun,players[1]->player);
    snapshot();
    TestTrue(TEXT("The CTB guest sees the same supply at the kill site as the host"),
        game.pickups.size()==1 && local.pickups.size()==1 &&
        local.pickups.begin()->second.kind==game.pickups.begin()->second.kind &&
        local.pickups.begin()->second.position.x==-35);
    TestTrue(TEXT("Elimination drops the battery and starts seven seconds of killer spectating"),
        local.battery.cells[0].place==district::BatteryPlace::Dropped && local.battery.cells[0].drop.x==-35 &&
        local.player.x==-35 && local.health==0 && local.respawnRemaining==7 && local.deathCameraSeat==0 &&
        local.respawns==1 && local.battery.captures[0]==0);
    const auto shots=players[1]->shots;
    const auto eye=players[1]->player;
    host.Line(TEXT("DATA 1 I 1 1 1 0 1 0 0 0 1"),game);
    players[1]->jump();
    host.Fire(game,1,1,0,0);
    game.hurt(*players[0],players[1],100,players,district::Weapon::Rifle,eye);
    TestTrue(TEXT("Waiting seats cannot jump, fire, or be eliminated again"),
             !players[1]->airborne && players[1]->shots==shots && players[1]->respawns==1);
    for (int tick=0;tick<69;++tick) host.TickHost(game,.1f);
    snapshot();
    TestTrue(TEXT("Still at the death position after 6.9 seconds"),local.health==0 && local.player.x==eye.x &&
             local.player.y==eye.y && local.battery.cells[0].place==district::BatteryPlace::Dropped &&
             local.respawnRemaining>0 && local.respawnRemaining<.2);
    host.TickHost(game,.1f); snapshot();
    TestTrue(TEXT("At seven seconds the guest respawns on its own room's furniture with one death"),
             local.health==district::maxHealth && local.player.y>60 && OnRespawnFurniture(local.player,1) && local.respawns==1 &&
             local.protection>0 && local.deathCameraSeat==-1 && local.respawnRemaining==0);
    stand(4,{-35,32,0});
    host.TickHost(game,.016f); snapshot();
    TestTrue(TEXT("A teammate's return releases the waiting carrier's point on both screens"),
        local.battery.captures[0]==1 && local.battery.cells[1].place==district::BatteryPlace::Home);
    TestTrue(TEXT("Host and guest both see the red capture effect"),game.captureEffect[0]>0 && local.captureEffect[0]>0);
    local.ageTrails(8); snapshot();
    TestEqual(TEXT("Repeated score snapshots do not replay the celebration"),local.captureEffect[0],0.f);
    const auto rifle=district::Weapon::Rifle;
    const int previousKill=game.lastElimination;
    game.advanceLifeTimers(district::spawnProtectionSeconds,players);
    game.hurt(*players[0],players[1],1,players,rifle,players[1]->player,nullptr,true);
    TestEqual(TEXT("A nonlethal headshot awards no medal"),game.lastElimination,previousKill);
    game.ageTrails(8);
    game.hurt(*players[0],players[1],district::maxHealth,players,rifle,players[1]->player,nullptr,true);
    snapshot();
    if (!TestFalse(TEXT("Guest receives the lethal shot"),local.eliminations.empty())) return false;
    TestTrue(TEXT("Second kill of the same life carries both awards to the guest"),
        local.eliminations.back().headshot && local.eliminations.back().lifeKills==2);
    game.hurt(*players[0],players[0],district::maxHealth,players,district::Weapon::Bazooka,players[0]->player);
    TestTrue(TEXT("Self-elimination clears the streak without an award"),players[0]->lifeKills==0 && game.eliminations.back().lifeKills==0);
    TestTrue(TEXT("Self-elimination has a fixed camera and clears spectators of the fallen attacker"),
             players[0]->deathCameraSeat==-1 && players[1]->deathCameraSeat==-1);
    game.advanceLifeTimers(7,players);
    game.advanceLifeTimers(district::spawnProtectionSeconds,players);
    auto late=district::launchToy(1,0,district::Weapon::Grenade,players[0]->player,{1,0,0});
    game.hurt(*players[0],players[1],district::maxHealth,players,late.weapon,players[1]->player,&late);
    TestEqual(TEXT("A projectile from the previous life earns no new-life streak"),players[0]->lifeKills,0);
    game.advanceLifeTimers(7,players);
    game.advanceLifeTimers(district::spawnProtectionSeconds,players);
    game.hurt(*players[0],players[1],district::maxHealth,players,rifle,players[1]->player);
    snapshot();
    TestTrue(TEXT("New-life body kill starts over without a headshot"),
        local.eliminations.back().lifeKills==1 && !local.eliminations.back().headshot);
    district::Round::Damage splash{};
    splash[4].amount=250;
    game.applyDamage(*players[0],splash,players,district::Weapon::Grenade);
    TestEqual(TEXT("Team-mates are protected from splash"),players[4]->health,district::maxHealth);
    game.advanceLifeTimers(7,players);
    stand(1,red); host.TickHost(game,.016f);
    stand(1,{-35,-30,0});
    game.hurt(*players[1],players[4],district::maxHealth,players,rifle,players[4]->player);
    TestEqual(TEXT("The fallen teammate follows the departing enemy"),players[4]->deathCameraSeat,1);
    host.Line(TEXT("DOWN 1"),game);
    TestTrue(TEXT("A disconnected killer releases the camera but keeps the seven-second wait"),
             players[4]->deathCameraSeat==-1 && players[4]->respawnRemaining==7);
    TestTrue(TEXT("Leaving drops the battery and frees the team slot"),
        game.battery.cells[0].place==district::BatteryPlace::Dropped && game.battery.teams[1]<0);
    game.battery.cells[0].unattended=29.99f;
    host.TickHost(game,.02f);
    TestTrue(TEXT("Abandoned battery returns home"),game.battery.cells[0].place==district::BatteryPlace::Home);
    join(1);
    for (int n=0;n<2;++n) {
        stand(0,blue); host.TickHost(game,.016f);
        stand(0,red); host.TickHost(game,.016f);
    }
    snapshot();
    TestTrue(TEXT("Third capture sends the winning results and score to the guest"),
        guest.Stage==ERoomStage::Results && local.battery.captures[0]==3 && local.captureEffect[0]>0);
    TestTrue(TEXT("The final scoreboard retains each carrier, weapon and medal after the feed expires"),
        guest.FinalRows[0].Seconds>=0 && guest.FinalRows[0].Detail.captures==game.matchDetails[0].captures &&
        guest.FinalRows[0].Detail.captures>=2 && guest.FinalRows[0].Detail.headshots>=1 &&
        guest.FinalRows[0].Detail.weaponKills[int(rifle)]>=2 && guest.FinalRows[0].Detail.bestStreak>=2);
    host.Start(game,0,0);
    TestTrue(TEXT("Starting from results leaves the final score visible"),
        host.Stage==ERoomStage::Results && game.battery.captures[0]==3);
    host.ReturnToLobby(game); snapshot();
    TestTrue(TEXT("Battery players return to the same ready lobby"),
        host.Stage==ERoomStage::Lobby && guest.Stage==ERoomStage::Lobby && local.screen==district::Screen::Map &&
        host.DistrictsReady() && guest.Seats.Num()==host.Seats.Num());
    TestTrue(TEXT("The host keeps its choice between matches"),host.TeamChoice(0)==ERoomTeam::Red);
    host.SelectTeam(game,ERoomTeam::Auto);
    host.Line(TEXT("DATA 1 TEAM 1 1"),game);
    host.Start(game,0,0); snapshot();
    TestTrue(TEXT("Automatic seats balance around the guest's explicit red selection"),
        local.battery.teams[0]==1 && local.battery.teams[1]==0 && local.battery.teams[4]==0);
    TestTrue(TEXT("Rematch resets score and both batteries"),guest.Stage==ERoomStage::Playing &&
        local.battery.captures[0]==0 && local.battery.cells[0].place==district::BatteryPlace::Home &&
        local.captureEffect[0]==0 && local.eliminations.empty() && host.Runners[0].Sim.lifeKills==0);
    TestTrue(TEXT("Rematch clears all supplies on both peers"),game.pickups.empty() && local.pickups.empty());
    auto& collector=host.Runners[1].Sim;
    const auto spot=game.dropPosition(collector);
    game.pickups.emplace(1,district::Pickup{district::PickupKind::Health,spot});
    game.pickups.emplace(2,district::Pickup{district::PickupKind::Ammo,spot});
    collector.health=450;
    collector.ammo[int(district::Weapon::Rifle)]={0,3,.75f};
    snapshot();
    pc->UpdatePickupProps();
    TestTrue(TEXT("Both supplies have visible world meshes"),pc->HealthProps.Num()>0 && pc->AmmoProps.Num()>0 &&
        pc->HealthProps[0]->IsVisible() && pc->AmmoProps[0]->IsVisible() &&
        pc->HealthProps[0]->GetNumSections()>0 && pc->AmmoProps[0]->GetNumSections()>0);
    TestTrue(TEXT("Guest sees both supplies before contact"),local.pickups.size()==2);
    game.collectPickups({nullptr,&collector}); snapshot(); pc->UpdatePickupProps();
    const auto& rifleAmmo=local.ammo[int(district::Weapon::Rifle)];
    const auto& spec=district::ammoSpecs[int(district::Weapon::Rifle)];
    TestTrue(TEXT("Contact removes both meshes and replicates healing and instant reload to the guest"),
        local.pickups.empty() && local.health==1250 && rifleAmmo.loaded==spec.capacity && rifleAmmo.reserve==spec.reserve &&
        rifleAmmo.reloading==0 && !pc->HealthProps[0]->IsVisible() && !pc->AmmoProps[0]->IsVisible());
    host.Deadline=0; host.TickHost(game,.016f); snapshot();
    TestTrue(TEXT("Equal scores at time-up produce a drawn result"),guest.Stage==ERoomStage::Results &&
        local.battery.captures[0]==local.battery.captures[1]);
    FPlatformProcess::ClosePipe(read,write);
    auto restore=[this,pc,oldFolder,oldMode,oldScreen,chase=pc->ChaseView]() {
        TestTrue(TEXT("Restore original map"),pc->InstallDistrict(oldFolder));
        pc->Game.mode=oldMode; pc->Game.screen=oldScreen; pc->ChaseView=chase;
        pc->UpdateBatteryProps(); pc->SwitchInput();
    };
    if (FParse::Param(FCommandLine::Get(),TEXT("MapwarScreenshots"))) {
        auto frame=[pc](int photo) {
            auto& g=pc->Game;
            g.start(0,0);
            const int team=photo==1 ? 1 : 0;
            const auto base=district::BatteryMatch::bases[team];
            g.player=g.roadSpawn(base.x+(team==0 ? 4 : 2),base.y+(team==0 ? 2 : -4));
            g.face({base.x,base.y,base.z+.55f});
            pc->ChaseView=photo>=2 && photo<=5;
            auto players=g.soloPlayers();
            if (photo>=7) {
                const auto target=photo==7 ? district::Point{base.x+1,base.y+1,base.z} : district::BatteryMatch::bases[1];
                g.bots[0].player=g.roadSpawn(target.x,target.y);
                g.face(g.bots[0].player);
                if (photo==8) g.battery.teams[1]=g.battery.teams[0];
            } else if (photo==4 || photo==5) {
                g.hurt(*players[1],&g,district::maxHealth,players,district::Weapon::Rifle,g.player);
                g.advanceLifeTimers(district::batteryRespawnSeconds,players);
                g.ageTrails(district::batteryRespawnSeconds);
                if (photo==5) g.advanceLifeTimers(district::spawnProtectionSeconds,players);
            } else if (photo==6) {
                g.hurt(*players[1],&g,302,players,district::Weapon::MachineGun,g.player);
            } else if (photo>=2) {
                g.battery.cells[1]={district::BatteryPlace::Carried,0};
                if (photo==2) {
                    for (bool head:{false,true}) {
                        g.advanceLifeTimers(7,players);
                        g.advanceLifeTimers(district::spawnProtectionSeconds,players);
                        g.hurt(g,players[1],district::maxHealth,players,district::Weapon::Rifle,players[1]->player,nullptr,head);
                    }
                } else {
                    g.player={base.x+1.15f,base.y+.55f,base.z+district::eyeHeight(0)};
                    g.updateBatteries(0,players);
                }
            }
            pc->SwitchInput(); pc->UpdateCamera(); pc->UpdateBatteryProps();
        };
        ADD_LATENT_AUTOMATION_COMMAND(FBatteryPhotos(frame,restore));
    } else restore();
    return true;
}

// The two packaged clients use files only to rendezvous and acknowledge what
// they actually received. All map, team, carrier and score data go over the relay.
class FMapwarBatteryPair final : public IAutomationLatentCommand {
    AMapwarController* pc;
    FAutomationTestBase& test;
    FString dir,oldFolder;
    bool host;
    bool choseTeam=false;
    int step=0;
    double expires=FPlatformTime::Seconds()+80;
    FVector firstCamera=FVector::ZeroVector;
    district::Mode oldMode;
public:
    FMapwarBatteryPair(AMapwarController* controller,FAutomationTestBase& t,FString path,bool master)
        :pc(controller),test(t),dir(MoveTemp(path)),oldFolder(pc->DistrictFolder),host(master),oldMode(pc->Game.mode) {}
    bool Update() override {
        auto& room=pc->Room;
        auto& game=pc->Game;
        auto exists=[&](const TCHAR* name) { return FPaths::FileExists(dir/name); };
        auto signal=[&](const TCHAR* name) { FFileHelper::SaveStringToFile(TEXT("ok"),*(dir/name)); };
        auto finish=[&]() {
            room.Leave(); pc->ResetRoomPin();
            pc->InstallDistrict(oldFolder); game.mode=oldMode; game.screen=district::Screen::Start;
            pc->SwitchInput(); return true;
        };
        if (FPlatformTime::Seconds()>expires) {
            test.AddError(FString::Printf(TEXT("Battery relay timeout at %s step %d, room %d, mode %d"),
                host ? TEXT("host") : TEXT("guest"),step,int(room.Stage),int(game.mode)));
            return finish();
        }
        if (step==0) {
            FString invite;
            if (!host && (!FFileHelper::LoadFileToString(invite,*(dir/TEXT("battery-invite"))) ||
                          !FMapwarRoom::IsInvite(invite))) return false;
            room.Open(host,invite); game.screen=district::Screen::Map; ++step;
        } else if (host) {
            if (step==1 && room.Stage==ERoomStage::Lobby && !room.Invite.IsEmpty()) {
                FFileHelper::SaveStringToFile(room.Invite,*(dir/TEXT("battery-invite"))); ++step;
            } else if (step==2 && room.ReadyDistrictCount()==2 && room.Seats.Num()==2) {
                for (const auto r:{menu::changeRules,menu::modeButton(district::Mode::CaptureBattery),menu::applyRules})
                    pc->LobbyInput(r.x+8,r.y+8,true);
                pc->LobbyInput(menu::redRoster.x+20,menu::redRoster.y+80,true);
                test.TestTrue(TEXT("Clicking a left-hand row chooses red from the lobby"),room.TeamChoice(0)==ERoomTeam::Red);
                pc->LobbyInput(menu::autoTeam.x+20,menu::autoTeam.y+15,true);
                test.TestTrue(TEXT("Automatic assignment is accessible from the lobby"),room.TeamChoice(0)==ERoomTeam::Auto);
                pc->LobbyInput(menu::blueRoster.x+20,menu::blueRoster.y+15,true);
                test.TestTrue(TEXT("The right header chooses blue without opening a panel"),
                    room.TeamChoice(0)==ERoomTeam::Blue && pc->LobbyPanel==menu::LobbyPanel::None);
                ++step;
            } else if (step==3 && room.DistrictsReady() && exists(TEXT("battery-lobby"))) {
                test.TestTrue(TEXT("The host sees the guest's confirmed red pick"),room.TeamChoice(1)==ERoomTeam::Red);
                room.Start(game,0,0); ++step;
            } else if (step==4 && exists(TEXT("battery-spawn"))) {
                auto p=district::BatteryMatch::bases[1]; p.z+=district::eyeHeight(0);
                room.Runners[1].Sim.player=p; ++step;
            } else if (step==5 && exists(TEXT("battery-carried"))) {
                auto p=district::BatteryMatch::bases[0]; p.z+=district::eyeHeight(0);
                room.Runners[1].Sim.player=p; ++step;
            } else if (step==6 && exists(TEXT("battery-scored"))) {
                test.TestEqual(TEXT("Live red capture at host"),game.battery.captures[0],1);
                district::Participants players{&room.Runners[0].Sim,&room.Runners[1].Sim};
                game.pickupRandomState=1; // This kill rolls a health kit.
                players[0]->health=450;
                game.hurt(*players[0],players[1],district::maxHealth,players,district::Weapon::Rifle,players[1]->player);
                room.Snapshot(game); ++step;
            } else if (step==7 && exists(TEXT("guest-spectating"))) {
                auto& killer=room.Runners[0].Sim;
                killer.player=room.Runners[1].Sim.player;
                room.Snapshot(game); ++step;
            } else if (step==8 && exists(TEXT("guest-returned"))) {
                district::Participants players{&room.Runners[0].Sim,&room.Runners[1].Sim};
                game.hurt(*players[1],players[0],district::maxHealth,players,district::Weapon::Rifle,players[0]->player);
                room.Snapshot(game); ++step;
            } else if (step==9 && room.Runners[0].Sim.canTakeDamage()) {
                district::Participants players{&room.Runners[0].Sim,&room.Runners[1].Sim};
                game.hurt(*players[1],players[0],district::maxHealth,players,district::Weapon::Rifle,players[0]->player,nullptr,true);
                room.Snapshot(game); ++step;
            } else if (step==10 && exists(TEXT("guest-medals"))) {
                return finish();
            }
        } else {
            if (step==1 && room.LocalDistrictReady() && room.HasDistrictSeat(room.LocalId) &&
                game.mode==district::Mode::CaptureBattery && game.mapKind==district::MapKind::Apartment) {
                if (!choseTeam) {
                    pc->LobbyInput(menu::redRoster.x+20,menu::redRoster.y+15,true);
                    choseTeam=true;
                } else if (room.TeamChoice(0)==ERoomTeam::Blue && room.TeamChoice(room.LocalId)==ERoomTeam::Red) {
                    FScreenshotRequest::RequestScreenshot(dir/TEXT("CTB-TeamLobby.png"),true,false);
                    signal(TEXT("battery-lobby")); ++step;
                }
            } else if (step==2 && room.Stage==ERoomStage::Playing && game.battery.teams[room.LocalId]==0 &&
                     game.player.y < -45) { signal(TEXT("battery-spawn")); ++step; }
            else if (step==3 && game.battery.cells[1].carrier==room.LocalId) { signal(TEXT("battery-carried")); ++step; }
            else if (step==4 && game.battery.captures[0]==1 && game.captureEffect[0]>0 &&
                     game.battery.cells[1].place==district::BatteryPlace::Home) { signal(TEXT("battery-scored")); ++step; }
            else if (step==5 && game.waitingToRespawn() && game.deathCameraSeat==0 && game.respawnRemaining>5 &&
                     game.pickups.size()==1 && game.pickups.begin()->second.kind==district::PickupKind::Health) {
                firstCamera=pc->GetViewTarget()->GetActorLocation();
                const auto hostEye=room.Seats[0].Position;
                const FVector eye(hostEye.x*100,-hostEye.y*100,hostEye.z*100);
                if (FVector::Dist(firstCamera,eye)<350) {
                    signal(TEXT("guest-spectating")); ++step;
                }
            } else if (step==6 && game.waitingToRespawn() && game.pickups.empty() && room.Seats[0].Health==1250 &&
                       FVector::Dist2D(pc->GetViewTarget()->GetActorLocation(),firstCamera)>350) {
                FScreenshotRequest::RequestScreenshot(dir/TEXT("CTB-DeathCamera.png"),true,false);
                ++step;
            } else if (step==7 && game.health==district::maxHealth && game.protection>0 &&
                       game.deathCameraSeat==-1 && game.player.y<0 && OnRespawnFurniture(game.player,0)) {
                FScreenshotRequest::RequestScreenshot(dir/TEXT("CTB-RoomRespawn.png"),true,false);
                signal(TEXT("guest-returned")); ++step;
            } else if (step==8 && !game.eliminations.empty()) {
                const auto& kill=game.eliminations.back();
                if (kill.killer==room.LocalId && kill.lifeKills==2 && kill.headshot) {
                    signal(TEXT("guest-medals")); ++step;
                }
            } else if (step==9 && room.Stage==ERoomStage::Offline) return finish();
        }
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarBatteryPairTest,"Mapwar.Online.BatteryRooms",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarBatteryPairTest::RunTest(const FString&) {
    FString dir;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPairDir="),dir)) return true;
    for (const auto& ctx:GEngine->GetWorldContexts()) if (ctx.World()) {
        if (auto* pc=Cast<AMapwarController>(ctx.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FMapwarBatteryPair(pc,*this,dir,FParse::Param(FCommandLine::Get(),TEXT("MapwarPairHost"))));
            return true;
        }
    }
    AddError(TEXT("Missing battery relay controller")); return false;
}
#endif
