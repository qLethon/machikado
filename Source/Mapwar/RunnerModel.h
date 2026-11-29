#pragma once

#include "CharacterMotion.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "UObject/WeakObjectPtrTemplates.h"
class UMapwarBodyMesh;

namespace runner {
struct Vec { float x=0, y=0, z=0; };
struct Vertex {
    Vec position, normal;
    float uv[2];
    unsigned joints[4];
    float weights[4];
};
enum class HairLock : uint8_t { Fixed, BobLeft, BobRight, BobBack, Cowlick, Ponytail, Long, Fringe, Cheek, Wisp };
struct Joint {
    std::string name;
    int parent;
    Vec pivot;
    HairLock hair=HairLock::Fixed;
    unsigned section=0;
    int drapeAttachment=-1;
    float drapeFraction=0;
    int animationIndex=-1;
};
struct Model {
    std::vector<Vertex> vertices;
    std::vector<std::array<float,4>> viewArm; // Prop-local wrist offset and signed forearm weight on view meshes.
    std::array<int,2> forearms{{-1,-1}};
    // Surface class, contact shadow and cheek coordinate for character shading.
    std::vector<std::array<float,3>> studioLighting;
    struct SkirtPoint {
        int vertex;
        float depth, front, left, blend, reach, fall;
    };
    std::vector<SkirtPoint> skirt;
    // Corrective section vertices, starting with skirt points and followed by shared seam vertices.
    std::vector<int> skirtVertices;
    mutable TWeakObjectPtr<UMapwarBodyMesh> bodyMesh[2];
    std::vector<std::array<int,3>> skirtFaces;
    int pelvis=-1;
    std::vector<int> indices;
    std::vector<Joint> bones;
    std::vector<uint8_t> texture;
    motion::Bank animations;
    float motionScale=1.f;
    int head=-1;
    std::array<int,2> feet{{-1,-1}};
    std::array<std::array<Vec,2>,2> soles{}; // heel and toe on each shoe
    Vec crown;
    bool hasHair=false, hasWisps=false, articulatedHair=false;
    bool load(const uint8_t* data, size_t length);
    bool fitStandingHeight(float metres);
};
struct HairLag { Vec offset; float turn=0, loft=0, wispLoft=0, curtainLoft=0, airborneWispLoft=0; };
constexpr unsigned drapeSections=24;
struct DrapeAngle { float pitch=0, wispPitch=0, side=0; };
// The original four samples also drive bangs, short hair and older rigs.
struct HairPose : std::array<HairLag,4> {
    std::array<DrapeAngle,drapeSections> drape{};
};
class HairDynamics {
    struct SurfaceLoad {
        float value=0, speed=0;
        void advance(float target,float frequency,float dt,bool settle);
    };
    struct Spring {
        std::array<float,4> offset{}, speed{};
        float loft=0, curtainLoft=0;
        SurfaceLoad surface, airborneSurface;
    };
    std::array<Spring,4> springs{};
    std::array<float,4> lastVelocity{};
    std::array<DrapeAngle,drapeSections> drapeAngles{}, drapeRates{};
    bool advanceDrape(float trail,float side,float suspension,float descent,float dt,HairPose& pose);
    bool active=false, wasAirborne=false;
public:
    // World displacement in glTF metres, heading and shortest turn in UE yaw radians.
    bool advance(Vec travel,float turn,float heading,float dt,HairPose& pose,bool followWisps=true,bool airborne=true);
};
struct Pose {
    float stride=0, speed=0, crouch=0, airborne=0, flash=0;
    float crouchHeight=0;
    HairPose hair{};
};
struct Sample { Vec position, normal; };
struct Facing { Vec forward{0,0,1},up{0,1,0}; };
struct BonePose { Facing axes; Vec pivot; float scale; };
struct RenderPose {
    std::vector<BonePose> bones;
    std::vector<Sample> skirt;
};
// Skin the mesh and return the muzzle joint in posed model space.
Vec deform(const Model& mesh, const Pose& pose, std::vector<Sample>& output, Vec* handMount=nullptr,
           const motion::Frame* frame=nullptr,Facing* facing=nullptr,bool skin=true,std::array<float,2>* shoeHeight=nullptr,
           std::array<Facing,2>* armFacing=nullptr);
// Supply a palette for a visible body, or nullptr for attachment and foot tracking alone.
Vec poseForRender(const Model& model,const Pose& pose,RenderPose* palette,Vec* handMount,const motion::Frame* frame,
                  Facing* facing,std::array<float,2>* shoeHeight=nullptr,std::array<Facing,2>* armFacing=nullptr);
}
