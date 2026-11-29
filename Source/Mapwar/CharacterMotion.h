#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "ToyWeapons.h"

namespace motion {
struct Rotation { float x=0,y=0,z=0,w=1; };
Rotation blend(Rotation a,Rotation b,float alpha);
struct Frame {
    std::vector<Rotation> joints;
    Rotation accessory, rotor;
    float root[3]{}, size=1;
    float accessoryOffset[3]{};
    void mix(const Frame& other,float alpha);
};
struct Channel {
    int joint,kind;
    std::vector<float> values;
};
struct Clip { float duration; bool loop; std::vector<Channel> channels; };
struct Bank {
    std::unordered_map<std::string,Clip> clips;
    std::vector<std::string> joints;
    std::vector<bool> upper;
    bool load(const uint8_t* bytes,size_t size);
    bool applySelection(const uint8_t* bytes,size_t size);
    int index(const std::string& name) const;
    void sample(const Clip& clip,float time,Frame& out,bool upperOnly=false) const;
};
struct Input {
    district::Weapon weapon=district::Weapon::MachineGun;
    bool armed=true,flying=false,air=false,secondJump=false,sprint=false,zoom=false,trigger=false,heavySwing=false,spinning=false;
    float crouch=0,forward=0,right=0,speed=0,vertical=0,pitch=0,turn=0;
    int health=2000,life=0,shots=0,hitSide=0;
    bool delayedRespawn=false;
};
struct Track {
    std::string name;
    float time=0;
    void play(const std::string& next,float dt,float start=0);
};
class Player {
    bool started=false;
    bool striding=false;
    bool swingSoundPending=false, swingContactPending=false;
    Input prior;
    std::string action,transition,follow,airStage;
    float actionLeft=0,transitionLeft=0,transitionClock=0,actionClock=0;
    float blendLeft=0;
    Frame previous,display;
public:
    Track body,arms;
    bool swingSound=false, swingContact=false, heavySound=false;
    int equipped=-1;
    bool awaitingSwingContact() const { return swingContactPending; }
    bool isStriding() const { return striding; }
    void reset();
    const Frame& advance(const Bank& bank,const Input& input,float dt);
};
const char* weaponName(district::Weapon weapon);
}
