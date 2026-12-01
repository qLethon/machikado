#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "District.h"
#include "GameAudio.h"
#include "KeyBindings.h"
#include "BuilderController.generated.h"

class ACameraActor;
class AMapwarRunner;
class UProceduralMeshComponent;
class UFont;
class UTexture2D;
namespace mapbuilder::editor { class FMapwarBuilder; }
namespace mapbuilder { struct TunnelGeometry; }

UCLASS()
class ABuilderMode : public AGameModeBase {
    GENERATED_BODY()
public:
    ABuilderMode();
};

UCLASS()
class ABuilderController : public APlayerController {
    GENERATED_BODY()
public:
    ABuilderController();
    void BeginPlay() override;
    void EndPlay(EEndPlayReason::Type reason) override;
    void PlayerTick(float dt) override;
    void SwitchInput();
    bool InstallStage(const FString& folder,const mapbuilder::TunnelGeometry* tunnels=nullptr);
    void UnloadStage();
    void UpdateCamera(float dt);
    void UpdateWalk(float dt,bool acceptCombatInput);
    void StopWalkCombat();
    float LookScale=.0022f;
    void Report(int event);
    district::Round Game;
    district::WorldCollision StagePick;
    FMapwarBindings Bindings;
    TSharedPtr<mapbuilder::editor::FMapwarBuilder> Builder;
    UPROPERTY() TObjectPtr<UFont> RoomFont;
    UPROPERTY() TObjectPtr<UTexture2D> WeaponIcons;
    UPROPERTY() TObjectPtr<AActor> DistrictActor;
    UPROPERTY() TObjectPtr<ACameraActor> DistrictCamera;
    UPROPERTY() TObjectPtr<AMapwarRunner> LocalBody;
    TArray<TWeakObjectPtr<UProceduralMeshComponent>> BuilderEnclosure;
    FVector2D MenuPointer{-1,-1};
    FString LoadError;
    int SelectedCharacter=0,Notice=0;
    double NoticeUntil=0;
private:
    void UpdateWalkWeapon();
    void PlayPreviewSound(gameaudio::Effect effect,float gain,float pitch=1.f);
    bool LoadCharacter();
    bool Closing=false;
    bool WalkTrigger=false,WalkHeavy=false;
    float WalkFlash=0.f;
};

UCLASS()
class ABuilderHUD : public AHUD {
    GENERATED_BODY()
public:
    void DrawHUD() override;
};
