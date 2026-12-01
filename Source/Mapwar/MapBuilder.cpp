#include "MapBuilder.h"
#include "MapBuilderLayout.h"
#include "MapBuilderSave.h"
#include "MapwarGame.h"
#include "DistrictMeshIO.h"
#include "Camera/CameraActor.h"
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
        stage.extent=float(gridCells);
        stage.id=id;
        if (!json->TryGetStringField(TEXT("name"),stage.name)) stage.name=id;
        Stages.Add(MoveTemp(stage));
    }

    TSharedPtr<FJsonObject> json;
    const TSharedPtr<FJsonObject>* catalog=nullptr;
    if (!ReadJson(Root(TEXT("Props"))/TEXT("props.json"),json) ||
        !json->TryGetObjectField(TEXT("props"),catalog) || !catalog->IsValid()) return;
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
        else continue;
        prop.id=id;
        if (!(*object)->TryGetStringField(TEXT("name"),prop.name)) prop.name=id;
        prop.size={float(size[0]),float(size[1]),float(size[2])};
        PropIndex.Add(id,Props.Add(MoveTemp(prop)));
    }
}
void FMapwarBuilder::ListSaves() {
    Saves.Reset();
    IFileManager::Get().FindFiles(Saves,*(FPaths::ProjectSavedDir()/TEXT("MapBuilder")/TEXT("*.json")),true,false);
    for (auto& name:Saves) name=FPaths::GetBaseFilename(name);
    Saves.RemoveAll([](const FString& name){return !validSaveName(name);});
    Saves.Sort();
}
void FMapwarBuilder::Open(AMapwarController& pc) {
    ReturnFolder=pc.DistrictFolder;
    OldChase=pc.ChaseView; OldCollision=pc.CollisionView;
    OldMode=pc.Game.mode;
    ReadCatalog();
    LoadThumbs();
    Tell(pc,Stages.IsEmpty() ? Event::Rejected : Event::Select,Stages.IsEmpty() ? Status::DataError : Status::None);
}
void FMapwarBuilder::Close(AMapwarController& pc) {
    CloseSave(pc);
    for (auto& entry:Rendered) Destroy(entry.Value.mesh);
    Rendered.Reset();
    for (auto& ghost:GhostMesh) Destroy(ghost.mesh);
}
void FMapwarBuilder::EndSession(AMapwarController& pc) {
    if (EditingStage!=INDEX_NONE) {
        pc.Game.mode=OldMode;
        if (!pc.InstallDistrict(ReturnFolder) && (ReturnFolder.IsEmpty() || !pc.InstallDistrict(FString()))) {
            if (pc.LoadError.IsEmpty()) pc.LoadError=TEXT("元の地区を読み込めませんでした。");
        } else pc.LoadError.Reset();
    }
    Close(pc);
    pc.ChaseView=OldChase; pc.CollisionView=OldCollision;
    pc.Game.screen=district::Screen::Start;
    Tell(pc,Event::Back);
    // The caller releases Builder after Tick returns.
    PendingExit=true;
}
bool FMapwarBuilder::Start(AMapwarController& pc,int index,Document doc,const FString& name) {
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
    if (!pc.InstallDistrict(Root(TEXT("Stages"))/stage.id,true)) {
        pc.LoadError=oldError;
        return false;
    }
    EditingStage=index;
    Screen=Page::Editing;
    Cursor=true;
    SaveName=name;
    Dirty=false;
    pc.ChaseView=false; pc.CollisionView=false; pc.TriggerHeld=false;
    pc.ScopedLife=INDEX_NONE; pc.NoxVoiceOpen=false;
    pc.AudioRound=-1;
    Map.reset(std::move(doc));
    const float limit=pc.Game.worldExtent();
    if (stage.hasFall) pc.Game.hazards.push_back({{-limit,-limit,-1001.f},{limit,limit,-900.f},district::Hazard::lethalDamage});
    // Find the initial safe position before loading objects, so that an
    // obstructed authored spawn can still fall back to the original start.
    pc.Game.start(0,0);
    pc.Game.yaw=0; pc.Game.pitch=-.30f;
    pc.LastEast=pc.Game.player.x; pc.LastNorth=pc.Game.player.y;
    for (const auto& entry:Map.doc.items) ApplyObject(pc,nullptr,&entry.second);
    TrySpawn(pc);
    ResetTool();
    RefreshPalette();
    pc.SwitchInput();
    pc.UpdatePlayers(0); pc.UpdateCamera();
    Tell(pc,Event::Applied);
    return true;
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
    if (prop.geometry) return true;
    district::Mesh mesh;
    TArray<uint8> bytes;
    const FString folder=Root(TEXT("Props"))/prop.id;
    if (!FFileHelper::LoadFileToArray(bytes,*(folder/TEXT("prop.mesh"))) ||
        !ReadMapwarDistrictMesh(bytes,mesh)) return false;
    auto geometry=MakeUnique<AssetGeometry>();
    std::vector<district::DrawChunk> chunks;
    for (uint32_t batch=district::materialCount;batch<mesh.batch.size();++batch) {
        const auto& vertices=mesh.batch[batch];
        if (vertices.empty()) continue;
        for (const auto& v:vertices)
            if (!std::isfinite(v.x+v.y+v.z+v.nx+v.ny+v.nz+v.u+v.v)) return false;
        auto* texture=FImageUtils::ImportFileAsTexture2D(folder/TEXT("Facades")/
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
void FMapwarBuilder::UpdateModel(AMapwarController& pc,RenderProp& state,const Item* item,bool ghost) {
    auto* component=state.mesh.Get();
    if (!item || item->kind!=Kind::Prop) {
        if (ghost && component) component->SetVisibility(false);
        else Destroy(state.mesh);
        return;
    }
    const auto* prop=FindProp(item->prop);
    if (!prop || !prop->geometry || !pc.DistrictActor) return;
    if (!component || state.prop!=prop->id) {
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
            component->CreateMeshSection_LinearColor(i,section.positions,section.indices,section.normals,
                section.uv,section.fineUV,{},{},colors,{},false,false);
            component->SetMaterial(i,ghost ? GhostMaterial.Get() : section.paint.Get());
        }
        component->RegisterComponent();
        state={component,prop->id};
    }
    const FTransform transform(FRotator(0,-FMath::RadiansToDegrees(item->yaw),0),
        World(item->pos),FVector(1,item->reflected ? -1 : 1,1));
    component->SetRelativeTransform(transform);
    component->SetVisibility(true);
}
void FMapwarBuilder::SyncGhosts(AMapwarController& pc) {
    UpdateModel(pc,GhostMesh[0],Ghost.item.IsSet() ? &Ghost.item.GetValue() : nullptr,true);
    UpdateModel(pc,GhostMesh[1],Ghost.mate.IsSet() ? &Ghost.mate.GetValue() : nullptr,true);
}
void FMapwarBuilder::SyncPad(AMapwarController& pc,Id id,const Item* after) {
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
void FMapwarBuilder::ApplyObject(AMapwarController& pc,const Item* before,const Item* after) {
    const Id id=after ? after->id : before->id;
    if (after && after->kind==Kind::Prop) {
        const auto* prop=FindProp(after->prop);
        pc.Game.collision.setEditorObject(id,transformedFaces(prop->geometry->faces,*after));
        UpdateModel(pc,Rendered.FindOrAdd(id),after,false);
    } else if (before && before->kind==Kind::Prop) {
        pc.Game.collision.setEditorObject(id,{});
        if (auto* slot=Rendered.Find(id)) UpdateModel(pc,*slot,nullptr,false);
        Rendered.Remove(id);
    }
    if ((before && before->kind==Kind::Pad) || (after && after->kind==Kind::Pad))
        SyncPad(pc,id,after && after->kind==Kind::Pad ? after : nullptr);
}
void FMapwarBuilder::ApplyEdit(AMapwarController& pc,const Edit* edit,bool forward) {
    if (!edit) return;
    Dirty=true;
    for (const auto& change:edit->items) {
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
void FMapwarBuilder::EditSelection(AMapwarController& pc,const TOptional<Item>& changed,const TOptional<Item>& changedMate) {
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
    Ghost={};
    Replacing=false;
    PaletteAsset=INDEX_NONE;
    Yaw=0;
}
void FMapwarBuilder::ChangeSymmetry(AMapwarController& pc,Symmetry mode) {
    if (mode!=Map.doc.symmetry) ApplyEdit(pc,Map.commit({{},Map.doc.symmetry,mode}),true);
}
void FMapwarBuilder::Rotate(AMapwarController& pc,float angle) {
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
TOptional<FMapwarBuilder::WorldRay> FMapwarBuilder::MakeRay(AMapwarController& pc) const {
    int32 w=0,h=0;
    pc.GetViewportSize(w,h);
    float x=.5f*w,y=.5f*h;
    if (Cursor && !pc.GetMousePosition(x,y)) return {};
    FVector from,direction;
    if (!pc.DeprojectScreenPositionToWorld(x,y,from,direction)) return {};
    return WorldRay{District(from),District(from+direction*(pc.Game.worldExtent()*300.))};
}
bool FMapwarBuilder::FitsWorld(float extent,const Item& item) const {
    float ex=.1f,ey=.1f,ez=0;
    if (item.kind==Kind::Prop) {
        const auto* prop=FindProp(item.prop);
        if (!prop) return false;
        const float c=std::abs(std::cos(item.yaw)),s=std::abs(std::sin(item.yaw));
        ex=.5f*(c*prop->size.x+s*prop->size.y);
        ey=.5f*(s*prop->size.x+c*prop->size.y);
        ez=prop->size.z;
    }
    auto inside=[&](Point p,float dx,float dy,float dz) {
        return std::abs(p.x)+dx<extent && std::abs(p.y)+dy<extent &&
            p.z>=-900 && p.z+dz<=1000;
    };
    return inside(item.pos,ex,ey,ez) && (item.kind!=Kind::Pad || inside(item.landing,.05f,.05f,0));
}
bool FMapwarBuilder::IsSupported(const AMapwarController& pc,const Hit& hit,bool buildOnly) const {
    const auto& stage=Stages[EditingStage];
    if (!permitted(hit,buildOnly ? stage.build : stage.walk)) return false;
    // The pool's water is an authored build plane for props, but not a safe spawn or landing.
    if (buildOnly && !hit.owner) return true;
    return std::none_of(pc.Game.hazards.begin(),pc.Game.hazards.end(),[&](const district::Hazard& box) {
            const Point p=hit.pos;
            return p.x>=box.min.x && p.x<=box.max.x && p.y>=box.min.y && p.y<=box.max.y &&
                p.z>=box.min.z && p.z<=box.max.z;
        });
}
bool FMapwarBuilder::FindContact(const AMapwarController& pc,Point pos,Id ignore,Id mate,bool buildOnly) const {
    const auto hit=cast(pc.Game,{pos.x,pos.y,pos.z+.04f},{pos.x,pos.y,pos.z-.04f},ignore,mate);
    return hit && std::abs(hit->pos.z-pos.z)<.006f && IsSupported(pc,*hit,buildOnly);
}
void FMapwarBuilder::PreviewAt(AMapwarController& pc,const TOptional<WorldRay>& ray) {
    Ghost={};
    const Item* current=Active==Tool::Grab ? SelectedItem() : nullptr;
    if (!ray) return;
    const auto hit=cast(pc.Game,ray->from,ray->to,current ? current->id : 0,current ? current->mate : 0);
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
    if (!hit) return;
    Item item;
    if (Active==Tool::Landing) {
        if (!PadStart.IsSet()) return;
        item=*PadStart; item.landing=hit->pos;
    } else {
        if (current) item=*current;
        else if (Active==Tool::Prop && Props.IsValidIndex(PaletteAsset)) item.prop=TCHAR_TO_UTF8(*Props[PaletteAsset].id);
        else if (Active==Tool::Red) item.kind=Kind::Red;
        else if (Active==Tool::Blue) item.kind=Kind::Blue;
        else if (Active==Tool::Pad) item.kind=Kind::Pad;
        else return;
        item.pos=hit->pos;
        item.surfaceZ=hit->pos.z;
        item.yaw=Yaw;
        if (!current) item.pairMode=Map.doc.symmetry;
    }
    Ghost.item=item;
    const bool prop=item.kind==Kind::Prop;
    const Id ignore=current ? current->id : 0,ignoreMate=current ? current->mate : 0;
    const float extent=pc.Game.worldExtent();
    Ghost.valid=IsSupported(pc,*hit,prop) && FitsWorld(extent,item);
    if (item.kind==Kind::Pad && Active!=Tool::Pad) {
        const Point d=district::difference(item.pos,item.landing);
        Ghost.valid &= district::dot(d,d)>=4*padRadius*padRadius;
        if (Active==Tool::Grab) Ghost.valid &= FindContact(pc,item.landing,ignore,ignoreMate,false);
    }
    if (item.pairMode!=Symmetry::Off) {
        const Item pair=mirrorItem(item,item.pairMode);
        Ghost.mate=pair;
        Ghost.valid &= std::hypot(pair.pos.x-item.pos.x,pair.pos.y-item.pos.y)>.02f &&
            FitsWorld(extent,pair) && FindContact(pc,pair.pos,ignore,ignoreMate,prop);
        if (item.kind==Kind::Pad && Active!=Tool::Pad)
            Ghost.valid &= FindContact(pc,pair.landing,ignore,ignoreMate,false);
    }
}
void FMapwarBuilder::CommitAt(AMapwarController& pc) {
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
    ApplyEdit(pc,Map.commit(std::move(edit)),true);
    if (Active==Tool::Landing) { PadStart.Reset(); Active=Tool::Pad; }
}
void FMapwarBuilder::TrySpawn(AMapwarController& pc) const {
    auto& game=pc.Game;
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
