#pragma once

#include "GameAudio.h"
#include "MapwarRoom.h"
#include "MenuUI.h"

class AMapwarController;
namespace pinmap { enum class EPlaceSearchState; }

namespace menufeedback {
enum class Event { None, Select, Back, Applied, Saved, Rejected, SettingChanged, BindSaved, BindSwapped, BindCleared,
    BindReset, Connecting, Connected, Disconnected, MemberJoined, MemberLeft, Ready, RoomNotice, PinSelected,
    Searching, SearchFound, SearchEmpty, SearchFailed, Generating, MapReady, Copied, NotReady,
    UpdateAvailable, UpdateUpToDate, UpdateDownloading, UpdateFailed };

struct Snapshot {
    district::Screen screen=district::Screen::Start;
    ERoomStage stage=ERoomStage::Offline;
    menu::LobbyPanel panel=menu::LobbyPanel::None;
    bool settings=false,bindings=false,listening=false,hold=false,dragging=false,settingsFailed=false;
    bool graphics=false,graphicsScreen=false;
    int graphicsRow=0;
    bool displayFailed=false;
    uint32 displayRevision=0;
    int sensitivity=100,selectedBinding=0;
    uint32 bindingRevision=0;
    FMapwarBindings::Feedback bindingResult=FMapwarBindings::Feedback::None;
    bool profile=false,editingName=false,equipment=false;
    int equipmentSlot=0;
    district::Loadout draft{};
    uint32 profileId=0,characterNotice=0,roomNotice=0;
    int character=0,team=0,seats=0;
    bool roomReady=false;
    district::Mode rules=district::Mode::FreeForAll,pendingRules=district::Mode::FreeForAll;
    int goal=0,pendingGoal=0;
    district::MapKind map=district::MapKind::City;
    bool pinOpen=false,pinned=false,pinBusy=false,library=false;
    int pinSelection=-1,libraryPage=0;
    double lat=0,lon=0;
    uint32 pinError=0;
    bool updateModal=false,updateManual=false;
    uint32 updateRevision=0;
    menu::UpdateState updateState=menu::UpdateState::Idle;
};

class Tracker {
public:
    gameaudio::Effect observe(const AMapwarController& pc,float dt);
    gameaudio::Effect update(const Snapshot& now,float dt);
    void report(Event event);
    void search(pinmap::EPlaceSearchState state);
    void draw(const menu::Canvas& ui) const;
    Event visible() const { return remaining>0 ? toast : Event::None; }
private:
    TOptional<Snapshot> previous;
    Event pending=Event::None,toast=Event::None;
    float remaining=0,selectCooldown=0;
    int sensitivityOnPress=100;
};
}
