#include "DistrictWater.h"
#include "District.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"

namespace {
bool ReadWater(const FString& File,TArray<FVector>& Positions,TArray<int32>& Indices) {
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes,*File) || Bytes.Num()<8 || FMemory::Memcmp(Bytes.GetData(),"MWW1",4)) return false;
    uint32 Count;
    FMemory::Memcpy(&Count,Bytes.GetData()+4,4);
    if (Count%3 || int64(Count)*12+8!=Bytes.Num()) return false;
    Positions.Reserve(Count);
    Indices.Reserve(Count);
    for (uint32 I=0;I<Count;++I) {
        float P[3];
        FMemory::Memcpy(P,Bytes.GetData()+8+I*12,12);
        if (!FMath::IsFinite(P[0]) || !FMath::IsFinite(P[1]) || !FMath::IsFinite(P[2])) return false;
        Positions.Emplace(100.*P[0],-100.*P[1],100.*P[2]);
        Indices.Add(I);
    }
    return true;
}

void FromChart(const district::Round& Map,TArray<FVector>& Positions,TArray<int32>& Indices) {
    // Old districts already draw terrain across the water. Follow those triangles
    // at their original one-metre half steps, just above the dry terrain material.
    const int Count=Map.gridWidth;
    TMap<FIntPoint,int32> Nodes;
    auto Node=[&](int East,int North) {
        const FIntPoint Key(East,North);
        if (auto* Id=Nodes.Find(Key)) return *Id;
        const int32 Id=Positions.Emplace(100.*East,-100.*North,100.*Map.floorZ(East,North)+5.);
        Nodes.Add(Key,Id);
        return Id;
    };
    for (int Row=0;Row<Count;++Row) for (int Col=0;Col<Count;++Col) {
        if (!Map.collision.blocked[Row*Count+Col]) continue;
        const int Left=2*Col-Count, Bottom=Count-2*Row-2;
        for (int Y=Bottom;Y<Bottom+2;++Y) for (int X=Left;X<Left+2;++X) {
            const int32 A=Node(X,Y),B=Node(X+1,Y),C=Node(X+1,Y+1),D=Node(X,Y+1);
            Indices.Append({A,B,C,A,C,D});
        }
    }
}
}

bool InstallDistrictWater(AActor& District,const FString& Folder,const district::Round& Map,bool HasWaterChart) {
    TArray<FVector> Positions;
    TArray<int32> Indices;
    const FString File=FPaths::Combine(Folder,TEXT("water.mesh"));
    if (FPaths::FileExists(File)) {
        if (!ReadWater(File,Positions,Indices)) return false;
    } else if (HasWaterChart) FromChart(Map,Positions,Indices);
    if (Indices.IsEmpty()) return true;

    auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_RiverWater.M_RiverWater"));
    if (!Material) return false;
    auto* Mesh=NewObject<UProceduralMeshComponent>(&District,TEXT("RiverSurface"));
    Mesh->SetupAttachment(District.GetRootComponent());
    District.AddInstanceComponent(Mesh);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(false);
    Mesh->RegisterComponent();
    TArray<FVector> Normals;
    Normals.Init(FVector::UpVector,Positions.Num());
    TArray<FVector2D> UV;
    UV.Reserve(Positions.Num());
    for (const FVector& P:Positions) UV.Emplace(P.X*.01,P.Y*.01);
    Mesh->CreateMeshSection_LinearColor(0,Positions,Indices,Normals,UV,{}, {},false);
    Mesh->SetMaterial(0,Material);
    return true;
}
