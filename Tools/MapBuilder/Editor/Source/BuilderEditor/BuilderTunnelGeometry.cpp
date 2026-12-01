#include "BuilderTunnelGeometry.h"

namespace mapbuilder {
namespace {
using district::Point;
using district::Vertex;
using district::along;
using district::cross;
using district::difference;
using district::dot;
Point point(const Vertex& v) { return {v.x,v.y,v.z}; }
float length(Point p) { return std::sqrt(dot(p,p)); }
Point unit(Point p) { const float d=length(p); return d>.00001f ? along({},p,1/d) : Point{}; }
Point mix(Point a,Point b,float w) { return along(a,difference(b,a),w); }
Point side(Point direction) {
    const Point d=cross({0,0,1},direction);
    return length(d)>.0001f ? unit(d) : Point{1,0,0};
}
bool samePlanePorts(const Tunnel& t) {
    return t.portals[0] && t.portals[1] && dot(*t.portals[0],*t.portals[1])>.995f &&
        std::abs(dot(difference(t.path.back(),t.path.front()),*t.portals[0]))<.035f;
}
using Ring=std::array<Point,4>;
Ring ring(Point centre,Point tangent,Point previous,float width,float height) {
    const Point across=side(tangent),up=unit(cross(tangent,across));
    const float w=(width*.5f)/std::max(.62f,std::abs(dot(across,side(previous))));
    const float h=(height*.5f)/std::max(.72f,std::abs(dot(up,unit(cross(previous,side(previous))))));
    return {along(along(centre,across,-w),up,-h),along(along(centre,across,w),up,-h),
        along(along(centre,across,w),up,h),along(along(centre,across,-w),up,h)};
}
TunnelCut hull(const Ring& a,const Ring& b) {
    std::array<Point,8> p;
    std::copy(a.begin(),a.end(),p.begin());
    std::copy(b.begin(),b.end(),p.begin()+4);
    TunnelCut cut{p[0],p[0],{}};
    for (const auto v:p) {
        auto& l=cut.low; auto& h=cut.high;
        l={std::min(l.x,v.x),std::min(l.y,v.y),std::min(l.z,v.z)};
        h={std::max(h.x,v.x),std::max(h.y,v.y),std::max(h.z,v.z)};
    }
    for (int i=0;i<8;++i) for (int j=i+1;j<8;++j) for (int k=j+1;k<8;++k) {
        Point normal=unit(cross(difference(p[j],p[i]),difference(p[k],p[i])));
        if (length(normal)<.9f) continue;
        float d=dot(normal,p[i]);
        float lo=0,hi=0;
        for (const auto v:p) { const float e=dot(normal,v)-d; lo=std::min(lo,e); hi=std::max(hi,e); }
        if (lo<-.0004f && hi>.0004f) continue;
        if (hi>.0004f) { normal=along({},normal,-1); d=-d; }
        if (std::none_of(cut.planes.begin(),cut.planes.end(),[&](const auto& q) {
            return dot(q.normal,normal)>.999999f && std::abs(q.offset-d)<.002f;
        })) cut.planes.push_back({normal,d});
    }
    return cut;
}
Vertex mix(Vertex a,Vertex b,float w) {
    const auto p=mix(point(a),point(b),w),n=unit(mix(Point{a.nx,a.ny,a.nz},Point{b.nx,b.ny,b.nz},w));
    return {p.x,p.y,p.z,a.u+(b.u-a.u)*w,a.v+(b.v-a.v)*w,n.x,n.y,n.z};
}
using Polygon=std::vector<Vertex>;
bool overlaps(const TunnelCut& c,const Polygon& p) {
    for (int axis=0;axis<3;++axis) {
        auto coord=[axis](Point q){ return axis==0 ? q.x : axis==1 ? q.y : q.z; };
        if (std::all_of(p.begin(),p.end(),[&](const auto& v){return coord(point(v))<coord(c.low)-.002f;}) ||
            std::all_of(p.begin(),p.end(),[&](const auto& v){return coord(point(v))>coord(c.high)+.002f;})) return false;
    }
    return true;
}
bool subtract(const TunnelCut& cut,const Polygon& polygon,std::vector<Polygon>& output,float inset) {
    if (!overlaps(cut,polygon)) { output.push_back(polygon); return false; }
    auto signedDistance=[&](const TunnelPlane& plane,const Vertex& v) {
        return dot(plane.normal,point(v))-plane.offset+inset;
    };
    for (const auto& plane:cut.planes) {
        if (std::all_of(polygon.begin(),polygon.end(),[&](const auto& v){return signedDistance(plane,v)>0;})) {
            output.push_back(polygon); return false;
        }
    }
    Polygon inside=polygon;
    std::vector<Polygon> rest;
    for (const auto& plane:cut.planes) {
        if (inside.size()<3) { output.push_back(polygon); return false; }
        Polygon keep,discard;
        auto a=inside.back();
        float da=signedDistance(plane,a);
        for (const auto b:inside) {
            const float db=signedDistance(plane,b);
            if ((da<=0)!=(db<=0)) {
                const auto v=mix(a,b,da/(da-db));
                keep.push_back(v); discard.push_back(v);
            }
            (db<=0 ? keep : discard).push_back(b);
            a=b; da=db;
        }
        if (discard.size()>=3) rest.push_back(std::move(discard));
        inside=std::move(keep);
    }
    if (inside.size()<3) { output.push_back(polygon); return false; }
    for (auto& p:rest) output.push_back(std::move(p));
    return true;
}
bool applyCuts(std::vector<Vertex>& vertices,const std::vector<TunnelCut>& cuts,size_t ownBegin,size_t ownEnd,float inset) {
    if (cuts.empty() || vertices.empty()) return false;
    std::vector<Vertex> out;
    out.reserve(vertices.size());
    bool changed=false;
    for (size_t i=0;i+2<vertices.size();i+=3) {
        Polygon tri{vertices[i],vertices[i+1],vertices[i+2]};
        std::vector<Polygon> parts{tri};
        for (size_t j=0;j<cuts.size() && !parts.empty();++j) {
            if ((j>=ownBegin && j<ownEnd) || !overlaps(cuts[j],tri)) continue;
            std::vector<Polygon> next;
            for (const auto& p:parts) changed|=subtract(cuts[j],p,next,inset);
            parts=std::move(next);
        }
        for (const auto& p:parts) for (size_t j=1;j+1<p.size();++j) {
            const auto a=point(p[0]),b=point(p[j]),c=point(p[j+1]);
            if (length(cross(difference(b,a),difference(c,a)))>.000002f)
                out.insert(out.end(),{p[0],p[j],p[j+1]});
        }
    }
    if (changed) vertices=std::move(out);
    return changed;
}
}

bool validTunnel(const Tunnel& t) {
    if (!t.id || t.id>1000000000 || t.path.size()<2 || t.path.size()>18) return false;
    if (!(t.width>=minTunnelWidth && t.width<=maxTunnelWidth && t.height>=minTunnelHeight && t.height<=maxTunnelHeight)) return false;
    for (const auto& portal:t.portals) if (portal && !(std::abs(length(*portal)-1)<.003f)) return false;
    for (size_t i=0;i<t.path.size();++i) {
        const auto p=t.path[i];
        if (!(std::abs(p.x)<=2048 && std::abs(p.y)<=2048 && std::abs(p.z)<=1000) ||
            (i && length(difference(p,t.path[i-1]))<.35f)) return false;
        if (i>=2 && dot(unit(difference(p,t.path[i-1])),unit(difference(t.path[i-1],t.path[i-2])))<-.94f) return false;
    }
    if (!t.rounded) {
        std::array<float,18> reach{};
        for (size_t i=1;i+1<t.path.size();++i) {
            const auto a=unit(difference(t.path[i],t.path[i-1])),b=unit(difference(t.path[i+1],t.path[i]));
            const float cos=dot(a,b);
            const auto turn=cross(a,b);
            reach[i]=(t.width*.5f*std::abs(turn.z)+t.height*.5f*std::hypot(turn.x,turn.y))/(1.f+cos);
        }
        for (size_t i=1;i<t.path.size();++i)
            if (reach[i-1]+reach[i]>.001f &&
                reach[i-1]+reach[i]+.025f>=length(difference(t.path[i],t.path[i-1]))) return false;
    }
    if (samePlanePorts(t) && t.path.size()==2 && length(difference(t.path.back(),t.path.front()))<
        (std::abs(t.portals[0]->z)>.7f ? t.height+.2f : t.width+.1f)) return false;
    return true;
}
std::array<Point,4> tunnelPortalOutline(Point centre,Point normal,float width,float height) {
    const auto direction=unit(normal);
    return ring(centre,direction,direction,width,height);
}
std::vector<Point> tunnelPath(const Tunnel& t) {
    if (t.path.size()<3) return t.path;
    std::vector<Point> control{t.path.front()};
    for (size_t i=1;i+1<t.path.size();++i) {
        const auto d=difference(t.path[i+1],control.back());
        const auto v=difference(t.path[i],control.back());
        const auto normal=unit(d);
        const float w=dot(v,normal);
        if (w>0 && w<length(d) && length(cross(v,normal))<.0008f) continue;
        control.push_back(t.path[i]);
    }
    control.push_back(t.path.back());
    if (!t.rounded || control.size()<3) return control;
    std::vector<Point> nodes{control.front()};
    for (size_t i=1;i+1<control.size();++i) {
        const auto a=control[i-1],b=control[i],c=control[i+1];
        const float r=std::min({length(difference(a,b))*.35f,length(difference(c,b))*.35f,6.f});
        const auto left=along(b,unit(difference(a,b)),r),right=along(b,unit(difference(c,b)),r);
        for (int k=0;k<=5;++k) {
            const float w=k/5.f;
            const auto p=mix(mix(left,b,w),mix(b,right,w),w);
            if (length(difference(p,nodes.back()))>.025f) nodes.push_back(p);
        }
    }
    nodes.push_back(control.back());
    return nodes;
}
TunnelGeometry makeTunnels(const std::map<uint32_t,Tunnel>& tunnels,const TunnelSleeves& sleeves) {
    TunnelGeometry out;
    struct Span { size_t firstSurface,cutBegin,cutEnd; std::array<std::vector<Vertex>,3> vertices; };
    std::vector<Span> raw;
    for (const auto& [id,t]:tunnels) {
        if (!validTunnel(t)) continue;
        auto nodes=tunnelPath(t);
        // A straight link on the same surface needs a real bore behind the
        // two flush mouths, rather than a zero-thickness cut in that face.
        if (nodes.size()==2 && samePlanePorts(t)) {
            const float lead=std::max(3.2f,std::max(t.width,t.height)*.5f+.4f);
            const auto a=nodes.front(),b=nodes.back();
            nodes={a,along(a,*t.portals[0],-lead),along(b,*t.portals[1],-lead),b};
        }
        std::vector<Ring> rings;
        auto orientPortal=[](const std::optional<Point>& normal,Point tangent) {
            if (!normal) return tangent;
            return dot(*normal,tangent)<0 ? along({},*normal,-1) : *normal;
        };
        const auto nose=orientPortal(t.portals[0],unit(difference(nodes[1],nodes[0])));
        const auto tail=orientPortal(t.portals[1],unit(difference(nodes.back(),nodes[nodes.size()-2])));
        for (size_t i=0;i<nodes.size();++i) {
            const auto prev=unit(difference(nodes[i],nodes[i ? i-1 : 0]));
            const auto next=unit(difference(nodes[std::min(i+1,nodes.size()-1)],nodes[i]));
            const auto tangent=unit(along(prev,next,1));
            if (i==0 && t.portals[0]) rings.push_back(tunnelPortalOutline(nodes[i],nose,t.width,t.height));
            else if (i+1==nodes.size() && t.portals[1]) rings.push_back(tunnelPortalOutline(nodes[i],tail,t.width,t.height));
            else rings.push_back(ring(nodes[i],tangent,i ? prev : next,t.width,t.height));
        }
        const auto found=sleeves.find(id);
        const auto room=found==sleeves.end() ? std::array<std::optional<TunnelRoomJoin>,2>{} : found->second;
        if (room[0] || room[1]) {
            auto extend=[&](bool entry,float depth) {
                if (depth<=.001f) return;
                const Point outward=entry ? along({},nose,-1) : tail;
                auto aperture=entry ? rings.front() : rings.back();
                const Point center=entry ? nodes.front() : nodes.back();
                for (auto& p:aperture) p=along(p,outward,depth);
                nodes.insert(entry ? nodes.begin() : nodes.end(),along(center,outward,depth));
                rings.insert(entry ? rings.begin() : rings.end(),aperture);
            };
            if (room[0]) extend(true,room[0]->depth);
            if (room[1]) extend(false,room[1]->depth);
        }
        float distance=0;
        const size_t surface=out.liners.size();
        out.liners.push_back({id,t.floorTexture,{}});
        out.liners.push_back({id,t.texture,{}});
        out.liners.push_back({id,t.ceilingTexture,{}});
        for (size_t i=0;i+1<rings.size();++i) {
            const auto dir=unit(difference(nodes[i+1],nodes[i]));
            const auto& a=rings[i]; const auto& b=rings[i+1];
            const auto cut=hull(a,b);
            if (cut.planes.size()<4) continue;
            const size_t first=out.cuts.size();
            out.cuts.push_back(cut);
            // The short penetration at a mouth is axial only. Widening the
            // whole span's hull left triangular gaps beside angled sleeves.
            auto collar=[&](const Ring& aperture,Point normal,float depth) {
                auto inside=aperture,outside=aperture;
                for (auto& p:inside) p=along(p,normal,-.025f);
                for (auto& p:outside) p=along(p,normal,depth);
                out.cuts.push_back(hull(inside,outside));
            };
            const bool start=i==0,finish=i+2==rings.size();
            const auto entryDirection=t.portals[0] ? nose : dir;
            const auto exitDirection=t.portals[1] ? tail : dir;
            // Keep nearby independently textured face layers open as well
            // (for example the underside of a tabletop or a hollow wall).
            // For a hollow room the sleeve already crosses both faces.
            // Do not punch into the room floor or side walls beyond it.
            if (start) collar(a,along({},entryDirection,-1),room[0] ? .004f : t.portals[0] ? .35f : .12f);
            if (finish) collar(b,exitDirection,room[1] ? .004f : t.portals[1] ? .35f : .12f);
            auto& buffers=raw.emplace_back(Span{surface,first,out.cuts.size(),{}}).vertices;
            const float until=distance+length(difference(nodes[i+1],nodes[i]));
            auto triangle=[&](std::vector<Vertex>& liner,Point x,Point y,Point z,std::array<float,3> u,std::array<float,3> v) {
                const auto n=unit(cross(difference(y,x),difference(z,x)));
                const Point p[]={x,y,z};
                for (int j=0;j<3;++j) liner.push_back({p[j].x,p[j].y,p[j].z,u[j]*.5f,v[j]*.5f,n.x,n.y,n.z});
            };
            std::array<Point,8> inside{},skin{};
            for (int j=0;j<8;++j) {
                inside[j]=j<4 ? a[j] : b[j-4];
                skin[j]=along(inside[j],unit(difference(inside[j],nodes[i+(j>=4)])),.045f);
            }
            for (const auto& plane:cut.planes) {
                std::vector<int> face;
                Point center{};
                bool front=false,back=false;
                for (int j=0;j<8;++j) if (std::abs(dot(plane.normal,inside[j])-plane.offset)<.00065f) {
                    face.push_back(j); center=along(center,inside[j],1);
                    front|=j<4; back|=j>=4;
                }
                if (!front || !back || face.size()<3) continue;
                center=along({},center,1.f/face.size());
                const auto u=unit(difference(inside[face[0]],center));
                const auto v=cross(plane.normal,u);
                std::sort(face.begin(),face.end(),[&](int l,int r) {
                    const auto L=difference(inside[l],center),R=difference(inside[r],center);
                    return std::atan2(dot(L,v),dot(L,u))<std::atan2(dot(R,v),dot(R,u));
                });
                int sideIndex=0;
                float highest=-10;
                for (int j=0;j<4;++j) {
                    const int k=(j+1)%4;
                    const auto expected=unit(cross(difference(a[k],a[j]),difference(b[k],a[j])));
                    const float score=3.f*std::count_if(face.begin(),face.end(),[&](int m) {
                        return m%4==j || m%4==k;
                    })+dot(expected,plane.normal);
                    if (score>highest) { highest=score; sideIndex=j; }
                }
                const int next=(sideIndex+1)%4;
                const bool dado=(sideIndex==1 || sideIndex==3) && t.texture.starts_with("tunnel-") &&
                    t.texture.ends_with("-wall");
                auto textureU=[&](int m) {
                    const auto& ringAt=m<4 ? a : b;
                    const auto edge=difference(ringAt[next],ringAt[sideIndex]);
                    const float size=length(edge);
                    const float at=std::clamp(dot(difference(inside[m],ringAt[sideIndex]),edge)/(size*size),0.f,1.f);
                    return dado ? (sideIndex==3 ? 1-at : at)*2 : at*size;
                };
                auto lengthV=[&](int m){return m<4 ? distance : until;};
                auto& inner=buffers[sideIndex==0 ? 0 : sideIndex==2 ? 2 : 1];
                // Loft and cutter share the exact hull triangulation even
                // when a slope makes the nominal quads non-planar.
                for (size_t j=1;j+1<face.size();++j) {
                    const int p=face[0],q=face[j],r=face[j+1];
                    triangle(inner,inside[p],inside[r],inside[q],
                        {textureU(p),textureU(r),textureU(q)},{lengthV(p),lengthV(r),lengthV(q)});
                    triangle(buffers[1],skin[p],skin[q],skin[r],
                        {textureU(p),textureU(q),textureU(r)},{lengthV(p),lengthV(q),lengthV(r)});
                }
            }
            auto rim=[&](int offset,Point outward,bool attached,const std::optional<TunnelRoomJoin>& join) {
                const Point pivot=nodes[i+(offset>0)];
                const auto across=unit(difference(inside[offset+1],inside[offset]));
                const auto up=unit(difference(inside[offset+3],inside[offset]));
                const float inset=attached ? -.012f : -.0015f;
                const float lip=attached ? .085f : inset;
                auto outer=[&](Point p) {
                    const auto d=difference(p,pivot);
                    return along(along(p,across,std::copysign(.14f,dot(d,across))),up,std::copysign(.14f,dot(d,up)));
                };
                auto quad=[&](Point a0,Point a1,Point b0,Point b1,Point facing,float span,float depth) {
                    if (dot(cross(difference(a1,a0),difference(b1,a0)),facing)<0) {
                        triangle(buffers[1],a0,b1,a1,{0,span,span},{0,depth,0});
                        triangle(buffers[1],a0,b0,b1,{0,0,span},{0,depth,depth});
                    } else {
                        triangle(buffers[1],a0,a1,b1,{0,span,span},{0,0,depth});
                        triangle(buffers[1],a0,b1,b0,{0,span,0},{0,depth,depth});
                    }
                };
                if (join && join->floor) {
                    const Point low0=inside[offset],low1=inside[offset+1];
                    const float level=std::min(*join->floor,inside[offset+3].z);
                    if (level>std::max(low0.z,low1.z)+.001f) {
                        // The room floor may sit above the tunnel floor. Seal
                        // the exposed edge and bridge the tiny cutter tolerance.
                        Point top0=along(low0,outward,.006f),top1=along(low1,outward,.006f);
                        top0.z=top1.z=level;
                        const Point step0{low0.x,low0.y,level},step1{low1.x,low1.y,level};
                        const float span=length(difference(low1,low0));
                        quad(low0,low1,step0,step1,along({},outward,-1.f),span,level-low0.z);
                        quad(step0,step1,top0,top1,{0,0,1},span,.006f);
                    }
                }
                for (int j=0;j<4;++j) {
                    const int p=offset+j,q=offset+(j+1)%4;
                    const float span=length(difference(inside[q],inside[p]));
                    const Point front0=along(inside[p],outward,lip),front1=along(inside[q],outward,lip);
                    if (!attached) {
                        quad(front0,front1,along(skin[p],outward,lip),along(skin[q],outward,lip),outward,span,.06f);
                        continue;
                    }
                    const Point cap0=outer(front0),cap1=outer(front1);
                    const Point back0=along(inside[p],outward,inset),back1=along(inside[q],outward,inset);
                    const Point inward=difference(pivot,mix(inside[p],inside[q],.5f));
                    quad(front0,front1,cap0,cap1,outward,span,.14f);
                    quad(front0,front1,back0,back1,inward,span,lip-inset);
                    quad(cap0,cap1,outer(back0),outer(back1),along({},inward,-1),span,lip-inset);
                    quad(back0,back1,outer(back0),outer(back1),along({},outward,-1),span,.14f);
                }
            };
            if (start) rim(0,along({},entryDirection,-1),t.portals[0].has_value(),room[0]);
            if (finish) rim(4,exitDirection,t.portals[1].has_value(),room[1]);
            distance=until;
        }
    }
    for (size_t i=0;i<raw.size();++i) {
        auto& [index,begin,end,buffers]=raw[i];
        for (size_t j=0;j<buffers.size();++j) {
            auto& verts=buffers[j];
            applyCuts(verts,out.cuts,begin,end,.002f);
            auto& dest=out.liners[index+j].vertices;
            dest.insert(dest.end(),verts.begin(),verts.end());
        }
    }
    return out;
}
bool cutTriangles(std::vector<Vertex>& vertices,const std::vector<TunnelCut>& cuts) {
    return applyCuts(vertices,cuts,0,0,0.f);
}
}
