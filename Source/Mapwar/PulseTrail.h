#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace district {
enum class Weapon;

struct Point {
    float x = 0, y = 0, z = 0;
};
inline Point along(Point p, Point direction, float distance) {
    return {p.x+direction.x*distance,p.y+direction.y*distance,p.z+direction.z*distance};
}
inline Point difference(Point a, Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline float dot(Point a, Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline Point cross(Point a, Point b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }

struct PulseTrail {
    static constexpr float duration = .30f;
    Point start, end;
    int muzzleOwner;
    float remaining = duration;
    Weapon weapon{};
    bool audioPending = true;
    int projectile = 0;

    // Bind only on the firing frame. An avatar may already have respawned when a room event arrives.
    void bindMuzzle(Point muzzle) {
        const auto offset = difference(muzzle,start), ray = difference(end,start);
        if (dot(offset,offset) < 4.f)
            start = dot(offset,ray) < dot(ray,ray) ? muzzle : end;
        muzzleOwner = -1;
    }
};

struct TrailVertex {
    Point position;
    float red, green, blue, alpha;
};
// Four cross sections taper each end. The pale centre and transparent edges share one ribbon.
inline std::array<TrailVertex,20> trailRibbon(const PulseTrail& trail, Point eye,float widthScale=1.f) {
    const auto ray = difference(trail.end,trail.start);
    const float length = std::sqrt(dot(ray,ray));
    const auto direction = along({},ray,1.f/std::max(length,.001f));
    auto side = cross(direction,difference(eye,trail.start));
    if (dot(side,side)<1e-8f) side = cross(direction,std::abs(direction.z)<.9f ? Point{0,0,1} : Point{0,1,0});
    side = along({},side,1.f/std::sqrt(std::max(dot(side,side),1e-8f)));
    const float life = std::clamp(trail.remaining/PulseTrail::duration,0.f,1.f);
    const float taper = std::min(.28f,length*.18f);
    const float sections[] = {0.f,taper,length-taper,length};
    constexpr float lanes[] = {-1.f,-.24f,0.f,.24f,1.f};
    std::array<TrailVertex,20> vertices{};
    for (int row=0;row<4;++row) {
        const bool tip = row==0 || row==3;
        const auto p = along(trail.start,direction,sections[row]);
        const auto view = difference(eye,p);
        const float width = widthScale*(.013f+.0011f*std::min(120.f,std::sqrt(dot(view,view))))*(tip?.28f:1.f);
        for (int lane=0;lane<5;++lane) {
            const bool core = lane==2;
            const float opacity = lane==0 || lane==4 ? 0.f : core ? 1.f : .65f;
            vertices[row*5+lane] = {along(p,side,width*lanes[lane]),core?.82f:.16f,1.f,core?.94f:.71f,
                                    opacity*life*(tip?.55f:1.f)};
        }
    }
    return vertices;
}
inline constexpr auto trailIndices = [] {
    std::array<int,72> indices{};
    int n=0;
    for (int row=0;row<3;++row) for (int lane=0;lane<4;++lane) {
        const int i=row*5+lane;
        for (int v : {i,i+5,i+1,i+1,i+5,i+6}) indices[n++]=v;
    }
    return indices;
}();
}
