#include "BuilderController.h"
#include "MapBuilder.h"
#include "MapBuilderLayout.h"

namespace mapbuilder::editor {
namespace {
constexpr district::Point bases[]={{1,0,0},{0,1,0},{0,0,1}};
using Event=menufeedback::Event;
}
bool FMapwarBuilder::ProjectEditPoint(const ABuilderController& pc,Point p,FVector2D& out) const {
    int32 w,h; pc.GetViewportSize(w,h);
    const float scale=FMath::Min(w/1280.f,h/720.f);
    if (scale<=0 || !pc.ProjectWorldLocationToScreen(FVector(p.x*100.,-p.y*100.,p.z*100.),out)) return false;
    out=(out-FVector2D((w-1280*scale)*.5f,(h-720*scale)*.5f))/scale;
    return true;
}
TOptional<FMapwarBuilder::Point> FMapwarBuilder::AxisAnchor() const {
    if (AxisMove) return AxisMove->preview;
    if (PickingOrigin || Replacing || ReattachingTunnelPortal) return {};
    if (Active==Tool::Tunnel) {
        const auto t=Map.doc.tunnels.find(SelectedTunnel);
        if (t!=Map.doc.tunnels.end() && SelectedNode>=0 && SelectedNode<int(t->second.path.size()))
            return t->second.path[SelectedNode];
    } else if (Active==Tool::Pick) {
        if (const auto* item=SelectedItem();item && item->kind==Kind::Prop &&
            (ShowVolumes || propVolume(item->prop)==district::VolumeKind::None)) return item->pos;
    }
    return {};
}
std::array<FMapwarBuilder::AxisArrow,3> FMapwarBuilder::ProjectAxes(const ABuilderController& pc,Point p) const {
    std::array<AxisArrow,3> axes{};
    FVector2D origin;
    if (!ProjectEditPoint(pc,p,origin)) return axes;
    const float probe=std::max(.1f,Orbit.distance*.05f);
    const FVector2D fallback[]={{.866,.5},{-.866,.5},{0,-1}};
    for (int i=0;i<3;++i) {
        FVector2D other;
        const bool seen=ProjectEditPoint(pc,district::along(p,bases[i],probe),other);
        const double pixels=seen ? (other-origin).Size() : 0;
        axes[i]=pixels>=5 ? AxisArrow{origin,(other-origin)/pixels,float(probe/pixels)} :
            AxisArrow{origin,fallback[i],std::max(.002f,Orbit.distance/600.f)};
        // Disambiguate axes that project onto the same ray at edge-on angles.
        for (int j=0;j<i;++j) if (FVector2D::DotProduct(axes[i].direction,axes[j].direction)>.955) {
            const auto v=axes[i].direction;
            axes[i].direction=FVector2D(v.X*.866-v.Y*.5,v.X*.5+v.Y*.866);
        }
    }
    if (Active==Tool::Tunnel) {
        const auto t=Map.doc.tunnels.find(SelectedTunnel);
        const auto mode=Map.doc.symmetry;
        if (t!=Map.doc.tunnels.end()) {
            const auto& route=t->second;
            const auto* face=SelectedNode==0 ? &route.portals[0] :
                SelectedNode==int(route.path.size())-1 ? &route.portals[1] : nullptr;
            if (face && *face) {
                const auto n=**face;
                const float values[]={n.x,n.y,n.z};
                for (int i=0;i<3;++i) if (std::abs(values[i])>.008f) axes[i].unitsPerPixel=0;
            }
        }
        if (t!=Map.doc.tunnels.end() &&
            pairedTunnelPoint(t->second,SelectedNode,mode,Map.doc.symmetryOrigin.value_or(Point{}))==SelectedNode) {
            if (mode==Symmetry::X || mode==Symmetry::Point) axes[0].unitsPerPixel=0;
            if (mode==Symmetry::Y || mode==Symmetry::Point) axes[1].unitsPerPixel=0;
        }
    }
    return axes;
}
bool FMapwarBuilder::ApplyAxisDestination(ABuilderController& pc,Point position) {
    if (Active==Tool::Tunnel) {
        const auto t=Map.doc.tunnels.find(SelectedTunnel);
        if (t==Map.doc.tunnels.end() || SelectedNode<0 || SelectedNode>=int(t->second.path.size())) return false;
        return CommitTunnel(pc,moveTunnelPoint(t->second,SelectedNode,position,Map.doc.symmetry,
            Map.doc.symmetryOrigin.value_or(Point{})));
    }
    const auto* original=SelectedItem();
    if (!original || original->kind!=Kind::Prop) return false;
    auto changed=*original;
    changed.pos=position;
    changed.surfaceZ=position.z;
    const auto mate=changed.mate ? TOptional<Item>(mirrorItem(changed,changed.pairMode)) : TOptional<Item>();
    const float extent=pc.Game.worldExtent();
    if (!FitsWorld(extent,changed) || (mate && (!FitsWorld(extent,*mate) ||
            std::hypot(mate->pos.x-changed.pos.x,mate->pos.y-changed.pos.y)<=.02f))) {
        Tell(pc,Event::Rejected,Status::NoSurface); return false;
    }
    EditSelection(pc,changed,mate);
    return true;
}
bool FMapwarBuilder::AxisInput(ABuilderController& pc,float x,float y,bool click) {
    using namespace builderui;
    if (!Cursor || Modal!=Dialog::None) return false;
    const FVector2D cursor(x,y);
    if (AxisMove) {
        if (pc.WasInputKeyJustPressed(EKeys::Escape) || pc.WasInputKeyJustPressed(EKeys::RightMouseButton)) {
            AxisMove.Reset(); Tell(pc,Event::Back); return true;
        }
        auto& drag=*AxisMove;
        const float delta=float(FVector2D::DotProduct(cursor-drag.start,drag.direction))*drag.unitsPerPixel;
        drag.preview=district::along(drag.before,bases[drag.axis],delta);
        if (pc.WasInputKeyJustReleased(EKeys::LeftMouseButton) || !pc.IsInputKeyDown(EKeys::LeftMouseButton)) {
            const auto result=drag.preview;
            AxisMove.Reset();
            if (std::abs(delta)>.0005f) ApplyAxisDestination(pc,result);
        }
        return true;
    }
    if (!click || toolStrip.contains(x,y) || contextPanel.contains(x,y) ||
        (Active==Tool::Tunnel ? tunnelPanel.contains(x,y) : palettePanel.contains(x,y))) return false;
    if (const auto anchor=AxisAnchor()) {
        const auto axes=ProjectAxes(pc,*anchor);
        int winner=INDEX_NONE;
        float closest=9;
        for (int i=0;i<3;++i) {
            if (axes[i].unitsPerPixel<=0) continue;
            const auto offset=cursor-axes[i].origin;
            const float distance=std::clamp(float(FVector2D::DotProduct(offset,axes[i].direction)),18.f,70.f);
            const float miss=float((offset-axes[i].direction*distance).Size());
            if (miss<closest) { closest=miss; winner=i; }
        }
        if (winner!=INDEX_NONE) {
            const auto& arrow=axes[winner];
            AxisMove=AxisDrag{winner,cursor,arrow.direction,*anchor,*anchor,arrow.unitsPerPixel};
            return true;
        }
    }
    return false;
}
}
