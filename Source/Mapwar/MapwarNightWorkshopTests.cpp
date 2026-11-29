#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DistrictSky.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

class FCheckNightWorkshop : public IAutomationLatentCommand {
    AMapwarController* PC;
    FAutomationTestBase* Test;
    FString OriginalFolder;
    district::Mode OriginalMode;
    district::Screen OriginalScreen;
    int Stage=0;
    double Next=0;
public:
    FCheckNightWorkshop(AMapwarController* Controller,FAutomationTestBase* Checks) :
        PC(Controller),Test(Checks),OriginalFolder(PC->DistrictFolder),OriginalMode(PC->Game.mode),OriginalScreen(PC->Game.screen) {}

    bool Update() override {
        if (FPlatformTime::Seconds()<Next) return false;
        auto& game=PC->Game;
        if (Stage==0) {
            game.screen=district::Screen::Map;
            PC->LobbyPanel=menu::LobbyPanel::Location;
            PC->LobbyInput(menu::workshopLocation.x+5,menu::workshopLocation.y+5,true);
            if (!Test->TestTrue(TEXT("Lobby loads the packaged observatory"),game.nightWorkshop() && PC->DistrictChart &&
                                PC->LobbyPanel==menu::LobbyPanel::None)) return true;
            auto* clouds=PC->DistrictSky ? PC->DistrictSky->FindComponentByClass<UVolumetricCloudComponent>() : nullptr;
            Test->TestTrue(TEXT("The indoor preset hides the outdoor cloud layer"),clouds && !clouds->IsVisible());
            game.mode=district::Mode::FreeForAll;
            game.start(game.mapStart.x,game.mapStart.y);
            Test->TestTrue(TEXT("Ground routes connect the two ends"),game.arenaCells.size()>1400);
            Test->TestTrue(TEXT("Room walls stop the player at 48 m"),!game.bodyFits(48,0,.1f,district::standingHeight));
            Test->TestFalse(TEXT("Explore flight cannot leave a walking spawn outside the set"),
                game.bodyFits(52,0,0,district::standingHeight) || game.bodyFits(0,0,25,district::standingHeight));
            district::Point selected{};
            game.mapPoint(district::panelX+.75f*district::panelSize,district::panelY+.25f*district::panelSize,selected);
            Test->TestTrue(TEXT("Selector uses the 100 m chart"),selected.x==25 && selected.y==25);
            for (float sign : {-1.f,1.f}) {
                district::Runner pad;
                pad.player={sign*15.5f,0,district::eyeHeight(0)};
                for (int i=0;i<150;++i) pad.move(game,1.f/60,0,0,false);
                Test->TestTrue(TEXT("Jump pad lands on the observation desk"),!pad.airborne &&
                    FMath::Abs(pad.player.z-district::eyeHeight(0)-6.5f)<.1f && FMath::Abs(pad.player.x)<10);
                district::Runner stairs;
                stairs.player={sign*4,sign*26,district::eyeHeight(0)};
                stairs.yaw=-sign*district::pi/2;
                for (int i=0;i<245;++i) stairs.move(game,1.f/60,1,0,false);
                Test->TestTrue(TEXT("Book staircase reaches the upper lane on foot"),stairs.player.z>7.8f && !stairs.airborne);
            }
            district::Runner under;
            under.player={0,-13,district::eyeHeight(0)};
            under.yaw=district::pi/2;
            for (int i=0;i<335;++i) under.move(game,1.f/60,1,0,false);
            Test->TestTrue(TEXT("Lower lane passes completely under the desk"),under.player.y>12 && under.player.z<2);
            game.mode=district::Mode::Explore;
            game.start(-16,-18);
            game.face({0,0,6.8f});
            PC->SwitchInput();
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+1.6;
        } else if (Stage==1 || Stage==3) {
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/
                (Stage==1 ? TEXT("NightWorkshop-Floor.png") : TEXT("NightWorkshop-Desk.png")),true,false);
            Next=FPlatformTime::Seconds()+.5;
        } else if (Stage==2) {
            game.player={6,-6,6.5f+district::eyeHeight(0)};
            game.face({-3,3,8.5f});
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+.8;
        } else {
            Test->TestTrue(TEXT("Original location can be reloaded"),PC->InstallDistrict(OriginalFolder));
            PC->Game.mode=OriginalMode;
            PC->Game.screen=OriginalScreen;
            PC->SwitchInput();
            return true;
        }
        ++Stage;
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNightWorkshopTest,"Mapwar.Gameplay.NightWorkshop",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FNightWorkshopTest::RunTest(const FString&) {
    for (const auto& context : GEngine->GetWorldContexts()) {
        UWorld* world=context.World();
        auto* pc=world ? Cast<AMapwarController>(world->GetFirstPlayerController()) : nullptr;
        if (!pc || !pc->IsLocalController()) continue;
        ADD_LATENT_AUTOMATION_COMMAND(FCheckNightWorkshop(pc,this));
        return true;
    }
    AddError(TEXT("Missing local game controller"));
    return false;
}
#endif
