#include "RunnerModel.h"
#include "CharacterVertices.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <stdint.h>
#include <stdio.h>
#include <limits.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>
#define CGLTF_LOCAL_CPP
#define CGLTF_VALIDATE_ENABLE_ASSERTS 0
#define CGLTF_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4996)
#endif
namespace {
#include "../ThirdParty/cgltf/cgltf.h"
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#undef CGLTF_IMPLEMENTATION
#undef CGLTF_LOCAL_CPP

namespace runner {
TAutoConsoleVariable<int32> ParallelVertices(TEXT("mapwar.ParallelCharacterVertices"),1,
    TEXT("Parallelize independent character vertices. Set to 0 for timing comparisons."));
static Vec add(Vec a,Vec b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
static Vec sub(Vec a,Vec b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
static Vec mul(Vec a,float t) { return {a.x*t,a.y*t,a.z*t}; }
static Vec cross(Vec a,Vec b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
static float dot(Vec a,Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static float smooth(float t) {
    t=std::clamp(t,0.f,1.f);
    return t*t*(3.f-2.f*t);
}

static HairLock hairLock(const std::string& name,unsigned& section) {
    if (name=="RunnerHair.Bob.L") return HairLock::BobLeft;
    if (name=="RunnerHair.Bob.R") return HairLock::BobRight;
    if (name=="RunnerHair.Bob.Back") return HairLock::BobBack;
    if (name=="RunnerHair.Cowlick") return HairLock::Cowlick;
    if (name=="Hair.Fringe.L" || name=="Hair.Fringe.C" || name=="Hair.Fringe.R") return HairLock::Fringe;
    if (name=="Hair.Cheek.L" || name=="Hair.Cheek.R") return HairLock::Cheek;
    const auto suffix=name.rfind('.');
    if (suffix==std::string::npos || suffix+3!=name.size()) return HairLock::Fixed;
    const auto prefix=name.substr(0,suffix);
    const bool pony=prefix=="Hair.Pony";
    const bool wisp=prefix=="Hair.Wisp.L" || prefix=="Hair.Wisp.R";
    if (!pony && !wisp && prefix!="Hair.L" && prefix!="Hair.R" && prefix!="Hair.Center") return HairLock::Fixed;
    const char tens=name[suffix+1], ones=name[suffix+2];
    if (tens<'0' || tens>'9' || ones<'0' || ones>'9') return HairLock::Fixed;
    const int number=(tens-'0')*10+(ones-'0')-1;
    if (number<0 || number>=int(pony ? 4 : drapeSections)) return HairLock::Fixed;
    section=unsigned(number);
    if (wisp) return HairLock::Wisp;
    return pony ? HairLock::Ponytail : HairLock::Long;
}

bool Model::load(const uint8_t* bytes, size_t length) {
    cgltf_options opts{};
    cgltf_data* raw=nullptr;
    if (cgltf_parse(&opts,bytes,length,&raw)!=cgltf_result_success) return false;
    std::unique_ptr<cgltf_data,decltype(&cgltf_free)> glb(raw,cgltf_free);
    if (cgltf_load_buffers(&opts,raw,nullptr)!=cgltf_result_success ||
        cgltf_validate(raw)!=cgltf_result_success || raw->meshes_count!=1 ||
        raw->meshes[0].primitives_count!=1 || raw->skins_count!=1 || raw->images_count!=1) return false;
    const auto& p=raw->meshes[0].primitives[0];
    auto attribute=[&](cgltf_attribute_type type) -> const cgltf_accessor* {
        for (size_t i=0;i<p.attributes_count;++i)
            if (p.attributes[i].type==type && p.attributes[i].index==0) return p.attributes[i].data;
        return nullptr;
    };
    auto pos=attribute(cgltf_attribute_type_position), norm=attribute(cgltf_attribute_type_normal);
    auto uv=attribute(cgltf_attribute_type_texcoord), joints=attribute(cgltf_attribute_type_joints);
    auto weights=attribute(cgltf_attribute_type_weights);
    const auto& skin=raw->skins[0];
    const auto* image=raw->images[0].buffer_view;
    if (!pos || !norm || !uv || !joints || !weights || !p.indices || !image || skin.joints_count==0) return false;
    Model result;
    const cgltf_accessor* skirtDepth=nullptr;
    for (size_t i=0;i<p.attributes_count;++i) {
        const auto& attr=p.attributes[i];
        if (attr.type==cgltf_attribute_type_custom && strcmp(attr.name,"_MAPWAR_SKIRT")==0) {
            if (attr.data->type!=cgltf_type_scalar || attr.data->count!=pos->count) return false;
            skirtDepth=attr.data;
        }
        if (attr.type==cgltf_attribute_type_custom && strcmp(attr.name,"_MAPWAR_VIEW_ARM")==0) {
            if (attr.data->type!=cgltf_type_vec4 || attr.data->count!=pos->count) return false;
            result.viewArm.resize(pos->count);
            for (size_t v=0;v<pos->count;++v)
                if (!cgltf_accessor_read_float(attr.data,v,result.viewArm[v].data(),4)) return false;
        }
        if (attr.type!=cgltf_attribute_type_custom || strcmp(attr.name,"_MAPWAR_LIGHTING")!=0) continue;
        if (attr.data->type!=cgltf_type_vec3 || attr.data->count!=pos->count) return false;
        result.studioLighting.resize(pos->count);
        for (size_t v=0;v<pos->count;++v)
            if (!cgltf_accessor_read_float(attr.data,v,result.studioLighting[v].data(),3)) return false;
    }
    for (size_t i=0;i<skin.joints_count;++i) {
        auto node=skin.joints[i];
        if (!node->name) return false;
        if (strcmp(node->name,"ForearmL")==0) result.forearms[0]=int(i);
        if (strcmp(node->name,"ForearmR")==0) result.forearms[1]=int(i);
        Vec pivot{node->translation[0],node->translation[1],node->translation[2]};
        int parent=-1;
        if (node->parent) {
            auto found=std::find(skin.joints,skin.joints+i,node->parent);
            if (found==skin.joints+i) return false;
            parent=int(found-skin.joints);
            pivot=add(pivot,result.bones[parent].pivot);
        }
        result.bones.push_back({node->name,parent,pivot});
        if (strcmp(node->name,"Pelvis")==0) result.pelvis=int(i);
        auto& bone=result.bones.back();
        if (bone.name=="Head") result.head=int(i);
        if (bone.name=="FootL" || bone.name=="FootR") result.feet[bone.name=="FootR"]=int(i);
        bone.hair=hairLock(bone.name,bone.section);
        result.hasHair|=bone.hair!=HairLock::Fixed;
        result.hasWisps|=bone.hair==HairLock::Wisp;
        result.articulatedHair|=bone.hair==HairLock::Long && bone.section==4;
    }
    // Walk each dense chain once to find its attachment and its distances along the bind pose.
    for (size_t end=0;end<result.bones.size();++end) {
        const auto& last=result.bones[end];
        if (last.section!=drapeSections-1) continue;
        std::array<int,drapeSections> chain;
        int joint=int(end);
        for (int i=int(chain.size())-1;i>=0;--i) {
            if (joint<0 || result.bones[joint].section!=unsigned(i) || result.bones[joint].hair!=last.hair) return false;
            chain[i]=joint;
            joint=result.bones[joint].parent;
        }
        if (joint<0) return false;
        std::array<float,drapeSections> distance{};
        for (size_t i=1;i<chain.size();++i) {
            const Vec segment=sub(result.bones[chain[i]].pivot,result.bones[chain[i-1]].pivot);
            distance[i]=distance[i-1]+std::sqrt(segment.x*segment.x+segment.y*segment.y+segment.z*segment.z);
        }
        if (!(distance.back()>0)) return false;
        for (size_t i=0;i<chain.size();++i) {
            auto& bone=result.bones[chain[i]];
            bone.drapeAttachment=joint;
            bone.drapeFraction=distance[i]/distance.back();
        }
    }
    result.vertices.resize(pos->count);
    for (size_t i=0;i<pos->count;++i) {
        auto& v=result.vertices[i];
        float xyz[3], n[3];
        if (!cgltf_accessor_read_float(pos,i,xyz,3) || !cgltf_accessor_read_float(norm,i,n,3) ||
            !cgltf_accessor_read_float(uv,i,v.uv,2) || !cgltf_accessor_read_uint(joints,i,v.joints,4) ||
            !cgltf_accessor_read_float(weights,i,v.weights,4)) return false;
        v.position={xyz[0],xyz[1],xyz[2]}; v.normal={n[0],n[1],n[2]};
        for (auto j:v.joints) if (j>=skin.joints_count) return false;
    }
    for (size_t i=0;i<p.indices->count;++i) {
        auto index=cgltf_accessor_read_index(p.indices,i);
        if (index>=pos->count) return false;
        result.indices.push_back(int(index));
    }
    if (skirtDepth) {
        if (result.pelvis<0 || result.feet[0]<0 || result.feet[1]<0) return false;
        for (int foot:result.feet) if (result.bones[foot].parent<0) return false;
        std::vector<int> local(pos->count,-1);
        for (size_t i=0;i<pos->count;++i) {
            float t;
            if (!cgltf_accessor_read_float(skirtDepth,i,&t,1) || !std::isfinite(t) || t>1.f) return false;
            if (t<0.f) continue;
            const auto at=result.vertices[i].position;
            local[i]=int(result.skirt.size());
            result.skirt.push_back({int(i),t,smooth((at.z+.10f)/.24f),smooth((at.x+.10f)/.20f),
                smooth(t/.32f),smooth(t/.60f),smooth((t-.60f)/.40f)});
        }
        for (const auto& point:result.skirt) result.skirtVertices.push_back(point.vertex);
        const auto tagged=local;
        for (size_t i=0;i+2<result.indices.size();i+=3) {
            const int a=result.indices[i],b=result.indices[i+1],c=result.indices[i+2];
            if (tagged[a]<0 && tagged[b]<0 && tagged[c]<0) continue;
            for (int index:{a,b,c}) if (local[index]<0) {
                local[index]=int(result.skirtVertices.size());
                result.skirtVertices.push_back(index);
            }
            if (tagged[a]<0 || tagged[b]<0 || tagged[c]<0) continue;
            auto face=std::array<int,3>{local[a],local[b],local[c]};
            const auto& v=result.vertices;
            const auto normal=cross(sub(v[b].position,v[a].position),sub(v[c].position,v[a].position));
            if (dot(normal,add(add(v[a].normal,v[b].normal),v[c].normal))<0) std::swap(face[1],face[2]);
            result.skirtFaces.push_back(face);
        }
    }
    const auto* png=cgltf_buffer_view_data(image);
    if (!png) return false;
    result.texture.assign(png,png+image->size);
    *this=std::move(result);
    return true;
}

namespace {
constexpr float radians=.01745329252f;
struct Basis {
    Vec x{1,0,0}, y{0,1,0}, z{0,0,1};
    Vec apply(Vec p) const {
        return {x.x*p.x+y.x*p.y+z.x*p.z, x.y*p.x+y.y*p.y+z.y*p.z, x.z*p.x+y.z*p.y+z.z*p.z};
    }
    Basis operator*(const Basis& b) const { return {apply(b.x),apply(b.y),apply(b.z)}; }
};
Basis quaternion(motion::Rotation q) {
    const auto [x,y,z,w]=q;
    return {{1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y)},
            {2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x)},
            {2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y)}};
}
struct Transform {
    Basis basis;
    Vec offset;
    float scale=1;
    Vec position(Vec point) const { return add(offset,mul(basis.apply(point),scale)); }
};

static Vec unit(Vec v) { return mul(v,1.f/std::max(1.e-7f,std::sqrt(dot(v,v)))); }
// Support the front panels on the knees while the back hem hangs from the waist.
// Each side follows its own knee through a crouched stride.
template<class SampleAt>
static void drapeSkirt(const Model& model,const std::vector<Transform>& transforms,float crouch,SampleAt sample) {
    const auto joint=[&](int id){ return transforms[id].position(model.bones[id].pivot); };
    const Vec hip=joint(model.pelvis), bindHip=model.bones[model.pelvis].pivot;
    const Vec left=joint(model.bones[model.feet[0]].parent),right=joint(model.bones[model.feet[1]].parent);
    const float scale=model.motionScale, waist=hip.y+.115f*scale;
    for (size_t i=0;i<model.skirt.size();++i) {
        const auto& p=model.skirt[i];
        const auto bind=model.vertices[p.vertex].position;
        const auto knee=add(right,mul(sub(left,right),p.left));
        const float back=waist-.34f*scale*p.depth;
        const float front=waist+(knee.y+.095f*scale-waist)*p.reach-.105f*scale*p.fall;
        const Vec target{bind.x+hip.x-bindHip.x+.03f*scale*p.reach*(2*p.left-1),
            back+(front-back)*p.front,
            bind.z+hip.z-bindHip.z+(knee.z-hip.z-.085f*scale)*p.reach*p.front};
        auto& at=sample(i).position;
        at=add(at,mul(sub(target,at),crouch*p.blend));
    }
    std::vector<Vec> normals(model.skirt.size());
    for (const auto& face:model.skirtFaces) {
        const auto vertex=[&](int corner){ return sample(face[corner]).position; };
        const Vec a=vertex(0),area=cross(sub(vertex(1),a),sub(vertex(2),a));
        for (int i:face) normals[i]=add(normals[i],area);
    }
    for (size_t i=0;i<model.skirt.size();++i) {
        const auto& p=model.skirt[i];
        if (dot(normals[i],normals[i])<1.e-18f) continue;
        auto& normal=sample(i).normal;
        normal=unit(add(normal,mul(sub(unit(normals[i]),normal),crouch*p.blend)));
    }
}
static Basis alignBone(Vec from,Vec to) {
    const auto a=unit(from),b=unit(to);
    const float w=1+dot(a,b);
    const Vec axis{a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
    const float factor=1.f/std::sqrt(std::max(1.e-9f,w*w+dot(axis,axis)));
    return quaternion({axis.x*factor,axis.y*factor,axis.z*factor,w*factor});
}
// Bend the legs to match the game's crouch clearance while keeping both authored ankle targets.
static void fitCrouchLeg(const Model& model,std::vector<Transform>& pose,int foot,float drop) {
    const int shin=model.bones[foot].parent,thigh=model.bones[shin].parent;
    const auto point=[&](int i){return pose[i].position(model.bones[i].pivot);};
    const Vec hip=point(thigh),knee=point(shin),ankle=point(foot);
    Vec target=ankle;target.y+=drop;
    const auto upper=sub(knee,hip),lower=sub(ankle,knee),reach=sub(target,hip);
    const float a=std::sqrt(dot(upper,upper)),b=std::sqrt(dot(lower,lower));
    const float distance=std::clamp(std::sqrt(dot(reach,reach)),std::abs(a-b)+.00001f,a+b-.00001f);
    const Vec axis=unit(reach);
    auto bend=sub(upper,mul(axis,dot(upper,axis)));
    if (dot(bend,bend)<.00001f) bend=sub({0,0,1},mul(axis,axis.z));
    const float along=(a*a-b*b+distance*distance)/(2*distance);
    const auto joint=add(hip,add(mul(axis,along),mul(unit(bend),std::sqrt(std::max(0.f,a*a-along*along)))));
    auto orient=[&](int index,Vec start,Vec from,Vec to) {
        auto& t=pose[index];
        t.basis=alignBone(from,to)*t.basis;
        t.offset=sub(start,t.basis.apply(model.bones[index].pivot));
    };
    orient(thigh,hip,upper,sub(joint,hip));
    orient(shin,joint,lower,sub(target,joint));
    pose[foot].offset.y+=drop;
}
// Rotate each bind-pose span about its real attachment; skinning preserves the
// different rest curves and the length of every bone in the five guides.
Vec drapeDirection(const Joint& bone,const Pose& pose) {
    const auto& angle=pose.hair.drape[bone.section];
    const float u=bone.drapeFraction;
    const float pitch=bone.hair==HairLock::Wisp ? angle.wispPitch : angle.pitch;
    // The hips move behind the hanging locks as the knees fold. Keep the upper
    // spans outside the cape and let the lower lengths hang down behind the seat.
    const float walkClearance=.16f*(1.f-u)+(.13f+.11f*u*u)*std::min(pose.speed/5.f,1.f);
    const float lowClearance=(.52f-.24f*u)*pose.crouch;
    const float clearance=std::max(walkClearance,lowClearance);
    // At rest the low locks already graze the skirt. On a return swing its back
    // surface stops the hair at the hanging direction while the legs can still move.
    const float rear=std::clamp(pitch*(.26f+.87f*u),0.f,2.3f);
    const float sideLimit=.046f+.18f*u;
    const float side=sideLimit*std::tanh(angle.side/sideLimit);
    // A sideways swing has to pass around the skirt even after the feet stop.
    const float skirtClearance=.85f*std::abs(side);
    return {clearance+std::max(rear,skirtClearance),0,side};
}

// Bend the skinned locks in glTF space (+Y up, +Z forward, +X actor left).
// Limits on inward swing keep the ponytail out of the collar and the long ends behind the skirt.
Vec hairBend(const Joint& bone,const Pose& pose,Vec& pivot,bool articulatedHair) {
    // The two upper guides subdivide the original long span. The four motion samples travel
    // down the five-joint chain; the long and wispy locks keep separate air responses.
    constexpr unsigned groundedSections[]{0,0,0,1,2};
    const bool longLock=bone.hair==HairLock::Long || bone.hair==HairLock::Wisp;
    const bool curved=longLock && articulatedHair && bone.section<5;
    const unsigned i=curved ? groundedSections[bone.section] : (longLock ? std::min(bone.section,2u) : bone.section);
    const HairLag& lag=pose.hair[i];
    const float x=lag.offset.x-lag.turn*bone.pivot.z;
    const float back=-(lag.offset.z+lag.turn*bone.pivot.x);
    // The section follows the head's acceleration while air catches the trailing lengths on descent.
    // The air load releases gradually after landing, even as the inertial spring reverses.
    const float springLift=std::tanh(6.f*std::max(0.f,lag.offset.y));
    const float support=bone.hair==HairLock::Long ? std::max(lag.loft,lag.curtainLoft) : lag.loft;
    const float lift=(1.f-.8f*support)*springLift+1.45f*support;
    if (bone.hair==HairLock::Fringe || bone.hair==HairLock::Cheek) {
        // Bangs and face-framing pieces can lift away from the skin. Their backward
        // movement stops at the authored resting surface, even when running forward.
        const float direction=bone.name.back()=='L' ? 1.f : (bone.name.back()=='R' ? -1.f : 0.f);
        const bool fringe=bone.hair==HairLock::Fringe;
        const float opening=std::tanh(.9f*springLift+.48f*lag.loft+1.6f*std::abs(back));
        const float splay=std::tanh(lift+std::max(0.f,direction*x));
        // A few millimetres of outward clearance let the cheeks slide past the ribbon
        // and the eyelash line as the head turns. Scalp vertices stay pinned to Head.
        const float drift=std::abs(lag.offset.x)+std::abs(lag.offset.z)+.14f*std::abs(lag.turn);
        pivot.x+=direction*.005f*std::tanh(7.f*drift+.8f*std::max(0.f,lag.offset.y)+.35f*lag.loft);
        return {-(fringe ? .27f : .40f)*opening,0,direction*(fringe ? .11f : .24f)*splay};
    }
    if (bone.hair==HairLock::Ponytail) {
        constexpr float lower[]{-.008f,-.032f,-.050f,-.056f},arc[]{.48f,.47f,.44f,.40f};
        constexpr float collar[]{.06f,.03f,.02f,.01f};
        // The head counter-rotates against the chest during a run or crouch; leave room for the shirt collar.
        const float lean=std::min(pose.speed/3.f,1.f)+1.8f*pose.crouch;
        const float clearance=collar[i]*lean+lower[i]*std::max(0.f,1.f-10.f*lean);
        const float pitch=arc[i]*std::tanh(1.24f*lift+4.f*back);
        return {std::max(clearance,pitch),0,.16f*std::tanh(11.f*x)};
    }
    if (longLock) {
        constexpr float arc[]{.38f,.49f,.53f},side[]{1.1f,1.6f,2.1f};
        constexpr float room[]{1.4f,1.8f,2.2f},lateral[]{.045f,.09f,.12f};
        constexpr float skirt[]{.18f,.09f,.07f};
        const float clearance=skirt[i]*std::min(pose.speed/5.f,1.f);
        const bool wisp=bone.hair==HairLock::Wisp;
        const float sweep=wisp ? 1.7f*std::max(lag.wispLoft,lag.airborneWispLoft) : lift;
        const float response=arc[i]*std::tanh(1.35f*sweep+std::max(0.f,3.6f*back)+room[i]*std::abs(x)/arc[i]);
        const float basePitch=clearance+(1.f-clearance/arc[i])*response;
        const float direction=std::clamp(bone.pivot.x/.1f,-1.f,1.f);
        const float fan=(wisp ? .25f : .12f)*direction*std::tanh(sweep);
        const float baseSide=fan+std::clamp(side[i]*x,-lateral[i],lateral[i]);
        if (!curved) {
            constexpr float jumpArc[]{.58f,.24f,.085f};
            const float loft=wisp ? lag.airborneWispLoft : lag.curtainLoft;
            return {basePitch+jumpArc[i]*std::tanh(1.5f*loft),0,baseSide};
        }
        // Absolute directions along the drape, measured from straight down. Taking the
        // difference of adjacent tangents lets the free ends turn back toward gravity.
        constexpr unsigned phases[]{0,0,1,2,3};
        constexpr float tangent[]{.45f,1.06f,1.29f,.86f,.4f};
        const auto supportAt=[&](unsigned joint) {
            const auto& p=pose.hair[phases[joint]];
            return std::tanh(1.7f*(wisp ? p.airborneWispLoft : std::max(p.curtainLoft,.15f*p.airborneWispLoft)));
        };
        const unsigned joint=bone.section;
        const float air=supportAt(joint);
        const float preceding=joint ? tangent[joint-1]*supportAt(joint-1) : 0.f;
        const bool guide=joint==1 || joint==2;
        // Once the upper strands catch air, the ground response must release along the
        // whole chain. Otherwise the tips kick out before the bend has reached them.
        const float blend=std::min(1.f,3.f*std::max(air,pose.hair.front().airborneWispLoft));
        const float pitch=(guide ? 0.f : basePitch*(1.f-blend))+tangent[joint]*air-preceding;
        return {pitch,0,guide ? 0.f : baseSide*(1.f-.46f*blend)};
    }
    const float side=bone.hair==HairLock::BobLeft ? 1.f : (bone.hair==HairLock::BobRight ? -1.f : 0.f);
    const float opening=std::max(-.062f,.56f*std::tanh(1.6f*lift+4.f*side*x+(1-std::abs(side))*4.f*back));
    if (bone.hair==HairLock::Cowlick) {
        // This short upward curl defines the crown. It flexes much less than the hanging bob.
        const float curl=(.15f-.085f*pose.crouch)*std::tanh(opening/.23f);
        return {.634f*curl,0,-.773f*curl};
    }
    if (bone.hair==HairLock::BobBack) return {opening,0,std::clamp(4.3f*x,-.095f,.095f)};
    return {std::clamp(4.3f*back,-.095f,.095f),0,side*opening};
}
}

void HairDynamics::SurfaceLoad::advance(float target,float frequency,float dt,bool settle) {
    // Exact critically damped step; the tips retain angular velocity through the landing.
    const float gap=value-target, rate=speed+frequency*gap, attenuation=std::exp(-frequency*dt);
    value=target+(gap+rate*dt)*attenuation;
    speed=(speed-frequency*rate*dt)*attenuation;
    if (settle && value<.0006f && std::abs(speed)<.004f) value=speed=0;
}

bool HairDynamics::advanceDrape(float trail,float side,float suspension,float descent,float dt,HairPose& pose) {
    // The upper lengths take most of the load. Adjacent span directions resist
    // bending apart and the free end carries momentum through the crest.
    struct Section { float stiffness, exposure; };
    static const auto sections=[] {
        std::array<Section,drapeSections> profile{};
        for (unsigned i=0;i<drapeSections;++i) {
            const float u=float(i)/(drapeSections-1);
            const float shoulder=(u-.27f)/.30f, surface=(u-.29f)/.45f;
            profile[i]={6.f+170.f*std::exp(-shoulder*shoulder),
                        std::min(1.f,.12f+3.5f*u)*(.44f+.56f*std::exp(-surface*surface))};
        }
        return profile;
    }();
    std::array<DrapeAngle,drapeSections> targets;
    const float mainLoad=1.78f*suspension+.58f*descent;
    const float wispLoad=1.96f*suspension+.58f*descent;
    for (unsigned i=0;i<drapeSections;++i) {
        const float exposure=sections[i].exposure;
        targets[i]={(mainLoad+trail)*exposure,(wispLoad+trail)*exposure,side*exposure};
    }
    // A clamped direction at the scalp and a free tip give the spatial bend a
    // finite travel speed. Small substeps resolve the actual 24 coupled spans.
    const int steps=std::max(1,int(std::ceil(dt*240.f-.00001f)));
    const float step=dt/steps;
    constexpr float bend=1.9f*1.9f*(drapeSections-1)*(drapeSections-1);
    const bool released=suspension==0 && descent==0;
    for (int k=0;k<steps;++k) {
        for (unsigned i=0;i<drapeSections;++i) {
            const auto& a=drapeAngles[i];
            auto& rate=drapeRates[i];
            const DrapeAngle root{-a.pitch,-a.wispPitch,-a.side};
            const auto& upper=i ? drapeAngles[i-1] : root;
            const auto& lower=drapeAngles[std::min(i+1,drapeSections-1)];
            const auto& target=targets[i];
            const auto integrate=[&](float angle,float speed,float parent,float child,float rest,float coupling) {
                const float damping=released && speed*(angle-rest)<0 ? 15.f : 5.0f;
                const float torque=bend*coupling*(parent+child-2.f*angle)+sections[i].stiffness*(rest-angle);
                return speed+step*(torque-damping*speed);
            };
            rate.pitch=integrate(a.pitch,rate.pitch,upper.pitch,lower.pitch,target.pitch,1.f);
            rate.wispPitch=integrate(a.wispPitch,rate.wispPitch,upper.wispPitch,lower.wispPitch,target.wispPitch,.86f);
            rate.side=integrate(a.side,rate.side,upper.side,lower.side,target.side,1.f);
        }
        for (unsigned i=0;i<drapeSections;++i) {
            auto& a=drapeAngles[i];
            const auto& r=drapeRates[i];
            a.pitch+=step*r.pitch;
            a.wispPitch+=step*r.wispPitch;
            a.side+=step*r.side;
        }
    }
    bool moving=false;
    for (unsigned i=0;i<drapeSections;++i) {
        const auto& a=drapeAngles[i];
        const auto& r=drapeRates[i];
        moving|=std::abs(a.pitch)+std::abs(a.wispPitch)+std::abs(a.side)>.00025f ||
                std::abs(r.pitch)+std::abs(r.wispPitch)+std::abs(r.side)>.002f;
    }
    if (!moving) { drapeAngles={}; drapeRates={}; }
    pose.drape=drapeAngles;
    return moving;
}

bool HairDynamics::advance(Vec travel,float turn,float heading,float dt,HairPose& pose,bool followWisps,bool airborne) {
    if (!(dt>0) || dt>.25f || travel.x*travel.x+travel.y*travel.y+travel.z*travel.z>1.25f*1.25f) {
        const bool changed=active;
        *this={};
        pose={};
        return changed;
    }
    const std::array<float,4> velocity{travel.x/dt,travel.y/dt,travel.z/dt,turn/dt};
    const bool hasInput=velocity!=std::array<float,4>{};
    if (!active && !hasInput) return false;
    active=hasInput;
    const float c=std::cos(heading),s=std::sin(heading);
    // A loose surface strand catches air as the rising head slows, before the whole curtain opens.
    const float deceleration=std::clamp((lastVelocity[1]-velocity[1])/(18.f*dt),0.f,1.f);
    const float wispLoad=.45f*deceleration+.8f*std::clamp(-velocity[1]/6.2f,0.f,1.f);
    // The touchdown sample still contains the last part of the fall. Crouching on the ground
    // keeps its ordinary response without refilling the extra air held under the long hair.
    const bool flight=airborne || (wasAirborne && velocity[1]<0);
    wasAirborne=airborne;
    float previousCurtain=0,previousWisp=0;
    for (size_t i=0;i<springs.size();++i) {
        auto& spring=springs[i];
        const float oldCurtain=spring.curtainLoft, oldWisp=spring.airborneSurface.value;
        // Exact underdamped response over this frame; each successive section settles later.
        const float frequency=16.5f-1.7f*float(i), decay=.65f*frequency, oscillation=.7599342f*frequency;
        const float envelope=std::exp(-decay*dt), cs=envelope*std::cos(oscillation*dt);
        const float sn=envelope*std::sin(oscillation*dt)/oscillation;
        for (size_t axis=0;axis<velocity.size();++axis) {
            const float rest=-.009f*velocity[axis]; // Air drag at constant velocity.
            const float x=spring.offset[axis]-rest, v=spring.speed[axis]+lastVelocity[axis]-velocity[axis];
            spring.offset[axis]=rest+cs*x+sn*(v+decay*x);
            spring.speed[axis]=cs*v-sn*(decay*v+frequency*frequency*x);
            if (!hasInput && std::abs(spring.offset[axis])<.00002f && std::abs(spring.speed[axis])<.0005f) {
                spring.offset[axis]=spring.speed[axis]=0;
            } else active=true;
        }
        const float load=std::clamp(-velocity[1]/4.2f,0.f,1.f);
        const float time=load>spring.loft ? .065f+.028f*float(i) : .23f+.052f*float(i);
        spring.loft+=(load-spring.loft)*(-std::expm1(-dt/time));
        if (!hasInput && spring.loft<.0008f) spring.loft=0;
        active|=spring.loft!=0;
        if (followWisps) {
            const float section=float(i);
            const float attack=18.f-2.5f*section;
            const float baseFrequency=wispLoad>spring.surface.value ? attack : 5.2f-.4f*section;
            spring.surface.advance(wispLoad,baseFrequency,dt,!hasInput);
            if (flight || previousCurtain!=0 || previousWisp!=0 || spring.curtainLoft!=0 || spring.airborneSurface.value!=0) {
                const float airLoad=i ? previousCurtain : (flight ? load : 0.f);
                const float surfaceLoad=i ? previousWisp : (flight ? wispLoad : 0.f);
                // Full lengths float as a sheet. As they approach the body, the return speeds up.
                const float release=.20f+.42f*std::clamp((spring.curtainLoft-.12f)/.64f,0.f,1.f);
                const float followTime=.058f*(.68f+.15f*section);
                const float curtainTime=i ? followTime : (airLoad>spring.curtainLoft ? .072f : release);
                spring.curtainLoft+=(airLoad-spring.curtainLoft)*(-std::expm1(-dt/curtainTime));
                if (airLoad==0 && spring.curtainLoft<.0005f) spring.curtainLoft=0;
                const float airFrequency=i ? 2.f/followTime : (surfaceLoad>spring.airborneSurface.value ? attack : 3.75f);
                spring.airborneSurface.advance(surfaceLoad,airFrequency,dt,surfaceLoad==0);
            }
            active|=spring.surface.value!=0 || spring.curtainLoft!=0 || spring.airborneSurface.value!=0;
        }
        // The next section follows the parent over the frame, including the landing sample.
        previousCurtain=.5f*(oldCurtain+spring.curtainLoft);
        previousWisp=.5f*(oldWisp+spring.airborneSurface.value);
        const auto& o=spring.offset;
        // A turn changes the attachment frame while the spring keeps its world-space momentum.
        pose[i]={{c*o[0]+s*o[2],o[1],-s*o[0]+c*o[2]},o[3],spring.loft,
                 spring.surface.value,spring.curtainLoft,spring.airborneSurface.value};
    }
    if (followWisps) {
        const float forward=-s*velocity[0]+c*velocity[2], sideways=c*velocity[0]+s*velocity[2];
        const auto& head=pose.front();
        const float trail=std::clamp(.06f*forward-1.45f*head.offset.z,-.25f,.53f);
        // Rotation also moves a root at the back of the skull tangentially.
        const float side=std::clamp(-.11f*sideways+1.7f*head.offset.x+.12f*head.turn,-.65f,.65f);
        const float descent=flight ? std::clamp(-velocity[1]/6.2f,0.f,1.f) : 0.f;
        // As the rising root loses speed, the hanging lengths unload first above the shoulders.
        const float rising=std::clamp(velocity[1]/5.5f,0.f,1.f);
        const float suspension=flight ? deceleration*(.58f+.42f*rising) : 0.f;
        active|=advanceDrape(trail,side,suspension,descent,dt,pose);
    }
    lastVelocity=velocity;
    return true;
}

static Vec evaluatePose(const Model& model,const Pose& pose,std::vector<Sample>* output,RenderPose* renderPose,
                        Vec* handMount,const motion::Frame* frame,Facing* facing,bool skin,
                        std::array<float,2>* shoeHeight,std::array<Facing,2>* armFacing) {
    Vec muzzle{};
    const float c=pose.crouch, air=pose.airborne;
    const float run=std::sin(pose.stride)*std::min(pose.speed/5.f,1.2f)*(1-.64f*c)*(1-air);
    const float lean=7*c+4*std::min(pose.speed/6.f,1.f);
    auto thigh=[&](float sign){return -83*c-35*sign*run-(sign>0?30:15)*air;};
    auto shin=[&](float sign){return 152*c+31*std::max(0.f,sign*run)+36*air;};
    // Cancel the rise of the planted foot caused by the crouch rotations.
    // Use the loaded rig, including its forward joint offsets and its display scale.
    float drop=0;
    for (const auto& bone:model.bones) {
        if (bone.parent<0 || (bone.name!="ShinR" && bone.name!="FootR")) continue;
        const Vec offset=sub(bone.pivot,model.bones[bone.parent].pivot);
        const float angle=(bone.name=="ShinR" ? -83.f : 69.f)*c*radians;
        drop+=offset.y*(std::cos(angle)-1.f)-offset.z*std::sin(angle);
    }
    std::vector<Transform> transforms;
    transforms.reserve(model.bones.size());
    for (const auto& bone:model.bones) {
        Transform t;
        float bodyAngle=0;
        const auto& id=bone.name;
        const float sign=id.back()=='R'?1.f:-1.f;
        if (id=="Chest") bodyAngle=lean;
        else if (id=="Head") bodyAngle=-.74f*lean;
        else if (id.compare(0,5,"Thigh")==0) bodyAngle=thigh(sign);
        else if (id.compare(0,4,"Shin")==0) bodyAngle=shin(sign);
        else if (id.compare(0,4,"Foot")==0) bodyAngle=-thigh(sign)-shin(sign);
        else if (id.compare(0,3,"Arm")==0) bodyAngle=(sign>0?-18:4)+15*sign*run-18*c;
        else if (id.compare(0,7,"Forearm")==0) bodyAngle=(sign>0?-33:-58)-20*c;
        else if (id.compare(0,4,"Hand")==0) bodyAngle=50+38*c-15*sign*run-lean;
        Vec pivot=bone.pivot;
        Vec bend{frame ? 0.f : bodyAngle*radians,0,0};
        if (bone.drapeAttachment>=0)
            bend=drapeDirection(bone,pose);
        else if (bone.hair!=HairLock::Fixed)
            bend=hairBend(bone,pose,pivot,model.articulatedHair);
        const float cx=std::cos(bend.x),sx=std::sin(bend.x),cz=std::cos(bend.z),sz=std::sin(bend.z);
        Basis local{{cz,sz,0},{-sz*cx,cz*cx,sx},{sz*sx,-cz*sx,cx}};
        if (frame && bone.animationIndex>=0) local=quaternion(frame->joints[bone.animationIndex])*local;
        if (bone.parent>=0) {
            const auto& parent=transforms[bone.parent];
            pivot=parent.position(pivot);
            // Dense drape angles are absolute in the attachment frame. The joints still
            // inherit their positions from their immediate parents, keeping each span inextensible.
            t.basis=(bone.drapeAttachment>=0 ? transforms[bone.drapeAttachment].basis : parent.basis)*local;
        } else {
            if (id=="Pelvis") {
                if (frame) pivot=add(pivot,mul({frame->root[0],pose.airborne>.5f ? std::min(0.f,frame->root[1]) : frame->root[1],frame->root[2]},model.motionScale));
                else pivot.y-=drop;
            }
            t.basis=local;
        }
        if (handMount && (id=="HandR" || id=="Grip")) *handMount=pivot;
        if (handMount && frame && id=="HandR") {
            const auto* offset=frame->accessoryOffset;
            *handMount=add(pivot,mul(t.basis.apply({offset[0],offset[1],offset[2]}),model.motionScale));
        }
        if (facing && frame && id=="HandR") {
            const auto prop=t.basis*quaternion(frame->accessory);
            *facing={prop.z,prop.y};
        }
        if (id=="Pulse") {
            muzzle=pivot;
            t.scale=pose.flash;
        }
        // Fold the joint pivot into the translation once per bone.
        t.offset=sub(pivot,mul(t.basis.apply(bone.pivot),t.scale));
        transforms.push_back(t);
    }
    if (armFacing) for (int side=0;side<2;++side) {
        const int joint=model.forearms[side];
        if (joint>=0) (*armFacing)[side]={transforms[joint].basis.z,transforms[joint].basis.y};
    }
    // The crouch correction below keeps the ankle in this position. Both
    // camera modes can measure the same soles even with vertex skinning off.
    if (shoeHeight) for (int side=0;side<2;++side) {
        const int foot=model.feet[side];
        if (foot<0) continue;
        const auto& sole=model.soles[side];
        const auto& t=transforms[foot];
        (*shoeHeight)[side]=std::min(t.position(sole[0]).y,t.position(sole[1]).y)-std::min(sole[0].y,sole[1].y);
    }
    if (frame && pose.crouchHeight>0 && model.head>=0 && model.feet[0]>=0 && model.feet[1]>=0) {
        float correction=transforms[model.head].position(model.crown).y-pose.crouchHeight;
        // Fade in upward fitting as the character settles into a low stance.
        if (correction<0) correction*=pose.crouch;
        if (std::abs(correction)>.0001f) {
            for (auto& t:transforms) t.offset.y-=correction;
            if (skin) for (int foot:model.feet) fitCrouchLeg(model,transforms,foot,correction);
            if (handMount) handMount->y-=correction;
            muzzle.y-=correction;
        }
    }
    if (!skin) return muzzle;
    if (renderPose) {
        renderPose->bones.resize(transforms.size());
        for (size_t i=0;i<transforms.size();++i) {
            const auto& t=transforms[i];
            renderPose->bones[i]={{t.basis.z,t.basis.y},t.position(model.bones[i].pivot),t.scale};
        }
    }
    const bool drape=frame && pose.crouch>0 && !model.skirt.empty();
    auto& samples=renderPose ? renderPose->skirt : *output;
    samples.resize(renderPose ? (drape ? model.skirtVertices.size() : 0) : model.vertices.size());
    updateVertices(int32(samples.size()),[&](int32 i) {
        const auto& v=model.vertices[renderPose ? model.skirtVertices[i] : i];
        if (v.weights[0]==1.f && v.weights[1]==0.f) {
            const auto& t=transforms[v.joints[0]];
            samples[i]={t.position(v.position),t.basis.apply(v.normal)};
            return;
        }
        Sample result{};
        for (int k=0;k<4 && v.weights[k]>0;++k) {
            const auto& t=transforms[v.joints[k]];
            result.position=add(result.position,mul(t.position(v.position),v.weights[k]));
            result.normal=add(result.normal,mul(t.basis.apply(v.normal),v.weights[k]));
        }
        samples[i]=result;
    });
    if (drape) drapeSkirt(model,transforms,pose.crouch,[&](size_t i)->Sample& {
        return samples[renderPose ? i : model.skirt[i].vertex];
    });
    return muzzle;
}

Vec deform(const Model& model,const Pose& pose,std::vector<Sample>& output,Vec* mount,const motion::Frame* frame,
           Facing* facing,bool skin,std::array<float,2>* shoes,std::array<Facing,2>* arms) {
    return evaluatePose(model,pose,&output,nullptr,mount,frame,facing,skin,shoes,arms);
}

Vec poseForRender(const Model& model,const Pose& pose,RenderPose* palette,Vec* mount,const motion::Frame* frame,
                  Facing* facing,std::array<float,2>* shoes,std::array<Facing,2>* arms) {
    return evaluatePose(model,pose,nullptr,palette,mount,frame,facing,palette!=nullptr,shoes,arms);
}

bool Model::fitStandingHeight(float metres) {
    std::vector<Sample> standing;
    deform(*this,{},standing);
    if (standing.empty() || !(metres>0)) return false;
    const auto bounds=std::minmax_element(standing.begin(),standing.end(),
        [](const Sample& a,const Sample& b) { return a.position.y<b.position.y; });
    const float sole=bounds.first->position.y, height=bounds.second->position.y-sole;
    if (!std::isfinite(height) || height<=0) return false;
    for (auto& mesh:bodyMesh) mesh.Reset();
    const float factor=metres/height;
    motionScale*=factor;
    const auto fit=[=](Vec point) { return mul(sub(point,{0,sole,0}),factor); };
    crown=fit(bounds.second->position);
    for (auto& vertex:vertices) vertex.position=fit(vertex.position);
    for (auto& bone:bones) bone.pivot=fit(bone.pivot);
    for (int side=0;side<2;++side) {
        if (feet[side]<0) continue;
        float bottom=std::numeric_limits<float>::max();
        for (const auto& v:vertices)
            if (int(v.joints[0])==feet[side]) bottom=std::min(bottom,v.position.y);
        auto& solePoints=soles[side];
        bool first=true;
        for (const auto& v:vertices) {
            if (int(v.joints[0])!=feet[side] || v.position.y>bottom+.012f) continue;
            if (first || v.position.z<solePoints[0].z) solePoints[0]=v.position;
            if (first || v.position.z>solePoints[1].z) solePoints[1]=v.position;
            first=false;
        }
    }
    return true;
}
}
