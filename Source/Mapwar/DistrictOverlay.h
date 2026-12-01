#pragma once

#include "MenuUI.h"
#include "GameHudVisual.h"

class UCanvas;
namespace district::overlay {
enum class PlayerMarker { None, AllyName, EnemyTriangle };

template<class InView>
PlayerMarker playerMarker(const Round& game,int viewer,int target,Point camera,Point feet,float crouch,InView inView) {
    if (!game.battle() || viewer==target) return PlayerMarker::None;
    const float height=bodyHeight(crouch);
    const Point head{feet.x,feet.y,feet.z+eyeHeight(crouch)};
    if (teamMode(game.mode) && game.battery.allies(viewer,target))
        return inView(head) ? PlayerMarker::AllyName : PlayerMarker::None;

    auto visible=[&](Point sample) {
        if (!inView(sample) || !game.clear(camera,sample)) return false;
        // The ground and road meshes are separate from the walls and props in clear().
        const Point ray=difference(sample,camera);
        const int steps=std::max(1,int(std::ceil(std::max(std::abs(ray.x),std::abs(ray.y)))));
        for (int i=1;i<=steps;++i) {
            const auto p=along(camera,ray,float(i)/steps);
            if (p.z<game.floorZ(p.x,p.y)) return false;
        }
        return true;
    };
    const Point chest{feet.x,feet.y,feet.z+.65f*height};
    if (visible(head) || visible(chest) || visible({feet.x,feet.y,feet.z+.24f*height}))
        return PlayerMarker::EnemyTriangle;
    const float distance=std::hypot(feet.x-camera.x,feet.y-camera.y);
    if (distance>.001f) {
        const Point shoulder{(feet.y-camera.y)*.19f/distance,(camera.x-feet.x)*.19f/distance,0};
        if (visible(along(chest,shoulder,1)) || visible(along(chest,shoulder,-1))) return PlayerMarker::EnemyTriangle;
    }
    return PlayerMarker::None;
}

constexpr float revealDistance = 32.f;
inline bool nearEdge(Point p,float halfWidth=extent) {
    return halfWidth - std::max(std::abs(p.x),std::abs(p.y)) < revealDistance;
}
inline float wallFade(float distance) {
    const float t = std::clamp(1.f-distance/revealDistance,0.f,1.f);
    return t*t*(3.f-2.f*t);
}
struct WallVertex { Point pos; float alpha; };
using WallQuad = std::array<WallVertex,4>;

// Only emit the nearby length of each side. Each column follows the district's elevation.
template<class Emit>
void boundary(const Round& map, Emit emit) {
    const Point eye = map.player;
    const float radius=map.worldExtent();
    if (!nearEdge(eye,radius)) return;
    for (int axis = 0; axis < 2; ++axis) {
        const float across = axis == 0 ? eye.x : eye.y;
        const float along = axis == 0 ? eye.y : eye.x;
        for (float edge : {-radius,radius}) {
            if (std::abs(across-edge) >= revealDistance) continue;
            auto column = [&](float t) {
                Point p = axis == 0 ? Point{edge,t,0} : Point{t,edge,0};
                p.z = map.floorZ(p.x,p.y);
                return WallVertex{p,wallFade(std::hypot(across-edge,along-t))};
            };
            const float start = std::max(-radius,2.f*std::floor((along-revealDistance)/2.f));
            const float end = std::min(radius,along+revealDistance);
            auto left = column(start);
            for (float t = start; t < end; t += 2.f) {
                const auto right = column(t+2.f);
                auto band = [&](WallVertex a, WallVertex b, float low, float high, float bottom, float top) {
                    WallQuad quad{a,b,b,a};
                    for (int i=0; i<4; ++i) {
                        quad[i].pos.z += i<2 ? low : high;
                        quad[i].alpha *= i<2 ? bottom : top;
                    }
                    emit(quad);
                };
                // Translucent field, with a light four-metre grid to make the surface legible.
                band(left,right,-1.f,4.8f,.21f,.16f);
                band(left,right,4.8f,8.f,.16f,0.f);
                for (float z : {.8f,4.8f}) band(left,right,z,z+.045f,.45f,.45f);
                if (int(t+radius)%4 == 0) {
                    const auto post = column(t+.045f);
                    band(left,post,-1.f,4.8f,.42f,.32f);
                    band(left,post,4.8f,8.f,.32f,0.f);
                }
                left = right;
            }
        }
    }
}

// After a team claims the antenna, diamonds close on the enemies for scanIntro seconds.
// Every scanPeriod the enemy marks reappear and fade out over scanFade seconds.
constexpr float scanIntro=.3f, scanPeriod=5.f, scanFade=1.f;
inline float scanMarkAlpha(float since) {
    if (!(since>=scanIntro)) return 0;
    const float t=std::fmod(since-scanIntro,scanPeriod);
    return t<scanFade ? 1-t/scanFade : 0;
}
struct Pixel { float x, y; };
struct PartyMap {
    int local=0;
    bool scanPulse=true; // false between the periodic scans
    std::array<std::optional<Point>,maxPlayers> allies{};
    std::array<std::optional<Point>,maxPlayers> scannedEnemies{};
};
PartyMap partyMap(const Round& game,const FMapwarRoom& room,TFunctionRef<bool(Point,float)> onScreen);
PartyMap partyMap(const Round& game,const FMapwarRoom& room,UCanvas* canvas);
constexpr menu::Rect mapRect{1059,475,176,176};
inline Pixel mapPosition(Point p,float radius=extent) {
    return {mapRect.x+mapRect.w*std::clamp((p.x+radius)/(2*radius),0.f,1.f),
            mapRect.y+mapRect.h*std::clamp((radius-p.y)/(2*radius),0.f,1.f)};
}
// Same chart and north-up coordinates as the start screen. The footer leaves corner streets visible.
template<class Image, class Triangle>
void minimap(const menu::Canvas& ui, const Round& game, bool hasBuildingLod, Image drawChart, Triangle triangle,
             const PartyMap& party={}) {
    using menu::Ink;
    using menu::Glyph;
    constexpr auto r = mapRect;
    // Theme 02: Pop Street Minimap Sticker (#FFFDF5 frame + thick black outline + hard shadow)
    const menu::Rect shell{r.x-8,r.y-8,r.w+16,r.h+(hasBuildingLod ? 59.f : 38.f)};
    ui.panelBox(shell,menu::SurfaceKind::HudGlass,Ink::Background,14.f);
    ui.box({r.x-2.5f,r.y-2.5f,r.w+5.f,r.h+5.f},Ink::Background);
    drawChart(r);
    const auto center=game.chartCenter();
    if (teamMode(game.mode)) {
        const auto marker=[&](Point point,Glyph mark,Ink color,bool large=false) {
            const auto p=mapPosition({point.x-center.x,point.y-center.y,0},game.chartExtent());
            const float size=large ? 19.f : 14.f;
            const float x=std::clamp(p.x-size/2,r.x,r.x+r.w-size),y=std::clamp(p.y-size/2,r.y,r.y+r.h-size);
            ui.box({x,y,size,size},Ink::Background);
            ui.symbol({x+1,y+1,size-2,size-2},mark,color);
            return menu::Rect{x,y,size,size};
        };
        if (game.mode==Mode::CaptureBattery) for (int team=0;team<2;++team) {
            const auto ink=gamehud::teamInk(team);
            const auto home=marker(game.batteryBase(team),Glyph::House,ink,true);
            const float badgeX=std::min(home.x+home.w-1,r.x+r.w-12);
            ui.box({badgeX,home.y,12,12},Ink::Background);
            ui.symbol({badgeX,home.y,12,12},gamehud::teamEmblem(team),ink);
            const auto& cell=game.battery.cells[team];
            if (cell.place==BatteryPlace::Home) {
                ui.box({badgeX,home.y+11,12,9},Ink::Background);
                ui.symbol({badgeX,home.y+11,12,9},Glyph::Battery,ink);
            } else if (cell.place==BatteryPlace::Dropped) {
                marker(cell.drop,Glyph::Battery,ink,true);
            }
        }
        for (int id=0;id<maxPlayers;++id) {
            if (id==party.local || !party.allies[id] || !game.battery.allies(party.local,id)) continue;
            const int team=game.battery.teams[id];
            const auto ally=marker(*party.allies[id],Glyph::People,gamehud::teamInk(team));
            const auto& carried=game.battery.cells[1-team];
            if (game.mode==Mode::CaptureBattery && carried.place==BatteryPlace::Carried && carried.carrier==id) {
                const float right=std::min(ally.x+ally.w-1,r.x+r.w-14);
                ui.box({right,ally.y,14,14},Ink::Background);
                ui.symbol({right,ally.y,14,14},Glyph::Battery,gamehud::teamInk(1-team));
            }
        }
        if (game.scannerOnFloor()) marker(game.scannerSpot(),Glyph::Antenna,Ink::Mint,true);
        if (game.scannerShowsEnemies(party.local) && party.scanPulse) {
            for (int id=0;id<maxPlayers;++id) if (party.scannedEnemies[id])
                marker(*party.scannedEnemies[id],Glyph::Target,gamehud::teamInk(1-game.sabotage.scanner));
        }
    }
    const auto pos = mapPosition({game.player.x-center.x,game.player.y-center.y,0},game.chartExtent());
    const float dx = std::cos(game.yaw), dy = -std::sin(game.yaw);
    auto vertex = [&](float forward,float side) {
        return Pixel{pos.x+dx*forward-dy*side,pos.y+dy*forward+dx*side};
    };
    triangle(vertex(9,0),vertex(-5,-6),vertex(-5,6),Ink::Background);
    triangle(vertex(6,0),vertex(-3,-3.5f),vertex(-3,3.5f),Ink::Orange);
    if (game.mode==Mode::CaptureBattery) for (int team=0;team<2;++team) {
        const auto& cell=game.battery.cells[team];
        if (cell.place==BatteryPlace::Carried && cell.carrier==party.local) {
            const auto x=std::clamp(pos.x+7,r.x,r.x+r.w-13),y=std::clamp(pos.y-7,r.y,r.y+r.h-13);
            ui.box({x,y,13,13},Ink::Background);
            ui.symbol({x,y,13,13},Glyph::Battery,gamehud::teamInk(team));
        }
    }
    // Theme 02 North Badge inside top-left of minimap
    ui.panelBox({r.x+6,r.y+6,20,20},menu::SurfaceKind::Keycap,Ink::Background,10.f);
    ui.centered({r.x+6,r.y+6,20,20},"N",10,Ink::Mint);
    const float y = r.y+r.h+6;
    triangle({r.x+5,y+2},{r.x+1,y+11},{r.x+9,y+11},Ink::Pink);
    ui.text(r.x+15,y-2,13,"N",Ink::Background);
    constexpr float scaleWidth = r.w*.2f;
    const float bar = r.x+r.w-86;
    ui.box({bar,y+9,scaleWidth,2},Ink::Background);
    ui.box({bar,y+5,2,6},Ink::Background);
    ui.box({bar+scaleWidth-2,y+5,2,6},Ink::Background);
    char distance[24];
    std::snprintf(distance,sizeof(distance),"%d m",int(std::lround(.4f*game.chartExtent())));
    ui.text(bar+scaleWidth+7,y-2,13,distance,Ink::Background);
    if (hasBuildingLod) {
        const float row = y+21;
        ui.panelBox({r.x-2,row-2,66,20},menu::SurfaceKind::Tag,Ink::BuildingLod3,5.f);
        ui.box({r.x,row,19,16},Ink::BuildingLod3);
        ui.symbol({r.x+2,row+1,15,14},Glyph::Building,Ink::Background);
        ui.text(r.x+23,row-1,13,"LOD3",Ink::Background);
        ui.panelBox({bar-2,row-2,66,20},menu::SurfaceKind::Tag,Ink::BuildingLod4,5.f);
        ui.box({bar,row,19,16},Ink::BuildingLod4);
        ui.symbol({bar+2,row+1,15,14},Glyph::Room,Ink::Paper);
        ui.text(bar+23,row-1,13,"LOD4",Ink::Paper);
    }
}
}
