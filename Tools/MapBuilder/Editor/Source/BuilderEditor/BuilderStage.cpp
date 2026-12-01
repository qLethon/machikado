#include "BuilderController.h"
#include "BuilderVolumeManifest.h"
#include "BuilderBlockTextures.h"
#include "BuilderTunnelGeometry.h"
#include "DistrictMeshIO.h"
#include "DistrictPrepared.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "ImageUtils.h"
#include "MapwarRunner.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonSerializer.h"

bool ReadMapwarDistrictMesh(const TArray<uint8>& bytes,district::Mesh& mesh) {
    if (bytes.Num()<8 || FMemory::Memcmp(bytes.GetData(),"MWZ4",4))
        return district::readMesh(bytes.GetData(),bytes.Num(),mesh);
    uint32 size=0;
    FMemory::Memcpy(&size,bytes.GetData()+4,4);
    if (size<8 || size>512u*1024*1024) return false;
    TArray<uint8> raw;
    raw.SetNumUninitialized(size);
    return FCompression::UncompressMemory(NAME_Zlib,raw.GetData(),size,bytes.GetData()+8,bytes.Num()-8) &&
        district::readMesh(raw.GetData(),size,mesh);
}

namespace {
bool readPoint(const FJsonObject& object,const TCHAR* key,district::Point& point) {
    const TArray<TSharedPtr<FJsonValue>>* values=nullptr;
    if (!object.TryGetArrayField(key,values) || values->Num()!=3) return false;
    float coords[3];
    for (int i=0;i<3;++i) {
        double value=0;
        if (!(*values)[i]->TryGetNumber(value) || !FMath::IsFinite(value) || FMath::Abs(value)>2048) return false;
        coords[i]=float(value);
    }
    point={coords[0],coords[1],coords[2]};
    return true;
}
bool readStageRules(const FJsonObject& manifest,district::Round& game) {
    const TArray<TSharedPtr<FJsonValue>>* items=nullptr;
    if (manifest.HasField(TEXT("hazards"))) {
        if (!manifest.TryGetArrayField(TEXT("hazards"),items)) return false;
        for (const auto& value:*items) {
            const TSharedPtr<FJsonObject>* obj=nullptr;
            district::Hazard hazard{};
            double damage=district::Hazard::lethalDamage;
            if (!value->TryGetObject(obj) || !readPoint(**obj,TEXT("min"),hazard.min) ||
                !readPoint(**obj,TEXT("max"),hazard.max) || hazard.min.x>hazard.max.x ||
                hazard.min.y>hazard.max.y || hazard.min.z>hazard.max.z ||
                ((*obj)->HasField(TEXT("damage")) && !(*obj)->TryGetNumberField(TEXT("damage"),damage)) ||
                !(damage>=1 && damage<=district::Hazard::lethalDamage && damage==std::floor(damage))) return false;
            hazard.damage=int(damage);
            game.hazards.push_back(hazard);
        }
    }
    if (manifest.HasField(TEXT("jump_pads"))) {
        if (!manifest.TryGetArrayField(TEXT("jump_pads"),items)) return false;
        for (const auto& value:*items) {
            const TSharedPtr<FJsonObject>* obj=nullptr;
            district::JumpPad pad{};
            double radius=0;
            if (!value->TryGetObject(obj) || !readPoint(**obj,TEXT("center"),pad.center) ||
                !readPoint(**obj,TEXT("landing"),pad.landing) ||
                !(*obj)->TryGetNumberField(TEXT("radius"),radius) || !(radius>0 && radius<=district::extent)) return false;
            pad.radius=float(radius);
            game.jumpPads.push_back(pad);
        }
    }
    return true;
}
}

bool ABuilderController::InstallStage(const FString& folder,const mapbuilder::TunnelGeometry* tunnels) {
    TArray<uint8> bytes;
    district::Round next;
    district::Mesh mesh;
    FString manifest;
    TSharedPtr<FJsonObject> json;
    if (!FFileHelper::LoadFileToArray(bytes,*(folder/TEXT("district.nav"))) ||
        !next.load(bytes.GetData(),bytes.Num()) ||
        !FFileHelper::LoadFileToArray(bytes,*(folder/TEXT("district.mesh"))) ||
        !ReadMapwarDistrictMesh(bytes,mesh) ||
        !FFileHelper::LoadFileToString(manifest,*(folder/TEXT("district.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(manifest),json) ||
        !json || !readStageRules(*json,next)) return false;
    next.builderStage=true;
    next.mode=district::Mode::Explore;
    next.setLoadout(Game.loadout);
    auto* photo=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_SurveyPhoto.M_SurveyPhoto"));
    if (!photo) return false;

    TSet<int32> enclosure;
    const TSharedPtr<FJsonObject> *stage=nullptr,*materials=nullptr;
    if (json->TryGetObjectField(TEXT("stage"),stage) && (*stage)->TryGetObjectField(TEXT("materials"),materials)) {
        for (const TCHAR* key:{TEXT("wall"),TEXT("ceiling"),TEXT("view"),TEXT("curtain")}) {
            const TSharedPtr<FJsonObject>* object=nullptr;
            FString sheet,suffix;
            int32 id=0;
            if ((*materials)->TryGetObjectField(key,object) && (*object)->TryGetStringField(TEXT("sheet"),sheet) &&
                FPaths::GetBaseFilename(sheet).Split(TEXT("_"),nullptr,&suffix) && LexTryParseString(id,*suffix) &&
                id>=0 && size_t(id)<mesh.batch.size()-district::materialCount) {
                id+=district::materialCount;
                enclosure.Add(id);
            }
        }
    }
    auto firstRoad=district::collisionInput::firstRoadPhotoBatch(mesh);
    const auto linerStart=firstRoad;
    if (tunnels && !tunnels->cuts.empty()) {
        auto& street=mesh.batch.front();
        std::vector<district::Vertex> untagged;
        for (size_t i=0;i+2<street.size();i+=3)
            if (street[i].u!=-2.f) untagged.insert(untagged.end(),street.begin()+i,street.begin()+i+3);
        street=std::move(untagged);
        for (auto& batch:mesh.batch) mapbuilder::cutTriangles(batch,tunnels->cuts);
        for (size_t i=firstRoad;i<mesh.batch.size();++i)
            for (auto v:mesh.batch[i]) { v.u=-2.f; street.push_back(v); }
        TSet<int32> shifted;
        for (int32 b:enclosure) shifted.Add(b>=int32(firstRoad) ? b+int32(tunnels->liners.size()) : b);
        enclosure=MoveTemp(shifted);
        for (const auto& l:tunnels->liners)
            mesh.batch.insert(mesh.batch.begin()+firstRoad++,l.vertices);
    }
    district::PreparedDistrict prepared;
    prepared.build(mesh,next.gridWidth,next.meshFloor,{});
    next.floor=std::move(prepared.floor);
    next.collision=std::move(prepared.collision);
    std::vector<district::BuilderVolume> volumes;
    if (!ReadBuilderVolumes(*json,volumes)) return false;
    for (size_t i=0;i<volumes.size();++i) next.collision.setBuilderVolume(uint32_t(0xff000000+i),volumes[i]);
    auto* actor=GetWorld()->SpawnActor<AActor>();
    auto* root=NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root); root->RegisterComponent();
    TMap<int32,UMaterialInstanceDynamic*> paints;
    TMap<int32,double> linerAspects;
    TArray<TWeakObjectPtr<UProceduralMeshComponent>> panels;
    FString lighting;
    json->TryGetStringField(TEXT("lighting"),lighting);
    for (const auto& chunk:prepared.chunks) {
        if (chunk.batch<district::materialCount) { actor->Destroy(); return false; }
        auto*& paint=paints.FindOrAdd(int32(chunk.batch));
        if (!paint) {
            const bool lined=tunnels && chunk.batch>=linerStart && chunk.batch<firstRoad;
            const int32 source=chunk.batch>=firstRoad ? int32(chunk.batch)-int32(firstRoad-linerStart) : int32(chunk.batch);
            const FString file=lined ? mapbuilder::blockTexturePath(tunnels->liners[chunk.batch-linerStart].texture) :
                folder/TEXT("Facades")/FString::Printf(TEXT("Kannai_%d.jpg"),source-district::materialCount);
            auto* texture=FImageUtils::ImportFileAsTexture2D(file);
            if (!texture) { actor->Destroy(); return false; }
            if (lined && texture->GetSizeY()>0) linerAspects.Add(chunk.batch,double(texture->GetSizeX())/texture->GetSizeY());
            paint=UMaterialInstanceDynamic::Create(photo,actor);
            paint->SetTextureParameterValue(TEXT("Surface"),texture);
            paint->SetScalarParameterValue(TEXT("Roughness"),.78f);
            paint->SetScalarParameterValue(TEXT("DiffuseFill"),lighting==TEXT("outdoor_day") ? 1500.f : 2400.f);
        }
        TArray<FVector> positions,normals;
        TArray<FVector2D> uv,fine;
        TArray<int32> indices;
        for (uint32 i:chunk.vertices) {
            const auto& v=mesh.batch[chunk.batch][i];
            positions.Emplace(v.x*100.,-v.y*100.,v.z*100.);
            normals.Emplace(v.nx,-v.ny,v.nz);
            const auto* aspect=linerAspects.Find(chunk.batch);
            const FVector2D scaled(v.u*1024./(aspect ? *aspect : 1.),v.v*1024.),
                whole(FMath::FloorToDouble(scaled.X),FMath::FloorToDouble(scaled.Y));
            uv.Add(whole/1024.); fine.Add(scaled-whole);
        }
        for (size_t i=0;i<chunk.indices.size();i+=3) {
            const uint32 a=chunk.indices[i],b=chunk.indices[i+1],c=chunk.indices[i+2];
            if (a!=b && b!=c && c!=a) indices.Append({int32(a),int32(b),int32(c)});
        }
        auto* part=NewObject<UProceduralMeshComponent>(actor);
        part->SetupAttachment(root);
        actor->AddInstanceComponent(part);
        part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        part->CreateMeshSection_LinearColor(0,positions,indices,normals,uv,fine,{},{},{},{},false);
        part->SetMaterial(0,paint);
        part->RegisterComponent();
        if (enclosure.Contains(int32(chunk.batch))) panels.Add(part);
    }
    // The cutaway applies to the placement ray only; the actual runner still collides with the room.
    for (int32 batch:enclosure) mesh.batch[batch].clear();
    district::WorldCollision pick;
    pick.build(mesh,firstRoad,{}, {},next.gridWidth);
    UnloadStage();
    DistrictActor=actor;
    BuilderEnclosure=MoveTemp(panels);
    Game=std::move(next);
    StagePick=std::move(pick);
    return true;
}

void ABuilderController::UnloadStage() {
    StopWalkCombat();
    BuilderEnclosure.Reset();
    StagePick={};
    if (DistrictActor) { DistrictActor->Destroy(); DistrictActor=nullptr; }
    if (LocalBody) LocalBody->SetActorHiddenInGame(true);
}
