#pragma once
#include <array>

namespace playable {
struct Character {
    const char* id;
    const char* name;
    const char* model;
    const char* postcard;
};
inline constexpr std::array<Character,3> characters{{
    {"runner","ランナー","runner.glb","result-postcard.png"},
    {"lumen","ルーメン","lumen.glb","result-lumen.png"},
    {"nox","ノクス","nox.glb","result-nox.png"}
}};
inline constexpr bool valid(int index) { return index>=0 && index<int(characters.size()); }
}
