#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace district::collisionInput {

// The bank below a road is drawn down to the water but must admit the player's
// cylinder as it steps from one side of the approach to the other.
constexpr float riverBankUV=-3.f, bridgeBankUV=-4.f;
template<class Vertex>
bool bankFace(std::size_t batch,const Vertex& a,const Vertex& b,const Vertex& c,float marker) {
    return batch==2 && a.u==marker && b.u==marker && c.u==marker;
}

// The generator appends road-photo sheets after all buildings and furniture. For each
// drawn road triangle, it also stores one UV=-2 contact triangle in the street batch.
template<class Mesh>
std::size_t firstRoadPhotoBatch(const Mesh& mesh, std::int64_t reportedTriangles = -1) {
    constexpr std::size_t firstAtlasBatch = 9;
    if (mesh.batch.size() <= firstAtlasBatch) return mesh.batch.size();
    if (reportedTriangles < 0) {
        reportedTriangles = 0;
        const auto& street = mesh.batch.front();
        for (std::size_t i=0; i+2<street.size(); i+=3) {
            if (street[i].u == -2.f) ++reportedTriangles;
        }
    }
    std::size_t first = mesh.batch.size();
    while (reportedTriangles > 0 && first > firstAtlasBatch) {
        const auto triangles = static_cast<std::int64_t>(mesh.batch[--first].size()/3);
        reportedTriangles -= triangles;
    }
    return reportedTriangles == 0 ? first : mesh.batch.size();
}

// Each tree is rendered as two perpendicular alpha-masked quads. The opaque trunk at
// the base of each view in tree-cards.png covers ~26 of its 1024 pixels.
template<class Vertices, class Emit>
void forEachTreeTrunk(const Vertices& foliage, Emit emit) {
    for (std::size_t i=0; i+11<foliage.size(); i+=12) {
        const auto& a = foliage[i];
        const auto& b = foliage[i+1];
        const auto& top = foliage[i+2];
        const auto& other = foliage[i+6];
        const auto& otherEnd = foliage[i+7];
        if (a.u!=0.f || b.u!=.5f || top.u!=.5f || other.u!=.5f || otherEnd.u!=1.f ||
            a.v!=1.f || b.v!=1.f || top.v!=0.f) continue;
        const float width = std::hypot(b.x-a.x,b.y-a.y);
        const float height = top.z-a.z;
        if (!(width>0 && height>0) || !std::isfinite(width+height)) continue;
        emit((a.x+b.x)*.5f,(a.y+b.y)*.5f,a.z,a.z+.30f*height,width*(13.f/1024.f));
    }
}

// chart.png is a semantic map. Water is drawn before roads, so bridges retain
// passable cells. Older districts can supply the same map embedded in selector.png.
inline std::vector<std::uint8_t> waterCells(const std::uint8_t* bgra, std::size_t byteCount,
                                           int width, int height, int gridSize, bool selector = false) {
    if (!bgra || width<1 || height<1 || gridSize<1 ||
        std::uint64_t(width)*std::uint64_t(height)*4 > byteCount) return {};
    if (selector && (width!=1280 || height!=720)) return {};
    const int left=selector ? 574 : 0, top=selector ? 72 : 0;
    const int mapWidth=selector ? 584 : width, mapHeight=selector ? 584 : height;
    const int tolerance=selector ? 5 : 0;
    std::vector<std::uint8_t> water(std::size_t(gridSize)*gridSize);
    for (int row=0; row<gridSize; ++row) {
        const auto y=top+(2LL*row+1)*mapHeight/(2LL*gridSize);
        for (int col=0; col<gridSize; ++col) {
            const auto x=left+(2LL*col+1)*mapWidth/(2LL*gridSize);
            const auto* pixel=bgra+4*(std::size_t(y)*width+std::size_t(x));
            water[std::size_t(row)*gridSize+col] = std::abs(int(pixel[0])-191)<=tolerance &&
                std::abs(int(pixel[1])-182)<=tolerance && std::abs(int(pixel[2])-139)<=tolerance;
        }
    }
    return water;
}

} // namespace district::collisionInput
