#pragma once
#include "District.h"
#include <map>
#include <optional>

namespace mapbuilder {
inline constexpr float minTunnelWidth=1.8f,maxTunnelWidth=20.f,defaultTunnelWidth=5.f;
inline constexpr float minTunnelHeight=1.8f,maxTunnelHeight=20.f,defaultTunnelHeight=2.6f;
struct Tunnel {
    uint32_t id=0;
    std::vector<district::Point> path;
    std::string texture="metal-steel";
    bool rounded=false;
    float width=3.1f;
    std::string floorTexture="stone-concrete",ceilingTexture="metal-painted";
    std::array<std::optional<district::Point>,2> portals;
    float height=defaultTunnelHeight;
};
struct TunnelPlane { district::Point normal; float offset; };
struct TunnelCut {
    district::Point low,high;
    std::vector<TunnelPlane> planes;
};
struct TunnelLiner {
    uint32_t id;
    std::string texture;
    std::vector<district::Vertex> vertices;
};
struct TunnelGeometry {
    std::vector<TunnelCut> cuts;
    std::vector<TunnelLiner> liners;
};
bool validTunnel(const Tunnel& t);
std::vector<district::Point> tunnelPath(const Tunnel& t);
std::array<district::Point,4> tunnelPortalOutline(district::Point centre,district::Point normal,float width,float height=defaultTunnelHeight);
struct TunnelRoomJoin {
    float depth=0;
    std::optional<float> floor;
};
using TunnelSleeves=std::map<uint32_t,std::array<std::optional<TunnelRoomJoin>,2>>;
TunnelGeometry makeTunnels(const std::map<uint32_t,Tunnel>& tunnels,const TunnelSleeves& sleeves={});
bool cutTriangles(std::vector<district::Vertex>& vertices,const std::vector<TunnelCut>& cuts);
}
