#include "MapwarGame.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "MapwarRunner.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

class FExerciseRifleScope final : public IAutomationLatentCommand {
    AMapwarController& pc;
    FAutomationTestBase& test;
    district::Round original;
    bool originalChase,originalHold;
    double readyDeadline=0;
    int step=0;
    double next=0;

    void key(EPlayAction action,EInputEvent event) {
        pc.InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                    pc.Bindings.Key(action),event,FPlatformTime::Cycles64()));
    }
    void tap(EPlayAction action) {
        key(action,IE_Pressed);
        key(action,IE_Released);
    }
    void capture(const TCHAR* file) {
        FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/file,true,false);
    }
    void expectScope() {
        const auto eye=pc.Game.player;
        const auto* camera=pc.DistrictCamera.Get();
        test.TestTrue(TEXT("Rifle sight is fully raised"),pc.IsRifleScoped());
        test.TestTrue(TEXT("Camera looks down the player's aim from eye level"),
            camera->GetActorLocation().Equals(FVector(eye.x,-eye.y,eye.z)*100.f,.2) &&
            camera->GetActorForwardVector().Equals(FVector(pc.Game.aim().x,-pc.Game.aim().y,pc.Game.aim().z),.001));
        test.TestTrue(TEXT("Character and view weapon are hidden in the lens"),
                      pc.LocalBody->IsHidden() && pc.HandMarker->IsHidden());
        test.TestEqual(TEXT("Scoped field of view"),camera->GetCameraComponent()->FieldOfView,38.f);
    }
public:
    FExerciseRifleScope(AMapwarController& owner,FAutomationTestBase& checks)
        :pc(owner),test(checks),original(owner.Game),originalChase(owner.ChaseView),originalHold(owner.MouseSettings.holdRifleScope) {}
    bool Update() override {
        if (FPlatformTime::Seconds()<next || FScreenshotRequest::IsScreenshotRequested()) return false;
        next=FPlatformTime::Seconds()+.48;
        auto& game=pc.Game;
        switch (step++) {
        case 0: {
            pc.MouseSettings.holdRifleScope=false;
            game.mode=district::Mode::FreeForAll;
            game.start(game.mapStart.x,game.mapStart.y);
            game.nextBotShot={10000,10000};
            for (int i=0;i<36;++i) {
                const float yaw=i*district::pi/18.f;
                const auto dir=district::viewDirection(yaw,0);
                if (game.clear(game.player,district::along(game.player,dir,-5)) &&
                    game.clear(game.player,district::along(game.player,dir,18))) {game.yaw=yaw;break;}
            }
            pc.ChaseView=true;pc.SwitchInput();
            tap(EPlayAction::Weapon4);
            break;
        }
        case 1:
            test.TestTrue(TEXT("Rifle selected via weapon controls"),game.weapon==district::Weapon::Rifle);
            tap(EPlayAction::Zoom);break;
        case 2: expectScope();capture(TEXT("Rifle-Scoped.png"));break;
        case 3: tap(EPlayAction::Zoom);break;
        case 4:
            test.TestTrue(TEXT("Second click restores third person"),!pc.IsRifleScoped() && !pc.LocalBody->IsHidden());
            test.TestEqual(TEXT("Normal field of view"),pc.DistrictCamera->GetCameraComponent()->FieldOfView,90.f);
            capture(TEXT("Rifle-Released.png"));break;
        case 5: tap(EPlayAction::View);break;
        case 6: tap(EPlayAction::Zoom);break;
        case 7: expectScope();tap(EPlayAction::Weapon2);break;
        case 8:
            test.TestTrue(TEXT("Changing weapon restores first person"),!pc.IsRifleScoped() && !pc.HandMarker->IsHidden());
            tap(EPlayAction::Zoom);break;
        case 9:
            test.TestTrue(TEXT("Machine gun zoom narrows the view with a visible weapon and slower aim"),
                pc.IsWeaponZoomed() && !pc.IsRifleScoped() && !pc.HandMarker->IsHidden() &&
                pc.WeaponLookScale()<pc.MouseSettings.lookScale());
            test.TestEqual(TEXT("Machine gun zoom field of view"),pc.DistrictCamera->GetCameraComponent()->FieldOfView,75.f);
            tap(EPlayAction::Weapon4);break;
        case 10:
            test.TestFalse(TEXT("Returning to the rifle starts unscoped"),pc.IsWeaponZoomed());
            tap(EPlayAction::Zoom);break;
        case 11:
            expectScope();
            game.shoot();
            test.TestTrue(TEXT("Scope drops on the firing frame while toggle stays latched"),
                          !pc.IsRifleScoped() && pc.WantsWeaponZoom() && !game.readyToFire());
            pc.UpdateCamera();
            capture(TEXT("Rifle-Reload.png"));
            readyDeadline=FPlatformTime::Seconds()+6;
            break;
        case 12:
            if (!game.readyToFire() && FPlatformTime::Seconds()<readyDeadline) { --step; next=0; break; }
            expectScope();
            test.TestTrue(TEXT("The re-raised sight can fire a follow-up immediately"),game.readyToFire());
            capture(TEXT("Rifle-Ready.png"));break;
        case 13:
            game.shoot();
            tap(EPlayAction::Zoom);
            break;
        case 14:
            test.TestFalse(TEXT("Clicking during reload cancels automatic re-aim"),pc.WantsWeaponZoom());
            pc.MouseSettings.holdRifleScope=true;
            key(EPlayAction::Zoom,IE_Pressed);
            readyDeadline=FPlatformTime::Seconds()+6;
            break;
        case 15:
            if (!game.readyToFire() && FPlatformTime::Seconds()<readyDeadline) { --step; next=0; break; }
            expectScope();
            game.shoot();
            key(EPlayAction::Zoom,IE_Released);
            readyDeadline=FPlatformTime::Seconds()+6;
            break;
        case 16:
            if (!game.readyToFire() && FPlatformTime::Seconds()<readyDeadline) { --step; next=0; break; }
            test.TestTrue(TEXT("Letting go during reload leaves the ready rifle unscoped"),
                          game.readyToFire() && !pc.WantsWeaponZoom() && !pc.IsRifleScoped());
            key(EPlayAction::Zoom,IE_Pressed);
            break;
        case 17:
            expectScope();
            key(EPlayAction::Zoom,IE_Released);
            break;
        case 18:
            test.TestFalse(TEXT("Releasing a held scope restores the normal view"),pc.IsRifleScoped());
            pc.MouseSettings.holdRifleScope=false;
            tap(EPlayAction::Zoom);
            break;
        case 19: ++game.respawns;break;
        default:
            test.TestFalse(TEXT("A new life starts unscoped"),pc.IsRifleScoped());
            pc.MouseSettings.holdRifleScope=originalHold;
            pc.Game=MoveTemp(original);pc.ChaseView=originalChase;pc.SwitchInput();pc.UpdateCamera();
            return true;
        }
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarRifleScopeTest,"Mapwar.Gameplay.RifleScope",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarRifleScopeTest::RunTest(const FString&) {
    const auto folder=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Automation")/FGuid::NewGuid().ToString());
    const FString file=folder/TEXT("settings.ini");
    menu::MouseSettings prefs;
    prefs.load(file);
    TestFalse(TEXT("Profiles without a scope preference use toggle"),prefs.holdRifleScope);
    prefs.opened=true;
    prefs.input({},menu::rifleHold.x+1,menu::rifleHold.y+1,true,false,false,false,false,0);
    prefs.load(file);
    TestTrue(TEXT("The hold button persists across profile reloads"),prefs.holdRifleScope);
    prefs.input({},0,0,false,false,false,false,false,0,true,false);
    prefs.load(file);
    TestFalse(TEXT("Switching back to toggle is saved"),prefs.holdRifleScope);
    IFileManager::Get().DeleteDirectory(*folder,false,true);

    using namespace district;
    for (int hz : {30,60,128}) {
        Runner rifle;
        rifle.equip(Weapon::Rifle);
        rifle.advanceFireCooldown(1.f);
        rifle.trackScope(true,rifleFocusSeconds);
        rifle.startShot(Weapon::Rifle);
        bool sawReload=false,sawRefocus=false,earlyFocus=false,visibleDuringReload=false;
        const float tick=1.f/hz;
        for (int i=0;i<3*hz && !rifle.readyToFire();++i) {
            rifle.advanceFireCooldown(tick);
            rifle.trackScope(true,tick);
            const bool loading=rifle.ammo[int(Weapon::Rifle)].reloading>0;
            sawReload|=loading;
            visibleDuringReload|=loading && rifle.rifleScoped();
            sawRefocus|=rifle.rifleScoped() && rifle.timeToNextShot()>0;
            earlyFocus|=rifle.accuracy.scopeTime>=rifleFocusSeconds && !rifle.readyToFire();
        }
        TestTrue(TEXT("The lens stays down throughout reload and rises before the next shot"),
                 sawReload && !visibleDuringReload && sawRefocus);
        TestTrue(TEXT("Full focus and the first fireable frame agree at each tick rate"),
                 !earlyFocus && rifle.readyToFire() && rifle.timeToNextShot()==0 &&
                 FMath::IsNearlyEqual(rifle.accuracy.scopeTime,rifleFocusSeconds,1.e-5f));
        rifle.ammo[int(Weapon::Rifle)].reserve=0;
        rifle.startShot(Weapon::Rifle);
        rifle.advanceFireCooldown(3.f);
        rifle.trackScope(true,3.f);
        TestTrue(TEXT("Firing the last round leaves the rifle empty and unscoped"),!rifle.readyToFire() && !rifle.rifleScoped());
    }
    for (const auto& context:GEngine->GetWorldContexts()) {
        if (context.WorldType!=EWorldType::Game || !context.World()) continue;
        auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController());
        if (pc && pc->LoadError.IsEmpty()) {
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseRifleScope(*pc,*this));
            return true;
        }
    }
    AddError(TEXT("The playable district must be loaded"));
    return false;
}
#endif
