#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RunnerModel.h"
#include "GameAudio.h"
#include "ToyWeapons.h"
#include "MapwarRunner.generated.h"

class UMapwarBodyComponent;
class UProceduralMeshComponent;
class UMaterialBillboardComponent;
class UMaterialInstanceDynamic;
class UTexture2D;

UCLASS()
class AMapwarRunner : public AActor {
    GENERATED_BODY()
public:
    AMapwarRunner();
    void SetModel(TSharedPtr<const runner::Model> Asset, UTexture2D* Texture, UMaterialInterface* PulseMaterial = nullptr,bool PlainHands=false);
    UMapwarBodyComponent* BodyComponent() const { return Body; }
    void SetFirstPerson();
    void SetLoadout(const district::Loadout& Selection);
    void SetWeapon(district::Weapon Weapon);
    void SetFlash(float Remaining);
    void SetSpawnProtection(float Remaining);
    FVector MuzzleWorld() const { return GetActorTransform().TransformPosition(Muzzle); }
    void SetBadge(FLinearColor Color);
    gameaudio::Cue PoseAt(FVector Feet, float Heading, float Crouch, bool Air, float Dt,const motion::Input* Input=nullptr,bool Skin=true);
    FTransform ViewGrip() const { return GripDelta; }
    int VisibleSlot() const { return Equipped; }
    district::WeaponVariant VisibleVariant() const { return EquippedVariant; }
    const motion::Player& Animation() const { return Playback; }
    const std::array<float,2>& SoleHeights() const { return ShoeHeight; }
    float ViewBob() const { return CameraBob; }
    void SetViewProp(const FTransform& CameraMount,const AMapwarRunner& PosedBody);
    float PropScale=1,PropRoll=0,SpadeSupport=0;
    void SetPose(const runner::Pose& Pose);
    virtual void SetActorHiddenInGame(bool bNewHidden) override;
private:
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Mesh;
    UPROPERTY() TObjectPtr<UMapwarBodyComponent> Body;
    runner::RenderPose RenderPose;
    bool ResetBodyHistory=true,ShowingDrape=false;
    void UpdateDrape();
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Badge;
    UPROPERTY() TObjectPtr<UMaterialBillboardComponent> Flash;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> FlashMaterial;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Attachment;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> SupportHand;
    struct FViewSleeve {
        struct FForearmVertex { int32 Index,Side; FVector Offset; float Weight; };
        TArray<FForearmVertex> Forearm;
        TArray<FVector> Rest,Posed,RestNormals,PosedNormals;
        std::array<FQuat,2> LastBend{FQuat::Identity,FQuat::Identity};
        TArray<int32> Moving;
        TArray<float> Weights;
        FVector Wrist=FVector::ZeroVector,End=FVector::ZeroVector;
        FVector LastTarget=FVector::ZeroVector;
        bool Positioned=false;
        void Bind(const TArray<FVector>& Points,const TArray<FVector>& Normals,bool Pencil,bool Left);
        void Pose(UProceduralMeshComponent* Component,int Section,const std::array<FQuat,2>& Bend,const FVector* Target=nullptr);
    };
    TArray<FViewSleeve> ViewSleeves;
    TArray<std::array<FQuat,2>> ReadyForearms;
    std::array<FQuat,2> ForearmDelta{FQuat::Identity,FQuat::Identity};
    district::Loadout Loadout{};
    int Equipped = -1;
    district::WeaponVariant EquippedVariant=district::WeaponVariant::Starter;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Rotor;
    float RotorAngle=0;
    FVector TipOffset = FVector::ZeroVector;
    FVector Muzzle = FVector::ZeroVector;
    TSharedPtr<const runner::Model> Geometry;
    TArray<FVector> Positions, Normals;
    TArray<FVector> PreviousPositions;
    uint64 PoseFrame=MAX_uint64;
    bool HasPreviousPose=false;
    FTransform LastPoseTransform=FTransform::Identity,PreviousPoseTransform=FTransform::Identity;
    runner::Pose Motion;
    runner::HairDynamics Hair;
    motion::Player Playback;
    gameaudio::Footsteps Steps;
    int StepLife=-1;
    std::array<float,2> ShoeHeight{};
    float HipAverage=0,CameraBob=0;
    bool TrackingHip=false;
    FTransform GripDelta;
    TArray<FTransform> ReadyGrips;
    int SupportThumb=-1;
    float ClosedThumbAngle=0;
    void ApplyPose(const runner::Pose& Pose,const motion::Frame* Frame,bool Skin);
    bool Authored=false,Armed=true,Positioned=false;
    bool ViewHands=false;
    bool ProtectionLit=false;
};
