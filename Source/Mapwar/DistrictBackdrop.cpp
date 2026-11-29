#include "DistrictBackdrop.h"
#include "District.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace {
struct FSurface {
    TArray<FVector> Points;
    TArray<int32> Indices;
    TArray<FVector2D> UV;
    void Quad(FVector A,FVector B,FVector C,FVector D) {
        const int32 I=Points.Num();
        Points.Append({A,B,C,D});
        if (FVector::CrossProduct(B-A,C-A).Z<0) Indices.Append({I,I+1,I+2,I,I+2,I+3});
        else Indices.Append({I,I+2,I+1,I,I+3,I+2});
    }
};

// Coordinates here are UE centimetres. Only continue edges exactly on the
// playable boundary. Riverbanks, bridge openings and pavement inside it stay intact.
void ExtendEdge(FSurface& Out,FVector A,FVector B,double Inner,double Outer) {
    if (FVector::DistSquared2D(A,B)<.01) return;
    for (int Axis=0;Axis<2;++Axis) {
        if (FMath::Abs(FMath::Abs(A[Axis])-Inner)>.2 || FMath::Abs(A[Axis]-B[Axis])>.2) continue;
        FVector C=B,D=A;
        C[Axis]=D[Axis]=FMath::Sign(A[Axis])*Outer;
        Out.Quad(A,B,C,D);
        return;
    }
}

// Sample a narrow strip of the installed street image for the distant ground.
// Averaging the recorded colours avoids stretching road paint across the skyline.
UTexture2D* EdgeColors(UTexture2D* Street) {
    auto* Data=Street ? Street->GetPlatformData() : nullptr;
    if (!Data || Data->PixelFormat!=PF_B8G8R8A8 || Data->Mips.IsEmpty()) return nullptr;
    auto& Mip=Data->Mips[0];
    const int W=Mip.SizeX,H=Mip.SizeY;
    if (W<2 || H<2 || Mip.BulkData.GetBulkDataSize()<int64(W)*H*4) return nullptr;
    const auto* Source=static_cast<const FColor*>(Mip.BulkData.LockReadOnly());
    if (!Source) { Mip.BulkData.Unlock(); return nullptr; }
    constexpr int Samples=256;
    TArray<FColor> Colors;
    Colors.Reserve(4*Samples);
    for (int Side=0;Side<4;++Side) for (int I=0;I<Samples;++I) {
        const float Along=I/float(Samples-1);
        FLinearColor Sum(0,0,0,0);
        for (int J=-2;J<=2;++J) for (int K=0;K<3;++K) {
            const float T=FMath::Clamp(Along+.002f*J,0.f,1.f);
            const float Edge=Side%2 ? 1.f-.001f-.002f*K : .001f+.002f*K;
            const int X=FMath::RoundToInt((Side<2 ? Edge : T)*(W-1));
            const int Y=FMath::RoundToInt((Side<2 ? T : Edge)*(H-1));
            Sum+=FLinearColor(Source[Y*W+X]);
        }
        Colors.Add((Sum/15.f).ToFColorSRGB());
    }
    Mip.BulkData.Unlock();
    const TConstArrayView64<uint8> Pixels(reinterpret_cast<const uint8*>(Colors.GetData()),Colors.Num()*sizeof(FColor));
    auto* Texture=UTexture2D::CreateTransient(Samples,4,PF_B8G8R8A8,NAME_None,Pixels);
    if (Texture) {
        Texture->AddressX=Texture->AddressY=TA_Clamp;
        Texture->Filter=TF_Bilinear;
        Texture->UpdateResource();
    }
    return Texture;
}
}

void AddCityBackdrop(AActor& District,const district::Round& Map,const district::Mesh& Geometry,
                     UMaterialInterface* GroundMaterial,UTexture2D* Street) {
    if (Map.mapKind!=district::MapKind::City && Map.mapKind!=district::MapKind::Pin) return;
    const double Inner=Map.worldExtent()*100.;
    double Outer=Inner;
    for (const auto& V:Geometry.batch[1])
        Outer=FMath::Max(Outer,100.*FMath::Max(FMath::Abs(V.x),FMath::Abs(V.y)));
    if (Outer<=Inner+100.) return;
    FSurface Land,Water;
    const auto& Ground=Geometry.batch[0];
    for (size_t I=0;I<Ground.size();I+=3) {
        const auto& A=Ground[I];
        if (FMath::Abs(A.nz)<.05f) continue;
        // The vast majority of the ground mesh is inside the city.
        const auto OnEdge=[Inner](const district::Vertex& V) {
            return FMath::Max(FMath::Abs(V.x),FMath::Abs(V.y))*100.>=Inner-.2;
        };
        if (!OnEdge(A) && !OnEdge(Ground[I+1])) continue;
        for (int J=0;J<3;++J) {
            const auto& P=Ground[I+J]; const auto& Q=Ground[I+(J+1)%3];
            ExtendEdge(Land,FVector(P.x,-P.y,P.z)*100.,FVector(Q.x,-Q.y,Q.z)*100.,Inner,Outer);
        }
    }
    auto* River=FindObjectFast<UProceduralMeshComponent>(&District,TEXT("RiverSurface"));
    if (const auto* Surface=River ? River->GetProcMeshSection(0) : nullptr) {
        const auto& Id=Surface->ProcIndexBuffer;
        const auto& V=Surface->ProcVertexBuffer;
        for (int I=0;I<Id.Num();I+=3) for (int J=0;J<3;++J)
            ExtendEdge(Water,V[Id[I+J]].Position,V[Id[I+(J+1)%3]].Position,Inner,Outer);
    }
    // Extrusion parallel to each side retains the surveyed river width and the
    // same nearest boundary height used to place the surrounding building footprints.
    for (int X:{-1,1}) for (int Y:{-1,1}) {
        const double Z=Map.floorZ(X*Inner*.01,-Y*Inner*.01)*100.;
        FSurface* Corner=&Land;
        double Level=Z;
        for (const auto& P:Water.Points)
            if (FMath::Abs(P.X-X*Inner)<.2 && FMath::Abs(P.Y-Y*Inner)<.2) { Corner=&Water; Level=P.Z; break; }
        Corner->Quad({X*Inner,Y*Inner,Level},{X*Outer,Y*Inner,Level},{X*Outer,Y*Outer,Level},{X*Inner,Y*Outer,Level});
    }
    auto* Mesh=NewObject<UProceduralMeshComponent>(&District,TEXT("CityBackdrop"));
    Mesh->SetupAttachment(District.GetRootComponent());
    District.AddInstanceComponent(Mesh);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(false);
    for (int Section=0;Section<2;++Section) {
        auto& Surface=Section ? Water : Land;
        if (Surface.Points.IsEmpty()) continue;
        for (int I=0;I<Surface.Points.Num();I+=4) {
            const FVector A=Surface.Points[I],B=Surface.Points[I+1];
            const bool SideX=FMath::Abs(A.X-B.X)<.2 && FMath::Abs(FMath::Abs(A.X)-Inner)<.2;
            int Side=SideX ? int(A.X>0) : 2+int(A.Y>0);
            for (int J=0;J<4;++J) {
                const auto& P=Surface.Points[I+J];
                float T=FMath::Clamp(.5+(SideX ? P.Y : P.X)/(2.*Inner),0.,1.);
                Surface.UV.Emplace(Section ? FVector2D(P.X*.01,P.Y*.01) : FVector2D(T,(Side+.5)/4.));
            }
        }
        TArray<FVector> Normals;
        Normals.Init(FVector::UpVector,Surface.Points.Num());
        Mesh->CreateMeshSection_LinearColor(Section,Surface.Points,Surface.Indices,Normals,Surface.UV,{}, {},false);
        if (Section) Mesh->SetMaterial(Section,River->GetMaterial(0));
        else {
            auto* Material=UMaterialInstanceDynamic::Create(GroundMaterial,&District);
            if (auto* Colors=EdgeColors(Street)) Material->SetTextureParameterValue(TEXT("Surface"),Colors);
            else Material->SetVectorParameterValue(TEXT("Tint"),FLinearColor(.22f,.21f,.18f));
            Mesh->SetMaterial(Section,Material);
        }
    }
    Mesh->RegisterComponent();
}
