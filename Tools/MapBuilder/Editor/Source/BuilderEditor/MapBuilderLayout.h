#pragma once

#include "MenuUI.h"

namespace builderui {
using menu::Rect;
constexpr Rect back{28,26,148,46}, catalogToggle{1018,26,234,46};
constexpr bool catalogBackAction(bool savedList,bool backKey,bool button) {
    return button || (savedList && backKey);
}
constexpr Rect previous{28,651,116,44}, next{1136,651,116,44}, open{513,651,254,44};
constexpr int catalogCols=4,catalogRows=2,catalogCount=catalogCols*catalogRows;
inline Rect card(int i) { return {28.f+(i%catalogCols)*307.f,127.f+(i/catalogCols)*248.f,298,234}; }
constexpr Rect toolStrip{20,19,1240,63}, palettePanel{20,92,324,604};
constexpr Rect editMode{28,25,143,50}, tunnelTool{178,25,172,50}, mode{357,25,143,50},
    frameView{728,25,98,50}, undo{833,25,59,50}, redo{898,25,59,50},
    save{963,25,69,50}, exportMap{1039,25,128,50}, exit{1174,25,78,50};
constexpr Rect contextPanel{355,92,905,104}, tunnelPanel{20,92,324,256};
constexpr Rect pick{364,100,62,40}, grab{432,100,66,40}, rotateLeft{504,100,60,40},
    rotateRight{570,100,60,40}, replace{636,100,78,40}, duplicate{720,100,67,40},
    terrain{793,100,79,40}, trash{878,100,56,40}, red{364,147,60,40},
    blue{430,147,60,40}, pad{496,147,70,40}, antenna{572,147,76,40}, volumeVisibility{1083,147,169,40};
inline Rect symmetry(int i) { return {941.f+49.f*i,100,44,40}; }
inline Rect tab(int i) { return {28.f+62.f*i,103,58,52}; }
constexpr Rect symmetryOrigin{1138,100,114,40};
inline Rect volumeTool(int i) { return {654.f+143.f*i,147,138,40}; }
constexpr Rect tunnelNew{364,100,155,40}, tunnelCurve{525,100,161,40}, tunnelTexture{692,100,178,40},
    tunnelAttach{737,147,162,40}, blockHollow{280,245,199,32}, tunnelWidthField{280,215,96,35}, tunnelHeightField{385,215,95,35};
constexpr int paletteCols=3,paletteRows=5,paletteCount=paletteCols*paletteRows;
inline Rect tile(int i) { return {29.f+(i%paletteCols)*103.f,166.f+(i/paletteCols)*87.f,98,82}; }
constexpr Rect palettePrev{30,642,66,43}, paletteNext{267,642,66,43};
constexpr Rect walkHint{28,25,153,50};
constexpr Rect blockPanel{257,140,766,448}, blockImport{280,518,150,46},
    blockCancel{699,518,126,46}, blockAccept{842,518,156,46}, blockSample{280,281,200,198};
inline Rect blockField(int axis) { return {500.f+axis*166.f,212,155,35}; }
inline Rect blockTab(int i,int count=6) { const float w=498.f/std::max(1,count); return {500.f+i*w,263,w-4,35}; }
inline Rect tunnelSurface(int i) { return {500.f+i*166.f,212,155,35}; }
inline Rect blockTile(int i) { return {500.f+(i%3)*166.f,311.f+(i/3)*91.f,155,83}; }
constexpr Rect dialogPanel{385,223,510,267}, inputName{418,312,444,49},
    cancel{418,400,142,51}, accept{651,400,211,51};
constexpr float markerHalf=14.f;
}
