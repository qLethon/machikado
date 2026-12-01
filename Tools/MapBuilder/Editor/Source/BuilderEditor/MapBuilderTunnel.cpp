#include "BuilderController.h"
#include "MapBuilder.h"
#include "MapBuilderLayout.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"

namespace mapbuilder::editor {
namespace {
using district::Point;
using district::Vertex;
Point point(const Vertex& v) { return {v.x,v.y,v.z}; }
FVector world(Point p) { return {p.x*100.,-p.y*100.,p.z*100.}; }
}

void FMapwarBuilder::UpdateCarvedScene(ABuilderController& pc) {
    auto geometry=makeDocumentTunnels(Map.doc);
    const auto& stage=Stages[EditingStage];
    const auto previous=pc.Game.player;
    const float oldYaw=pc.Game.yaw,oldPitch=pc.Game.pitch;
    const auto path=FPaths::ProjectContentDir()/TEXT("District/Stages")/stage.id;
    if (!pc.InstallStage(path,&geometry)) { Tell(pc,menufeedback::Event::Rejected,Status::StageError); return; }
    Carved=std::move(geometry);
    Rendered.Reset(); Pads.Reset();
    for (auto& ghost:GhostMesh) ghost={};
    const float limit=pc.Game.worldExtent();
    if (stage.hasFall) pc.Game.hazards.push_back({{-limit,-limit,-1001.f},{limit,limit,-900.f},district::Hazard::lethalDamage});
    pc.Game.start(0,0);
    for (const auto& [id,item]:Map.doc.items) ApplyObject(pc,nullptr,&item);
    pc.Game.player=previous; pc.Game.yaw=oldYaw; pc.Game.pitch=oldPitch;
    WalkSpawnPending=true;
}

void FMapwarBuilder::ApplyCarvedProp(ABuilderController& pc,const Item& item) {
    const auto* prop=FindProp(item.prop);
    if (!prop || !prop->geometry || !pc.DistrictActor) return;
    const bool block=isBlock(item);
    const auto dim=localScale(item);
    auto* image=block ? BlockImage(item.texture) : nullptr;
    const float aspect=image && image->GetSizeY()>0 ? float(image->GetSizeX())/image->GetSizeY() : 1.f;
    const float c=std::cos(item.yaw),s=std::sin(item.yaw),mirror=item.reflected ? -1.f : 1.f;
    auto& slot=Rendered.FindOrAdd(item.id);
    auto* previous=slot.mesh.Get();
    auto* component=NewObject<UProceduralMeshComponent>(pc.DistrictActor.Get());
    component->SetupAttachment(pc.DistrictActor->GetRootComponent());
    component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    pc.DistrictActor->AddInstanceComponent(component);
    std::vector<district::WorldCollision::Face> faces;
    const float thickness=shellThickness(dim);
    int section=0;
    for (const auto& local:prop->geometry->sections) {
        std::vector<Vertex> triangles;
        triangles.reserve(local.indices.Num()*(item.hollow ? 2 : 1));
        auto vertex=[&](int j,bool inside) {
            const FVector p=local.positions[j]*.01,n=local.normals[j];
            float x=float(p.X)*dim.x,y=-float(p.Y)*dim.y,z=float(p.Z)*dim.z;
            if (inside) {
                x=p.X*(dim.x-2*thickness); y=-p.Y*(dim.y-2*thickness);
                z=thickness+p.Z*(dim.z-2*thickness);
            }
            y*=mirror;
            const float nx=n.X,ny=-n.Y*mirror,nz=n.Z;
            const float orient=inside ? -1.f : 1.f;
            auto uv=local.uv[j]+local.fineUV[j]/1024.;
            if (block) {
                const float shrink=inside ? 2*thickness : 0;
                uv.X*=((std::abs(n.X)>.5 ? dim.y : dim.x)-shrink)*.5/aspect;
                uv.Y*=((std::abs(n.Z)>.5 ? dim.y : dim.z)-shrink)*.5;
            }
            return Vertex{item.pos.x+c*x-s*y,item.pos.y+s*x+c*y,item.pos.z+z,float(uv.X),float(uv.Y),
                orient*(c*nx-s*ny),orient*(s*nx+c*ny),orient*nz};
        };
        for (int k=0;k<(item.hollow ? 2 : 1);++k) {
            const bool reverse=(item.reflected!=(k!=0));
            for (int i=0;i+2<local.indices.Num();i+=3)
                for (int j=0;j<3;++j)
                    triangles.push_back(vertex(local.indices[i+(j && reverse ? 3-j : j)],k!=0));
        }
        cutTriangles(triangles,Carved.cuts);
        if (triangles.empty()) continue;
        TArray<FVector> positions,normals;
        TArray<FVector2D> uv,fine;
        TArray<int32> indices;
        for (const auto& v:triangles) {
            indices.Add(positions.Num()); positions.Add(world(point(v))); normals.Emplace(v.nx,-v.ny,v.nz);
            const FVector2D scaled(v.u*1024.,v.v*1024.),whole(FMath::FloorToDouble(scaled.X),FMath::FloorToDouble(scaled.Y));
            uv.Add(whole/1024.); fine.Add(scaled-whole);
        }
        for (size_t i=0;i+2<triangles.size();i+=3)
            faces.push_back({point(triangles[i]),point(triangles[i+1]),point(triangles[i+2])});
        auto* material=block ? BlockPaint(item.texture) : local.paint.Get();
        component->CreateMeshSection_LinearColor(section,positions,indices,normals,uv,fine,{},{},{},{},false);
        component->SetMaterial(section++,material);
    }
    pc.Game.collision.setEditorObject(item.id,std::move(faces));
    if (previous) previous->DestroyComponent();
    component->RegisterComponent();
    slot={component,prop->id,dim,item.texture};
}

TOptional<Point> FMapwarBuilder::PointOnPlane(const WorldRay& ray,float z) {
    const auto d=district::difference(ray.to,ray.from);
    if (std::abs(d.z)<.001f) return {};
    const float t=(z-ray.from.z)/d.z;
    return t>=0 && t<=1 ? TOptional<Point>(district::along(ray.from,d,t)) : TOptional<Point>();
}
void FMapwarBuilder::PreviewTunnel(ABuilderController& pc,const TOptional<WorldRay>& ray) {
    TunnelGhost.Reset();
    TunnelHitNormal.Reset();
    if (!ray) return;
    const bool plane=!ReattachingTunnelPortal && (pc.IsInputKeyDown(EKeys::LeftAlt) ||
        pc.IsInputKeyDown(EKeys::RightAlt) || pc.IsInputKeyDown(EKeys::LeftControl) || pc.IsInputKeyDown(EKeys::RightControl));
    if (plane) {
        const float level=DraftTunnel.path.empty() ? Orbit.pivot.z : DraftTunnel.path.back().z;
        TunnelGhost=PointOnPlane(*ray,AirZ.Get(level));
    } else if (const auto hit=cast(pc.Game,ray->from,ray->to,0,0,&pc.StagePick,false)) {
        TunnelGhost=hit->pos;
        const auto d=district::difference(ray->to,ray->from);
        TunnelHitNormal=district::dot(hit->normal,d)>0 ? district::along({},hit->normal,-1) : hit->normal;
    }
}
int FMapwarBuilder::TunnelHandle(const ABuilderController& pc,float x,float y,Id& id) const {
    float best=14.f*14.f;
    int winner=INDEX_NONE;
    auto scan=[&](const Tunnel& t) {
        for (int i=0;i<int(t.path.size());++i) {
            FVector2D p;
            if (!ProjectEditPoint(pc,t.path[i],p)) continue;
            const float dx=p.X-x,dy=p.Y-y;
            if (dx*dx+dy*dy>=best) continue;
            best=dx*dx+dy*dy; winner=i; id=t.id;
        }
    };
    for (const auto& [key,t]:Map.doc.tunnels) scan(t);
    return winner;
}
TOptional<FMapwarBuilder::TunnelInsert> FMapwarBuilder::FindTunnelInsert(const ABuilderController& pc,FVector2D cursor) const {
    TOptional<TunnelInsert> result;
    float best=11*11;
    const auto eye=Orbit.eye(),forward=district::difference(Orbit.pivot,eye);
    for (const auto& [id,t]:Map.doc.tunnels) {
        if (t.path.size()>=18) continue;
        for (int i=1;i<int(t.path.size());++i) {
            const auto a=t.path[i-1],b=t.path[i];
            FVector2D p,q;
            if (!ProjectEditPoint(pc,a,p) || !ProjectEditPoint(pc,b,q)) continue;
            const auto line=q-p;
            if (line.SizeSquared()<1) continue;
            const float screen=float(FVector2D::DotProduct(cursor-p,line)/line.SizeSquared());
            if (screen<=0 || screen>=1) continue;
            const float miss=float((p+line*screen-cursor).SizeSquared());
            if (miss>=best) continue;
            const float start=district::dot(district::difference(a,eye),forward);
            const float end=district::dot(district::difference(b,eye),forward);
            if (start<=0 || end<=0) continue;
            const float f=screen*start/((1-screen)*end+screen*start);
            const auto span=district::difference(b,a);
            if (std::min(f,1-f)*std::sqrt(district::dot(span,span))<.35f) continue;
            result=TunnelInsert{id,i,district::along(a,span,f)}; best=miss;
        }
    }
    return result;
}
bool FMapwarBuilder::CommitTunnel(ABuilderController& pc,const Tunnel& t) {
    const auto before=Map.doc.tunnels.find(t.id);
    if (!validTunnel(t) || !BlockImage(t.texture) || !BlockImage(t.floorTexture) || !BlockImage(t.ceilingTexture) ||
        (before==Map.doc.tunnels.end() && Map.doc.tunnels.size()>=24)) {
        Tell(pc,menufeedback::Event::Rejected,Status::TunnelPath); return false;
    }
    const float extent=pc.Game.worldExtent();
    for (auto p:t.path) if (std::abs(p.x)>=extent || std::abs(p.y)>=extent) {
        Tell(pc,menufeedback::Event::Rejected,Status::TunnelPath); return false;
    }
    Edit edit{{},Map.doc.symmetry,Map.doc.symmetry};
    edit.tunnel=Edit::TunnelChange{before==Map.doc.tunnels.end() ? std::nullopt : std::optional<Tunnel>(before->second),t};
    Map.nextId=std::max(Map.nextId,t.id+1);
    ApplyEdit(pc,Map.commit(std::move(edit)),true);
    SelectedTunnel=t.id;
    return true;
}
void FMapwarBuilder::CommitTunnelPoint(ABuilderController& pc,bool waypoint,bool orthogonal) {
    if (!TunnelGhost) { Tell(pc,menufeedback::Event::Rejected,Status::NoSurface); return; }
    Point p=*TunnelGhost;
    auto& t=DraftTunnel;
    if (ReattachingTunnelPortal) {
        const auto prev=Map.doc.tunnels.find(SelectedTunnel);
        if (!TunnelHitNormal || prev==Map.doc.tunnels.end() ||
            (SelectedNode!=0 && SelectedNode!=int(prev->second.path.size())-1)) return;
        auto edit=prev->second;
        edit.path[SelectedNode]=p;
        edit.portals[SelectedNode==0 ? 0 : 1]=*TunnelHitNormal;
        if (CommitTunnel(pc,edit)) ReattachingTunnelPortal=false;
        return;
    }
    if (t.path.empty()) {
        if (Map.nextId>1000000000) return;
        t.id=Map.nextId; SelectedTunnel=0; SelectedNode=INDEX_NONE; t.path={p};
        t.portals={TunnelHitNormal ? std::optional<Point>(*TunnelHitNormal) : std::nullopt,std::nullopt};
        if (Map.doc.symmetry!=Symmetry::Off) {
            const auto end=mirror(p,Map.doc.symmetry,Map.doc.symmetryOrigin.value_or(Point{}));
            t.path.push_back(end);
            if (t.portals[0]) {
                const auto n=mirror(*t.portals[0],Map.doc.symmetry);
                const auto hit=cast(pc.Game,district::along(end,n,.055f),district::along(end,n,-.055f),0,0,&pc.StagePick,false);
                if (hit && std::abs(district::dot(hit->normal,n))>.98f) t.portals[1]=n;
            }
            if (CommitTunnel(pc,t)) { t.path.clear(); AirZ.Reset(); }
            else t.path.pop_back();
        }
        return;
    }
    if (orthogonal) {
        const auto last=t.path.back();
        if (std::abs(p.x-last.x)<std::abs(p.y-last.y)) p.x=last.x; else p.y=last.y;
    }
    if (t.path.size()>=18) return;
    const auto delta=district::difference(p,t.path.back());
    if (district::dot(delta,delta)<.35f*.35f) { Tell(pc,menufeedback::Event::Rejected,Status::TunnelPath); return; }
    t.path.push_back(p);
    if (!waypoint) {
        t.portals[1]=TunnelHitNormal ? std::optional<Point>(*TunnelHitNormal) : std::nullopt;
        if (CommitTunnel(pc,t)) { t.path.clear(); AirZ.Reset(); }
        else t.path.pop_back();
    }
}
}
