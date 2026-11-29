#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Audio.h"
#include "AudioDevice.h"
#include "Async/Async.h"
#include "ImageUtils.h"
#include "MapwarRunner.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"
#include "UnrealClient.h"

// Record only the game's master mix. This audition uses the bundled Kannai district.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPulseAudition, "Mapwar.Audio.Audition",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarFootstepAudition, "Mapwar.Audio.Footsteps",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

static void SaveAudition(FAudioDevice& Device, FAutomationTestBase& Report, const TCHAR* Filename) {
    float channels=0, rate=0;
    const auto& mix = Device.StopRecording(nullptr,channels,rate);
    TArray<int16> pcm;
    int peak=0;
    pcm.Reserve(mix.Num());
    for (float sample : mix) {
        const int value = FMath::RoundToInt(32767.f*FMath::Clamp(sample,-1.f,1.f));
        pcm.Add(static_cast<int16>(value));
        peak=FMath::Max(peak,FMath::Abs(value));
    }
    if (!Report.TestTrue(TEXT("Master mix contains audible effects"),peak>300 && rate>0 && channels>0)) return;
    TArray<uint8> wav;
    SerializeWaveFile(wav,reinterpret_cast<const uint8*>(pcm.GetData()),pcm.Num()*sizeof(int16),int(channels),int(rate));
    const auto dir = FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("Audio"));
    IFileManager::Get().MakeDirectory(*dir,true);
    Report.TestTrue(TEXT("Saved the in-game audition"),FFileHelper::SaveArrayToFile(wav,*FPaths::Combine(dir,Filename)));
}

static TFuture<bool> SaveReviewFrame(FString path,int32 width,int32 height,TArray<FColor> pixels) {
    return Async(EAsyncExecution::ThreadPool,[path=MoveTemp(path),width,height,pixels=MoveTemp(pixels)]() {
        TArray64<uint8> bytes;
        return FImageUtils::CompressImage(bytes,TEXT("jpg"),FImageView(pixels.GetData(),width,height),92) &&
               FFileHelper::SaveArrayToFile(bytes,*path);
    });
}

class FRecordMapwarShots : public IAutomationLatentCommand {
public:
    FRecordMapwarShots(AMapwarController* Controller, FAutomationTestBase* Test)
        : PC(Controller), Report(Test) {}
    ~FRecordMapwarShots() override {
        if (ScreenshotHandle.IsValid()) UGameViewportClient::OnScreenshotCaptured().Remove(ScreenshotHandle);
    }
    bool Update() override {
        if (!PC.IsValid()) { Report->AddError(TEXT("Controller disappeared")); return true; }
        const double Now=FPlatformTime::Seconds();
        if (Now<ReviewUntil && PC->LocalBody) {
            const auto& pose=PC->LocalBody->Animation();
            const auto tip=PC->LocalBody->MuzzleWorld()-PC->LocalBody->GetActorLocation();
            const auto device=PC->GetWorld()->GetAudioDevice();
            Trace+=FString::Printf(TEXT("%.6f,%.6f,%d,%s,%.6f,%d,%d,%.3f,%.3f,%.3f\n"),Now-RecordingStart,
                device->GetInterpolatedAudioClock()-AudioStart,
                int(ReviewHeavy),UTF8_TO_TCHAR(pose.arms.name.c_str()),pose.arms.time,int(pose.swingSound),
                int(pose.swingContact),tip.X,tip.Y,tip.Z);
        }
        if (ScreenshotHandle.IsValid() && Now<ReviewUntil && Now-LastFrame>=1./30 && !FScreenshotRequest::IsScreenshotRequested()) {
            FramePath=FString::Printf(TEXT("%s/MeleeReview/%s-%05d.jpg"),*FPaths::ProjectSavedDir(),
                ReviewHeavy ? TEXT("heavy") : TEXT("light"),FMath::RoundToInt(float((Now-RecordingStart)*1000)));
            FScreenshotRequest::RequestScreenshot(false);
            LastFrame=Now;
        }
        if (Now<Due) return false;
        auto& G = PC->Game;
        auto Device = PC->GetWorld()->GetAudioDevice();
        if (!Device.IsValid()) { Report->AddError(TEXT("No game audio device")); return true; }
        const auto Key = [&](EPlayAction Action,EInputEvent Event) {
            PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                PC->Bindings.Key(Action),Event,FPlatformTime::Cycles64()));
        };
        if (!Started) {
            G.mode = district::Mode::FreeForAll;
            G.start(39,-35);
            G.nextBotShot = {100.f,100.f};
            G.yaw = 0; G.pitch = .8f;
            Device->StartRecording(nullptr,15.f);
            RecordingStart=Now;
            AudioStart=Device->GetInterpolatedAudioClock();
            Key(EPlayAction::Forward,IE_Pressed);
            Started = true;
            Due = Now + .45;
            return false;
        }
        const bool heavy=Slot==int(district::weapons.size());
        if (Slot > int(district::weapons.size())) {
            SaveAudition(*Device,*Report,TEXT("PulseAudition.wav"));
            if (ScreenshotHandle.IsValid()) {
                UGameViewportClient::OnScreenshotCaptured().Remove(ScreenshotHandle);
                ScreenshotHandle.Reset();
                for (auto& write:Writes) Report->TestTrue(TEXT("Saved melee frame"),write.Get());
            }
            if (ReviewUntil>0) Report->TestTrue(TEXT("Saved timed melee poses"),
                FFileHelper::SaveStringToFile(Trace,*(FPaths::ProjectSavedDir()/TEXT("MeleeReview/poses.csv"))));
            return true;
        }
        const auto Weapon = heavy ? district::Weapon::Spade : static_cast<district::Weapon>(Slot);
        const auto attack=heavy ? EPlayAction::Zoom : EPlayAction::Fire;
        if (!Holding) {
            if (!DrawPressed) {
                if (Weapon == district::Weapon::Spade)
                    Key(EPlayAction::Forward,IE_Released);
                if (Weapon == district::Weapon::MachineGun)
                    Key(EPlayAction::Right,IE_Pressed);
                Key(PC->Bindings.Weapon(int(Weapon)),IE_Pressed);
                DrawPressed = true;
                Deadline = Now + 2.;
                return false;
            }
            if (G.weapon != Weapon && Now < Deadline) return false;
            if (!DrawReleased) {
                Key(PC->Bindings.Weapon(int(Weapon)),IE_Released);
                DrawReleased = true;
            }
            if (G.weapon != Weapon) {
                Report->AddError(FString::Printf(TEXT("Slot %d did not equip through its binding"),Slot+1));
                return true;
            }
            if (G.drawRemaining>0) return false;
            // Aim both launchers at the same patch of street so their arrivals are audible.
            G.pitch = district::isLauncher(Weapon) ? -.30f : .65f;
            if (Weapon == district::Weapon::Spade) {
                auto& rival = G.bots[0];
                rival.protection = 0;
                rival.player = district::along(G.player,{1,0,0},1.3f);
                auto chest = rival.player;
                chest.z -= .4f;
                G.face(chest);
                HitsBefore = G.hits;
            }
            if (Weapon==district::Weapon::Spade && FParse::Param(FCommandLine::Get(),TEXT("MapwarMeleeReview"))) {
                IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir()/TEXT("MeleeReview")),true);
                if (!ScreenshotHandle.IsValid() && !FParse::Param(FCommandLine::Get(),TEXT("MapwarMeleeTraceOnly")))
                    ScreenshotHandle=UGameViewportClient::OnScreenshotCaptured().AddLambda(
                        [this](int32 width,int32 height,const TArray<FColor>& pixels) {
                            Writes.Add(SaveReviewFrame(FramePath,width,height,pixels));
                        });
                ReviewHeavy=heavy;
                ReviewUntil=Now+(heavy ? district::heavySwingInterval : G.weaponStats().interval);
            }
            ShotsBefore = G.shots;
            Key(attack,IE_Pressed);
            Holding = true;
            Deadline = Now + 4.;
            return false;
        }
        const int Target = (Weapon == district::Weapon::MachineGun || Weapon == district::Weapon::Gatling) ? 6 : 1;
        if (G.shots - ShotsBefore < Target && Now < Deadline) return false;
        Key(attack,IE_Released);
        if (Weapon == district::Weapon::MachineGun) Key(EPlayAction::Right,IE_Released);
        Report->TestTrue(FString::Printf(TEXT("Slot %d fired through the game trigger"),Slot+1),G.shots-ShotsBefore>=Target);
        if (Weapon == district::Weapon::Spade)
            Report->TestTrue(TEXT("The selected melee attack connected during the recording"),G.hits>HitsBefore && G.heavySwing==heavy);
        Holding = false;
        DrawPressed = false;
        DrawReleased = false;
        ++Slot;
        Due = FMath::Max(ReviewUntil,Now + (heavy ? district::heavySwingInterval+.35 : district::isLauncher(Weapon) ? 1.3 : .42));
        return false;
    }
private:
    TWeakObjectPtr<AMapwarController> PC;
    FAutomationTestBase* Report;
    int Slot=0, ShotsBefore=0, HitsBefore=0;
    bool Started=false, Holding=false, DrawPressed=false, DrawReleased=false;
    double AudioStart=0;
    FString FramePath;
    FDelegateHandle ScreenshotHandle;
    TArray<TFuture<bool>> Writes;
    FString Trace=TEXT("time,audio_time,heavy,clip,clip_time,swish,contact,tip_x,tip_y,tip_z\n");
    bool ReviewHeavy=false;
    double Due=0, Deadline=0, RecordingStart=0, ReviewUntil=0, LastFrame=0;
    FScopedCVar<int32> RenderSilence{TEXT("au.NeverDisableSubmixes"),1};
};

// Exercise the movement bindings on one stretch of street, with a silent pause before jumping.
class FRecordFootsteps : public IAutomationLatentCommand {
public:
    FRecordFootsteps(AMapwarController* Controller, FAutomationTestBase* Test) : PC(Controller), Report(Test) {}
    ~FRecordFootsteps() { UGameViewportClient::OnScreenshotCaptured().Remove(ScreenshotHandle); }
    bool Update() override {
        if (!PC.IsValid()) { Report->AddError(TEXT("Controller disappeared")); return true; }
        auto& G=PC->Game;
        SawAir |= G.airborne;
        const double now=FPlatformTime::Seconds();
        if (Review && Phase>0) Capture(now);
        if (now<Due) return false;
        auto device=PC->GetWorld()->GetAudioDevice();
        if (!device.IsValid()) { Report->AddError(TEXT("No game audio device")); return true; }
        using A=EPlayAction;
        auto key=[&](A action,EInputEvent event) {
            PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                PC->Bindings.Key(action),event,FPlatformTime::Cycles64()));
        };
        switch (Phase++) {
        case 0:
            G.mode=Review ? district::Mode::FreeForAll : district::Mode::Explore;
            G.start(39,-35);
            G.yaw=0;
            if (Review) {
                int32 Character=1;
                FParse::Value(FCommandLine::Get(),TEXT("MapwarReviewCharacter="),Character);
                PC->ChooseCharacter(Character);
                G.equip(FParse::Param(FCommandLine::Get(),TEXT("MapwarMeleeReview")) ? district::Weapon::Spade : district::Weapon::MachineGun);
                G.nextBotShot={100.f,100.f};
                PC->ChaseView=true;
                Camera=PC->GetWorld()->SpawnActor<ACameraActor>();
                if (!Report->TestNotNull(TEXT("Side camera"),Camera.Get())) return true;
                Camera->GetCameraComponent()->PostProcessSettings=PC->DistrictCamera->GetCameraComponent()->PostProcessSettings;
                Camera->GetCameraComponent()->SetFieldOfView(60.f);
                PC->SetViewTarget(Camera.Get());
                IFileManager::Get().MakeDirectory(*Folder,true);
                ScreenshotHandle=UGameViewportClient::OnScreenshotCaptured().AddLambda(
                    [this](int32 width,int32 height,const TArray<FColor>& pixels) {
                        auto path=Folder/FString::Printf(TEXT("%04d.jpg"),Frame-1);
                        Writes.Add(SaveReviewFrame(path,width,height,pixels));
                    });
            }
            device->StartRecording(nullptr,12.f);
            Start=FPlatformTime::Seconds();
            Due=now+.35;
            break;
        case 1: key(Review ? A::Back : A::Forward,IE_Pressed); Due=now+(Review ? .95 : 1.7); break;
        case 2:
            key(Review ? A::Back : A::Forward,IE_Released); key(Review ? A::Forward : A::Back,IE_Pressed); key(A::Sprint,IE_Pressed);
            Due=now+(Review ? 1.9 : 1.35);
            break;
        case 3:
            key(A::Sprint,IE_Released); key(Review ? A::Forward : A::Back,IE_Released); key(A::Crouch,IE_Pressed);
            if (!Review) key(A::Forward,IE_Pressed);
            Due=now+(Review ? 1.1 : 1.85);
            break;
        case 4: key(A::Forward,IE_Released); key(A::Crouch,IE_Released); Due=now+.45; break;
        case 5: key(A::Jump,IE_Pressed); Due=now+.12; break;
        case 6: key(A::Jump,IE_Released); Due=now+1.1; break;
        default:
            Report->TestTrue(TEXT("Jump left the ground and landed"),SawAir && !G.airborne);
            SaveAudition(*device,*Report,TEXT("Footsteps.wav"));
            if (Review) {
                UGameViewportClient::OnScreenshotCaptured().Remove(ScreenshotHandle);
                for (auto& write:Writes) Report->TestTrue(TEXT("Saved review image"),write.Get());
                Report->TestTrue(TEXT("Recorded review images"),Writes.Num()>35);
                Report->TestTrue(TEXT("Saved synchronized shoe samples"),FFileHelper::SaveStringToFile(Trace,*(Folder/TEXT("frames.csv"))));
                PC->SetViewTarget(PC->DistrictCamera);
                Camera->Destroy();
            }
            return true;
        }
        return false;
    }
private:
    TWeakObjectPtr<AMapwarController> PC;
    FAutomationTestBase* Report;
    int Phase=0;
    double Due=0;
    bool SawAir=false;
    const bool Review=FParse::Param(FCommandLine::Get(),TEXT("MapwarRunReview"));
    const bool LowCamera=FParse::Param(FCommandLine::Get(),TEXT("MapwarReviewLowAngle"));
    const FString Folder=FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("RunReview"));
    FString Trace=TEXT("time,frame,left,right,crouch,eye,phase\n");
    int Frame=0;
    TWeakObjectPtr<ACameraActor> Camera;
    FDelegateHandle ScreenshotHandle;
    TArray<TFuture<bool>> Writes;
    double Start=0,LastImage=-1;
    void Capture(double now) {
        const auto feet=PC->LocalBody->GetActorLocation();
        const FVector target=feet+FVector(0,0,80);
        const bool pencil=PC->Game.weapon==district::Weapon::Spade;
        const FVector view=FVector(-.40,pencil ? 1. : -1.,.14).GetSafeNormal();
        FVector position=target+view*275.;
        if (LowCamera) {
            const auto& game=PC->Game;
            position.Z=100.*game.floorZ(game.player.x,game.player.y,feet.Z/100.)+18.;
        }
        Camera->SetActorLocationAndRotation(position,(target-position).Rotation());
        PC->PlayerCameraManager->UpdateCamera(PC->GetWorld()->GetDeltaSeconds());
        int image=-1;
        if ((Phase<7 || now<Due) && now-LastImage>=.030 && !FScreenshotRequest::IsScreenshotRequested()) {
            image=Frame++;LastImage=now;
            FScreenshotRequest::RequestScreenshot(Folder/FString::Printf(TEXT("%04d.png"),image),false,false);
        }
        const auto& h=PC->LocalBody->SoleHeights();
        Trace+=FString::Printf(TEXT("%.6f,%d,%.5f,%.5f,%.4f,%.4f,%d\n"),
            now-Start,image,h[0],h[1],PC->Game.crouch,district::eyeHeight(PC->Game.crouch),Phase);
    }
    // Keep pauses and the time spent airborne in the recorded master mix.
    FScopedCVar<int32> RenderSilence{TEXT("au.NeverDisableSubmixes"),1};
};

static AMapwarController* AuditionController() {
    for (const auto& context : GEngine->GetWorldContexts()) {
        if (context.WorldType!=EWorldType::Game || !context.World()) continue;
        auto* pc = Cast<AMapwarController>(context.World()->GetFirstPlayerController());
        if (pc && !pc->Game.nav.empty()) return pc;
    }
    return nullptr;
}

bool FMapwarPulseAudition::RunTest(const FString&) {
    auto* pc=AuditionController();
    if (!TestNotNull(TEXT("Kannai game world"),pc)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FRecordMapwarShots(pc,this));
    return true;
}

bool FMapwarFootstepAudition::RunTest(const FString&) {
    auto* pc=AuditionController();
    if (!TestNotNull(TEXT("Kannai game world"),pc)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FRecordFootsteps(pc,this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarDamageAudition,"Mapwar.Audio.ReceivedHit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarDamageAudition::RunTest(const FString&) {
    auto* pc=AuditionController();
    if (!TestNotNull(TEXT("Local game world"),pc)) return false;
    auto device=pc->GetWorld()->GetAudioDevice();
    if (!TestTrue(TEXT("Audio device for the victim's mix"),device.IsValid())) return false;
    auto& game=pc->Game;
    const auto original=MakeShared<district::Round>(game);
    game.mode=district::Mode::FreeForAll;
    game.start(39,-35);
    game.nextBotShot={10000,10000};
    device->StartRecording(nullptr,1.f);
    game.hurt(game.bots[0],&game,302,game.soloPlayers(),district::Weapon::MachineGun,game.player);
    const double end=FPlatformTime::Seconds()+.8;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(([this,pc,device,end,original]() mutable {
        if (FPlatformTime::Seconds()<end) return false;
        SaveAudition(*device,*this,TEXT("DamageReceived.wav"));
        pc->Game=MoveTemp(*original);
        return true;
    })));
    return true;
}
#endif
