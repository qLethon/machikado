#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "ArenaRouteTest.h"
#include "MapwarRunner.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

namespace {
void CheckGardenPaths(district::Round& game,FAutomationTestBase& test) {
    using namespace district;
    using arena_test::Landing;
    using arena_test::reach;
    const auto scanner=game.scannerSpot();
    int firstTime=0;
    for (int team:{0,1}) {
        const float side=team==0 ? -1.f : 1.f;
        game.battery.teams.fill(team);
        for (int seat=0;seat<maxPlayers;++seat) {
            const auto p=game.sabotageSpawn(seat);
            test.TestTrue(TEXT("Each seat fits a standing player"),game.bodyFits(p.x,p.y,p.z-eyeHeight(0),standingHeight));
            test.TestFalse(TEXT("The central scanner cannot see into either spawn"),
                game.clear({scanner.x,scanner.y,scanner.z+eyeHeight(0)},p));
        }
        Runner runner;
        runner.player=game.sabotageSpawn(0);
        runner.weapon=Weapon::MachineGun;
        const Landing home{runner.player.x,runner.player.y,0};
        const std::array<Landing,6> path={{{side*39,-12,0},{side*24,-12,0},{side*24,-3,0},
            {side*16,-3,0},{side*7,-3,2.7f},{scanner.x,scanner.y,scanner.z}}};
        int frames=0;
        for (auto landing:path) {
            const int time=reach(game,runner,landing,test);
            if (!time) return;
            frames+=time;
        }
        if (!team) firstTime=frames;
        else test.TestTrue(TEXT("The mirrored walks to the scanner take the same time"),std::abs(firstTime-frames)<=2);
        for (auto it=path.rbegin()+1;it!=path.rend();++it) if (!reach(game,runner,*it,test)) return;
        if (!reach(game,runner,home,test)) return;
        for (float lane:{-19.f,19.f}) {
            runner.player={side*26,lane,eyeHeight(0)};
            if (!reach(game,runner,{-side*26,lane,0},test)) return;
        }
        runner.weapon=Weapon::Spade;
        runner.player={side*4,-15,eyeHeight(0)};
        if (!reach(game,runner,{side*4,-12,.78f,1},test) ||
            !reach(game,runner,{side*4,-9.3f,2.46f,2},test) ||
            !reach(game,runner,{side*4,-6.3f,2.7f,1},test)) return;
    }
    game.mode=Mode::CaptureBattery;
    game.start(0,0);
    bool carried=false;
    for (int tick=0;tick<90*60 && !game.battery.captures[1];++tick) {
        game.update(1.f/60,0,0,false);
        carried|=game.battery.cells[0].carrier==1;
    }
    test.TestTrue(TEXT("The solo CPU walks to the enemy battery and scores at its own garden pavilion"),
        carried && game.battery.captures[1]>0);
}
}

class FCheckFountainGarden final : public IAutomationLatentCommand {
    AMapwarController& pc;
    FAutomationTestBase& test;
    FString originalFolder;
    district::Mode originalMode;
    district::Screen originalScreen;
    bool originalChase,originalHud;
    int stage=-2;
    double next=0;

    bool finish() {
        pc.ChaseView=originalChase;
        if (pc.GetHUD()) pc.GetHUD()->bShowHUD=originalHud;
        pc.HiddenActors.RemoveSingle(pc.HandMarker.Get());
        test.TestTrue(TEXT("Restore original district after the garden"),pc.InstallDistrict(originalFolder));
        pc.Game.mode=originalMode;
        pc.Game.screen=originalScreen;
        pc.LobbyPanel=menu::LobbyPanel::None;
        pc.SwitchInput();
        return true;
    }
    bool click(menu::Rect r) { return pc.LobbyInput(r.x+r.w*.5f,r.y+r.h*.5f,true); }
    void capture(const TCHAR* name) {
        FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/name,true,false);
    }
    void view(district::Point eye,district::Point target) {
        pc.Game.player=eye;
        pc.Game.face(target);
        pc.UpdateCamera();
        next=FPlatformTime::Seconds()+.75;
    }
public:
    FCheckFountainGarden(AMapwarController& controller,FAutomationTestBase& checks)
        :pc(controller),test(checks),originalFolder(pc.DistrictFolder),originalMode(pc.Game.mode),
         originalScreen(pc.Game.screen),originalChase(pc.ChaseView),originalHud(pc.GetHUD() && pc.GetHUD()->bShowHUD) {}
    bool Update() override {
        using namespace district;
        if (FPlatformTime::Seconds()<next || FScreenshotRequest::IsScreenshotRequested()) return false;
        auto& game=pc.Game;
        switch (stage++) {
        case -2:
            game.screen=Screen::Map;
            pc.LobbyPanel=menu::LobbyPanel::None;
            click(menu::changeLocation);
            next=FPlatformTime::Seconds()+.3;
            break;
        case -1: capture(TEXT("Garden-Choose.png")); break;
        case 0:
            if (!test.TestTrue(TEXT("The solo location panel selects the packaged palace garden"),
                click(menu::gardenLocation) && game.mapKind==MapKind::FountainGarden &&
                pc.DistrictChart && pc.LobbyPanel==menu::LobbyPanel::None)) return finish();
            click(menu::changeLocation);
            next=FPlatformTime::Seconds()+.4;
            break;
        case 1:
            capture(TEXT("Garden-Location.png"));
            break;
        case 2: {
            click(menu::closeLocation);
            auto* water=FindObjectFast<UProceduralMeshComponent>(pc.DistrictActor,TEXT("RiverSurface"));
            test.TestTrue(TEXT("Pools and fountain jets use their animated materials on nonblocking water geometry"),
                water && water->IsVisible() && water->GetCollisionEnabled()==ECollisionEnabled::NoCollision &&
                water->GetNumSections()==2 && water->GetMaterial(0) && water->GetMaterial(1) &&
                water->GetMaterial(0)->GetName()==TEXT("M_GardenWater") && water->GetMaterial(1)->GetName()==TEXT("M_GardenJets"));
            game.mode=Mode::Sabotage;
            game.start(0,0);
            CheckGardenPaths(game,test);
            game.mode=Mode::Explore;
            game.start(game.mapStart.x,game.mapStart.y);
            pc.ChaseView=false;
            pc.SwitchInput();
            pc.UpdateCamera();
            next=FPlatformTime::Seconds()+1.2;
            break;
        }
        case 3: capture(TEXT("Garden-Arrival.png")); break;
        case 4: view({-6.8f,-6.3f,2.7f+eyeHeight(0)},{0,3.6f,5.7f}); break;
        case 5: capture(TEXT("Garden-Fountain.png")); break;
        case 6: view({-7,-3,2.7f+eyeHeight(0)},{-36,7,3.2f}); break;
        case 7: capture(TEXT("Garden-West.png")); break;
        case 8: view({7,-3,2.7f+eyeHeight(0)},{36,7,3.2f}); break;
        case 9: capture(TEXT("Garden-East.png")); break;
        case 10: view({21,-12.7f,eyeHeight(0)},{2,4,3.5f}); break;
        case 11: capture(TEXT("Garden-Canal.png")); break;
        case 12:
            game.setFlight(game,true);
            if (pc.GetHUD()) pc.GetHUD()->bShowHUD=false;
            pc.HiddenActors.Add(pc.HandMarker.Get());
            view({-23,-31,17},{4,5,1});
            break;
        case 13: capture(TEXT("Garden-Overview.png")); break;
        default: return finish();
        }
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarGardenTest,"Mapwar.Gameplay.FountainGarden",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarGardenTest::RunTest(const FString&) {
    for (const auto& ctx:GEngine->GetWorldContexts()) if (ctx.WorldType==EWorldType::Game && ctx.World()) {
        if (auto* pc=Cast<AMapwarController>(ctx.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FCheckFountainGarden(*pc,*this));
            return true;
        }
    }
    AddError(TEXT("The garden test requires a game controller"));
    return false;
}
#endif
