#pragma once
#include "District.h"
#include <unordered_map>

// Derived data only. Every position, normal and UV still comes from district.mesh.
namespace district {
struct DrawChunk {
    uint32_t batch=0;
    bool concrete=false;
    std::vector<uint32_t> vertices,indices;
};
struct PreparedDistrict {
    std::vector<DrawChunk> chunks;
    StreetFloor floor;
    WorldCollision collision;

    struct VertexKey {
        Vertex vertex;
        float bottom,top;
        bool operator==(const VertexKey& other) const {return std::memcmp(this,&other,sizeof(*this))==0;}
    };
    struct KeyHash {
        size_t operator()(const VertexKey& k) const {
            uint32_t words[10];
            static_assert(sizeof(words)==sizeof(k));
            std::memcpy(words,&k,sizeof(k));
            size_t h=0;
            for (auto v:words) h^=size_t(v)+0x9e3779b9+(h<<6)+(h>>2);
            return h;
        }
    };
    static void split(const std::vector<Vertex>& source,uint32_t batch,bool concrete,bool wall,
                      std::vector<uint32_t>& tris,size_t begin,size_t end,std::vector<DrawChunk>& output) {
        // Split dense batches at their spatial median. Bounds follow real triangles, including
        // long triangles crossing the split. No triangle is clipped, duplicated or dropped.
        if (end-begin>8192) {
            constexpr float max=std::numeric_limits<float>::max();
            float lo[3]={max,max,max}, hi[3]={-max,-max,-max};
            auto center=[&](uint32_t t,int axis) {
                const auto coord=[axis](const Vertex& v){return axis==0 ? v.x : axis==1 ? v.y : v.z;};
                return coord(source[t])+coord(source[t+1])+coord(source[t+2]);
            };
            for (size_t i=begin;i<end;++i) for(int k=0;k<3;++k) {
                const float x=center(tris[i],k);
                lo[k]=std::min(lo[k],x); hi[k]=std::max(hi[k],x);
            }
            int axis=0;
            for (int k=1;k<3;++k) if(hi[k]-lo[k]>hi[axis]-lo[axis]) axis=k;
            const size_t mid=begin+(end-begin)/2;
            std::nth_element(tris.begin()+begin,tris.begin()+mid,tris.begin()+end,[&](uint32_t a,uint32_t b){
                const float ca=center(a,axis),cb=center(b,axis);
                return ca==cb ? a<b : ca<cb;
            });
            split(source,batch,concrete,wall,tris,begin,mid,output);
            split(source,batch,concrete,wall,tris,mid,end,output);
            return;
        }
        if (begin==end) return;
        auto& chunk=output.emplace_back();
        chunk.batch=batch; chunk.concrete=concrete;
        std::sort(tris.begin()+begin,tris.begin()+end);
        std::unordered_map<VertexKey,uint32_t,KeyHash> shared;
        chunk.indices.reserve((end-begin)*3);
        for (size_t i=begin;i<end;++i) {
            const uint32_t t=tris[i];
            const float bottom=wall ? std::min({source[t].z,source[t+1].z,source[t+2].z}) : 0.f;
            const float top=wall ? std::max({source[t].z,source[t+1].z,source[t+2].z}) : 0.f;
            for (uint32_t j=t;j<t+3;++j) {
                const auto [it,added]=shared.try_emplace(VertexKey{source[j],bottom,top},uint32_t(chunk.vertices.size()));
                if (added) chunk.vertices.push_back(j);
                chunk.indices.push_back(it->second);
            }
        }
    }
    void build(const Mesh& mesh,int width,bool meshFloor,const std::vector<SurfaceUse>& uses) {
        if(meshFloor) floor.build(mesh.batch.front(),float(width));
        collision.build(mesh,collisionInput::firstRoadPhotoBatch(mesh),{},uses,width);
        for(uint32_t i=0;i<mesh.batch.size();++i) {
            const auto& v=mesh.batch[i];
            std::vector<uint32_t> material,concrete;
            for(uint32_t t=0;t<v.size();t+=3) {
                const auto& a=v[t];const auto& b=v[t+1];const auto& c=v[t+2];
                if(i==0 && a.u==-2.f) continue;
                const bool vertical=meshFloor && i==0 && std::abs(a.nz)<.02f && std::abs(b.nz)<.02f && std::abs(c.nz)<.02f;
                const bool bank=collisionInput::bankFace(i,a,b,c,collisionInput::riverBankUV) ||
                                collisionInput::bankFace(i,a,b,c,collisionInput::bridgeBankUV);
                (vertical || bank ? concrete : material).push_back(t);
            }
            split(v,i,false,i==6,material,0,material.size(),chunks);
            split(v,i,true,false,concrete,0,concrete.size(),chunks);
        }
    }

    // Only index the geometry here. The live water mask and water level are map inputs.
    template<class Archive> bool archive(Archive& ar,const Mesh& mesh,int width,bool measured) {
        uint32_t count=uint32_t(chunks.size());
        if (!ar.scalar(count) || count>100000) return false;
        chunks.resize(count);
        for(auto& c:chunks) {
            uint32_t concrete=c.concrete;
            if(!ar.scalar(c.batch)||c.batch>=mesh.batch.size()||!ar.scalar(concrete)||concrete>1) return false;
            c.concrete=concrete!=0;
            if(!ar.array(c.vertices)||!ar.array(c.indices)||c.indices.size()%3 || c.vertices.empty()) return false;
            if constexpr (Archive::reading) {
                for(auto i:c.vertices) if(i>=mesh.batch[c.batch].size()) return false;
                for(auto i:c.indices) if(i>=c.vertices.size()) return false;
            }
        }
        if (!ar.scalar(floor.across)||!ar.scalar(floor.halfWidth)||floor.across<=0||floor.across>1024||
            !ar.array(floor.faces)||!ar.bins(floor.bins,measured ? size_t(floor.across)*floor.across : 0,floor.faces.size())) return false;
        if (!ar.scalar(collision.halfSize)||collision.halfSize!=width||!ar.scalar(collision.binCount)||
            collision.binCount!=int(std::ceil(2.f*width/collision.binWidth))||
            !ar.array(collision.faces)||!ar.array(collision.faceUse)||!ar.array(collision.indoorBins)) return false;
        const size_t n=size_t(collision.binCount)*collision.binCount;
        return (collision.faceUse.empty() || collision.faceUse.size()==collision.faces.size()) &&
            (collision.indoorBins.empty() || collision.indoorBins.size()==n) && ar.bins(collision.bins,n,collision.faces.size());
    }
};

template<class Sink> struct PreparedWriter {
    static constexpr bool reading=false;
    Sink put;
    template<class T> bool scalar(T& v){return put(&v,sizeof(v));}
    template<class T> bool array(std::vector<T>& v) {
        uint32_t n=uint32_t(v.size());
        return scalar(n) && (!n || put(v.data(),n*sizeof(T)));
    }
    bool bins(std::vector<std::vector<uint32_t>>& v,size_t expected,size_t) {
        if(v.size()!=expected) return false;
        for(auto& b:v) if(!array(b)) return false;
        return true;
    }
};

struct PreparedReader {
    static constexpr bool reading=true;
    const uint8_t* pos; size_t left;
    bool bytes(void* dst,size_t n) {
        if(n>left) return false;
        if(n) std::memcpy(dst,pos,n);
        pos+=n;left-=n;return true;
    }
    template<class T> bool scalar(T& v){return bytes(&v,sizeof(v));}
    template<class T> bool array(std::vector<T>& v) {
        uint32_t n;
        if(!scalar(n)||n>left/sizeof(T)) return false;
        v.resize(n);return bytes(v.data(),n*sizeof(T));
    }
    bool bins(std::vector<std::vector<uint32_t>>& v,size_t expected,size_t faceCount) {
        if(expected>left/4) return false;
        v.resize(expected);
        for(auto& b:v) {
            if(!array(b)) return false;
            for(auto id:b) if(id>=faceCount) return false;
        }
        return true;
    }
};
} // namespace district
