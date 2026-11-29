#pragma once
#include "MenuUI.h"
#include "NoxVoice.h"

namespace noxvoice {
struct Callout {Cue cue;menu::Glyph icon;const char* label;};
inline constexpr std::array<Callout,12> callouts{{
    {Cue::Quiet,menu::Glyph::EyeClosed,"しずかに"},
    {Cue::Enemy,menu::Glyph::Target,"敵を発見"},
    {Cue::Behind,menu::Glyph::LookBack,"後ろに注意"},
    {Cue::Help,menu::Glyph::Shield,"援護をお願い"},
    {Cue::Follow,menu::Glyph::ArrowUp,"こちらです"},
    {Cue::Retreat,menu::Glyph::Back,"下がりましょう"},
    {Cue::Agree,menu::Glyph::Check,"任せてください"},
    {Cue::Thanks,menu::Glyph::People,"ありがとう"},
    {Cue::Praise,menu::Glyph::Medal,"すごいです"},
    {Cue::Sorry,menu::Glyph::Person,"ごめんなさい"},
    {Cue::ShyLaugh,menu::Glyph::Sun,"照れ笑い"},
    {Cue::Laugh,menu::Glyph::Sound,"嬉しい笑い"}
}};
inline constexpr menu::Rect closeVoice{985,128,48,40};
inline constexpr menu::Rect voiceHint{36,526,202,43};
inline menu::Rect calloutRect(int index) {return {244.f+198.f*(index%4),191.f+108.f*(index/4),186,96};}
inline int calloutAt(float x,float y) {
    for (int i=0;i<int(callouts.size());++i) if (calloutRect(i).contains(x,y)) return i;
    return -1;
}
}
