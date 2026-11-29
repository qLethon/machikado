#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DistrictSky.h"
#include "Components/VolumetricCloudComponent.h"
#include "Materials/MaterialInterface.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

class FCheckOsakaExpo : public IAutomationLatentCommand {
    AMapwarController* PC;
    FAutomationTestBase* Test;
    FString OriginalFolder;
    district::Mode OriginalMode;
    district::Screen OriginalScreen;
    int Stage=0;
    double Next=0;
public:
    FCheckOsakaExpo(AMapwarController* Controller,FAutomationTestBase* Checks)
        : PC(Controller),Test(Checks),OriginalFolder(PC->DistrictFolder),OriginalMode(PC->Game.mode),OriginalScreen(PC->Game.screen) {}
    bool Update() override {
        if (FPlatformTime::Seconds()<Next) return false;
        auto& game=PC->Game;
        if (Stage==0) {
            game.screen=district::Screen::Map;
            PC->LobbyPanel=menu::LobbyPanel::Location;
            PC->LobbyInput(menu::expoLocation.x+5,menu::expoLocation.y+5,true);
            if (!Test->TestTrue(TEXT("Location picker loads Osaka Expo from the package"),
                game.mapKind==district::MapKind::OsakaExpo && PC->DistrictChart && game.worldExtent()==1000)) return true;
            Test->TestTrue(TEXT("Surveyed furniture, pavilions and terrain have collision"),
                           game.collision.faces.size()>1000000 && game.floor.faces.size()>20000);
            auto* clouds=PC->DistrictSky ? PC->DistrictSky->FindComponentByClass<UVolumetricCloudComponent>() : nullptr;
            Test->TestTrue(TEXT("Outdoor districts load the cooked summer cloud material"),
                           clouds && clouds->IsVisible() && clouds->GetMaterial() &&
                           clouds->GetMaterial()->GetFName()==TEXT("MI_SummerClouds"));
            district::Point pin{};
            game.mapPoint(district::panelX+.8f*district::panelSize,district::panelY+.25f*district::panelSize,pin);
            Test->TestTrue(TEXT("Site selector uses the two-kilometre district"),FMath::IsNearlyEqual(pin.x,600.f,.01f) && pin.y==500);
            game.mode=district::Mode::Explore;
            game.start(game.mapStart.x,game.mapStart.y);
            Test->TestTrue(TEXT("Default departure is on the east approach beyond the old district edge"),
                           game.player.x>350 && game.player.z>8 && game.free(game.player.x,game.player.y));
            const auto before=game.player;
            for (int frame=0;frame<30;++frame) game.move(game,1.f/60,1,0,false);
            Test->TestTrue(TEXT("Can walk towards the ring"),std::hypot(game.player.x-before.x,game.player.y-before.y)>1);
            district::Runner deck;
            deck.player={41,-425,21.82f+district::eyeHeight(0)};
            for (int frame=0;frame<60;++frame) deck.move(game,1.f/60,1,0,false);
            Test->TestTrue(TEXT("Southern ring walkway supports a pedestrian above the waterfront"),
                           deck.player.x>43 && deck.player.z>22 && !deck.airborne);
            PC->SwitchInput();
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+1.5;
        } else if (Stage==1 || Stage==3 || Stage==5 || Stage==7) {
            const TCHAR* captures[]={TEXT("OsakaExpo-East.png"),TEXT("OsakaExpo-Ring.png"),TEXT("OsakaExpo-SummerSky.png"),TEXT("OsakaExpo-Sun.png")};
            const TCHAR* name=captures[Stage/2];
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/name,true,false);
            Next=FPlatformTime::Seconds()+.65;
        } else if (Stage==2) {
            game.setFlight(game,true);
            game.player={690,-820,510};
            game.face({40,-110,10});
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+1.;
        } else if (Stage==4) {
            // From the northeast roof walk, include both the pavilions and the afternoon sky.
            game.player={276,120,29};
            game.face({-74,-140,82});
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+1.5;
        } else if (Stage==6) {
            game.face({-74,-200,311});
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+1.;
        } else {
            Test->TestTrue(TEXT("Original district reloads"),PC->InstallDistrict(OriginalFolder));
            PC->Game.mode=OriginalMode;
            PC->Game.screen=OriginalScreen;
            PC->SwitchInput();
            return true;
        }
        ++Stage;
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarOsakaExpoTest,"Mapwar.Gameplay.OsakaExpo",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarOsakaExpoTest::RunTest(const FString&) {
    for (const auto& context : GEngine->GetWorldContexts()) {
        auto* world=context.World();
        auto* pc=world ? Cast<AMapwarController>(world->GetFirstPlayerController()) : nullptr;
        if (pc && pc->IsLocalController()) {
            ADD_LATENT_AUTOMATION_COMMAND(FCheckOsakaExpo(pc,this));
            return true;
        }
    }
    AddError(TEXT("Missing local game controller"));
    return false;
}
#endif
