#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HudTexture.h"
#include "MapwarRunner.h"
#include "MapwarBodyMesh.h"
#include "SkeletalRenderPublic.h"
#include "RenderingThread.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "InputKeyEventArgs.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "SceneInterface.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarHairFilm, "Mapwar.Capture.CharacterHair",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

// Drive the local player's gameplay and chase-view update at the same time step for
// every take. Screenshot readback can take several world ticks on slower machines.
class FRecordCharacterHair final : public IAutomationLatentCommand {
public:
    FRecordCharacterHair(AMapwarController* Controller, FAutomationTestBase* Test, FString Folder, int Index, bool Chase, int Count)
        : PC(Controller), Checks(Test), Output(MoveTemp(Folder)), Character(Index), StandardChase(Chase), FrameCount(Count) {}

    bool Update() override {
        if (!PC.IsValid()) { Checks->AddError(TEXT("Capture world closed")); return true; }
        if (!Started) {
            Started=true;
            PC->SetActorTickEnabled(false);
            PC->ChooseCharacter(Character);
            FrontChase=StandardChase && FParse::Param(FCommandLine::Get(),TEXT("MapwarFilmFront"));
            PC->Game.mode=FrontChase ? district::Mode::FreeForAll : district::Mode::Explore;
            auto Start=PC->Game.mapStart;
            FParse::Value(FCommandLine::Get(),TEXT("MapwarEast="),Start.x);
            FParse::Value(FCommandLine::Get(),TEXT("MapwarNorth="),Start.y);
            PC->Game.start(Start.x,Start.y);
            float Heading=38.f;
            FParse::Value(FCommandLine::Get(),TEXT("MapwarHeading="),Heading);
            FParse::Value(FCommandLine::Get(),TEXT("MapwarFilmAzimuth="),Azimuth);
            ForwardJump=FParse::Param(FCommandLine::Get(),TEXT("MapwarFilmForwardJump"));
            PC->Game.yaw=FMath::DegreesToRadians(Heading);
            PC->Game.pitch=-.065f;
            FParse::Value(FCommandLine::Get(),TEXT("MapwarFilmPitch="),PC->Game.pitch);
            PC->ChaseView=true;
            PC->bShowMouseCursor=false;
            if (FrontChase) {
                PC->Game.weapon=district::Weapon::MachineGun;
                PC->Game.nextBotShot={10000,10000};
                LookBack(IE_Pressed);
                if (!Checks->TestTrue(TEXT("Front gameplay camera is held"),PC->IsLookingBack())) return true;
            }
            PC->UpdateCamera();
            if (FParse::Param(FCommandLine::Get(),TEXT("MapwarFilmShowTSR"))) {
                SavedShowTSR=bool(GEngine->GameViewport->EngineShowFlags.VisualizeTemporalUpscaler);
                GEngine->GameViewport->EngineShowFlags.SetVisualizeTemporalUpscaler(true);
            }
            const auto& Model=*PC->CharacterModels[Character];
            if (!Checks->TestTrue(TEXT("Runtime model contains hair joints"),Model.hasHair)) return true;
            auto* Mesh=PC->LocalBody->BodyComponent();
            if (!ConfigureMaterial(Mesh,Model)) return true;
            const auto vertices=Mesh->SamplePositions();
            for (int32 Index=0;Index<vertices.Num();++Index) {
                const auto& V=Model.vertices[Index];
                float HairWeight=0;
                for (int K=0;K<4 && V.weights[K]>0;++K)
                    if (Model.bones[V.joints[K]].hair!=runner::HairLock::Fixed) HairWeight+=V.weights[K];
                if (HairWeight>.65f) {
                    HairIndices.Add(Index);
                    HairRest.Add(vertices[Index]);
                }
            }
            if (!Checks->TestTrue(TEXT("Rendered mesh has weighted hair vertices"),!HairIndices.IsEmpty())) return true;
            if (!StandardChase) {
                Camera=PC->GetWorld()->SpawnActor<ACameraActor>();
                if (!Camera.IsValid()) { Checks->AddError(TEXT("Could not spawn capture camera")); return true; }
                Camera->GetCameraComponent()->PostProcessSettings=PC->DistrictCamera->GetCameraComponent()->PostProcessSettings;
                PC->SetViewTarget(Camera.Get());
                PC->GetHUD()->bShowHUD=false;
            }
            WaitUntil=FPlatformTime::Seconds()+1.4;
        }
        if (FPlatformTime::Seconds()<WaitUntil) return false;
        if (!Pending.IsEmpty()) {
            if (IFileManager::Get().FileSize(*Pending)<=0) {
                if (FPlatformTime::Seconds()<Deadline) return false;
                Checks->AddError(FString::Printf(TEXT("No rendered frame at %s"),*Pending));
                return true;
            }
            if (!ExpectedDrawPose.IsEmpty()) {
                TArray<FMatrix44f> drawn;
                const auto* object=PC->LocalBody->BodyComponent()->GetMeshObject();
                ENQUEUE_RENDER_COMMAND(ReadMapwarDrawPose)([object,&drawn](FRHICommandListImmediate&) {
                    if (object) drawn.Append(object->GetReferenceToLocalMatrices());
                });
                FlushRenderingCommands();
                int mismatches=0;
                for (int i=0;i<FMath::Min(drawn.Num(),ExpectedDrawPose.Num());++i)
                    mismatches+=!drawn[i].Equals(ExpectedDrawPose[i],.015f);
                if (!Checks->TestTrue(FString::Printf(TEXT("Rendered frame %d received the animated palette (%d/%d bones differ, %d uploaded)"),
                    Frame-1,mismatches,ExpectedDrawPose.Num(),drawn.Num()),drawn.Num()==ExpectedDrawPose.Num() && !mismatches)) return true;
                ExpectedDrawPose.Reset();
            }
            Pending.Empty();
        }
        if (Frame==0) {
            const auto* object=PC->LocalBody->BodyComponent()->GetMeshObject();
            if (!Checks->TestTrue(TEXT("The visible character uses the GPU skin renderer"),object && !object->IsCPUSkinned())) return true;
        }
        if (Frame==FrameCount) {
            if (SavedShowTSR.IsSet())
                GEngine->GameViewport->EngineShowFlags.SetVisualizeTemporalUpscaler(SavedShowTSR.GetValue());
            if (FrameCount>1)
                Checks->AddInfo(FString::Printf(TEXT("Frames between captured poses: min %llu, max %llu"),MinFrameGap,MaxFrameGap));
            Checks->TestTrue(TEXT("The local player's jump reached the air"),FrameCount<=25 || SawAir);
            Checks->TestTrue(TEXT("The local player landed"),FrameCount<=58 || SawLanding);
            if (FrameCount>58) {
                Checks->AddInfo(FString::Printf(TEXT("Gameplay capture: %d hair vertices, maximum %.2f mm of hair movement in first jump"),
                    HairIndices.Num(),PeakHairDisplacement*10.));
                Checks->TestTrue(TEXT("Hair moved relative to the body during the stationary jump"),PeakHairDisplacement>.05);
            }
            if (ForwardJump && FrameCount>=125) {
                Checks->AddInfo(FString::Printf(TEXT("Forward jump: %.2f m travelled in air"),ForwardAirDistance));
                Checks->TestTrue(TEXT("Forward jump travelled and landed"),ForwardLanded && ForwardAirDistance>1.f);
            }
            if (!PreviousHairSamples.IsEmpty()) {
                PC->LocalBody->SetActorHiddenInGame(true);
                PC->UpdateCamera();
                CheckHairVelocity(true);
            }
            PC->LocalBody->BodyComponent()->bPerBoneMotionBlur=true;
            PC->SetActorTickEnabled(true);
            if (FrontChase) LookBack(IE_Released);
            if (OriginalMaterial.IsValid())
                PC->LocalBody->BodyComponent()->SetMaterial(0,OriginalMaterial.Get());
            PC->SetViewTarget(PC->DistrictCamera);
            PC->GetHUD()->bShowHUD=true;
            if (Camera.IsValid()) Camera->Destroy();
            return true;
        }
        auto& Game=PC->Game;
        if (Frame>0) {
            const uint64 Gap=GFrameCounter-PreviousFrame;
            MinFrameGap=FMath::Min(MinFrameGap,Gap);
            MaxFrameGap=FMath::Max(MaxFrameGap,Gap);
        }
        PreviousFrame=GFrameCounter;
        constexpr float Step=1.f/30.f;
        if (ForwardJump) {
            const bool Running=Frame>=78 && Frame<120;
            const float PreviousDistance=Game.distanceWalked;
            const bool WasAirborne=Game.airborne;
            Game.update(Step,Running ? 1.f : 0.f,0,Running,Frame==23 || Frame==91);
            if (Frame>=91 && (Game.airborne || WasAirborne)) {
                ForwardAirDistance+=Game.distanceWalked-PreviousDistance;
                ForwardLanded|=WasAirborne && !Game.airborne;
            }
        } else {
            const bool Travelling=Frame>=64 && Frame<82;
            if (Frame>=63 && Frame<79) Game.look(-.063f,0);
            else if (Frame>=88 && Frame<103) Game.look(.066f,0);
            Game.update(Step,0,Travelling ? .36f : 0.f,false,Frame==23 || Frame==91);
        }
        SawLanding|=SawAir && !Game.airborne;
        SawAir|=Game.airborne;
        PC->UpdateCamera();
        if (FrontChase) {
            if (PC->LocalBody->IsHidden()) PreviousHairSamples.Reset();
            else CheckHairVelocity(false);
        }
        // The first jump is vertical, with no stride or crouch. Comparing actor-local
        // vertices removes the travel of the whole player through the air.
        if (Frame>=23 && Frame<=58) {
            const auto vertices=PC->LocalBody->BodyComponent()->SamplePositions();
            for (int32 I=0;I<HairIndices.Num();++I)
                PeakHairDisplacement=FMath::Max(PeakHairDisplacement,
                    FVector::Distance(HairRest[I],vertices[HairIndices[I]]));
        }
        if (!StandardChase) {
            const FVector Feet=PC->LocalBody->GetActorLocation();
            const float Ground=100.f*Game.floorZ(Game.player.x,Game.player.y,Feet.Z/100.f);
            const float Lift=Feet.Z-Ground;
            const float Heights[]={132.f,126.f,102.f};
            const float Spans[]={104.f,133.f,178.f};
            const FVector Target(Feet.X,Feet.Y,Ground+Heights[Character]+Lift*.83f);
            const FVector View=FRotator(2.f,Azimuth,0.f).Vector();
            constexpr float Distance=258.f;
            const FIntPoint Size=GEngine->GameViewport->Viewport->GetSizeXY();
            auto* Lens=Camera->GetCameraComponent();
            const float Aspect=Size.X/float(FMath::Max(1,Size.Y));
            Lens->bConstrainAspectRatio=true;
            Lens->AspectRatio=Aspect;
            Lens->SetFieldOfView(FMath::RadiansToDegrees(2.f*FMath::Atan(Spans[Character]*Aspect/(2.f*Distance))));
            Camera->SetActorLocationAndRotation(Target+View*Distance,(-View).Rotation());
        }
        PC->PlayerCameraManager->UpdateCamera(Step);
        if (!PC->LocalBody->IsHidden() && (Frame==0 || Frame==38 || Frame==74))
            PC->LocalBody->BodyComponent()->GetCurrentRefToLocalMatrices(ExpectedDrawPose,0);
        Pending=Output/FString::Printf(TEXT("%04d.png"),Frame++);
        Deadline=FPlatformTime::Seconds()+25;
        FScreenshotRequest::RequestScreenshot(Pending,StandardChase,false);
        return false;
    }
private:
    void CheckHairVelocity(bool JustShown) {
        auto* Mesh=PC->LocalBody->BodyComponent();
        const auto current=Mesh->SamplePositions(),previous=Mesh->SamplePositions(true);
        const bool hadSamples=!PreviousHairSamples.IsEmpty();
        constexpr int stride=1024;
        PreviousHairSamples.SetNumUninitialized(FMath::DivideAndRoundUp(HairIndices.Num(),stride));
        for (int i=0;i<PreviousHairSamples.Num();++i) {
            const int index=HairIndices[i*stride];
            if ((JustShown || hadSamples) && !previous[index].Equals(JustShown ? current[index] : PreviousHairSamples[i],.01)) {
                Checks->AddError(FString::Printf(TEXT("Incorrect previous bone palette at frame %d, hair vertex %d"),Frame,index));
                break;
            }
            PreviousHairSamples[i]=current[index];
        }
    }

    void LookBack(EInputEvent Event) {
        PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
            PC->Bindings.Key(EPlayAction::LookBack),Event,FPlatformTime::Cycles64()));
        PC->PlayerInput->ProcessInputStack({},1.f/30.f,false);
    }

    bool ConfigureMaterial(UMapwarBodyComponent* Mesh,const runner::Model& Model) {
        const bool Mips=FParse::Param(FCommandLine::Get(),TEXT("MapwarFilmMips"));
        const bool WithoutVelocity=FParse::Param(FCommandLine::Get(),TEXT("MapwarFilmNoVelocity"));
        auto* Texture=PC->CharacterTextures[Character].Get();
        if (Mips || WithoutVelocity) {
            OriginalMaterial.Reset(Mesh->GetMaterial(0));
            UMaterialInterface* Base=OriginalMaterial->GetMaterial();
            if (WithoutVelocity) {
                Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_CharacterPortraitCapture.M_CharacterPortraitCapture"));
                if (!Checks->TestNotNull(TEXT("Control material without vertex velocity"),Base)) return false;
            }
            if (Mips) {
                FImage Image;
                if (!Checks->TestTrue(TEXT("Decode character atlas"),
                    FImageUtils::DecompressImage(Model.texture.data(),Model.texture.size(),Image))) return false;
                Image.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
                auto* Filtered=CreateFilteredHudTexture(Image);
                if (!Checks->TestNotNull(TEXT("Filtered character atlas"),Filtered)) return false;
                Filtered->AddressX=Texture->AddressX;
                Filtered->AddressY=Texture->AddressY;
                Filtered->UpdateResource();
                Texture=Filtered;
                if (!Checks->TestTrue(TEXT("Atlas contains minification levels"),Texture->GetNumMips()>1)) return false;
            }
            auto* Material=UMaterialInstanceDynamic::Create(Base,Mesh);
            Material->CopyInterpParameters(CastChecked<UMaterialInstanceDynamic>(OriginalMaterial.Get()));
            Material->SetTextureParameterValue(TEXT("Surface"),Texture);
            Mesh->SetMaterial(0,Material);
        }
        Mesh->bPerBoneMotionBlur=!WithoutVelocity;
        Checks->AddInfo(FString::Printf(TEXT("Capture atlas %d x %d, %d mips, per-bone velocity %d"),
            Texture->GetSizeX(),Texture->GetSizeY(),Texture->GetNumMips(),!WithoutVelocity));
        return true;
    }

    TStrongObjectPtr<UMaterialInterface> OriginalMaterial;
    bool FrontChase=false;
    TOptional<bool> SavedShowTSR;
    uint64 PreviousFrame=0,MinFrameGap=MAX_uint64,MaxFrameGap=0;
    TWeakObjectPtr<AMapwarController> PC;
    FAutomationTestBase* Checks;
    FString Output,Pending;
    int Character;
    bool StandardChase;
    int FrameCount;
    int Frame=0;
    float Azimuth=78.f;
    float ForwardAirDistance=0.f;
    bool ForwardJump=false,ForwardLanded=false;
    double WaitUntil=0,Deadline=0;
    double PeakHairDisplacement=0;
    TArray<FMatrix44f> ExpectedDrawPose;
    TArray<int32> HairIndices;
    TArray<FVector> HairRest;
    TArray<FVector> PreviousHairSamples;
    bool Started=false,SawAir=false,SawLanding=false;
    TWeakObjectPtr<ACameraActor> Camera;
};

bool FMapwarHairFilm::RunTest(const FString&) {
    FString Output,Profile;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarHairFrames="),Output) || Output.IsEmpty()) {
        AddInfo(TEXT("Supply -MapwarHairFrames=<new folder> to record gameplay frames."));
        return true;
    }
    if (!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),Profile) || Profile.IsEmpty()) {
        AddError(TEXT("Use a temporary -UserDir for the character selection."));
        return false;
    }
    int Character=0,Frames=146;
    FParse::Value(FCommandLine::Get(),TEXT("MapwarFilmCharacter="),Character);
    FParse::Value(FCommandLine::Get(),TEXT("MapwarFilmLength="),Frames);
    if (!playable::valid(Character) || Frames<1 || Frames>180) { AddError(TEXT("Invalid capture selection")); return false; }
    Output=FPaths::ConvertRelativePathToFull(Output);
    if (IFileManager::Get().FileExists(*(Output/TEXT("0000.png"))) || !IFileManager::Get().MakeDirectory(*Output,true)) {
        AddError(TEXT("The frame output requires an unused directory")); return false;
    }
    for (const auto& Context:GEngine->GetWorldContexts()) {
        if (Context.WorldType!=EWorldType::Game || !Context.World()) continue;
        auto* PC=Cast<AMapwarController>(Context.World()->GetFirstPlayerController());
        if (!TestNotNull(TEXT("Gameplay controller"),PC) || !TestTrue(TEXT("Playable model loaded"),PC->LoadError.IsEmpty() && PC->EnsureCharacter(Character) && PC->CharacterModels[Character].IsValid()))
            return false;
        const bool Chase=FParse::Param(FCommandLine::Get(),TEXT("MapwarFilmChase"));
        ADD_LATENT_AUTOMATION_COMMAND(FRecordCharacterHair(PC,this,Output,Character,Chase,Frames));
        return true;
    }
    AddError(TEXT("No game world to record")); return false;
}
#endif
