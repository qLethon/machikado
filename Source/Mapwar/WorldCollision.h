#pragma once

#include "DistrictCollisionInput.h"
#include "PulseTrail.h"
#include "StreetRoutes.h"
#include "BuilderVolumes.h"
#include <cstdint>
#include <limits>
#include <map>
#include <unordered_map>
#include <vector>

namespace district {

enum class SurfaceUse : uint8_t { Always, Indoor, ClosedDoor };
inline bool visibleSurface(SurfaceUse use,bool explore) {
    return use==SurfaceUse::Always || (explore ? use==SurfaceUse::Indoor : use==SurfaceUse::ClosedDoor);
}

// Two-sided surfaces in district metres. The same indexed triangles feed collision and its visualizer.
class WorldCollision {
    friend struct PreparedDistrict;
public:
    struct Face { Point a,b,c; };
    enum class EditorUse { Solid, PlayerOnly, PickOnly };
    std::map<uint32_t,BuilderVolume> builderVolumes;
    std::vector<Face> faces;
    std::vector<uint8_t> blocked;
    std::vector<SurfaceUse> faceUse;
    float waterCeiling=std::numeric_limits<float>::infinity();
    static constexpr float skin=.001f;
    static constexpr float stepHeight=.34f;
    bool active() const { return !bins.empty(); }

    template<class MeshType>
    void build(const MeshType& mesh,size_t firstRoadBatch,std::vector<uint8_t> exclusions,
               const std::vector<SurfaceUse>& batchUse={},int width=grid) {
        halfSize=width;
        binCount=int(std::ceil(2.f*width/binWidth));
        faces.clear(); bins.assign(binCount*binCount,{});
        editorObjects.clear(); editorBins.clear(); builderVolumes.clear();
        faceUse.clear();
        indoorBins.assign(batchUse.empty() ? 0 : binCount*binCount,0);
        blocked=std::move(exclusions);
        if (blocked.size()!=size_t(width*width)) blocked.assign(width*width,0);
        for (size_t batch=1;batch<std::min(firstRoadBatch,mesh.batch.size());++batch) {
            if (batch==7) continue; // Transparent intersecting tree cards don't describe solid surfaces.
            const auto& vertices=mesh.batch[batch];
            for (size_t i=0;i+2<vertices.size();i+=3) {
                const auto& a=vertices[i]; const auto& b=vertices[i+1]; const auto& c=vertices[i+2];
                if (collisionInput::bankFace(batch,a,b,c,collisionInput::bridgeBankUV)) continue;
                add({{a.x,a.y,a.z},{b.x,b.y,b.z},{c.x,c.y,c.z}},
                    batch<batchUse.size() ? batchUse[batch] : SurfaceUse::Always);
            }
        }
        if (mesh.batch.size()>8 && mesh.batch[8].empty()) {
            collisionInput::forEachTreeTrunk(mesh.batch[7],[&](float x,float y,float z,float top,float radius) {
                constexpr int sides=8;
                std::array<Point,sides> ring;
                for (int i=0;i<sides;++i) {
                    const float a=i*(6.283185307f/sides);
                    ring[i]={x+radius*std::cos(a),y+radius*std::sin(a),z};
                }
                for (int i=0;i<sides;++i) {
                    const Point a=ring[i], b=ring[(i+1)%sides];
                    const Point ta{a.x,a.y,top},tb{b.x,b.y,top};
                    add({a,b,tb}); add({a,tb,ta}); add({{x,y,top},ta,tb});
                }
            });
        }
    }

    template<class Emit>
    void nearby(float x,float y,float radius,Emit emit,bool explore=false) const {
        query(x-radius,y-radius,x+radius,y+radius,explore,[&](const Face& f){emit(f);return false;});
    }

    // Static district faces/caches remain untouched. A bin entry groups a
    // placed object's triangles so removal touches only that object's bins.
    void setEditorObject(uint32_t id,std::vector<Face> geometry,EditorUse use=EditorUse::Solid) {
        if (!id || !active()) return;
        if (const auto old=editorObjects.find(id);old!=editorObjects.end()) {
            for (const int cell:old->second.cells) {
                auto bin=editorBins.find(cell);
                bin->second.erase(id);
                if (bin->second.empty()) editorBins.erase(bin);
            }
            editorObjects.erase(old);
        }
        if (geometry.empty()) return;
        auto& object=editorObjects[id];
        object.use=use;
        object.faces=std::move(geometry);
        for (uint32_t i=0;i<object.faces.size();++i) {
            const auto& f=object.faces[i];
            if (!validFace(f)) continue;
            for (int y=bin(minY(f));y<=bin(maxY(f));++y)
                for (int x=bin(minX(f));x<=bin(maxX(f));++x) {
                    const int cell=y*binCount+x;
                    auto& indices=editorBins[cell][id];
                    if (indices.empty()) object.cells.push_back(cell);
                    indices.push_back(i);
                }
        }
    }
    void setBuilderVolume(uint32_t id,const BuilderVolume& volume={}) {
        builderVolumes.erase(id);
        if (!validVolume(volume)) { setEditorObject(id,{}); return; }
        builderVolumes.emplace(id,volume);
        const auto ring=volumeRing(volume,float(halfSize));
        const int count=volume.kind==VolumeKind::WallCylinder ? 32 : 4;
        const float height=std::min(volume.size.z,4096.f);
        const Point upper{volume.pos.x,volume.pos.y,volume.pos.z+height};
        std::vector<Face> geometry;
        geometry.reserve(count*4);
        for (int i=0;i<count;++i) {
            const auto a=ring[i],b=ring[(i+1)%count];
            const Point A{a.x,a.y,upper.z},B{b.x,b.y,upper.z};
            geometry.insert(geometry.end(),{{a,b,B},{a,B,A},{upper,A,B},{volume.pos,b,a}});
        }
        setEditorObject(id,std::move(geometry),volume.kind==VolumeKind::FallBox ? EditorUse::PickOnly : EditorUse::PlayerOnly);
    }
    template<class Emit>
    void editorRayFaces(Point a,Point b,Emit emit) const {
        const float x0=std::min(a.x,b.x),y0=std::min(a.y,b.y),x1=std::max(a.x,b.x),y1=std::max(a.y,b.y);
        queryStatic(x0,y0,x1,y1,true,[&](const Face& f){emit(f,0);return false;});
        queryEditor(x0,y0,x1,y1,[&](const Face& f,uint32_t id){emit(f,id);return false;});
    }
    static float segmentFraction(const Face& f,Point a,Point b) {
        const Point d=difference(b,a),e=difference(f.b,f.a),g=difference(f.c,f.a);
        const Point h=cross(d,g);
        const double det=dot(e,h);
        if (std::abs(det)<1.e-9) return -1.f;
        const Point start=difference(a,f.a),s=cross(start,e);
        const double u=dot(start,h)/det,v=dot(d,s)/det;
        if (u<0 || v<0 || u+v>1) return -1.f;
        const double t=dot(g,s)/det;
        return t>=0 && t<=1 ? float(t) : -1.f;
    }

    bool nearIndoor(float x,float y,float reach) const {
        if (indoorBins.empty()) return false;
        for (int row=bin(y-reach);row<=bin(y+reach);++row)
            for (int col=bin(x-reach);col<=bin(x+reach);++col)
                if (indoorBins[row*binCount+col]) return true;
        return false;
    }

    bool hasIndoorFooting(Point feet,float radius,float tolerance) const {
        if (!nearIndoor(feet.x,feet.y,radius)) return false;
        return query(feet.x-radius,feet.y-radius,feet.x+radius,feet.y+radius,true,[&](const Face& f) {
            const Point n=cross(difference(f.b,f.a),difference(f.c,f.a));
            if (n.z*n.z < .49f*(n.x*n.x+n.y*n.y)) return false;
            return touches(slice(f,feet.z-tolerance,feet.z+tolerance),feet.x,feet.y,radius*radius);
        });
    }

    // Inside a mapped room, a street sampled at the same XY can lie above the
    // current storey. Leave the outdoor terrain in charge elsewhere.
    float roomGround(float x,float y,float feet,float street) const {
        if (street<=feet+.02f || !nearIndoor(x,y,0)) return street;
        float support=-std::numeric_limits<float>::infinity();
        bool cover=false;
        queryStatic(x,y,x,y,true,[&](const Face& f) {
            if (faceUse[&f-faces.data()]!=SurfaceUse::Indoor) return false;
            const Point n=cross(difference(f.b,f.a),difference(f.c,f.a));
            if (std::abs(n.z)<.7f*std::hypot(n.x,n.y) || std::abs(n.z)<1.e-7f) return false;
            const double dx=x-f.a.x,dy=y-f.a.y;
            const double u=(dx*(f.c.y-f.a.y)-dy*(f.c.x-f.a.x))/n.z;
            const double v=(dy*(f.b.x-f.a.x)-dx*(f.b.y-f.a.y))/n.z;
            if (u<-.000001 || v<-.000001 || u+v>1.000001) return false;
            const float z=float(f.a.z+u*(f.b.z-f.a.z)+v*(f.c.z-f.a.z));
            if (z<=feet+.06f) support=std::max(support,z);
            else if (z>feet+1.f) cover=true;
            return false;
        });
        return cover && std::isfinite(support) ? std::min(street,support) : street;
    }

    bool fits(float x,float y,float bottom,float top,float radius,bool explore=false,bool forPlayer=true) const {
        if (std::max(std::abs(x),std::abs(y))+radius>halfSize) return false;
        if (forPlayer) for (const auto& [id,v]:builderVolumes)
            if (v.kind!=VolumeKind::FallBox && touchesVolume(v,x,y,bottom+skin,top-skin,0)) return false;
        const float rr=radius*radius;
        if (bottom<=waterCeiling && water(x-radius,y-radius,x+radius,y+radius,[&](const Polygon& p){return touches(p,x,y,rr);})) return false;
        return !overlapsFaces(x,y,bottom+skin,top-skin,radius,explore,forPlayer);
    }

    // Sweep the complete disk along its path, then project remaining movement along the contact plane.
    Point moveHorizontal(Point feet,float height,float radius,float dx,float dy,bool explore=false) const {
        for (int pass=0;pass<3;++pass) {
            const float length=std::hypot(dx,dy);
            if (length<skin*.1f) break;
            Hit hit;
            if (dx>0) hit.record((halfSize-radius-feet.x)/dx,-1,0);
            if (dx<0) hit.record((-halfSize+radius-feet.x)/dx,1,0);
            if (dy>0) hit.record((halfSize-radius-feet.y)/dy,0,-1);
            if (dy<0) hit.record((-halfSize+radius-feet.y)/dy,0,1);
            const float x0=std::min(feet.x,feet.x+dx)-radius,y0=std::min(feet.y,feet.y+dy)-radius;
            const float x1=std::max(feet.x,feet.x+dx)+radius,y1=std::max(feet.y,feet.y+dy)+radius;
            auto cast=[&](const Polygon& p) {
                sweepPolygon(p,feet.x,feet.y,dx,dy,radius,hit);
                return false;
            };
            if (feet.z<=waterCeiling) water(x0,y0,x1,y1,cast);
            query(x0,y0,x1,y1,explore,[&](const Face& f) {
                return cast(slice(f,feet.z+skin,feet.z+height-skin));
            });
            const float t=hit.t<1 ? std::max(0.f,hit.t-skin/length) : 1.f;
            feet.x+=dx*t; feet.y+=dy*t;
            if (hit.t>=1) break;
            const float into=dx*hit.nx+dy*hit.ny;
            dx=(dx-hit.nx*into)*(1-t);
            dy=(dy-hit.ny*into)*(1-t);
        }
        return feet;
    }

    // An ordinary grounded stride can climb a sill or tread. Check the entire
    // body on the way up, across and down, and require support at the far side.
    Point walkIndoorStep(Point feet,Point moved,float height,float radius,float dx,float dy,bool furnishedArena=false) const {
        const float distance=std::hypot(dx,dy);
        if (distance<=skin || (!furnishedArena && !nearIndoor(feet.x,feet.y,radius+distance))) return moved;
        const float advance=(moved.x-feet.x)*dx+(moved.y-feet.y)*dy;
        if (advance>=(distance-skin)*distance) return moved;
        const float lift=moveVertical(feet,height,radius,stepHeight,true);
        if (lift<=skin) return moved;
        Point raised=feet;
        raised.z+=lift;
        raised=moveHorizontal(raised,height,radius,dx,dy,true);
        if ((raised.x-feet.x)*dx+(raised.y-feet.y)*dy<=advance+skin*distance) return moved;
        const float drop=moveVertical(raised,height,radius,-lift-2*skin,true);
        if (lift+drop<=skin) return moved;
        raised.z+=drop;
        return raised;
    }

    // Sweep just the leading circular cap. This also handles roofs, lintels and standing up under a beam.
    float moveVertical(Point feet,float height,float radius,float dz,bool explore=false,bool forPlayer=true) const {
        if (dz==0) return 0;
        const float cap=dz<0 ? feet.z : feet.z+height;
        const auto obstructed=[&](float travel) {
            const float end=cap+travel;
            return travel<0 ? overlapsFaces(feet.x,feet.y,end+skin,cap+skin,radius,explore,forPlayer) :
                              overlapsFaces(feet.x,feet.y,cap-skin,end-skin,radius,explore,forPlayer);
        };
        if (!obstructed(dz)) return dz;
        float lo=0,hi=1;
        for (int i=0;i<12 && (hi-lo)*std::abs(dz)>.0005f;++i) {
            const float t=(lo+hi)*.5f;
            if (obstructed(dz*t)) hi=t; else lo=t;
        }
        return std::copysign(std::max(0.f,std::abs(dz)*lo-skin),dz);
    }

    Point contactNormal(Point a,Point b) const {
        Point normal{};
        if (!active()) return normal;
        query(std::min(a.x,b.x),std::min(a.y,b.y),std::max(a.x,b.x),std::max(a.y,b.y),false,[&](const Face& f) {
            if (!intersectsSegment(f,a,b)) return false;
            normal=cross(difference(f.b,f.a),difference(f.c,f.a));
            const float length=std::sqrt(dot(normal,normal));
            if (length<1.e-6f) return false;
            normal=along({},normal,(dot(normal,difference(b,a))>0 ? -1.f : 1.f)/length);
            return true;
        },false);
        return normal;
    }
    bool clearSegment(Point a,Point b,bool explore=false) const {
        if (std::max({std::abs(a.x),std::abs(a.y),std::abs(b.x),std::abs(b.y)})>=halfSize) return false;
        const Point d=difference(b,a);
        // Short sections avoid visiting every bin in the bounding box of a long diagonal.
        const int steps=std::max(1,int(std::ceil(std::max(std::abs(d.x),std::abs(d.y))/binWidth)));
        Point p=a;
        for (int i=1;i<=steps;++i) {
            const Point q=along(a,d,float(i)/steps);
            if (query(std::min(p.x,q.x),std::min(p.y,q.y),std::max(p.x,q.x),std::max(p.y,q.y),explore,
                      [&](const Face& f) { return intersectsSegment(f,p,q); },false)) return false;
            p=q;
        }
        return true;
    }

private:
    int halfSize=grid;
    int binCount=100;
    static constexpr float binWidth=5.f;
    std::vector<std::vector<uint32_t>> bins;
    std::vector<uint8_t> indoorBins;
    struct EditorObject { std::vector<Face> faces; std::vector<int> cells; EditorUse use=EditorUse::Solid; };
    std::unordered_map<uint32_t,EditorObject> editorObjects;
    std::unordered_map<int,std::map<uint32_t,std::vector<uint32_t>>> editorBins;
    struct Polygon { std::array<Point,8> v; int count=0; };
    struct Hit {
        float t=1,nx=0,ny=0;
        void record(float fraction,float x,float y) {
            if (fraction>=-.00001f && fraction<t) { t=std::max(0.f,fraction); nx=x; ny=y; }
        }
    };
    int bin(float coordinate) const {
        return int(std::clamp((coordinate+halfSize)/binWidth,0.f,float(binCount-1)));
    }
    static float minX(const Face& f) { return std::min({f.a.x,f.b.x,f.c.x}); }
    static float minY(const Face& f) { return std::min({f.a.y,f.b.y,f.c.y}); }
    static float maxX(const Face& f) { return std::max({f.a.x,f.b.x,f.c.x}); }
    static float maxY(const Face& f) { return std::max({f.a.y,f.b.y,f.c.y}); }
    bool validFace(const Face& f) const {
        if (!std::isfinite(f.a.x+f.a.y+f.a.z+f.b.x+f.b.y+f.b.z+f.c.x+f.c.y+f.c.z) ||
            minX(f)>halfSize || maxX(f)<-halfSize || minY(f)>halfSize || maxY(f)<-halfSize) return false;
        const Point n=cross(difference(f.b,f.a),difference(f.c,f.a));
        return dot(n,n)>=1.e-16f;
    }
    void add(Face f,SurfaceUse use=SurfaceUse::Always) {
        if (!validFace(f)) return;
        const uint32_t id=uint32_t(faces.size());
        faces.push_back(f);
        if (!indoorBins.empty()) faceUse.push_back(use);
        for (int y=bin(minY(f));y<=bin(maxY(f));++y)
            for (int x=bin(minX(f));x<=bin(maxX(f));++x) {
                bins[y*binCount+x].push_back(id);
                if (use!=SurfaceUse::Always) indoorBins[y*binCount+x]=1;
            }
    }
    template<class Visit>
    bool queryStatic(float x0,float y0,float x1,float y1,bool explore,Visit&& visit) const {
        if (!active()) return false;
        const int left=bin(x0), bottom=bin(y0), right=bin(x1),top=bin(y1);
        for (int y=bottom;y<=top;++y) for (int x=left;x<=right;++x) {
            for (uint32_t id:bins[y*binCount+x]) {
                if (!faceUse.empty() && !visibleSurface(faceUse[id],explore)) continue;
                const auto& f=faces[id];
                const float fx=minX(f),fy=minY(f);
                // Visit a triangle once, at the first bin shared by the triangle bounds and query.
                if (x!=std::max(left,bin(fx)) || y!=std::max(bottom,bin(fy)) ||
                    fx>x1 || fy>y1 || maxX(f)<x0 || maxY(f)<y0) continue;
                if (visit(f)) return true;
            }
        }
        return false;
    }
    template<class Visit>
    bool queryEditor(float x0,float y0,float x1,float y1,Visit&& visit) const {
        if (editorBins.empty()) return false;
        const int left=bin(x0),bottom=bin(y0),right=bin(x1),top=bin(y1);
        for (int y=bottom;y<=top;++y) for (int x=left;x<=right;++x) {
            const auto bucket=editorBins.find(y*binCount+x);
            if (bucket==editorBins.end()) continue;
            for (const auto& [id,indices]:bucket->second) {
                const auto& geometry=editorObjects.at(id).faces;
                for (const uint32_t index:indices) {
                    const auto& f=geometry[index];
                    const float fx=minX(f),fy=minY(f);
                    if (x!=std::max(left,bin(fx)) || y!=std::max(bottom,bin(fy)) ||
                        fx>x1 || fy>y1 || maxX(f)<x0 || maxY(f)<y0) continue;
                    if (visit(f,id)) return true;
                }
            }
        }
        return false;
    }
    template<class Visit>
    bool query(float x0,float y0,float x1,float y1,bool explore,Visit&& visit,bool forPlayer=true) const {
        return queryStatic(x0,y0,x1,y1,explore,visit) ||
            queryEditor(x0,y0,x1,y1,[&](const Face& f,uint32_t id) {
                const auto kind=editorObjects.at(id).use;
                return (kind==EditorUse::Solid || (forPlayer && kind==EditorUse::PlayerOnly)) && visit(f);
            });
    }
    template<class Visit>
    bool water(float x0,float y0,float x1,float y1,Visit visit) const {
        auto cell=[this](float v){return int(std::clamp(std::floor((v+halfSize)/2),0.f,float(halfSize-1)));};
        for (int row=cell(-y1);row<=cell(-y0);++row) for (int col=cell(x0);col<=cell(x1);++col) {
            if (!blocked[row*halfSize+col]) continue;
            const float x=col*2-halfSize,y=halfSize-row*2;
            Polygon p{{Point{x,y,0},Point{x+2,y,0},Point{x+2,y-2,0},Point{x,y-2,0}},4};
            if (visit(p)) return true;
        }
        return false;
    }
    static Polygon clip(const Polygon& polygon,float level,bool above) {
        Polygon out;
        if (!polygon.count) return out;
        Point a=polygon.v[polygon.count-1];
        bool inside=above ? a.z>=level : a.z<=level;
        for (int i=0;i<polygon.count;++i) {
            const Point b=polygon.v[i];
            const bool next=above ? b.z>=level : b.z<=level;
            if (inside!=next) out.v[out.count++]=along(a,difference(b,a),(level-a.z)/(b.z-a.z));
            if (next) out.v[out.count++]=b;
            a=b; inside=next;
        }
        return out;
    }
    static Polygon slice(const Face& f,float bottom,float top) {
        if (bottom>top || std::max({f.a.z,f.b.z,f.c.z})<bottom || std::min({f.a.z,f.b.z,f.c.z})>top) return {};
        Polygon p{{f.a,f.b,f.c},3};
        if (std::min({f.a.z,f.b.z,f.c.z})<bottom) p=clip(p,bottom,true);
        if (std::max({f.a.z,f.b.z,f.c.z})>top) p=clip(p,top,false);
        return p;
    }
    static bool touches(const Polygon& p,float x,float y,float radiusSquared) {
        if (!p.count) return false;
        bool positive=false,negative=false;
        float twiceArea=0;
        for (int i=0;i<p.count;++i) {
            const Point a=p.v[i], b=p.v[(i+1)%p.count];
            const float ex=b.x-a.x,ey=b.y-a.y,ax=x-a.x,ay=y-a.y;
            const float side=ex*ay-ey*ax;
            positive|=side>0; negative|=side<0;
            twiceArea+=(a.x-p.v[0].x)*(b.y-p.v[0].y)-(a.y-p.v[0].y)*(b.x-p.v[0].x);
            const float len2=ex*ex+ey*ey;
            const float t=len2>0 ? std::clamp((ax*ex+ay*ey)/len2,0.f,1.f) : 0.f;
            const float dx=ax-ex*t,dy=ay-ey*t;
            if (dx*dx+dy*dy<radiusSquared) return true;
        }
        return std::abs(twiceArea)>1.e-9f && !(positive&&negative);
    }
    bool overlapsFaces(float x,float y,float bottom,float top,float r,bool explore,bool forPlayer=true) const {
        return query(x-r,y-r,x+r,y+r,explore,[&](const Face& f){return touches(slice(f,bottom,top),x,y,r*r);},forPlayer);
    }
    static void sweepPolygon(const Polygon& p,float x,float y,float dx,float dy,float radius,Hit& hit) {
        const float speed2=dx*dx+dy*dy;
        for (int i=0;i<p.count;++i) {
            const Point a=p.v[i], b=p.v[(i+1)%p.count];
            const float ax=x-a.x,ay=y-a.y,ex=b.x-a.x,ey=b.y-a.y;
            const float len=std::hypot(ex,ey);
            if (len>1.e-6f) {
                float nx=-ey/len,ny=ex/len;
                if (ax*nx+ay*ny<0) { nx=-nx; ny=-ny; }
                const float speed=dx*nx+dy*ny;
                if (speed < -1.e-7f) {
                    const float t=std::max(0.f,(radius-ax*nx-ay*ny)/speed);
                    const float alongEdge=(ax+dx*t)*ex+(ay+dy*t)*ey;
                    if (alongEdge>=0 && alongEdge<=len*len) hit.record(t,nx,ny);
                }
            }
            const float toward=-(ax*dx+ay*dy);
            if (toward<=0) continue;
            const float discriminant=toward*toward-speed2*(ax*ax+ay*ay-radius*radius);
            if (discriminant<0) continue;
            const float t=std::max(0.f,(toward-std::sqrt(discriminant))/speed2);
            if (t>=hit.t) continue;
            const float nx=ax+t*dx,ny=ay+t*dy,n=std::hypot(nx,ny);
            if (n>1.e-7f) hit.record(t,nx/n,ny/n);
        }
    }
    static bool intersectsSegment(const Face& f,Point a,Point b) {
        return segmentFraction(f,a,b)>=0;
    }
};
}
