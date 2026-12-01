#include "MapBuilder.h"
#include "MapBuilderLayout.h"
#include "MapBuilderSave.h"
#include "BuilderController.h"
#include "BuilderBlockTextures.h"
#include "MapwarRunner.h"
#include "DistrictMeshIO.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "DistrictPrepared.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace mapbuilder::editor {
namespace {
using Event=menufeedback::Event;
using JsonValues=TArray<TSharedPtr<FJsonValue>>;
const FString catalogRoot=TEXT("District");

FString Root(const TCHAR* directory) { return FPaths::ProjectContentDir()/catalogRoot/directory; }
FVector World(Point p) { return {p.x*100.,-p.y*100.,p.z*100.}; }
Point District(FVector v) { return {float(v.X*.01),float(-v.Y*.01),float(v.Z*.01)}; }
bool ReadJson(const FString& path,TSharedPtr<FJsonObject>& out) {
    FString data;
    return FFileHelper::LoadFileToString(data,*path) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(data),out) && out.IsValid();
}
bool ReadNumbers(const JsonValues& a,double* out,int count) {
    if (a.Num()!=count) return false;
    for (int i=0;i<count;++i)
        if (!a[i]->TryGetNumber(out[i]) || !FMath::IsFinite(out[i]) || FMath::Abs(out[i])>2048) return false;
    return true;
}
bool ReadPoint(const FJsonObject& object,const TCHAR* key,Point& point) {
    const JsonValues* array=nullptr;
    double xyz[3];
    if (!object.TryGetArrayField(key,array) || !ReadNumbers(*array,xyz,3)) return false;
    point={float(xyz[0]),float(xyz[1]),float(xyz[2])};
    return true;
}
bool ReadSurfaces(const FJsonObject& config,const TCHAR* key,std::vector<Surface>& out) {
    const JsonValues* entries=nullptr;
    if (!config.TryGetArrayField(key,entries)) return false;
    for (const auto& value:*entries) {
        const TSharedPtr<FJsonObject>* object=nullptr;
        const JsonValues* points=nullptr;
        double z;
        if (!value->TryGetObject(object) || !object->IsValid() ||
            !(*object)->TryGetNumberField(TEXT("z"),z) || !FMath::IsFinite(z) || FMath::Abs(z)>1000 ||
            !(*object)->TryGetArrayField(TEXT("polygon"),points) || points->Num()<3) return false;
        Surface s;
        s.z=float(z);
        for (const auto& point:*points) {
            const JsonValues* pair=nullptr;
            double xy[2];
            if (!point->TryGetArray(pair) || !ReadNumbers(*pair,xy,2)) return false;
            s.polygon.push_back({float(xy[0]),float(xy[1]),s.z});
        }
        out.push_back(std::move(s));
    }
    return !out.empty();
}
void Destroy(TWeakObjectPtr<UProceduralMeshComponent>& weak) {
    if (auto* mesh=weak.Get()) mesh->DestroyComponent();
    weak.Reset();
}
}

void FMapwarBuilder::ReadCatalog() {
    TArray<FString> names;
    IFileManager::Get().FindFiles(names,*(Root(TEXT("Stages"))/TEXT("*")),false,true);
    names.Sort();
    for (const FString& id:names) {
        if (!validDocument({TCHAR_TO_UTF8(*id),Symmetry::Off,{}})) continue;
        TSharedPtr<FJsonObject> json;
        const TSharedPtr<FJsonObject>* settings=nullptr;
        Stage stage;
        const FString folder=Root(TEXT("Stages"))/id;
        FString manifestId,boundary;
        double gridCells=0;
        if (!ReadJson(folder/TEXT("district.json"),json) ||
            !json->TryGetObjectField(TEXT("stage"),settings) || !settings->IsValid() ||
            !(*settings)->TryGetStringField(TEXT("id"),manifestId) || manifestId!=id ||
            !(*settings)->TryGetStringField(TEXT("boundary"),boundary) ||
            !(*settings)->TryGetNumberField(TEXT("grid_cells"),gridCells) ||
            !(gridCells>=1 && gridCells<=2048 && gridCells==std::floor(gridCells)) ||
            !ReadSurfaces(**settings,TEXT("build_surface"),stage.build) ||
            !ReadSurfaces(**settings,TEXT("walkable"),stage.walk) ||
            !FPaths::FileExists(folder/TEXT("selector.png"))) continue;
        stage.hasFall=boundary==TEXT("fall");
        const TSharedPtr<FJsonObject>* materials=nullptr;
        stage.hasRoadOverlay=(*settings)->TryGetObjectField(TEXT("materials"),materials) &&
            materials->IsValid() && (*materials)->HasField(TEXT("road"));
        stage.extent=float(gridCells);
        stage.id=id;
        if (!json->TryGetStringField(TEXT("name"),stage.name)) stage.name=id;
        Stages.Add(MoveTemp(stage));
    }

    TSharedPtr<FJsonObject> json;
    const TSharedPtr<FJsonObject>* catalog=nullptr;
    if (!ReadJson(Root(TEXT("Props"))/TEXT("props.json"),json) ||
        !json->TryGetObjectField(TEXT("props"),catalog) || !catalog->IsValid()) return;
    TSharedPtr<FJsonObject> kit;
    const TSharedPtr<FJsonObject>* containers=nullptr;
    if (ReadJson(Root(TEXT("Props"))/TEXT("desk-kit.json"),kit) &&
        kit->TryGetObjectField(TEXT("props"),containers) && containers->IsValid())
        for (const auto& entry:(*containers)->Values)
            if (FStringView(*entry.Key).StartsWith(TEXT("desk-kit-")) && !(*catalog)->HasField(entry.Key))
                (*catalog)->SetField(entry.Key,entry.Value);
    TSharedPtr<FJsonObject> rails;
    ReadJson(Root(TEXT("Props"))/TEXT("rail-sockets.json"),rails);
    names.Reset();
    for (const auto& entry:(*catalog)->Values) names.Emplace(*entry.Key);
    names.Sort();
    for (const FString& id:names) {
        const TSharedPtr<FJsonObject>* object=nullptr;
        const JsonValues* dimensions=nullptr;
        FString role;
        Prop prop;
        double size[3];
        if (!(*catalog)->TryGetObjectField(id,object) || !object->IsValid() ||
            !(*object)->TryGetStringField(TEXT("role"),role) ||
            !(*object)->TryGetArrayField(TEXT("size_m"),dimensions) ||
            !ReadNumbers(*dimensions,size,3) || size[0]<=0 || size[1]<=0 || size[2]<=0) continue;
        if (role==TEXT("terrain")) prop.role=0;
        else if (role==TEXT("cover")) prop.role=1;
        else if (role==TEXT("building")) prop.role=2;
        else if (role==TEXT("container") && id.StartsWith(TEXT("desk-kit-"))) prop.role=3;
        else continue;
        prop.id=id;
        if (!(*object)->TryGetStringField(TEXT("name"),prop.name)) prop.name=id;
        (*object)->TryGetBoolField(TEXT("catalog_hidden"),prop.catalogHidden);
        prop.size={float(size[0]),float(size[1]),float(size[2])};
        if (!FMath::IsFinite(prop.size.x) || !FMath::IsFinite(prop.size.y) || !FMath::IsFinite(prop.size.z) ||
            prop.size.x<=0 || prop.size.y<=0 || prop.size.z<=0) continue;
        const TSharedPtr<FJsonObject>* rail=nullptr;
        FString railWidth;
        const JsonValues* sockets=nullptr;
        if (rails.IsValid() && rails->TryGetObjectField(id,rail) && rail->IsValid() &&
            (*rail)->TryGetStringField(TEXT("width"),railWidth) &&
            (*rail)->TryGetArrayField(TEXT("sockets"),sockets) && sockets->Num()<=2) {
            prop.railWidth=railWidth==TEXT("narrow") ? 1 : railWidth==TEXT("wide") ? 2 : 0;
            if (prop.railWidth) for (const auto& value:*sockets) {
                const TSharedPtr<FJsonObject>* socket=nullptr;
                RailSocket rs;
                if (value->TryGetObject(socket) && socket->IsValid() &&
                    ReadPoint(**socket,TEXT("position"),rs.pos) && ReadPoint(**socket,TEXT("out"),rs.out) &&
                    ReadPoint(**socket,TEXT("up"),rs.up) &&
                    std::abs(district::dot(rs.out,rs.out)-1.f)<.002f && std::abs(district::dot(rs.up,rs.up)-1.f)<.002f &&
                    std::abs(district::dot(rs.out,rs.up))<.002f)
                    prop.rail.Add(rs);
            }
        }
        Props.Add(MoveTemp(prop));
    }
    if (!names.Contains(TEXT("terrain-block")) && FPaths::FileExists(blockLibraryPath()/TEXT("block.mesh"))) {
        auto& block=Props.AddDefaulted_GetRef();
        block.id=TEXT("terrain-block"); block.name=TEXT("地形ブロック"); block.size={1,1,1};
    }
    BlockDraft.prop=terrainBlock;
    const TCHAR* volumeLabels[]={TEXT("透明壁・箱"),TEXT("透明壁・円柱"),TEXT("即死エリア・箱")};
    for (int i=0;i<3;++i) {
        auto& volume=Props.AddDefaulted_GetRef();
        volume.id=FString(TEXT("volume-"))+UTF8_TO_TCHAR(district::volumeNames[i]);
        volume.name=volumeLabels[i];
        volume.size=district::baseVolumeSize(district::VolumeKind(i+1));
    }
    ReadBlockLibrary();
    Props.Sort([](const Prop& a,const Prop& b) {
        const float da=FMath::Max3(a.size.x,a.size.y,a.size.z),db=FMath::Max3(b.size.x,b.size.y,b.size.z);
        return da==db ? a.id.Compare(b.id,ESearchCase::CaseSensitive)<0 : da<db;
    });
    for (int i=0;i<Props.Num();++i) PropIndex.Add(Props[i].id,i);
}
void FMapwarBuilder::ReadBlockLibrary() {
    auto read=[&](const TCHAR* file,TArray<BlockCategory>& groups,int maxGroups) {
    FString data;
    JsonValues root;
    if (!FFileHelper::LoadFileToString(data,*(blockLibraryPath()/file)) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(data),root)) return;
    for (const auto& value:root) {
        const TSharedPtr<FJsonObject>* group=nullptr;
        const JsonValues* textures=nullptr;
        BlockCategory category;
        if (!value->TryGetObject(group) || !group->IsValid() ||
            !(*group)->TryGetStringField(TEXT("name"),category.name) ||
            !(*group)->TryGetArrayField(TEXT("textures"),textures)) continue;
        for (const auto& entry:*textures) {
            const TSharedPtr<FJsonObject>* object=nullptr;
            BlockTexture texture;
            if (entry->TryGetObject(object) && object->IsValid() &&
                (*object)->TryGetStringField(TEXT("id"),texture.id) && (*object)->TryGetStringField(TEXT("name"),texture.name) &&
                validBlockTexture(TCHAR_TO_UTF8(*texture.id))) category.textures.Add(MoveTemp(texture));
            if (category.textures.Num()==6) break;
        }
        if (!category.textures.IsEmpty()) groups.Add(MoveTemp(category));
        if (groups.Num()==maxGroups) break;
    }
    };
    read(TEXT("materials.json"),BlockCategories,6);
    read(TEXT("tunnel-materials.json"),TunnelCategories,3);
}
int FMapwarBuilder::BlockCategoryCount() const {
    return BlockCategories.Num()+int(TunnelTextureDialog && TunnelCategories.IsValidIndex(TunnelSurfaceIndex));
}
const FMapwarBuilder::BlockCategory& FMapwarBuilder::BlockCategoryAt(int i) const {
    if (TunnelTextureDialog && TunnelCategories.IsValidIndex(TunnelSurfaceIndex)) {
        if (!i) return TunnelCategories[TunnelSurfaceIndex];
        --i;
    }
    return BlockCategories[i];
}
void FMapwarBuilder::FocusBlockTexture() {
    BlockTextureFocus=0; BlockCategoryIndex=0;
    const FString key=UTF8_TO_TCHAR(BlockDialogTexture.c_str());
    for (int i=0;i<BlockCategoryCount();++i) {
        const auto& options=BlockCategoryAt(i).textures;
        for (int j=0;j<options.Num();++j) if (options[j].id==key) {
            BlockCategoryIndex=i; BlockTextureFocus=j; return;
        }
    }
}
UTexture2D* FMapwarBuilder::BlockImage(const std::string& id) const {
    const FString key=UTF8_TO_TCHAR(id.c_str());
    if (const auto* found=BlockImages.Find(key)) return found->Get();
    const auto path=blockTexturePath(id);
    if (path.IsEmpty() || !FPaths::FileExists(path)) return nullptr;
    auto* texture=FImageUtils::ImportFileAsTexture2D(path);
    if (texture) BlockImages.Add(key,TStrongObjectPtr<UTexture2D>(texture));
    return texture;
}
UMaterialInterface* FMapwarBuilder::BlockPaint(const std::string& id) {
    const FString key=UTF8_TO_TCHAR(id.c_str());
    if (const auto* found=BlockPaints.Find(key)) return found->Get();
    auto* image=BlockImage(id);
    if (!image) return nullptr;
    auto* mat=UMaterialInstanceDynamic::Create(Photo.Get(),GetTransientPackage());
    if (!mat) return nullptr;
    mat->SetTextureParameterValue(TEXT("Surface"),image);
    mat->SetScalarParameterValue(TEXT("DiffuseFill"),1500.f);
    mat->SetScalarParameterValue(TEXT("Roughness"),.88f);
    BlockPaints.Add(key,TStrongObjectPtr<UMaterialInterface>(mat));
    return mat;
}
void FMapwarBuilder::ListSaves() {
    Saves.Reset();
    IFileManager::Get().FindFiles(Saves,*(FPaths::ProjectSavedDir()/TEXT("MapBuilder")/TEXT("*.json")),true,false);
    for (auto& name:Saves) name=FPaths::GetBaseFilename(name);
    Saves.RemoveAll([](const FString& name){return !validSaveName(name);});
    Saves.Sort();
}
void FMapwarBuilder::Open(ABuilderController& pc) {
    ReadCatalog();
    LoadThumbs();
    Tell(pc,Stages.IsEmpty() ? Event::Rejected : Event::Select,Stages.IsEmpty() ? Status::DataError : Status::None);
}
void FMapwarBuilder::Close(ABuilderController& pc) {
    CloseSave(pc);
    for (auto& entry:Rendered) Destroy(entry.Value.mesh);
    Rendered.Reset();
    for (auto& ghost:GhostMesh) Destroy(ghost.mesh);
}
void FMapwarBuilder::EndSession(ABuilderController& pc) {
    if (EditingStage!=INDEX_NONE) {
        Close(pc);
        pc.UnloadStage();
        Pads.Reset();
        Carved={};
        EditingStage=INDEX_NONE;
        Dirty=false; Screen=Page::Stages; Modal=Dialog::None;
        ResetTool(); Selected=0;
        pc.Game.screen=district::Screen::Start;
        pc.SwitchInput();
        LoadThumbs();
        Tell(pc,Event::Back);
        return;
    }
    Close(pc);
    PendingExit=true;
}
bool FMapwarBuilder::Start(ABuilderController& pc,int index,Document doc,const FString& name) {
    if (!Stages.IsValidIndex(index) || !validDocument(doc)) return false;
    const auto& stage=Stages[index];
    if (doc.stage!=TCHAR_TO_UTF8(*stage.id)) return false;
    Photo.Reset(LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_SurveyPhoto.M_SurveyPhoto")));
    GhostMaterial.Reset(LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_DistrictBoundary.M_DistrictBoundary")));
    if (!Photo.Get() || !GhostMaterial.Get()) return false;
    for (const auto& entry:doc.items) {
        const auto& item=entry.second;
        if (!FitsWorld(stage.extent,item)) return false;
        if (item.kind==Kind::Prop) {
            auto* prop=FindProp(item.prop);
            if (!prop || !PrepareProp(*prop)) return false;
        }
    }
    const FString oldError=pc.LoadError;
    auto carve=makeDocumentTunnels(doc);
    if (!pc.InstallStage(Root(TEXT("Stages"))/stage.id,&carve)) {
        pc.LoadError=oldError;
        return false;
    }
    EditingStage=index;
    Carved=std::move(carve);
    Screen=Page::Editing;
    Cursor=true;
    SaveName=name;
    Dirty=false;
    Map.reset(std::move(doc));
    const float limit=pc.Game.worldExtent();
    if (stage.hasFall) pc.Game.hazards.push_back({{-limit,-limit,-1001.f},{limit,limit,-900.f},district::Hazard::lethalDamage});
    // Find the initial safe position before loading objects, so that an
    // obstructed authored spawn can still fall back to the original start.
    pc.Game.start(0,0);
    pc.Game.yaw=0; pc.Game.pitch=-.30f;
    for (const auto& entry:Map.doc.items) ApplyObject(pc,nullptr,&entry.second);
    TrySpawn(pc);
    WalkSpawnPending=false;
    ResetTool();
    FrameOrbit(); RefreshPalette();
    pc.SwitchInput();
    if (Cursor) UpdateOrbit(pc); else pc.UpdateCamera(0);
    Tell(pc,Event::Applied);
    return true;
}
void FMapwarBuilder::FrameOrbit() {
    if (const auto* item=SelectedItem()) {
        if (propVolume(item->prop)!=district::VolumeKind::None) {
            const auto v=itemVolume(*item);
            const float limit=Stages[EditingStage].extent;
            Orbit.frame({v.pos.x,v.pos.y,v.pos.z+std::min(v.size.z*.5f,limit*.25f)},
                std::min(std::max({v.size.x,v.size.y,v.size.z,3.f}),limit)*1.35f);
            return;
        }
        const auto* prop=item->kind==Kind::Prop ? FindProp(item->prop) : nullptr;
        const Point scalar=localScale(*item);
        const float height=prop ? prop->size.z*scalar.z : .7f;
        const float span=prop ? std::max({prop->size.x*scalar.x,prop->size.y*scalar.y,height}) : 2.f;
        Orbit.frame({item->pos.x,item->pos.y,item->pos.z+.5f*height},span*1.35f);
        return;
    }
    const auto& surfaces=Stages[EditingStage].build;
    Point lo=surfaces[0].polygon[0],hi=lo;
    for (const auto& surface:surfaces) for (Point p:surface.polygon) {
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }
    Orbit.frame({(lo.x+hi.x)*.5f,(lo.y+hi.y)*.5f,(lo.z+hi.z)*.5f},
                std::max({hi.x-lo.x,hi.y-lo.y,hi.z-lo.z,4.f}));
}
void FMapwarBuilder::UpdateOrbit(ABuilderController& pc) const {
    if (!pc.DistrictCamera) return;
    const FVector eye=World(Orbit.eye());
    pc.DistrictCamera->GetCameraComponent()->SetFieldOfView(90.f);
    pc.DistrictCamera->SetActorLocationAndRotation(eye,(World(Orbit.pivot)-eye).Rotation());
    if (pc.LocalBody) pc.LocalBody->SetActorHiddenInGame(true);
    for (auto& part:pc.BuilderEnclosure) if (part.IsValid()) part->SetVisibility(false);
}
FMapwarBuilder::Prop* FMapwarBuilder::FindProp(const std::string& id) {
    const int32* i=PropIndex.Find(UTF8_TO_TCHAR(id.c_str()));
    return i ? &Props[*i] : nullptr;
}
const FMapwarBuilder::Prop* FMapwarBuilder::FindProp(const std::string& id) const {
    const int32* i=PropIndex.Find(UTF8_TO_TCHAR(id.c_str()));
    return i ? &Props[*i] : nullptr;
}
bool FMapwarBuilder::PrepareProp(Prop& prop) {
    if (propVolume(TCHAR_TO_UTF8(*prop.id))!=district::VolumeKind::None) return true;
    if (prop.geometry) return true;
    district::Mesh mesh;
    TArray<uint8> bytes;
    const FString folder=Root(TEXT("Props"))/prop.id;
    const bool block=prop.id==TEXT("terrain-block");
    const FString meshPath=block ? blockLibraryPath()/TEXT("block.mesh") : folder/TEXT("prop.mesh");
    if (!FFileHelper::LoadFileToArray(bytes,*meshPath) ||
        !ReadMapwarDistrictMesh(bytes,mesh)) return false;
    auto geometry=MakeUnique<AssetGeometry>();
    std::vector<district::DrawChunk> chunks;
    for (uint32_t batch=district::materialCount;batch<mesh.batch.size();++batch) {
        const auto& vertices=mesh.batch[batch];
        if (vertices.empty()) continue;
        for (const auto& v:vertices)
            if (!std::isfinite(v.x+v.y+v.z+v.nx+v.ny+v.nz+v.u+v.v)) return false;
        auto* texture=block ? BlockImage(defaultBlockTexture) : FImageUtils::ImportFileAsTexture2D(folder/TEXT("Facades")/
            FString::Printf(TEXT("Kannai_%d.jpg"),int(batch)-district::materialCount));
        if (!texture) return false;
        auto* paint=UMaterialInstanceDynamic::Create(Photo.Get(),GetTransientPackage());
        if (!paint) return false;
        paint->SetTextureParameterValue(TEXT("Surface"),texture);
        paint->SetScalarParameterValue(TEXT("DiffuseFill"),1500.f);
        paint->SetScalarParameterValue(TEXT("Roughness"),.78f);
        TStrongObjectPtr<UMaterialInterface> keepPaint(paint);
        std::vector<uint32_t> starts;
        starts.reserve(vertices.size()/3);
        for (uint32_t t=0;t<vertices.size();t+=3) {
            starts.push_back(t);
            const auto &a=vertices[t],&b=vertices[t+1],&c=vertices[t+2];
            geometry->faces.push_back({{a.x,a.y,a.z},{b.x,b.y,b.z},{c.x,c.y,c.z}});
        }
        chunks.clear();
        district::PreparedDistrict::split(vertices,batch,false,false,starts,0,starts.size(),chunks);
        for (const auto& chunk:chunks) {
            auto& section=geometry->sections.AddDefaulted_GetRef();
            section.paint.Reset(paint);
            for (const auto j:chunk.vertices) {
                const auto& v=vertices[j];
                section.positions.Add(World({v.x,v.y,v.z}));
                section.normals.Emplace(v.nx,-v.ny,v.nz);
                const FVector2D uv(v.u*1024.,v.v*1024.);
                const FVector2D coarse(FMath::FloorToDouble(uv.X),FMath::FloorToDouble(uv.Y));
                section.uv.Add(coarse/1024.);
                section.fineUV.Add(uv-coarse);
            }
            for (size_t i=0;i<chunk.indices.size();i+=3) {
                const uint32_t a=chunk.indices[i],b=chunk.indices[i+1],c=chunk.indices[i+2];
                if (a!=b && b!=c && c!=a) section.indices.Append({int32(a),int32(b),int32(c)});
            }
        }
    }
    if (geometry->faces.empty()) return false;
    prop.geometry=MoveTemp(geometry);
    return true;
}
void FMapwarBuilder::UpdateModel(ABuilderController& pc,RenderProp& state,const Item* item,bool ghost) {
    auto* component=state.mesh.Get();
    if (!item || item->kind!=Kind::Prop) {
        if (ghost && component) component->SetVisibility(false);
        else Destroy(state.mesh);
        return;
    }
    const auto* prop=FindProp(item->prop);
    if (!prop || !prop->geometry || !pc.DistrictActor) return;
    const bool block=isBlock(*item);
    const Point scalar=localScale(*item);
    const auto& last=state.dims;
    if (!component || state.prop!=prop->id || (block && (state.texture!=item->texture ||
        last.x!=scalar.x || last.y!=scalar.y || last.z!=scalar.z))) {
        Destroy(state.mesh);
        component=NewObject<UProceduralMeshComponent>(pc.DistrictActor.Get());
        component->SetupAttachment(pc.DistrictActor->GetRootComponent());
        component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        component->SetCastShadow(!ghost);
        pc.DistrictActor->AddInstanceComponent(component);
        TArray<FLinearColor> colors;
        for (int i=0;i<prop->geometry->sections.Num();++i) {
            const auto& section=prop->geometry->sections[i];
            if (ghost) colors.Init(FLinearColor(.003f,.013f,.010f,.16f),section.positions.Num());
            auto* surface=block ? BlockPaint(item->texture) : nullptr;
            if (block && !surface) surface=BlockPaint(defaultBlockTexture);
            TArray<FVector2D> uv,fine;
            const bool tiled=block;
            if (tiled) {
                uv=section.uv; fine=section.fineUV;
                const auto* image=BlockImage(item->texture);
                const double aspect=image && image->GetSizeY()>0 ?
                    double(image->GetSizeX())/image->GetSizeY() : 1.;
                for (int j=0;j<uv.Num();++j) {
                    const auto normal=section.normals[j];
                    const auto repeatU=(std::abs(normal.X)>.5 ? scalar.y : scalar.x)*.5/aspect;
                    const auto repeatV=(std::abs(normal.Z)>.5 ? scalar.y : scalar.z)*.5;
                    const FVector2D scaled=(uv[j]*1024.+fine[j])*FVector2D(repeatU,repeatV);
                    const FVector2D coarse(FMath::FloorToDouble(scaled.X),FMath::FloorToDouble(scaled.Y));
                    uv[j]=coarse/1024.; fine[j]=scaled-coarse;
                }
            }
            component->CreateMeshSection_LinearColor(i,section.positions,section.indices,section.normals,
                tiled ? uv : section.uv,tiled ? fine : section.fineUV,{},{},colors,{},false,false);
            component->SetMaterial(i,surface ? surface : ghost ? GhostMaterial.Get() : section.paint.Get());
        }
        component->RegisterComponent();
        state={component,prop->id,scalar,item->texture};
    }
    const FTransform transform(FRotator(0,-FMath::RadiansToDegrees(item->yaw),0),
        World(item->pos),FVector(scalar.x,item->reflected ? -scalar.y : scalar.y,scalar.z));
    component->SetRelativeTransform(transform);
    component->SetVisibility(true);
}
void FMapwarBuilder::SyncGhosts(ABuilderController& pc) {
    UpdateModel(pc,GhostMesh[0],Ghost.item.IsSet() ? &Ghost.item.GetValue() : nullptr,true);
    UpdateModel(pc,GhostMesh[1],Ghost.mate.IsSet() ? &Ghost.mate.GetValue() : nullptr,true);
}
void FMapwarBuilder::SyncPad(ABuilderController& pc,Id id,const Item* after) {
    auto& pads=pc.Game.jumpPads;
    const int link=Pads.IndexOfByPredicate([&](const PadLink& entry){return entry.id==id;});
    if (link!=INDEX_NONE) {
        const int slot=Pads[link].slot;
        if (after) pads[slot]={after->pos,after->landing,padRadius};
        else {
            const int tail=int(pads.size())-1;
            if (slot!=tail) {
                pads[slot]=pads.back();
                for (auto& entry:Pads) if (entry.slot==tail) {entry.slot=slot;break;}
            }
            pads.pop_back();
            Pads.RemoveAtSwap(link);
        }
    } else if (after) {
        Pads.Add({id,int32(pads.size())});
        pads.push_back({after->pos,after->landing,padRadius});
    }
}
void FMapwarBuilder::ApplyObject(ABuilderController& pc,const Item* before,const Item* after) {
    auto spawn=[](const Item* item) {return item && (item->kind==Kind::Red || item->kind==Kind::Blue);};
    WalkSpawnPending|=spawn(before) || spawn(after);
    const Id id=after ? after->id : before->id;
    if (before && propVolume(before->prop)!=district::VolumeKind::None) pc.Game.collision.setBuilderVolume(id);
    if (after && propVolume(after->prop)!=district::VolumeKind::None) {
        pc.Game.collision.setBuilderVolume(id,itemVolume(*after));
        if (auto* slot=Rendered.Find(id)) UpdateModel(pc,*slot,nullptr,false);
        Rendered.Remove(id);
    } else if (after && after->kind==Kind::Prop) {
        if (after->hollow || !Carved.cuts.empty()) ApplyCarvedProp(pc,*after);
        else {
            const auto* prop=FindProp(after->prop);
            pc.Game.collision.setEditorObject(id,transformedFaces(prop->geometry->faces,*after));
            UpdateModel(pc,Rendered.FindOrAdd(id),after,false);
        }
    } else if (before && before->kind==Kind::Prop) {
        pc.Game.collision.setEditorObject(id,{});
        if (auto* slot=Rendered.Find(id)) UpdateModel(pc,*slot,nullptr,false);
        Rendered.Remove(id);
    }
    if ((before && before->kind==Kind::Pad) || (after && after->kind==Kind::Pad))
        SyncPad(pc,id,after && after->kind==Kind::Pad ? after : nullptr);
}
void FMapwarBuilder::ApplyEdit(ABuilderController& pc,const Edit* edit,bool forward) {
    if (!edit) return;
    Dirty=true;
    const bool roomChanged=!Map.doc.tunnels.empty() && std::any_of(edit->items.begin(),edit->items.end(),[](const auto& change) {
        return (change.before && change.before->hollow) || (change.after && change.after->hollow);
    });
    if (edit->tunnel || roomChanged) {
        UpdateCarvedScene(pc);
        if (!Map.doc.tunnels.contains(SelectedTunnel)) { SelectedTunnel=0; SelectedNode=INDEX_NONE; }
        else if (SelectedNode>=int(Map.doc.tunnels.at(SelectedTunnel).path.size())) SelectedNode=INDEX_NONE;
    }
    if (!edit->tunnel && !roomChanged) for (const auto& change:edit->items) {
        const auto& before=forward ? change.before : change.after;
        const auto& after=forward ? change.after : change.before;
        ApplyObject(pc,before ? &*before : nullptr, after ? &*after : nullptr);
    }
    if (!SelectedItem()) Selected=0;
    Tell(pc,Event::Applied);
}
const Item* FMapwarBuilder::SelectedItem() const {
    const auto item=Map.doc.items.find(Selected);
    return item==Map.doc.items.end() ? nullptr : &item->second;
}
void FMapwarBuilder::EditSelection(ABuilderController& pc,const TOptional<Item>& changed,const TOptional<Item>& changedMate) {
    const auto* current=SelectedItem();
    if (!current) return;
    Edit edit{{},Map.doc.symmetry,Map.doc.symmetry};
    edit.items.push_back({*current,changed.IsSet() ? std::optional<Item>(*changed) : std::nullopt});
    if (current->mate) {
        const auto oldMate=Map.doc.items.find(current->mate);
        if (oldMate==Map.doc.items.end()) return;
        edit.items.push_back({oldMate->second,changedMate.IsSet() ? std::optional<Item>(*changedMate) : std::nullopt});
    }
    ApplyEdit(pc,Map.commit(std::move(edit)),true);
}
void FMapwarBuilder::ResetTool() {
    Active=Tool::Pick;
    PadStart.Reset();
    PickingOrigin=false;
    OriginGhost.Reset();
    AirZ.Reset();
    TunnelGhost.Reset();
    TunnelHitNormal.Reset(); ReattachingTunnelPortal=false;
    SelectedTunnel=0; SelectedNode=INDEX_NONE; AxisMove.Reset(); DraftTunnel.path.clear();
    Ghost={};
    Replacing=Duplicating=false;
    DuplicateReflected=false;
    PaletteAsset=INDEX_NONE;
    Yaw=0;
    SizeScale=1.f;
}
void FMapwarBuilder::ChangeSymmetry(ABuilderController& pc,Symmetry mode) {
    if (mode!=Map.doc.symmetry) ApplyEdit(pc,Map.commit({{},Map.doc.symmetry,mode}),true);
}
void FMapwarBuilder::Rotate(ABuilderController& pc,float angle) {
    if (Active==Tool::Landing) return;
    if (Active!=Tool::Pick) {
        Yaw=std::remainder(Yaw+angle,2*district::pi);
        Tell(pc,Event::Select);
        return;
    }
    if (const auto* prev=SelectedItem()) {
        Item item=*prev;
        item.yaw=std::remainder(prev->yaw+angle,2*district::pi);
        const TOptional<Item> mate=item.mate ? TOptional<Item>(mirrorItem(item,item.pairMode)) : TOptional<Item>();
        if (!FitsWorld(pc.Game.worldExtent(),item) || (mate && !FitsWorld(pc.Game.worldExtent(),*mate))) {
            Tell(pc,Event::Rejected,Status::NoSurface); return;
        }
        EditSelection(pc,item,mate);
    }
}
bool FMapwarBuilder::Resize(ABuilderController& pc,int steps) {
    auto scaled=[&](float before,std::string_view id) {
        const float value=propVolume(id)!=district::VolumeKind::None ?
            float(std::clamp(double(before)*std::pow(1.1,double(steps)),double(minPropScale),double(district::maxVolumeScale))) :
            FMath::Clamp(before*std::pow(1.1f,float(steps)),minPropScale,maxPropScale);
        return FMath::IsNearlyEqual(value,1.f,.00001f) ? 1.f : value;
    };
    const auto* chosen=SelectedItem();
    if (Active==Tool::Prop || (Active==Tool::Grab && chosen && chosen->kind==Kind::Prop)) {
        const auto next=Active==Tool::Grab ? scaled(SizeScale,chosen->prop) :
            Props.IsValidIndex(PaletteAsset) ? scaled(SizeScale,TCHAR_TO_UTF8(*Props[PaletteAsset].id)) : SizeScale;
        if (isBlock(BlockDraft) && ((Active==Tool::Grab && isBlock(*chosen)) ||
                (Props.IsValidIndex(PaletteAsset) && Props[PaletteAsset].id==TEXT("terrain-block")))) {
            auto box=BlockDraft;
            box.scale=next;
            if (!validBox(box)) return true;
        }
        if (next!=SizeScale) { SizeScale=next; Tell(pc,Event::Select); }
        return true;
    }
    if (Active!=Tool::Pick || Replacing || !chosen || chosen->kind!=Kind::Prop) return false;
    Item item=*chosen;
    item.scale=scaled(item.scale,item.prop);
    if (item.scale==chosen->scale) return true;
    const TOptional<Item> pair=item.mate ? TOptional<Item>(mirrorItem(item,item.pairMode)) : TOptional<Item>();
    const float extent=pc.Game.worldExtent();
    if (FitsWorld(extent,item) && (!pair.IsSet() || FitsWorld(extent,*pair))) EditSelection(pc,item,pair);
    else Tell(pc,Event::Rejected,Status::NoSurface);
    return true;
}
TOptional<FMapwarBuilder::WorldRay> FMapwarBuilder::MakeRay(ABuilderController& pc) const {
    int32 w=0,h=0;
    pc.GetViewportSize(w,h);
    float x=.5f*w,y=.5f*h;
    if (Cursor && !pc.GetMousePosition(x,y)) return {};
    FVector from,direction;
    if (!pc.DeprojectScreenPositionToWorld(x,y,from,direction)) return {};
    const double reach=std::max(double(pc.Game.worldExtent())*300.,double(Orbit.distance)*200.);
    return WorldRay{District(from),District(from+direction*reach)};
}
bool FMapwarBuilder::FitsWorld(float extent,const Item& item) const {
    float ex=.1f,ey=.1f,ez=0;
    if (item.kind==Kind::Prop) {
        const auto* prop=FindProp(item.prop);
        if (!prop) return false;
        if (propVolume(item.prop)!=district::VolumeKind::None)
            return std::abs(item.pos.x)<extent && std::abs(item.pos.y)<extent && district::validVolume(itemVolume(item));
        // The anchor still has to be in the stage. Decoration can overhang.
        ex=ey=0.f;
        if (isBlock(item) && !validBox(item)) return false;
        ez=prop->size.z*localScale(item).z;
    }
    auto inside=[&](Point p,float dx,float dy,float dz) {
        return std::abs(p.x)+dx<extent && std::abs(p.y)+dy<extent &&
            p.z>=-900 && p.z+dz<=1000;
    };
    return inside(item.pos,ex,ey,ez) && (item.kind!=Kind::Pad || inside(item.landing,.05f,.05f,0));
}
bool FMapwarBuilder::OnRoadDeck(Point p) const {
    const auto& stage=Stages[EditingStage];
    if (!stage.hasRoadOverlay) return false;
    // The model towns paint their road mesh 0.02 m above the walkway to
    // avoid z-fighting. Treat it as the same deck, not an actual step.
    return std::any_of(stage.walk.begin(),stage.walk.end(),[&](const Surface& s) {
        return p.z>=s.z-.002f && p.z<=s.z+.025f && s.contains({p.x,p.y,s.z});
    });
}
bool FMapwarBuilder::IsSupported(const ABuilderController& pc,const Hit& hit,bool forProp) const {
    // StagePick sees the actual diorama and placed meshes. Decorations do
    // not require an authored gameplay/build polygon or a safe floor.
    if (forProp) return hit.normal.z>.05f;
    const auto& stage=Stages[EditingStage];
    if (!permitted(hit,stage.walk) && (hit.owner || hit.normal.z<.999f || !OnRoadDeck(hit.pos))) return false;
    if (pc.Game.inFallVolume(hit.pos.x,hit.pos.y,hit.pos.z,hit.pos.z+district::standingHeight)) return false;
    return std::none_of(pc.Game.hazards.begin(),pc.Game.hazards.end(),[&](const district::Hazard& box) {
            const Point p=hit.pos;
            return p.x>=box.min.x && p.x<=box.max.x && p.y>=box.min.y && p.y<=box.max.y &&
                p.z>=box.min.z && p.z<=box.max.z;
        });
}
mapbuilder::Document FMapwarBuilder::ExportDocument(const ABuilderController& pc) const {
    auto doc=Map.doc;
    if (std::any_of(doc.items.begin(),doc.items.end(),[](const auto& entry){return entry.second.kind==Kind::Antenna;}))
        return doc;
    const Point c=pc.Game.chartCenter();
    const auto hit=cast(pc.Game,{c.x,c.y,500.f},{c.x,c.y,-500.f},0,0,&pc.StagePick,false);
    Item antenna;
    antenna.id=Map.nextId;
    antenna.kind=Kind::Antenna;
    antenna.pos={c.x,c.y,hit ? hit->pos.z : pc.Game.floorZ(c.x,c.y)};
    antenna.surfaceZ=antenna.pos.z;
    doc.items.emplace(antenna.id,antenna);
    return doc;
}
bool FMapwarBuilder::FindContact(const ABuilderController& pc,Point pos,Id ignore,Id mate,bool forProp) const {
    const auto hit=cast(pc.Game,{pos.x,pos.y,pos.z+.04f},{pos.x,pos.y,pos.z-.04f},ignore,mate,&pc.StagePick,false);
    return hit && (std::abs(hit->pos.z-pos.z)<.006f ||
        (!hit->owner && hit->normal.z>.999f && OnRoadDeck(hit->pos) && OnRoadDeck(pos))) &&
        IsSupported(pc,*hit,forProp);
}
bool FMapwarBuilder::SnapRail(const ABuilderController& pc,const WorldRay& ray,const std::optional<Hit>& hit,
                             Id ignore,Id mate,Item& item,Point& joint) const {
    using district::difference;
    using district::dot;
    const auto* moving=FindProp(item.prop);
    if (!moving || moving->rail.IsEmpty() || pc.IsInputKeyDown(EKeys::LeftAlt) || pc.IsInputKeyDown(EKeys::RightAlt))
        return false;
    const auto delta=difference(ray.to,ray.from);
    const float length=std::sqrt(dot(delta,delta));
    if (length<=0.f) return false;
    const auto rayDirection=district::along({},delta,1.f/length);
    struct Endpoint { Id id; RailSocket socket; };
    TArray<Endpoint,TInlineAllocator<32>> nearby;
    TArray<Endpoint,TInlineAllocator<64>> world;
    for (const auto& [id,placed]:Map.doc.items) {
        if (id==ignore || id==mate || placed.kind!=Kind::Prop) continue;
        const auto* prop=FindProp(placed.prop);
        if (!prop || prop->railWidth!=moving->railWidth || !FMath::IsNearlyEqual(placed.scale,item.scale,.0001f)) continue;
        for (const auto& local:prop->rail) {
            const auto socket=worldRailSocket(placed,local);
            world.Add({id,socket});
            const auto offset=difference(socket.pos,ray.from);
            const float depth=dot(offset,rayDirection);
            if (depth<=0.f || depth>length) continue;
            // An endpoint slightly under its own running surface remains pickable.
            if (hit && depth>hit->fraction*length+.85f && hit->owner!=id) continue;
            const auto miss=difference(offset,district::along({},rayDirection,depth));
            const float radius=FMath::Clamp(depth*.013f,.42f,2.5f);
            if (dot(miss,miss)<=radius*radius) nearby.Add({id,socket});
        }
    }
    const float extent=pc.Game.worldExtent();
    auto open=[&](const Endpoint& a) {
        return !world.ContainsByPredicate([&](const Endpoint& b) {
            return a.id!=b.id && railJoined(a.socket,b.socket);
        });
    };
    float best=std::numeric_limits<float>::infinity();
    std::optional<Item> winner;
    for (const auto& target:nearby) {
        if (!open(target)) continue;
        const auto offset=difference(target.socket.pos,ray.from);
        const float depth=dot(offset,rayDirection);
        const auto miss=difference(offset,district::along({},rayDirection,depth));
        for (const auto& source:moving->rail) {
            auto aligned=alignRail(item,source,target.socket);
            if (!aligned || !FitsWorld(extent,*aligned)) continue;
            // Keep the player's selected rotation when either end could attach.
            const float rotation=std::abs(std::remainder(aligned->yaw-item.yaw,2*district::pi));
            const float score=dot(miss,miss)/(depth*depth)+rotation*.00002f;
            if (score>=best) continue;
            if (item.pairMode!=Symmetry::Off) {
                const auto mirrored=mirrorItem(*aligned,item.pairMode);
                if (std::hypot(mirrored.pos.x-aligned->pos.x,mirrored.pos.y-aligned->pos.y)>.02f) {
                    if (!FitsWorld(extent,mirrored)) continue;
                    const auto mirrorSocket=worldRailSocket(mirrored,source);
                    if (!world.ContainsByPredicate([&](const Endpoint& e) {
                            const auto separation=difference(e.socket.pos,target.socket.pos);
                            return dot(separation,separation)>.03f*.03f && railJoined(mirrorSocket,e.socket) && open(e);
                        })) continue;
                } else if (item.mate) continue;
            }
            best=score; winner=std::move(aligned); joint=target.socket.pos;
        }
    }
    if (!winner) return false;
    item=std::move(*winner);
    return true;
}
void FMapwarBuilder::PreviewAt(ABuilderController& pc,const TOptional<WorldRay>& ray) {
    Ghost={};
    OriginGhost.Reset();
    if (PickingOrigin) {
        if (ray) {
            const auto hit=cast(pc.Game,ray->from,ray->to,0,0,&pc.StagePick,false);
            if (hit && hit->normal.z>.1f && validSymmetryOrigin(hit->pos)) OriginGhost=hit->pos;
        }
        return;
    }
    const Item* current=Active==Tool::Grab ? SelectedItem() : nullptr;
    if (!ray) return;
    auto hit=cast(pc.Game,ray->from,ray->to,current ? current->id : 0,current ? current->mate : 0,
        &pc.StagePick,Active==Tool::Pick && ShowVolumes);
    const bool movingBox=(current && isBlock(*current)) || (Active==Tool::Prop &&
        Props.IsValidIndex(PaletteAsset) && Props[PaletteAsset].id==TEXT("terrain-block"));
    const bool floating=movingBox && BlockDraft.hollow &&
        (AirZ.IsSet() || pc.IsInputKeyDown(EKeys::LeftAlt) || pc.IsInputKeyDown(EKeys::RightAlt));
    if (floating) {
        const auto pos=PointOnPlane(*ray,AirZ.Get(Orbit.pivot.z));
        hit=pos ? std::optional<Hit>(Hit{*pos,{0,0,1},1,0}) : std::nullopt;
    }
    if (Active==Tool::Pick) {
        Ghost.hovered=hit ? hit->owner : 0;
        const auto delta=district::difference(ray->to,ray->from);
        const float distance=std::sqrt(district::dot(delta,delta));
        // Markers are screen-space handles (also legible behind scenery).
        // Choose the nearest handle whose drawn rectangle contains the pointer.
        double depth=distance;
        const FVector centre=World(ray->from),forward=World(delta).GetSafeNormal();
        int32 width=0,height=0;
        pc.GetViewportSize(width,height);
        const float scale=FMath::Min(width/1280.f,height/720.f);
        FVector2D pointer(width*.5,height*.5);
        if (Cursor) pointer=FVector2D((width-1280*scale)*.5+pc.MenuPointer.X*scale,
                                     (height-720*scale)*.5+pc.MenuPointer.Y*scale);
        for (const auto& [id,item]:Map.doc.items) if (item.kind!=Kind::Prop) {
            const auto position=World({item.pos.x,item.pos.y,item.pos.z+.55f});
            const double projected=FVector::DotProduct(position-centre,forward)*.01;
            FVector2D screen;
            if (projected<=0 || projected>=depth || !pc.ProjectWorldLocationToScreen(position,screen)) continue;
            if (FMath::Abs(pointer.X-screen.X)<=builderui::markerHalf*scale &&
                FMath::Abs(pointer.Y-screen.Y)<=builderui::markerHalf*scale) {
                Ghost.hovered=id; depth=projected;
            }
        }
        return;
    }
    Item item;
    if (Active==Tool::Landing) {
        if (!hit || !PadStart.IsSet()) return;
        item=*PadStart; item.landing=hit->pos;
    } else {
        if (current) {
            item=*current;
            if (isBlock(item)) { item.boxSize=BlockDraft.boxSize; item.texture=BlockDraft.texture; item.hollow=BlockDraft.hollow; }
        }
        else if (Active==Tool::Prop && Props.IsValidIndex(PaletteAsset)) {
            item.prop=TCHAR_TO_UTF8(*Props[PaletteAsset].id);
            if (isBlock(item)) { item.boxSize=BlockDraft.boxSize; item.texture=BlockDraft.texture; item.hollow=BlockDraft.hollow; }
            if (Duplicating) item.reflected=DuplicateReflected;
        }
        else if (Active==Tool::Red) item.kind=Kind::Red;
        else if (Active==Tool::Blue) item.kind=Kind::Blue;
        else if (Active==Tool::Pad) item.kind=Kind::Pad;
        else if (Active==Tool::Antenna) item.kind=Kind::Antenna;
        else return;
        if (hit) { item.pos=hit->pos; item.surfaceZ=hit->pos.z; }
        item.yaw=Yaw;
        if (item.kind==Kind::Prop) item.scale=SizeScale;
        if (!current && item.kind!=Kind::Antenna) {
            item.pairMode=Map.doc.symmetry;
            if (item.pairMode!=Symmetry::Off) item.pairOrigin=Map.doc.symmetryOrigin.value_or(Point{});
        }
    }
    const bool prop=item.kind==Kind::Prop;
    const Id ignore=current ? current->id : 0,ignoreMate=current ? current->mate : 0;
    const float extent=pc.Game.worldExtent();
    Point joint;
    const bool snapped=prop && SnapRail(pc,*ray,hit,ignore,ignoreMate,item,joint);
    if (!snapped && !hit) return;
    if (snapped) Ghost.railJoint=joint;
    Ghost.item=item;
    Ghost.valid=snapped || (IsSupported(pc,*hit,prop) && FitsWorld(extent,item));
    if (item.kind==Kind::Pad && Active!=Tool::Pad) {
        const Point d=district::difference(item.pos,item.landing);
        Ghost.valid &= district::dot(d,d)>=4*padRadius*padRadius;
        if (Active==Tool::Grab) Ghost.valid &= FindContact(pc,item.landing,ignore,ignoreMate,false);
    }
    if (item.pairMode!=Symmetry::Off) {
        const Item pair=mirrorItem(item,item.pairMode);
        const bool distinct=std::hypot(pair.pos.x-item.pos.x,pair.pos.y-item.pos.y)>.02f;
        if (prop && !item.mate && !distinct) {
            // On the symmetry axis/centre there is no room for a separate
            // counterpart. Keep the original orientation and place once.
            Ghost.item->pairMode=Symmetry::Off;
            Ghost.item->pairOrigin={};
            return;
        }
        Ghost.mate=pair;
        Ghost.valid &= distinct && FitsWorld(extent,pair) && (snapped || (floating && item.hollow) ||
            FindContact(pc,pair.pos,ignore,ignoreMate,prop));
        if (item.kind==Kind::Pad && Active!=Tool::Pad)
            Ghost.valid &= FindContact(pc,pair.landing,ignore,ignoreMate,false);
    }
}
void FMapwarBuilder::CommitAt(ABuilderController& pc) {
    if (PickingOrigin) {
        if (!OriginGhost) { Tell(pc,Event::Rejected,Status::NoSurface); return; }
        const Point p=*OriginGhost;
        PickingOrigin=false;
        OriginGhost.Reset();
        const auto& before=Map.doc.symmetryOrigin;
        if (!before || before->x!=p.x || before->y!=p.y || before->z!=p.z)
            ApplyEdit(pc,Map.commit({{},Map.doc.symmetry,Map.doc.symmetry,Edit::OriginChange{before,p}}),true);
        return;
    }
    if (Active==Tool::Pick) {
        if (Selected!=Ghost.hovered) {
            Selected=Ghost.hovered; Replacing=false;
            RefreshPalette();
            Tell(pc,Selected ? Event::Select : Event::Back);
        }
        return;
    }
    if (!Ghost.valid || !Ghost.item.IsSet()) {
        Tell(pc,Event::Rejected,Ghost.mate.IsSet() ? Status::PairedSurface : Status::NoSurface);
        return;
    }
    Item item=*Ghost.item;
    if (Active==Tool::Pad) { PadStart=item; Active=Tool::Landing; Tell(pc,Event::Select); return; }
    if (Active==Tool::Grab) {
        EditSelection(pc,item,Ghost.mate);
        Active=Tool::Pick;
        return;
    }
    if (Map.doc.items.size()+(item.pairMode==Symmetry::Off ? 1 : 2)>4096 || Map.nextId>999999999) {
        Tell(pc,Event::Rejected,Status::Limit); return;
    }
    Edit edit{{},Map.doc.symmetry,Map.doc.symmetry};
    item.id=Map.nextId++;
    if (item.pairMode!=Symmetry::Off) item.mate=Map.nextId++;
    edit.items.push_back({{},item});
    if (item.mate) edit.items.push_back({{},mirrorItem(item,item.pairMode)});
    // A stage has one antenna. Placing another moves it, as one undoable edit.
    if (item.kind==Kind::Antenna)
        for (const auto& [id,other]:Map.doc.items) if (other.kind==Kind::Antenna) edit.items.push_back({other,{}});
    ApplyEdit(pc,Map.commit(std::move(edit)),true);
    if (Duplicating) { ResetTool(); Selected=item.id; }
    if (Active==Tool::Landing) { PadStart.Reset(); Active=Tool::Pad; }
}
void FMapwarBuilder::TrySpawn(ABuilderController& pc) const {
    auto& game=pc.Game;
    game.crouch=0.f;
    game.airborne=game.usedAirJump=false;
    game.verticalSpeed=0.f;
    game.padMotion={};
    TArray<const Item*> candidates;
    for (const auto& entry:Map.doc.items) {
        const auto& item=entry.second;
        if ((item.kind==Kind::Red || item.kind==Kind::Blue) &&
            FindContact(pc,item.pos,0,0,false) && game.bodyFits(item.pos.x,item.pos.y,item.pos.z,district::standingHeight))
            candidates.Add(&item);
    }
    if (!candidates.IsEmpty()) {
        const auto& item=*candidates[game.respawns%candidates.Num()];
        game.player={item.pos.x,item.pos.y,item.pos.z+district::eyeHeight(0)};
        game.yaw=item.yaw; game.pitch=0;
    } else {
        game.player=game.roadSpawn(game.mapStart.x,game.mapStart.y);
        if (!game.bodyFits(game.player.x,game.player.y,game.player.z-district::eyeHeight(0),district::standingHeight) ||
            std::any_of(game.hazards.begin(),game.hazards.end(),[&](const auto& h){return game.touchesHazard(game,h);})) {
            for (const auto& surface:Stages[EditingStage].walk) {
                for (size_t i=1;i+1<surface.polygon.size();++i) {
                    const Point a=surface.polygon[0],b=surface.polygon[i],c=surface.polygon[i+1];
                    const Point p{(a.x+b.x+c.x)/3,(a.y+b.y+c.y)/3,surface.z};
                    if (!FindContact(pc,p,0,0,false) || !game.bodyFits(p.x,p.y,p.z,district::standingHeight)) continue;
                    game.player={p.x,p.y,p.z+district::eyeHeight(0)};
                    return;
                }
            }
        }
    }
}
}
