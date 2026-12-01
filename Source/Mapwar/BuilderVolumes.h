#pragma once
#include "StreetRoutes.h"
#include <array>
#include <cmath>
#include <limits>
#include <string_view>
#include <vector>

namespace district {
enum class VolumeKind { None, WallBox, WallCylinder, FallBox };
struct BuilderVolume { VolumeKind kind{}; Point pos{},size{}; float yaw=0; };
inline constexpr std::array volumeNames{"wall-box","wall-cylinder","fall-box"};
// Keep enough headroom for multiplying by the largest stock model dimension.
inline constexpr float maxVolumeScale=std::numeric_limits<float>::max()/8.f;
inline VolumeKind volumeKind(std::string_view name) {
    for (size_t i=0;i<volumeNames.size();++i) if (name==volumeNames[i]) return VolumeKind(i+1);
    return VolumeKind::None;
}
inline Point baseVolumeSize(VolumeKind kind) {
    if (kind==VolumeKind::WallBox) return {4.f,.4f,3.f};
    if (kind==VolumeKind::WallCylinder) return {2.f,2.f,3.f};
    return {4.f,4.f,1.f};
}
inline bool validVolume(const BuilderVolume& v) {
    auto side=[](float x) { return x>0 && std::isfinite(x); };
    return v.kind!=VolumeKind::None && side(v.size.x) && side(v.size.y) && side(v.size.z) &&
        (v.kind!=VolumeKind::WallCylinder || v.size.x==v.size.y) && std::abs(v.yaw)<=3.142f &&
        std::abs(v.pos.x)<=2048 && std::abs(v.pos.y)<=2048 && std::abs(v.pos.z)<=1000;
}
inline std::array<Point,32> volumeRing(const BuilderVolume& v,float extent) {
    // Anything farther than the opposite playable corner is already outside
    // the stage. Limit only generated geometry, not the authored size.
    const float far=4*extent+16;
    const float rx=std::min(v.size.x*.5f,far),ry=std::min(v.size.y*.5f,far);
    std::array<Point,32> ring{};
    const float c=std::cos(v.yaw),s=std::sin(v.yaw);
    for (int i=0;i<(v.kind==VolumeKind::WallCylinder ? 32 : 4);++i) {
        const float a=i*(6.283185307f/32);
        const float x=v.kind==VolumeKind::WallCylinder ? rx*std::cos(a) : i==0 || i==3 ? -rx : rx;
        const float y=v.kind==VolumeKind::WallCylinder ? ry*std::sin(a) : i<2 ? -ry : ry;
        ring[i]={v.pos.x+c*x-s*y,v.pos.y+s*x+c*y,v.pos.z};
    }
    return ring;
}
inline bool touchesVolume(const BuilderVolume& v,float x,float y,float bottom,float top,float radius) {
    if (bottom>double(v.pos.z)+v.size.z || top<v.pos.z) return false;
    const float c=std::cos(v.yaw),s=std::sin(v.yaw),dx=x-v.pos.x,dy=y-v.pos.y;
    if (v.kind==VolumeKind::WallCylinder) return std::hypot(dx,dy)<=v.size.x*.5+radius;
    const float u=std::max(0.f,std::abs(c*dx+s*dy)-v.size.x*.5f);
    const float w=std::max(0.f,std::abs(-s*dx+c*dy)-v.size.y*.5f);
    return std::hypot(u,w)<=radius;
}
}
