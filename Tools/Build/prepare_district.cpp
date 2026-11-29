#include "DistrictPrepared.h"
#include <fstream>
#include <fcntl.h>
#include <io.h>
#include <iostream>

int main(int argc,char** argv) {
    if(argc!=3) return 1;
    const int width=std::stoi(argv[1]);const bool measured=std::stoi(argv[2])!=0;
    _setmode(_fileno(stdin),_O_BINARY);_setmode(_fileno(stdout),_O_BINARY);
    uint32_t n=0;
    if(!std::cin.read(reinterpret_cast<char*>(&n),4)||n>512u*1024*1024) return 1;
    std::vector<uint8_t> bytes(n);
    district::Mesh mesh;
    if(!std::cin.read(reinterpret_cast<char*>(bytes.data()),n)||!district::readMesh(bytes.data(),n,mesh)) return 1;
    std::vector<uint8_t>().swap(bytes);
    std::vector<district::SurfaceUse> uses;
    for(int tag;(tag=std::cin.get())!=EOF;) uses.push_back(static_cast<district::SurfaceUse>(tag));
    if(!uses.empty() && uses.size()!=mesh.batch.size()) return 1;
    district::PreparedDistrict result;
    result.build(mesh,width,measured,uses);
    auto put=[](const void* p,size_t n){return bool(std::cout.write(static_cast<const char*>(p),n));};
    district::PreparedWriter<decltype(put)> writer{put};
    return result.archive(writer,mesh,width,measured) && std::cout.flush() ? 0 : 1;
}
