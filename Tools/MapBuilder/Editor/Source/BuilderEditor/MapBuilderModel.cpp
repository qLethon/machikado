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
Point OrbitCamera::eye() const {
    const float reach=distance*std::cos(elevation);
    return {pivot.x+reach*std::cos(yaw),pivot.y+reach*std::sin(yaw),pivot.z+distance*std::sin(elevation)};
}
void OrbitCamera::frame(Point centre,float metres) {
    pivot=centre;
    distance=std::clamp(metres,1.f,5000.f);
}
void OrbitCamera::orbit(float dx,float dy) {
    yaw=std::remainder(yaw-dx*.014f,2*district::pi);
    elevation=std::clamp(elevation+dy*.014f,.05f,district::pi/2-.005f);
}
void OrbitCamera::pan(float dx,float dy) {
    const float scale=distance/640.f, c=std::cos(yaw), s=std::sin(yaw);
    pivot.x=std::clamp(pivot.x+scale*(s*dx+c*dy),-4096.f,4096.f);
    pivot.y=std::clamp(pivot.y+scale*(-c*dx+s*dy),-4096.f,4096.f);
}
void OrbitCamera::zoom(int steps) {
    distance=std::clamp(distance*std::pow(.85f,float(std::clamp(steps,-100,100))),1.f,5000.f);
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

Point mirror(Point p,Symmetry mode,Point origin) {
    if (mode==Symmetry::X || mode==Symmetry::Point) p.x=2*origin.x-p.x;
    if (mode==Symmetry::Y || mode==Symmetry::Point) p.y=2*origin.y-p.y;
    return p;
}
namespace {
constexpr float pathMatch=.006f;
float apart(Point a,Point b) {
    const auto d=difference(a,b);
    return std::sqrt(dot(d,d));
}
bool symmetricPortals(const Tunnel& t,Symmetry mode,Point pivot) {
    return mode!=Symmetry::Off && t.path.size()>=2 &&
        apart(mirror(t.path.front(),mode,pivot),t.path.back())<=pathMatch;
}
float onSegment(Point p,Point a,Point b,float& distance) {
    const auto d=difference(b,a);
    const float size=dot(d,d);
    if (size<=0) { distance=apart(p,a); return 0; }
    const float f=std::clamp(dot(difference(p,a),d)/size,0.f,1.f);
    distance=apart(p,along(a,d,f));
    return f;
}
}
std::optional<int> pairedTunnelPoint(const Tunnel& t,int index,Symmetry mode,Point origin) {
    if (index<=0 || index>=int(t.path.size())-1 || !symmetricPortals(t,mode,origin)) return {};
    const auto counterpart=mirror(t.path[index],mode,origin);
    if (apart(t.path[index],counterpart)<=pathMatch) return index;
    int best=-1;
    float nearest=pathMatch;
    for (int i=1;i<int(t.path.size())-1;++i) {
        const float miss=apart(counterpart,t.path[i]);
        if (i!=index && miss<nearest) { nearest=miss; best=i; }
    }
    return best<0 ? std::nullopt : std::optional<int>(best);
}
std::optional<TunnelPointEdit> insertTunnelPoint(const Tunnel& t,int span,Point pick,Symmetry mode,Point origin) {
    if (span<1 || span>=int(t.path.size()) || t.path.size()>=18) return {};
    const auto a=t.path[span-1],b=t.path[span];
    float miss;
    const float f=onSegment(pick,a,b,miss);
    if (miss>pathMatch || f<=0 || f>=1) return {};
    auto p=along(a,difference(b,a),f);
    TunnelPointEdit result{t,span,{}};
    auto& path=result.tunnel.path;
    if (mode!=Symmetry::Off) {
        if (!symmetricPortals(t,mode,origin)) return {};
        const auto reflected=mirror(p,mode,origin);
        const float separation=apart(p,reflected);
        bool addPair=true;
        if (separation<.35f) {
            const auto middle=along(p,difference(reflected,p),.5f);
            float gap=0;
            const float center=onSegment(middle,a,b,gap);
            if (gap<=pathMatch && center>0 && center<1) { p=middle; addPair=false; }
        }
        if (addPair) {
            for (size_t i=1;i+1<path.size();++i)
                if (apart(path[i],reflected)<=pathMatch) { addPair=false; break; }
        }
        if (addPair) {
            int other=-1;
            float otherF=0,nearest=pathMatch;
            // Prefer the corresponding span in reverse order when a route
            // crosses itself and more than one segment contains the point.
            const int reverse=int(path.size())-span;
            for (int i=1;i<int(path.size());++i) {
                float gap=0;
                const float at=onSegment(reflected,path[i-1],path[i],gap);
                if (at>0 && at<1 && (gap<nearest || (gap<=nearest && i==reverse))) {
                    other=i; otherF=at; nearest=gap;
                }
            }
            if (other<0 || path.size()+2>18) return {};
            if (other<span || (other==span && otherF<f)) {
                path.insert(path.begin()+span,p);
                path.insert(path.begin()+other,reflected);
                result.index=span+1;
            } else {
                path.insert(path.begin()+other,reflected);
                path.insert(path.begin()+span,p);
            }
        } else path.insert(path.begin()+span,p);
    } else path.insert(path.begin()+span,p);
    if (!validTunnel(result.tunnel)) return {};
    result.mirrorIndex=pairedTunnelPoint(result.tunnel,result.index,mode,origin);
    return result;
}
Tunnel moveTunnelPoint(const Tunnel& t,int index,Point p,Symmetry mode,Point origin) {
    auto changed=t;
    if (index<0 || index>=int(t.path.size())) return changed;
    const auto* attachment=index==0 ? &t.portals[0] : index+1==int(t.path.size()) ? &t.portals[1] : nullptr;
    if (attachment && *attachment) {
        const auto n=**attachment;
        p=along(p,n,-dot(difference(p,t.path[index]),n)/dot(n,n));
    }
    const auto pair=pairedTunnelPoint(t,index,mode,origin);
    const auto reflected=mirror(p,mode,origin);
    if (pair && *pair==index) p=along(p,difference(reflected,p),.5f);
    else if (pair) changed.path[*pair]=reflected;
    changed.path[index]=p;
    return changed;
}
bool validSymmetryOrigin(Point p) { return finitePoint(p); }
Item mirrorItem(Item item,Symmetry mode) {
    if (mode==Symmetry::Off) return item;
    item.pos=mirror(item.pos,mode,item.pairOrigin);
    if (item.kind==Kind::Pad) item.landing=mirror(item.landing,mode,item.pairOrigin);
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
        close(std::remainder(a.yaw-b.yaw,2*district::pi),0) && std::abs(a.scale-b.scale)<.0001f &&
        a.reflected==b.reflected && a.hollow==b.hollow && a.pairMode==b.pairMode && equalPoint(a.pairOrigin,b.pairOrigin) &&
        (!isBlock(a) || (equalPoint(a.boxSize,b.boxSize) && a.texture==b.texture));
}
bool isBlock(const Item& item) { return item.kind==Kind::Prop && item.prop==terrainBlock; }
float shellThickness(Point size) { return std::min({.25f,size.x*.22f,size.y*.22f,size.z*.22f}); }
bool customBlockTexture(const std::string& name) { return name.starts_with("user-"); }
bool validBlockTexture(const std::string& name) {
    if (!assetId(name) || name.size()>64) return false;
    if (!customBlockTexture(name)) return true;
    return name.size()==37 && std::all_of(name.begin()+5,name.end(),[](unsigned char c) {
        return (c>='a' && c<='f') || (c>='0' && c<='9');
    });
}
Point localScale(const Item& item) {
    return isBlock(item) ? along({},item.boxSize,item.scale) : Point{item.scale,item.scale,item.scale};
}
bool validBox(const Item& item) {
    const auto side=localScale(item);
    const auto valid=[](float value) { return value>=minBoxEdge && value<=maxBoxEdge; };
    return valid(item.boxSize.x) && valid(item.boxSize.y) && valid(item.boxSize.z) &&
        valid(side.x) && valid(side.y) && valid(side.z) && validBlockTexture(item.texture);
}
TunnelGeometry makeDocumentTunnels(const Document& doc) {
    // The saved endpoint is on the face that was clicked. If it is on
    // the outside of a hollow block and the route approaches from outside,
    // the lining has to reach through the wall to the opposite face.
    TunnelSleeves sleeves;
    for (const auto& [id,t]:doc.tunnels) {
        if (!validTunnel(t)) continue;
        for (size_t end=0;end<2;++end) {
            if (!t.portals[end]) continue;
            const auto p=end ? t.path.back() : t.path.front();
            const auto neighbour=t.path[end ? t.path.size()-2 : 1];
            auto normal=*t.portals[end];
            const float aim=district::dot(normal,district::difference(p,neighbour));
            if (std::abs(aim)<.0001f) continue;
            if (aim<0) normal=district::along({},normal,-1);
            for (const auto& [itemId,item]:doc.items) {
                if (!item.hollow || !isBlock(item)) continue;
                const auto size=localScale(item);
                const float c=std::cos(item.yaw),s=std::sin(item.yaw);
                const Point d=district::difference(p,item.pos);
                const float pos[]={c*d.x+s*d.y,-s*d.x+c*d.y,d.z-size.z*.5f};
                const float n[]={c*normal.x+s*normal.y,-s*normal.x+c*normal.y,normal.z};
                const float half[]={size.x*.5f,size.y*.5f,size.z*.5f};
                constexpr float faceTolerance=.012f;
                for (int axis=0;axis<3;++axis) {
                    const int u=(axis+1)%3,v=(axis+2)%3;
                    if (std::abs(n[axis])<.9999f || std::abs(pos[u])>half[u]+faceTolerance ||
                        std::abs(pos[v])>half[v]+faceTolerance) continue;
                    const float depth=half[axis]+std::copysign(1.f,n[axis])*pos[axis];
                    const float wall=shellThickness(size);
                    if (std::abs(depth)>faceTolerance && std::abs(depth-wall)>faceTolerance) continue;
                    const float reach=(wall-depth)/std::abs(n[axis]);
                    auto& sleeve=sleeves[id][end];
                    if (!sleeve || reach>sleeve->depth) {
                        sleeve=TunnelRoomJoin{std::max(0.f,reach),axis!=2 ?
                            std::optional<float>(item.pos.z+wall) : std::nullopt};
                    }
                }
            }
        }
    }
    return makeTunnels(doc.tunnels,sleeves);
}
bool validDocument(const Document& doc) {
    if (!assetId(doc.stage) || doc.items.size()>4096 || unsigned(doc.symmetry)>unsigned(Symmetry::Point) ||
        (doc.symmetryOrigin && !validSymmetryOrigin(*doc.symmetryOrigin))) return false;
    for (const auto& [id,item]:doc.items) {
        if (id!=item.id || !id || id>1000000000 || item.mate==id || unsigned(item.kind)>unsigned(Kind::Antenna) ||
            (item.kind==Kind::Antenna && item.mate) ||
            !finitePoint(item.pos) || !finitePoint(item.landing) || !close(item.surfaceZ,item.pos.z) ||
            !std::isfinite(item.yaw) || std::abs(item.yaw)>district::pi+.001f ||
            !std::isfinite(item.scale) || item.scale<minPropScale ||
            item.scale>(propVolume(item.prop)!=district::VolumeKind::None ? district::maxVolumeScale : maxPropScale) ||
            (isBlock(item) ? !validBox(item) : item.hollow) ||
            !validSymmetryOrigin(item.pairOrigin) || (!item.mate && !equalPoint(item.pairOrigin,{})) ||
            unsigned(item.pairMode)>unsigned(Symmetry::Point) || (item.mate!=0)!=(item.pairMode!=Symmetry::Off) ||
            (item.kind==Kind::Prop ? !assetId(item.prop) : (!item.prop.empty() || item.reflected || item.scale!=1.f)) ||
            (item.kind!=Kind::Pad && !equalPoint(item.landing,{}))) return false;
        if (item.mate) {
            const auto mate=doc.items.find(item.mate);
            if (mate==doc.items.end() || !sameItem(mirrorItem(item,item.pairMode),mate->second)) return false;
        }
    }
    if (std::count_if(doc.items.begin(),doc.items.end(),[](const auto& entry){return entry.second.kind==Kind::Antenna;})>1)
        return false;
    if (doc.tunnels.size()>24) return false;
    for (const auto& [id,t]:doc.tunnels)
        if (id!=t.id || doc.items.contains(id) || !validTunnel(t) || !validBlockTexture(t.texture) ||
            !validBlockTexture(t.floorTexture) || !validBlockTexture(t.ceilingTexture)) return false;
    return true;
}
bool replaceProp(Item& item,const std::string& prop,Point oldSize,Point newSize) {
    if (item.kind!=Kind::Prop || !assetId(prop) || !similarSize(oldSize,newSize)) return false;
    item.prop=prop;
    if (!isBlock(item)) item.hollow=false;
    return true;
}

std::optional<Hit> cast(const Round& map,Point from,Point to,Id ignore,Id ignoreMate,
                        const district::WorldCollision* stagePick,bool pickVolumes) {
    using Collision=district::WorldCollision;
    const Point delta=difference(to,from);
    const int parts=std::clamp(int(std::ceil(std::max(std::abs(delta.x),std::abs(delta.y))/5.f)),1,1024);
    Point a=from;
    for (int i=1;i<=parts;++i) {
        const Point b=along(from,delta,float(i)/parts);
        std::optional<Hit> hit;
        float best=1.f;
        auto visit=[&](const Collision::Face& face,Id owner) {
            if (owner && (owner==ignore || owner==ignoreMate ||
                (!pickVolumes && map.collision.builderVolumes.contains(owner)))) return;
            const float t=Collision::segmentFraction(face,a,b);
            if (t<0 || t>best || (hit && t==best)) return;
            Point normal=cross(difference(face.b,face.a),difference(face.c,face.a));
            const float length=std::sqrt(dot(normal,normal));
            if (!(length>0)) return;
            best=t;
            hit=Hit{along(a,difference(b,a),t),along({},normal,1.f/length),(i-1+t)/parts,owner};
        };
        map.floor.rayFaces(a,b,[&](const auto& f){visit(f,0);});
        if (stagePick) {
            stagePick->editorRayFaces(a,b,visit);
            map.collision.editorRayFaces(a,b,[&](const Collision::Face& f,Id id){if (id) visit(f,id);});
        } else map.collision.editorRayFaces(a,b,visit);
        if (hit) return hit;
        a=b;
    }
    return {};
}

bool permitted(const Hit& hit,const std::vector<Surface>& surfaces) {
    if (hit.normal.z<.65f) return false;
    return hit.owner || std::any_of(surfaces.begin(),surfaces.end(),[&](const Surface& s){return s.contains(hit.pos);});
}
RailSocket worldRailSocket(const Item& item,const RailSocket& socket) {
    const float c=std::cos(item.yaw),s=std::sin(item.yaw);
    auto rotate=[&](Point p) {
        if (item.reflected) p.y=-p.y;
        return Point{c*p.x-s*p.y,s*p.x+c*p.y,p.z};
    };
    return {along(item.pos,rotate(socket.pos),item.scale),rotate(socket.out),rotate(socket.up)};
}
bool railJoined(const RailSocket& a,const RailSocket& b) {
    const auto offset=difference(a.pos,b.pos);
    return dot(offset,offset)<.03f*.03f && dot(a.out,b.out)<-.999f && dot(a.up,b.up)>.999f;
}
std::optional<Item> alignRail(Item item,const RailSocket& local,const RailSocket& target) {
    Item rotationOnly; rotationOnly.reflected=item.reflected; rotationOnly.scale=item.scale;
    const auto source=worldRailSocket(rotationOnly,local);
    const bool vertical=std::hypot(source.out.x,source.out.y)<.01f;
    const Point from=vertical ? source.up : source.out;
    const Point to=vertical ? target.up : along({},target.out,-1.f);
    if (std::hypot(to.x,to.y)<.01f) return {};
    item.yaw=std::remainder(std::atan2(to.y,to.x)-std::atan2(from.y,from.x),2*district::pi);
    rotationOnly.yaw=item.yaw;
    item.pos=difference(target.pos,worldRailSocket(rotationOnly,local).pos);
    item.surfaceZ=item.pos.z;
    if (!railJoined(worldRailSocket(item,local),target)) return {};
    return item;
}
std::vector<district::WorldCollision::Face> transformedFaces(
    const std::vector<district::WorldCollision::Face>& local,const Item& item) {
    const float cosine=std::cos(item.yaw),sine=std::sin(item.yaw);
    const Point size=localScale(item);
    auto transform=[&](Point p) {
        p={p.x*size.x,p.y*size.y,p.z*size.z};
        if (item.reflected) p.y=-p.y;
        return along(item.pos,{cosine*p.x-sine*p.y,sine*p.x+cosine*p.y,p.z},1.f);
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
    if (!doc.tunnels.empty()) nextId=std::max(nextId,doc.tunnels.rbegin()->first+1);
}
void History::apply(const Edit& edit,bool forward) {
    doc.symmetry=forward ? edit.after : edit.before;
    if (edit.origin) doc.symmetryOrigin=forward ? edit.origin->after : edit.origin->before;
    if (edit.tunnel) {
        const auto& src=forward ? edit.tunnel->before : edit.tunnel->after;
        const auto& dst=forward ? edit.tunnel->after : edit.tunnel->before;
        if (dst) doc.tunnels.insert_or_assign(dst->id,*dst);
        else if (src) doc.tunnels.erase(src->id);
    }
    for (const auto& change:edit.items) {
        const auto& src=forward ? change.before : change.after;
        const auto& dst=forward ? change.after : change.before;
        if (dst) doc.items.insert_or_assign(dst->id,*dst);
        else if (src) doc.items.erase(src->id);
    }
}
const Edit* History::commit(Edit edit) {
    if (edit.items.empty() && edit.before==edit.after && !edit.origin && !edit.tunnel) return nullptr;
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
