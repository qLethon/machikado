#pragma once

#include "MenuUI.h"

namespace builderui {
using menu::Rect;
constexpr Rect back{28,26,148,46}, catalogToggle{1018,26,234,46};
constexpr Rect previous{28,651,116,44}, next{1136,651,116,44}, open{513,651,254,44};
constexpr int catalogCols=4,catalogRows=2,catalogCount=catalogCols*catalogRows;
inline Rect card(int i) { return {28.f+(i%catalogCols)*307.f,127.f+(i/catalogCols)*248.f,298,234}; }
constexpr Rect toolStrip{20,19,1240,63}, palettePanel{20,92,324,604};
constexpr Rect mode{27,25,74,50}, pick{107,25,64,50}, red{177,25,64,50}, blue{247,25,64,50},
    pad{317,25,64,50}, grab{387,25,64,50}, rotateLeft{457,25,58,50}, rotateRight{521,25,58,50},
    trash{585,25,58,50}, replace{649,25,80,50}, undo{735,25,58,50}, redo{799,25,58,50},
    save{863,25,70,50}, exit{1177,25,76,50};
inline Rect symmetry(int i) { return {940.f+58.f*i,25,52,50}; }
inline Rect tab(int i) { return {28.f+104.f*i,103,100,52}; }
constexpr int paletteCols=3,paletteRows=5,paletteCount=paletteCols*paletteRows;
inline Rect tile(int i) { return {29.f+(i%paletteCols)*103.f,166.f+(i/paletteCols)*87.f,98,82}; }
constexpr Rect palettePrev{30,642,66,43}, paletteNext{267,642,66,43};
constexpr Rect walkHint{1074,24,181,54};
constexpr Rect dialogPanel{385,223,510,267}, inputName{418,312,444,49},
    cancel{418,400,142,51}, accept{651,400,211,51};
constexpr float markerHalf=14.f;
}
