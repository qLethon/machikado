#include "CharacterMotion.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace motion {
Rotation blend(Rotation a,Rotation b,float t) {
    if (t<=0) return a;
    if (t>=1) return b;
    const float sign=a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w<0 ? -1.f : 1.f;
    Rotation r{a.x*(1-t)+sign*b.x*t,a.y*(1-t)+sign*b.y*t,a.z*(1-t)+sign*b.z*t,a.w*(1-t)+sign*b.w*t};
    float inv=1.f/std::sqrt(r.x*r.x+r.y*r.y+r.z*r.z+r.w*r.w);
    return {r.x*inv,r.y*inv,r.z*inv,r.w*inv};
}
void Frame::mix(const Frame& other,float t) {
    for (size_t i=0;i<joints.size();++i) joints[i]=blend(joints[i],other.joints[i],t);
    accessory=blend(accessory,other.accessory,t);rotor=blend(rotor,other.rotor,t);
    for (int i=0;i<3;++i) root[i]+=(other.root[i]-root[i])*t;
    for (int i=0;i<3;++i) accessoryOffset[i]+=(other.accessoryOffset[i]-accessoryOffset[i])*t;
    size+=(other.size-size)*t;
}
namespace {
struct Reader {
    const uint8_t* p;
    size_t left;
    bool ok=true;
    template<class T> T read() {
        T v{}; if (sizeof(T)>left) {ok=false;return v;}
        std::memcpy(&v,p,sizeof(T));p+=sizeof(T);left-=sizeof(T);return v;
    }
    std::string text() {
        const auto n=read<uint8_t>();
        if (!n || n>left) {ok=false;return {};}
        std::string v(reinterpret_cast<const char*>(p),n);p+=n;left-=n;return v;
    }
};
constexpr int width[]={4,3,1};
}
int Bank::index(const std::string& name) const {
    auto it=std::find(joints.begin(),joints.end(),name);
    return it==joints.end() ? -1 : int(it-joints.begin());
}
bool Bank::load(const uint8_t* bytes,size_t size) {
    if (!bytes || size<7 || std::memcmp(bytes,"MWM1",4)) return false;
    Reader r{bytes+4,size-4};
    Bank parsed;
    const int bones=r.read<uint8_t>(),count=r.read<uint16_t>();
    if (!bones || !count) return false;
    for(int i=0;i<bones;++i) {
        auto name=r.text();
        if (!r.ok || parsed.index(name)>=0) return false;
        parsed.upper.push_back(name!="Pelvis" && name.find("Thigh")!=0 && name.find("Shin")!=0 && name.find("Foot")!=0);
        parsed.joints.push_back(name);
    }
    for(int i=0;i<count;++i) {
        auto name=r.text();
        const auto ticks=r.read<uint16_t>();const auto loop=r.read<uint8_t>();
        Clip clip{ticks/60.f,loop==1,{}};
        const auto tracks=r.read<uint16_t>();
        if (!r.ok || !ticks || loop>1 || !tracks || tracks>bones*3) return false;
        for(int k=0;k<tracks;++k) {
            int joint=r.read<uint8_t>(),kind=r.read<uint8_t>(),frames=r.read<uint16_t>();
            if (!r.ok || joint>=bones || kind>2 || frames<=0 || frames>ticks+1) return false;
            size_t n=size_t(frames)*width[kind];
            if (n*sizeof(float)>r.left) return false;
            Channel c{joint,kind,{}};
            c.values.resize(n);std::memcpy(c.values.data(),r.p,n*sizeof(float));
            if (!std::all_of(c.values.begin(),c.values.end(),[](float x){return std::isfinite(x);})) return false;
            r.left-=n*sizeof(float);r.p+=n*sizeof(float);
            clip.channels.push_back(std::move(c));
        }
        if (!parsed.clips.emplace(name,std::move(clip)).second) return false;
    }
    if (r.left) return false;
    *this=std::move(parsed);return true;
}
bool Bank::applySelection(const uint8_t* bytes,size_t size) {
    if (!bytes || size<8) return false;
    const bool legacy=std::memcmp(bytes,"MWS1",4)==0;
    if (!legacy && std::memcmp(bytes,"MWS2",4)) return false;
    uint32_t meta=0;
    std::memcpy(&meta,bytes+4,4);
    if (meta>size-8) return false;
    const auto offset=size_t(8)+meta;
    Bank picked;
    if (!picked.load(bytes+offset,size-offset) || picked.joints!=joints) return false;
    for (const auto& entry:picked.clips) {
        auto it=clips.find(entry.first);
        if (it==clips.end() || it->second.duration!=entry.second.duration ||
            it->second.loop!=entry.second.loop || it->second.channels.size()!=entry.second.channels.size()) return false;
        for (size_t j=0;j<entry.second.channels.size();++j) {
            const auto& actual=entry.second.channels[j];const auto& expected=it->second.channels[j];
            if (actual.kind!=expected.kind || actual.joint!=expected.joint) return false;
        }
    }
    const int accessory=index("Accessory");
    for (auto& entry:picked.clips) {
        // Older studio selections embed the pre-constraint arm animation. Keep
        // their unarmed picks; the studio rebuilds the armed picks on next open.
        const auto& tracks=entry.second.channels;
        if (legacy && std::any_of(tracks.begin(),tracks.end(),[accessory](const Channel& track) {
            return track.joint==accessory && track.kind==2;
        })) continue;
        clips.at(entry.first)=std::move(entry.second);
    }
    return true;
}
void Bank::sample(const Clip& clip,float time,Frame& out,bool upperOnly) const {
    if (!upperOnly) {
        out.joints.assign(joints.size(),{});std::fill_n(out.root,3,0.f);
    } else {
        for (size_t j=0;j<joints.size();++j) if (upper[j]) out.joints[j]={};
    }
    out.accessory={};out.rotor={};out.size=1;
    std::fill_n(out.accessoryOffset,3,0.f);
    const float phase=clip.loop ? std::fmod(std::max(0.f,time),clip.duration)/clip.duration :
                                   std::clamp(time/clip.duration,0.f,1.f);
    for (const auto& c:clip.channels) {
        if (upperOnly && !upper[c.joint]) continue;
        const int stride=width[c.kind],last=int(c.values.size())/stride-1;
        const float at=phase*last;const int i=int(at);
        const float* a=c.values.data()+i*stride;
        const float* b=i==last ? a : a+stride;
        const float t=at-i;
        if (c.kind==1) {
            auto* delta=joints[c.joint]=="Accessory" ? out.accessoryOffset : out.root;
            for(int k=0;k<3;++k) delta[k]=a[k]+(b[k]-a[k])*t;
        }
        else if (c.kind==2) out.size=a[0]+(b[0]-a[0])*t;
        else {
            Rotation q=blend({a[0],a[1],a[2],a[3]},{b[0],b[1],b[2],b[3]},t);
            out.joints[c.joint]=q;
            if (joints[c.joint]=="Accessory") out.accessory=q;
            else if (joints[c.joint]=="PropRotor") out.rotor=q;
        }
    }
}
}
