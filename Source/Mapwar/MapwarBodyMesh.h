#pragma once
#include "CoreMinimal.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "RunnerModel.h"
#include "MapwarBodyMesh.generated.h"

// Shared bind geometry. Every visible actor has its own component and bone palette.
UCLASS(Transient)
class UMapwarBodyMesh : public USkeletalMesh {
    GENERATED_BODY()
public:
    static UMapwarBodyMesh* Get(const runner::Model& Model,bool PlainHands,UMaterialInterface* Material);
    TArray<int32> SkirtTriangles;
#if WITH_DEV_AUTOMATION_TESTS
    TArray<int32> SourceToRender;
#endif
};

UCLASS()
class UMapwarBodyComponent : public UPoseableMeshComponent {
    GENERATED_BODY()
public:
    void Apply(const runner::RenderPose& Pose,bool ResetHistory);
#if WITH_DEV_AUTOMATION_TESTS
    TArray<FVector> SamplePositions(bool Previous=false) const;
#endif
private:
    uint64 LastPoseFrame=MAX_uint64;
    bool DiscardFrameVelocity=false;
    TArray<FTransform> PreviousFrameBones;
};
