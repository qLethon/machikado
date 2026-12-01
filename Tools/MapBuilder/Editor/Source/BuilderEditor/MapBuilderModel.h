#pragma once

#include "District.h"
#include "BuilderTunnelGeometry.h"
#include <map>
#include <optional>

namespace mapbuilder {
using district::Point;
using district::Round;
using Id = uint32_t;
inline constexpr float padRadius=.8f;
inline constexpr float minPropScale=.25f,maxPropScale=4.f;
inline constexpr char terrainBlock[]="terrain-block";
inline constexpr char defaultBlockTexture[]="stone-concrete";
inline constexpr float minBoxEdge=.1f,maxBoxEdge=200.f;
struct OrbitCamera {
    Point pivot{};
    float yaw=-2.35f,elevation=.98f,distance=30.f;
    Point eye() const;
    void frame(Point centre,float metres);
    void orbit(float dx,float dy);
    void pan(float dx,float dy);
    void zoom(int steps);
};
enum class Symmetry { Off, X, Y, Point };
// Antenna: the sabotage scanner's floor point. At most one, never paired.
enum class Kind { Prop, Red, Blue, Pad, Antenna };

struct Item {
    Id id=0, mate=0;
    Kind kind=Kind::Prop;
    std::string prop;
    Point pos{}, landing{};
    float yaw=0, surfaceZ=0;
    float scale=1.f;
    Point boxSize{2,2,2};
    std::string texture=defaultBlockTexture;
    bool reflected=false;
    bool hollow=false;
    Symmetry pairMode=Symmetry::Off;
    Point pairOrigin{};
};
bool isBlock(const Item& item);
float shellThickness(Point size);
inline district::VolumeKind propVolume(std::string_view id) {
    return id.starts_with("volume-") ? district::volumeKind(id.substr(7)) : district::VolumeKind::None;
}
inline district::BuilderVolume itemVolume(const Item& item) {
    const auto kind=propVolume(item.prop);
    return {kind,item.pos,district::along({},district::baseVolumeSize(kind),item.scale),item.yaw};
}
bool validBlockTexture(const std::string& name);
bool customBlockTexture(const std::string& name);
Point localScale(const Item& item);
bool validBox(const Item& item);
struct Document {
    std::string stage;
    Symmetry symmetry=Symmetry::Off;
    std::map<Id,Item> items;
    std::optional<Point> symmetryOrigin;
    std::map<Id,Tunnel> tunnels;
};
TunnelGeometry makeDocumentTunnels(const Document& doc);
struct Surface {
    std::vector<Point> polygon;
    float z=0;
    bool contains(Point p) const;
};
struct Hit {
    Point pos{}, normal{};
    float fraction=1;
    Id owner=0; // Zero denotes the stage; markers are picked separately.
};
struct RailSocket {
    Point pos{},out{},up{};
};
RailSocket worldRailSocket(const Item& item,const RailSocket& socket);
bool railJoined(const RailSocket& a,const RailSocket& b);
std::optional<Item> alignRail(Item item,const RailSocket& local,const RailSocket& target);

Point mirror(Point p,Symmetry mode,Point origin={});
struct TunnelPointEdit { Tunnel tunnel; int index; std::optional<int> mirrorIndex; };
std::optional<TunnelPointEdit> insertTunnelPoint(const Tunnel& tunnel,int span,Point p,Symmetry mode,Point origin);
std::optional<int> pairedTunnelPoint(const Tunnel& tunnel,int index,Symmetry mode,Point origin);
Tunnel moveTunnelPoint(const Tunnel& tunnel,int index,Point p,Symmetry mode,Point origin);
bool validSymmetryOrigin(Point p);
Item mirrorItem(Item item,Symmetry mode);
bool similarSize(Point base, Point candidate);
bool sameItem(const Item& a,const Item& b);
bool validDocument(const Document& doc);
bool replaceProp(Item& item,const std::string& prop,Point oldSize,Point newSize);
std::optional<Hit> cast(const Round& map,Point from,Point to,Id ignore=0,Id ignoreMate=0,
                        const district::WorldCollision* stagePick=nullptr,bool pickVolumes=true);
bool permitted(const Hit& hit,const std::vector<Surface>& surfaces);
std::vector<district::WorldCollision::Face> transformedFaces(
    const std::vector<district::WorldCollision::Face>& local,const Item& item);

// World state is not copied for each edit. Transactions contain just the
// affected IDs (at most the selected item and its partner).
struct Change { std::optional<Item> before,after; };
struct Edit {
    std::vector<Change> items;
    Symmetry before=Symmetry::Off,after=Symmetry::Off;
    struct OriginChange { std::optional<Point> before,after; };
    std::optional<OriginChange> origin;
    struct TunnelChange { std::optional<Tunnel> before,after; };
    std::optional<TunnelChange> tunnel;
};
class History {
    std::vector<Edit> past,future;
    void apply(const Edit& edit,bool forward);
public:
    Document doc;
    Id nextId=1;
    void reset(Document loaded);
    const Edit* commit(Edit edit);
    const Edit* undo();
    const Edit* redo();
    bool canUndo() const { return !past.empty(); }
    bool canRedo() const { return !future.empty(); }
};
}
