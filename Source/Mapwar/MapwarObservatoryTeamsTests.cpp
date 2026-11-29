#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/VolumetricCloudComponent.h"
#include "DistrictSky.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

namespace {
struct Landing {
    float x,y,z;
    int jumps=0;
};

int reach(const district::Round& game,district::Runner& runner,Landing target,FAutomationTestBase& test) {
    const auto heading=std::atan2(target.y-runner.player.y,target.x-runner.player.x);
    runner.yaw=heading;
    if (target.jumps) runner.jump();
    bool boosted=false;
    for (int frame=1;frame<=1200;++frame) {
        if (target.jumps==2 && !boosted && runner.airborne && runner.verticalSpeed<.55f) {
            runner.jump();
            boosted=true;
        }
        const float remaining=(target.x-runner.player.x)*std::cos(heading)+(target.y-runner.player.y)*std::sin(heading);
        const bool forward=remaining>.035f;
        runner.move(game,1.f/120,forward ? 1.f : 0.f,0,true);
        if (!forward && !runner.airborne && std::hypot(target.x-runner.player.x,target.y-runner.player.y)<.16f &&
            FMath::IsNearlyEqual(runner.player.z-district::eyeHeight(0),target.z,.09f) && (target.jumps!=2 || boosted)) return frame;
    }
    test.AddError(FString::Printf(TEXT("Factory landing (%.2f, %.2f, %.2f) after %d jumps; actual feet (%.2f, %.2f, %.2f)"),
        target.x,target.y,target.z,target.jumps,runner.player.x,runner.player.y,runner.player.z-district::eyeHeight(0)));
    return 0;
}

void checkFactoryRoute(const district::Round& game,FAutomationTestBase& test) {
    using namespace district;
    TArray<int> westTimes;
    Runner lower;
    lower.weapon=Weapon::Spade;
    lower.player={0,-21,eyeHeight(0)};
    if (!reach(game,lower,{0,9,0},test)) return;
    for (const float side:{-1.f,1.f}) {
        Runner runner;
        runner.weapon=Weapon::Spade;
        runner.player={side*25,-31,eyeHeight(0)};
        const Landing sprue[]={
            {side*25,-28.05f,.80f,1},{side*25,-23.95f,1.69f,1},{side*25,-20.40f,3.62f,2},{side*25,-16,5.40f,2},
            {side*21.52f,-16,5.40f},{side*17.50f,-16,5.58f,1},{side*2.55f,-16,5.58f},
            {-side*2.55f,-16,5.58f,1},{-side*17.50f,-16,5.58f},{-side*21.95f,-16,5.40f,1},{-side*25,-16,5.40f},{-side*25,-8,0}
        };
        for (auto landing:sprue) if (!reach(game,runner,landing,test)) return;
        runner.player={side*2.55f,-16,5.58f+eyeHeight(0)};
        const Landing feeder[]={{side*2.55f,-6,4.80f},{side*2.55f,-2.5f,4.80f},{0,0,4.80f}};
        for (auto landing:feeder) if (!reach(game,runner,landing,test)) return;

        for (const int door:{-1,1}) {
            runner.player={side*39,1,eyeHeight(0)};
            const std::array<Landing,8> path={{{side*37,1,0},{side*37,door*13.65f,0},{side*27,door*13.65f,0},
                {side*27,3.60f,0},{side*18.85f,3.60f,0},{side*5.55f,3.60f,4.80f},{0,3.60f,4.80f},{0,0,4.80f}}};
            int frames=0;
            for (auto target:path) {
                const int count=reach(game,runner,target,test);
                if (!count) return;
                frames+=count;
            }
            if (side<0) westTimes.Add(frames);
            else test.TestEqual(TEXT("Red and blue reach the scanner in the same time by the corresponding doorway"),
                frames,westTimes[door<0 ? 0 : 1]);
            for (auto it=path.rbegin()+1;it!=path.rend();++it) if (!reach(game,runner,*it,test)) return;
            if (!reach(game,runner,{side*39,1,0},test)) return;
        }
    }
}
}

class FCheckObservatoryTeams final : public IAutomationLatentCommand {
public:
    FCheckObservatoryTeams(AMapwarController& controller,FAutomationTestBase& checks)
        : pc(controller),test(checks),originalFolder(controller.DistrictFolder),originalMode(controller.Game.mode),
          originalChase(controller.ChaseView) {}

    bool Update() override {
        using namespace district;
        const double now=FPlatformTime::Seconds();
        if (now<next || FScreenshotRequest::IsScreenshotRequested()) return false;
        next=now+.20;
        auto& game=pc.Game;
        switch (step++) {
        case 0:
            if (!test.TestTrue(TEXT("Fresh game opens at the title"),game.screen==Screen::Start)) return true;
            tap(EKeys::Enter);
            break;
        case 1:
            if (!test.TestTrue(TEXT("Solo opens the lobby"),game.screen==Screen::Map)) return true;
            workshop();
            selectRule(Mode::CaptureBattery);
            capture(TEXT("Observatory-BatteryRules"));
            break;
        case 2:
            click(menu::applyRules);
            if (!observatory(Mode::CaptureBattery)) return true;
            click(menu::changeLocation);
            capture(TEXT("Observatory-BatteryMap"));
            break;
        case 3:
            click(menu::closeLocation);
            pc.PlayedFeedback.Reset();
            pc.PlayedFeedbackPitch.Reset();
            tap(EKeys::Enter);
            break;
        case 4:
            if (!playing(Mode::CaptureBattery)) return true;
            if (!test.TestEqual(TEXT("The observatory renders two docks and their batteries"),pc.BatteryProps.Num(),4)) return true;
            for (int side=0;side<2;++side) {
                const auto base=game.batteryBase(side);
                const FVector dock(base.x*100,-base.y*100,base.z*100);
                test.TestTrue(TEXT("Night-room docks meet the touch point on each side"),
                    pc.BatteryProps[side]->IsVisible() && pc.BatteryProps[side]->GetComponentLocation().Equals(dock,1.));
                test.TestTrue(TEXT("The home battery is visible above its own dock"),pc.BatteryProps[2+side]->IsVisible() &&
                    pc.BatteryProps[2+side]->GetComponentLocation().Equals(dock+FVector(0,0,15),1.));
            }
            game.nextBotShot[0]=game.elapsed+30;
            // Frame the blue battery from the arena floor before entering its touch radius.
            {
                const auto base=game.batteryBase(1);
                const auto target=game.batteryBase(0);
                const float dist=std::max(.01f,std::hypot(target.x-base.x,target.y-base.y));
                game.player=game.roadSpawn(base.x+6*(target.x-base.x)/dist,base.y+6*(target.y-base.y)/dist);
                game.face({base.x,base.y,base.z+.7f});
                pc.UpdateCamera();
            }
            next=now+.55;
            break;
        case 5:
            capture(TEXT("Observatory-BatteryDock"));
            break;
        case 6:
            standOnBattery(1);
            break;
        case 7:
            test.TestTrue(TEXT("Standing at the blue dock really takes the battery"),
                game.battery.cells[1].place==BatteryPlace::Carried && game.battery.cells[1].carrier==0 &&
                pc.PlayedFeedback.Contains(gameaudio::BatteryTake));
            capture(TEXT("Observatory-Carrying"));
            break;
        case 8:
            standOnBattery(0);
            break;
        case 9:
            test.TestTrue(TEXT("Returning to the red dock scores and returns the blue battery home"),
                game.battery.captures[0]==1 && game.matchDetails[0].captures==1 &&
                game.battery.cells[1].place==BatteryPlace::Home && pc.PlayedFeedback.Contains(gameaudio::BatteryScore));
            capture(TEXT("Observatory-BatteryScore"));
            break;
        case 10:
            tap(EKeys::Escape);
            break;
        case 11:
            if (!test.TestTrue(TEXT("Pause is available during the battery match"),game.screen==Screen::Pause)) return true;
            tap(EKeys::M);
            break;
        case 12:
            if (!test.TestTrue(TEXT("Return to the observatory lobby"),game.screen==Screen::Map && game.nightWorkshop())) return true;
            workshop(); // Return to the city, then select the next rule before selecting the venue.
            selectRule(Mode::Sabotage);
            click(menu::applyRules);
            if (!test.TestTrue(TEXT("Selecting sabotage in the city first opens the factory"),game.mapKind==MapKind::Factory)) return true;
            checkFactoryRoute(game,test);
            workshop();
            if (!observatory(Mode::Sabotage)) return true;
            click(menu::changeLocation);
            capture(TEXT("Observatory-SabotageMap"));
            break;
        case 13:
            click(menu::closeLocation);
            tap(EKeys::Enter);
            break;
        case 14:
            if (!playing(Mode::Sabotage)) return true;
            test.TestTrue(TEXT("Both sides begin a new observatory round"),game.sabotage.round==1 &&
                game.battery.teams[0]!=game.battery.teams[1] && game.soloBotCount()==1);
            for (auto prop:pc.BatteryProps)
                test.TestTrue(TEXT("Battery props are hidden during sabotage"),!prop->IsVisible());
            capture(TEXT("Observatory-SabotageStart"));
            break;
        case 15: {
            pc.ChaseView=false;
            const auto spot=game.scannerSpot();
            test.TestTrue(TEXT("The first minute starts with the scanner pending"),game.sabotage.scanner==SabotageMatch::scannerPending);
            game.seconds=SabotageMatch::scannerSeconds+.05f;
            game.nextBotShot[0]=game.elapsed+18;
            game.player={spot.x+4,spot.y+1.25f,spot.z+eyeHeight(0)};
            game.face({spot.x,spot.y,spot.z+.5f});
            pc.UpdateCamera();
            next=now+.6;
            break;
        }
        case 16:
            test.TestTrue(TEXT("Reaching one minute shows the scanner on the telescope table and plays its cue"),
                game.scannerOnFloor() && pc.ScannerProp && pc.ScannerProp->IsVisible() && pc.PlayedFeedback.Contains(gameaudio::Ready));
            capture(TEXT("Observatory-Scanner"));
            break;
        case 17: {
            const auto spot=game.scannerSpot();
            game.player={spot.x,spot.y,spot.z+eyeHeight(0)};
            game.face({0,15,spot.z+eyeHeight(0)});
            pc.UpdateCamera();
            break;
        }
        case 18:
            test.TestTrue(TEXT("Taking the scanner reveals opponents on the local team's HUD and removes the floor prop"),
                game.scannerShowsEnemies(0) && !game.scannerShowsEnemies(1) && pc.ScannerProp && !pc.ScannerProp->IsVisible());
            capture(TEXT("Observatory-ScannerTaken"));
            break;
        case 19: {
            // The original map's lower approach is walkable all the way under the telescope desk.
            game.player={0,-12,eyeHeight(0)};
            auto& opponent=game.bots[0];
            opponent.player={0,-9,eyeHeight(0)};
            opponent.health=1;
            opponent.protection=0;
            game.nextBotShot[0]=game.elapsed+15;
            game.equip(Weapon::MachineGun);
            game.drawRemaining=game.fireCooldown=0;
            game.face({0,-9,eyeHeight(0)-.35f});
            pc.UpdateCamera();
            tap(EKeys::LeftMouseButton);
            break;
        }
        case 20:
            if (!test.TestTrue(TEXT("Firing the last hit closes the round and awards one point"),
                game.shots>0 && game.hits>0 && game.bots[0].health==0 && game.sabotage.wins[0]==1 && game.sabotage.winner==0)) return true;
            capture(TEXT("Observatory-SabotageRound"));
            next=now+SabotageMatch::intermissionSeconds+.15;
            roundDeadline=next+8;
            break;
        case 21:
            if (game.sabotage.round<2 && now<roundDeadline) { --step; break; }
            test.TestTrue(TEXT("Both teams respawn in the same observatory for round two"),
                game.sabotage.round==2 && game.sabotage.playing() && game.sabotage.wins[0]==1 &&
                game.health==maxHealth && game.bots[0].health==maxHealth && game.nightWorkshop() &&
                game.sabotage.scanner==SabotageMatch::scannerPending && !game.scannerShowsEnemies(0));
            tap(EKeys::Escape);
            break;
        case 22:
            tap(EKeys::M);
            break;
        case 23:
            if (!test.TestTrue(TEXT("Return to the team lobby after the round reset"),game.screen==Screen::Map)) return true;
            click(menu::changeLocation);
            click(menu::factoryLocation);
            tap(EKeys::Enter);
            break;
        case 24:
            if (!test.TestTrue(TEXT("The factory route is photographed in an actual sabotage match"),
                game.screen==Screen::Play && game.mapKind==MapKind::Factory && game.mode==Mode::Sabotage)) return true;
            game.player={25,-16,5.40f+eyeHeight(0)};
            game.face({1,-17,4.9f});
            pc.UpdateCamera();
            next=now+.50;
            break;
        case 25:
            capture(TEXT("Factory-WindingStation"));
            break;
        default:
            pc.ChaseView=originalChase;
            test.TestTrue(TEXT("Reload the starting map after reviewing the two stages"),pc.InstallDistrict(originalFolder));
            game.mode=originalMode;
            game.screen=Screen::Start;
            pc.SwitchInput();
            return true;
        }
        return false;
    }
private:
    void click(menu::Rect rect) {
        test.TestTrue(TEXT("The visible lobby control accepts the click"),
            pc.LobbyInput(rect.x+rect.w*.5f,rect.y+rect.h*.5f,true));
    }
    void workshop() { click(menu::changeLocation); click(menu::workshopLocation); }
    void selectRule(district::Mode mode) { click(menu::changeRules); click(menu::modeButton(mode)); }
    bool observatory(district::Mode mode) {
        return test.TestTrue(TEXT("The lobby keeps the requested team rule and the observatory"),
            pc.Game.nightWorkshop() && pc.Game.mode==mode && pc.LobbyPanel==menu::LobbyPanel::None && pc.DistrictChart);
    }
    bool playing(district::Mode mode) {
        auto* clouds=pc.DistrictSky ? pc.DistrictSky->FindComponentByClass<UVolumetricCloudComponent>() : nullptr;
        return test.TestTrue(TEXT("The match uses the real observatory world, chart and indoor sky"),
            pc.Game.screen==district::Screen::Play && observatory(mode) && clouds && !clouds->IsVisible());
    }
    void standOnBattery(int team) {
        auto base=pc.Game.batteryBase(team);
        base.z+=district::eyeHeight(0);
        pc.Game.player=base;
        pc.Game.face({0,0,5});
        pc.UpdateCamera();
    }
    void tap(FKey key) {
        for (const auto event:{IE_Pressed,IE_Released})
            pc.InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                key,event,FPlatformTime::Cycles64()));
    }
    void capture(const TCHAR* name) {
        const TCHAR* ext=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText")) ? TEXT("-NoText.png") : TEXT(".png");
        FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/(FString(name)+ext),true,false);
    }
    AMapwarController& pc;
    FAutomationTestBase& test;
    FString originalFolder;
    district::Mode originalMode;
    bool originalChase;
    int step=0;
    double next=0,roundDeadline=0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObservatoryTeamsTest,"Mapwar.Live.ObservatoryTeams",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FObservatoryTeamsTest::RunTest(const FString&) {
    for (const auto& ctx:GEngine->GetWorldContexts()) if (ctx.WorldType==EWorldType::Game && ctx.World()) {
        auto* pc=Cast<AMapwarController>(ctx.World()->GetFirstPlayerController());
        if (pc && pc->IsLocalController()) {
            ADD_LATENT_AUTOMATION_COMMAND(FCheckObservatoryTeams(*pc,*this));
            return true;
        }
    }
    AddError(TEXT("A local game controller is required"));
    return false;
}
#endif
