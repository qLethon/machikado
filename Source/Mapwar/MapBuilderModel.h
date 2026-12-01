#pragma once

#include "District.h"
#include <map>
#include <optional>

namespace mapbuilder {
using district::Point;
using district::Round;
using Id = uint32_t;
inline constexpr float padRadius=.8f;
enum class Symmetry { Off, X, Y, Point };
enum class Kind { Prop, Red, Blue, Pad };

struct Item {
    Id id=0, mate=0;
    Kind kind=Kind::Prop;
    std::string prop;
    Point pos{}, landing{};
    float yaw=0, surfaceZ=0;
    bool reflected=false;
    Symmetry pairMode=Symmetry::Off;
};
struct Document {
    std::string stage;
    Symmetry symmetry=Symmetry::Off;
    std::map<Id,Item> items;
};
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

Point mirror(Point p,Symmetry mode);
Item mirrorItem(Item item,Symmetry mode);
bool similarSize(Point base, Point candidate);
bool sameItem(const Item& a,const Item& b);
bool validDocument(const Document& doc);
bool replaceProp(Item& item,const std::string& prop,Point oldSize,Point newSize);
std::optional<Hit> cast(const Round& map,Point from,Point to,Id ignore=0,Id ignoreMate=0);
bool permitted(const Hit& hit,const std::vector<Surface>& surfaces);
std::vector<district::WorldCollision::Face> transformedFaces(
    const std::vector<district::WorldCollision::Face>& local,const Item& item);

// World state is not copied for each edit. Transactions contain just the
// affected IDs (at most the selected item and its partner).
struct Change { std::optional<Item> before,after; };
struct Edit {
    std::vector<Change> items;
    Symmetry before=Symmetry::Off,after=Symmetry::Off;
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
