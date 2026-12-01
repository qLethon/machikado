#include "MapBuilderModel.h"

namespace mapbuilder {
namespace {
using district::along;
using district::cross;
using district::difference;
using district::dot;
constexpr float tolerance=.002f;
bool close(float a,float b) { return std::abs(a-b)<=tolerance; }
bool equalPoint(Point a,Point b) { return close(a.x,b.x) && close(a.y,b.y) && close(a.z,b.z); }
bool finitePoint(Point p) {
    return std::abs(p.x)<=2048 && std::abs(p.y)<=2048 && std::abs(p.z)<=1000;
}
bool assetId(const std::string& key) {
    return !key.empty() && key.size()<=128 && std::all_of(key.begin(),key.end(),[](unsigned char c) {
        return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='-' || c=='_';
    });
}
}
bool Surface::contains(Point p) const {
    if (!close(p.z,z) || polygon.size()<3) return false;
    bool inside=false;
    for (size_t i=0,j=polygon.size()-1;i<polygon.size();j=i++) {
        const Point a=polygon[j],b=polygon[i];
        const float dx=b.x-a.x,dy=b.y-a.y,l2=dx*dx+dy*dy;
        if (l2>0) {
            const float t=std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/l2,0.f,1.f);
            if (std::hypot(p.x-a.x-t*dx,p.y-a.y-t*dy)<tolerance) return true;
        }
        if ((a.y>p.y)!=(b.y>p.y) && p.x<a.x+(p.y-a.y)*dx/dy) inside=!inside;
    }
    return inside;
}

Point mirror(Point p,Symmetry mode) {
    if (mode==Symmetry::X || mode==Symmetry::Point) p.x=-p.x;
    if (mode==Symmetry::Y || mode==Symmetry::Point) p.y=-p.y;
    return p;
}
Item mirrorItem(Item item,Symmetry mode) {
    if (mode==Symmetry::Off) return item;
    item.pos=mirror(item.pos,mode);
    if (item.kind==Kind::Pad) item.landing=mirror(item.landing,mode);
    if (item.kind==Kind::Red) item.kind=Kind::Blue;
    else if (item.kind==Kind::Blue) item.kind=Kind::Red;
    if (item.mate) std::swap(item.id,item.mate);
    const Point direction=mirror({std::cos(item.yaw),std::sin(item.yaw),0},mode);
    item.yaw=std::atan2(direction.y,direction.x);
    if (item.kind==Kind::Prop && mode!=Symmetry::Point) item.reflected=!item.reflected;
    return item;
}
bool similarSize(Point a,Point b) {
    auto within=[](float x,float y) { return x>0 && y>=x*.75f && y<=x*1.25f; };
    return within(a.x,b.x) && within(a.y,b.y) && within(a.z,b.z);
}
bool sameItem(const Item& a,const Item& b) {
    return a.id==b.id && a.mate==b.mate && a.kind==b.kind && a.prop==b.prop &&
        equalPoint(a.pos,b.pos) && equalPoint(a.landing,b.landing) && close(a.surfaceZ,b.surfaceZ) &&
        close(std::remainder(a.yaw-b.yaw,2*district::pi),0) && a.reflected==b.reflected && a.pairMode==b.pairMode;
}
bool validDocument(const Document& doc) {
    if (!assetId(doc.stage) || doc.items.size()>4096 || unsigned(doc.symmetry)>unsigned(Symmetry::Point)) return false;
    for (const auto& [id,item]:doc.items) {
        if (id!=item.id || !id || id>1000000000 || item.mate==id || unsigned(item.kind)>unsigned(Kind::Pad) ||
            !finitePoint(item.pos) || !finitePoint(item.landing) || !close(item.surfaceZ,item.pos.z) ||
            !std::isfinite(item.yaw) || std::abs(item.yaw)>district::pi+.001f ||
            unsigned(item.pairMode)>unsigned(Symmetry::Point) || (item.mate!=0)!=(item.pairMode!=Symmetry::Off) ||
            (item.kind==Kind::Prop ? !assetId(item.prop) : (!item.prop.empty() || item.reflected)) ||
            (item.kind!=Kind::Pad && !equalPoint(item.landing,{}))) return false;
        if (item.mate) {
            const auto mate=doc.items.find(item.mate);
            if (mate==doc.items.end() || !sameItem(mirrorItem(item,item.pairMode),mate->second)) return false;
        }
    }
    return true;
}
bool replaceProp(Item& item,const std::string& prop,Point oldSize,Point newSize) {
    if (item.kind!=Kind::Prop || !assetId(prop) || !similarSize(oldSize,newSize)) return false;
    item.prop=prop;
    return true;
}

std::optional<Hit> cast(const Round& map,Point from,Point to,Id ignore,Id ignoreMate) {
    using Collision=district::WorldCollision;
    const Point delta=difference(to,from);
    const int parts=std::clamp(int(std::ceil(std::max(std::abs(delta.x),std::abs(delta.y))/5.f)),1,1024);
    Point a=from;
    for (int i=1;i<=parts;++i) {
        const Point b=along(from,delta,float(i)/parts);
        std::optional<Hit> hit;
        float best=1.f;
        auto visit=[&](const Collision::Face& face,Id owner) {
            if (owner && (owner==ignore || owner==ignoreMate)) return;
            const float t=Collision::segmentFraction(face,a,b);
            if (t<0 || t>best || (hit && t==best)) return;
            Point normal=cross(difference(face.b,face.a),difference(face.c,face.a));
            const float length=std::sqrt(dot(normal,normal));
            if (!(length>0)) return;
            best=t;
            hit=Hit{along(a,difference(b,a),t),along({},normal,1.f/length),(i-1+t)/parts,owner};
        };
        map.floor.rayFaces(a,b,[&](const auto& f){visit(f,0);});
        map.collision.editorRayFaces(a,b,visit);
        if (hit) return hit;
        a=b;
    }
    return {};
}

bool permitted(const Hit& hit,const std::vector<Surface>& surfaces) {
    if (hit.normal.z<.65f) return false;
    return hit.owner || std::any_of(surfaces.begin(),surfaces.end(),[&](const Surface& s){return s.contains(hit.pos);});
}
std::vector<district::WorldCollision::Face> transformedFaces(
    const std::vector<district::WorldCollision::Face>& local,const Item& item) {
    const float cosine=std::cos(item.yaw),sine=std::sin(item.yaw);
    auto transform=[&](Point p) {
        if (item.reflected) p.y=-p.y;
        return Point{item.pos.x+cosine*p.x-sine*p.y,item.pos.y+sine*p.x+cosine*p.y,item.pos.z+p.z};
    };
    std::vector<district::WorldCollision::Face> out;
    out.reserve(local.size());
    for (const auto& f:local) {
        const Point a=transform(f.a),b=transform(f.b),c=transform(f.c);
        out.push_back(item.reflected ? district::WorldCollision::Face{a,c,b} : district::WorldCollision::Face{a,b,c});
    }
    return out;
}

void History::reset(Document loaded) {
    doc=std::move(loaded);
    past.clear(); future.clear();
    nextId=doc.items.empty() ? 1 : doc.items.rbegin()->first+1;
}
void History::apply(const Edit& edit,bool forward) {
    doc.symmetry=forward ? edit.after : edit.before;
    for (const auto& change:edit.items) {
        const auto& src=forward ? change.before : change.after;
        const auto& dst=forward ? change.after : change.before;
        if (dst) doc.items.insert_or_assign(dst->id,*dst);
        else if (src) doc.items.erase(src->id);
    }
}
const Edit* History::commit(Edit edit) {
    if (edit.items.empty() && edit.before==edit.after) return nullptr;
    apply(edit,true);
    if (past.size()>=128) past.erase(past.begin());
    past.push_back(std::move(edit)); future.clear();
    return &past.back();
}
const Edit* History::undo() {
    if (past.empty()) return nullptr;
    future.push_back(std::move(past.back())); past.pop_back();
    apply(future.back(),false); return &future.back();
}
const Edit* History::redo() {
    if (future.empty()) return nullptr;
    past.push_back(std::move(future.back())); future.pop_back();
    apply(past.back(),true); return &past.back();
}
}
