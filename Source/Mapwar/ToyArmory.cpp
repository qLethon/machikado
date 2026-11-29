#include "ToyArmory.h"
#include "RunnerModel.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"

namespace toyarmory {
namespace {
struct Library {
    Prop props[district::weapons.size()][4];
    TArray<uint8> atlas;
    Library() {
        const TCHAR* names[]={TEXT("spade"),TEXT("machinegun"),TEXT("shotgun"),TEXT("rifle"),
            TEXT("gatling"),TEXT("bazooka"),TEXT("grenade")};
        const TCHAR* suffixes[]={TEXT(""),TEXT("-quick"),TEXT("-custom"),TEXT("-heavy")};
        for (int slot=0;slot<UE_ARRAY_COUNT(names);++slot) for (int variant=0;variant<UE_ARRAY_COUNT(suffixes);++variant) {
            if (!district::weaponVariantAvailable(static_cast<district::Weapon>(slot),static_cast<district::WeaponVariant>(variant))) continue;
            const auto path=FPaths::ProjectContentDir()/TEXT("District/FPS")/FString::Printf(TEXT("toy-%s%s.glb"),names[slot],suffixes[variant]);
            TArray<uint8> bytes;
            runner::Model model;
            if (!FFileHelper::LoadFileToArray(bytes,*path) || !model.load(bytes.GetData(),bytes.Num())) {
                UE_LOG(LogTemp,Error,TEXT("Cannot load toy prop %s"),*path);
                continue;
            }
            if (atlas.IsEmpty()) atlas.Append(model.texture.data(),model.texture.size());
            auto& prop=props[slot][variant];
            auto axes=[](runner::Vec v) { return FVector(v.z,-v.x,v.y); };
            int rotor=-1;
            for (int i=0;i<int(model.bones.size());++i) {
                if (model.bones[i].name=="Pulse") prop.tip=axes(model.bones[i].pivot)*100.;
                if (model.bones[i].name=="Rotor") rotor=i;
            }
            TArray<int32> index;
            index.SetNumUninitialized(model.vertices.size());
            for (size_t i=0;i<model.vertices.size();++i) {
                const auto& v=model.vertices[i];
                auto& part=int(v.joints[0])==rotor ? prop.rotor : prop.body;
                index[i]=part.positions.Add(axes(v.position)*100.);
                part.normals.Add(axes(v.normal));
                part.uv.Emplace(v.uv[0],v.uv[1]);
            }
            for (int i:model.indices) {
                auto& part=int(model.vertices[i].joints[0])==rotor ? prop.rotor : prop.body;
                part.indices.Add(index[i]);
            }
        }
    }
};
const Library& library() { static const Library value; return value; }
}
const Prop& get(district::Weapon weapon,district::WeaponVariant variant) {
    if (int(weapon)<0 || int(weapon)>=int(district::weapons.size())) weapon=district::Weapon::Spade;
    if (!district::weaponVariantAvailable(weapon,variant)) variant=district::WeaponVariant::Starter;
    return library().props[int(weapon)][int(variant)];
}
UTexture2D* enamel() {
    static TWeakObjectPtr<UTexture2D> texture;
    if (!texture.IsValid()) texture=FImageUtils::ImportBufferAsTexture2D(library().atlas);
    return texture.Get();
}
UMaterialInstanceDynamic* paint(UObject* outer) {
    auto* base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_ToyEnamel.M_ToyEnamel"));
    auto* result=UMaterialInstanceDynamic::Create(base,outer);
    if (result) result->SetTextureParameterValue(TEXT("Surface"),enamel());
    return result;
}
void Part::apply(UProceduralMeshComponent* mesh) const {
    if (indices.IsEmpty()) mesh->ClearMeshSection(0);
    else mesh->CreateMeshSection_LinearColor(0,positions,indices,normals,uv,{}, {},false);
}
}
