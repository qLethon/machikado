#pragma once
#include "CoreMinimal.h"
#include "ToyWeapons.h"

class UTexture2D;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;

namespace toyarmory {
struct Part {
    TArray<FVector> positions,normals;
    TArray<FVector2D> uv;
    TArray<int32> indices;
    void apply(UProceduralMeshComponent* mesh) const;
};
struct Prop { Part body,rotor; FVector tip=FVector::ZeroVector; };
const Prop& get(district::Weapon weapon,district::WeaponVariant variant=district::WeaponVariant::Starter);
UTexture2D* enamel();
UMaterialInstanceDynamic* paint(UObject* outer);
}
