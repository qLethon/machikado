#include "MenuFeedback.h"
#include "MapwarGame.h"
#include "Misc/Crc.h"
#include "PinPlaceSearch.h"

namespace menufeedback {
namespace {
using E=Event;
using G=menu::Glyph;
using I=menu::Ink;

struct Presentation {
    gameaudio::Effect sound;
    G icon;
    const char* label;
    I ink;
    int priority;
};
constexpr Presentation describe(E event) {
    using namespace gameaudio;
    switch (event) {
    case E::Select: return {UiSelect,G::None,"",I::Mint,1};
    case E::Back: return {UiBack,G::Back,"",I::Muted,1};
    case E::Applied: return {UiConfirm,G::Check,"決定しました",I::Mint,3};
    case E::Saved: return {UiConfirm,G::Save,"保存しました",I::Mint,3};
    case E::Rejected: return {UiReject,G::Warning,"操作を完了できませんでした",I::Orange,5};
    case E::SettingChanged: return {UiConfirm,G::Check,"設定を変更しました",I::Mint,3};
    case E::BindSaved: return {UiConfirm,G::Keyboard,"キーを割り当てました",I::Mint,3};
    case E::BindSwapped: return {UiConfirm,G::Swap,"キーを入れ替えました",I::Mint,3};
    case E::BindCleared: return {UiConfirm,G::Trash,"割り当てを解除しました",I::Mint,3};
    case E::BindReset: return {UiConfirm,G::Retry,"標準の割り当てに戻しました",I::Mint,3};
    case E::Connecting: return {UiSelect,G::Waiting,"部屋に接続しています",I::Paper,2};
    case E::Connected: return {gameaudio::Connected,G::Link,"部屋に入りました",I::Mint,4};
    case E::Disconnected: return {gameaudio::Disconnected,G::Exit,"部屋を退出しました",I::Paper,4};
    case E::MemberJoined: return {gameaudio::Connected,G::People,"メンバーが参加しました",I::Mint,3};
    case E::MemberLeft: return {gameaudio::Disconnected,G::People,"メンバーが退出しました",I::Paper,3};
    case E::Ready: return {gameaudio::Ready,G::Check,"全員の準備ができました",I::Mint,4};
    case E::RoomNotice: return {UiSelect,G::People,"部屋の案内が更新されました",I::Paper,2};
    case E::PinSelected: return {UiSelect,G::Pin,"ピンを選びました",I::Mint,2};
    case E::Searching: return {UiSelect,G::Search,"場所を検索しています",I::Paper,2};
    case E::SearchFound: return {gameaudio::SearchFound,G::Pin,"検索結果が見つかりました",I::Mint,3};
    case E::SearchEmpty: return {UiReject,G::Search,"場所が見つかりませんでした",I::Orange,5};
    case E::SearchFailed: return {UiReject,G::Warning,"検索できませんでした",I::Orange,5};
    case E::Generating: return {UiSelect,G::Waiting,"街を準備しています",I::Paper,2};
    case E::MapReady: return {TaskComplete,G::Pin,"街の準備ができました",I::Mint,4};
    case E::Copied: return {UiConfirm,G::Link,"コピーしました",I::Mint,3};
    case E::NotReady: return {UiReject,G::Waiting,"まだ開始できません",I::Orange,5};
    case E::UpdateAvailable: return {TaskComplete,G::Download,"新しいアップデートがあります",I::Mint,4};
    case E::UpdateUpToDate: return {UiConfirm,G::Check,"最新のバージョンです",I::Mint,3};
    case E::UpdateDownloading: return {UiSelect,G::Download,"アップデートをダウンロードしています",I::Paper,2};
    case E::UpdateFailed: return {UiReject,G::Warning,"アップデートを確認できませんでした",I::Orange,5};
    default: return {Silent,G::None,"",I::Muted,0};
    }
}

E bindingEvent(FMapwarBindings::Feedback result) {
    using F=FMapwarBindings::Feedback;
    switch (result) {
    case F::Saved: return E::BindSaved;
    case F::Swapped: return E::BindSwapped;
    case F::Reset: return E::BindReset;
    case F::Cleared: return E::BindCleared;
    case F::Failed: return E::Rejected;
    default: return E::None;
    }
}

E roomEvent(const Snapshot& a,const Snapshot& b) {
    using R=ERoomStage;
    if (a.stage!=b.stage) {
        if (b.stage==R::Connecting) return E::Connecting;
        if (b.stage==R::Lobby && (a.stage==R::Offline || a.stage==R::JoinPrompt || a.stage==R::Connecting)) return E::Connected;
        if (b.stage==R::Offline && a.stage==R::Connecting && b.roomNotice) return E::Rejected;
        if (b.stage==R::Offline && (a.stage==R::Lobby || a.stage==R::Playing || a.stage==R::Results)) return E::Disconnected;
        if (b.stage==R::JoinPrompt) return E::Select;
        if (b.stage==R::Offline) return E::Back;
    }
    if (b.stage==R::JoinPrompt && b.roomNotice && b.roomNotice!=a.roomNotice) return E::RoomNotice;
    if (a.stage!=R::Lobby || b.stage!=R::Lobby) return E::None;
    if (!a.roomReady && b.roomReady) return E::Ready;
    if (b.seats!=a.seats) return b.seats>a.seats ? E::MemberJoined : E::MemberLeft;
    if (b.team!=a.team) return E::Applied;
    if (b.roomNotice && b.roomNotice!=a.roomNotice) return E::RoomNotice;
    return E::None;
}

E menuEvent(const Snapshot& a,const Snapshot& b) {
    if (b.characterNotice && b.characterNotice!=a.characterNotice) return E::Rejected;
    if (b.pinError && b.pinError!=a.pinError) return E::Rejected;
    if (!a.pinBusy && b.pinBusy) return E::Generating;
    if (a.pinBusy && !b.pinBusy && b.pinOpen && !b.pinError) return E::Back;
    if (a.pinOpen && b.pinOpen && b.pinned && (!a.pinned || a.lat!=b.lat || a.lon!=b.lon)) return E::PinSelected;
    if ((a.pinOpen && !b.pinOpen) || (a.library && !b.library)) return E::Back;
    if ((!a.pinOpen && b.pinOpen) || (!a.library && b.library) || (a.library && b.library &&
        (a.pinSelection!=b.pinSelection || a.libraryPage!=b.libraryPage))) return E::Select;
    if (a.profile && b.profile && a.profileId!=b.profileId) return E::Applied;
    if (a.equipment && b.equipment && (a.equipmentSlot!=b.equipmentSlot || a.draft!=b.draft)) return E::Select;
    if (a.rules!=b.rules || a.goal!=b.goal || a.map!=b.map || a.character!=b.character)
        if (a.screen==district::Screen::Map && b.screen==district::Screen::Map) return E::Applied;
    if (a.panel==menu::LobbyPanel::Rules && b.panel==a.panel && (a.pendingRules!=b.pendingRules || a.pendingGoal!=b.pendingGoal))
        return E::Select;
    if (a.panel!=b.panel) return b.panel==menu::LobbyPanel::None ? E::Back : E::Select;
    if (a.editingName!=b.editingName) return b.editingName ? E::Select : E::Back;
    if (a.profile!=b.profile) return b.profile ? E::Select : E::Back;
    if (a.updateModal!=b.updateModal) return b.updateModal ? E::Select : E::Back;
    if (a.equipment!=b.equipment) return b.equipment ? E::Select : E::Back;
    if (a.bindings!=b.bindings) return b.bindings ? E::Select : E::Back;
    if (a.graphics!=b.graphics) return b.graphics ? E::Select : E::Back;
    if (b.graphics && (a.graphicsScreen!=b.graphicsScreen || a.graphicsRow!=b.graphicsRow)) return E::Select;
    if (a.settings!=b.settings) return b.settings ? E::Select : E::Back;
    if (b.bindings && b.listening!=a.listening) return b.listening ? E::Select : E::Back;
    if (b.bindings && b.selectedBinding!=a.selectedBinding) return E::Select;
    if (a.screen!=b.screen) {
        if (b.screen==district::Screen::Start || b.screen==district::Screen::Pause) return E::Back;
        if (b.screen==district::Screen::Map) return a.screen==district::Screen::Start ? E::Select : E::Back;
        if (a.screen==district::Screen::Map && b.screen==district::Screen::Play) return E::Select;
    }
    return E::None;
}
}

void Tracker::report(Event event) {
    if (describe(event).priority>=describe(pending).priority) pending=event;
}

void Tracker::search(pinmap::EPlaceSearchState state) {
    using S=pinmap::EPlaceSearchState;
    switch (state) {
    case S::Loading: report(E::Searching);break;
    case S::Ready: report(E::SearchFound);break;
    case S::Empty: report(E::SearchEmpty);break;
    case S::Invalid: case S::Failed: report(E::SearchFailed);break;
    default: break;
    }
}

gameaudio::Effect Tracker::update(const Snapshot& now,float dt) {
    remaining=FMath::Max(0.f,remaining-dt);
    selectCooldown=FMath::Max(0.f,selectCooldown-dt);
    const auto explicitEvent=pending;
    pending=E::None;
    if (previous.IsSet()) {
        const auto& old=previous.GetValue();
        report(menuEvent(old,now));
        report(roomEvent(old,now));
        if (now.bindings && now.bindingRevision!=old.bindingRevision) report(bindingEvent(now.bindingResult));
        if (now.updateRevision!=old.updateRevision) {
            using U=menu::UpdateState;
            if (now.updateState==U::Available) report(E::UpdateAvailable);
            else if (now.updateState==U::UpToDate && now.updateManual) report(E::UpdateUpToDate);
            else if (now.updateState==U::Downloading) report(E::UpdateDownloading);
            else if (now.updateState==U::Failed && (now.updateManual || now.updateModal)) report(E::UpdateFailed);
        }
        if (old.settings && now.settings) {
            if (now.dragging && !old.dragging) sensitivityOnPress=old.sensitivity;
            const bool sensitivityChanged=!now.dragging &&
                (old.dragging ? now.sensitivity!=sensitivityOnPress : now.sensitivity!=old.sensitivity);
            const bool mouseChanged=old.hold!=now.hold || sensitivityChanged;
            if (mouseChanged || (!now.dragging && !old.settingsFailed && now.settingsFailed))
                report(now.settingsFailed ? E::Rejected : E::SettingChanged);
            if (old.displayRevision!=now.displayRevision) report(now.displayFailed ? E::Rejected : E::SettingChanged);
        }
    }
    previous=now;
    report(explicitEvent); // A source-confirmed outcome wins over incidental navigation in the same tick.
    const Event event=pending;
    pending=E::None;
    const Presentation view=describe(event);
    if (event==E::Select && selectCooldown>0) return gameaudio::Silent;
    if (event==E::Select) selectCooldown=.12f;
    if (*view.label) {toast=event;remaining=view.priority>=5 ? 2.4f : 1.55f;}
    else if (event==E::Back) remaining=0;
    return view.sound;
}

gameaudio::Effect Tracker::observe(const AMapwarController& pc,float dt) {
    Snapshot state;
    const auto& room=pc.Room;
    state.screen=pc.Game.screen;state.stage=room.Stage;
    if (room.Stage==ERoomStage::Lobby) {
        state.seats=room.DistrictSeatCount();state.roomReady=room.DistrictsReady();
        if (room.LocalId>=0 && room.LocalId<district::maxPlayers) state.team=int(room.TeamChoice(room.LocalId));
    }
    if (!room.Notice.IsEmpty()) state.roomNotice=GetTypeHash(room.Notice);
    state.panel=pc.LobbyPanel;state.rules=pc.Game.mode;state.goal=pc.Game.killLimit;state.map=pc.Game.mapKind;
    state.pendingRules=pc.PendingMode;state.pendingGoal=pc.PendingKills;state.character=room.LocalCharacter();
    if (!pc.CharacterNotice.IsEmpty()) state.characterNotice=GetTypeHash(pc.CharacterNotice);
    state.profile=pc.ProfileOpen;state.editingName=pc.ProfileEntry.IsValid();
    if (state.profile) state.profileId=GetTypeHash(pc.Profiles.Current.Id);
    state.equipment=pc.EquipmentOpen;
    if (state.equipment) {state.equipmentSlot=pc.EquipmentSlot;state.draft=pc.PendingEquipment;}
    const auto& mouse=pc.MouseSettings;state.settings=mouse.opened;
    if (state.settings) {
        state.dragging=mouse.dragging;state.hold=mouse.holdRifleScope;state.sensitivity=mouse.percent;state.settingsFailed=mouse.saveFailed;
        state.displayRevision=pc.DisplaySettings.feedbackRevision;state.displayFailed=pc.DisplaySettings.saveFailed;
        state.graphics=mouse.graphicsOpen;state.graphicsScreen=mouse.graphicsScreen;state.graphicsRow=mouse.graphicsRow;
        state.bindings=pc.Bindings.Open;state.listening=pc.Bindings.Listening;state.selectedBinding=pc.Bindings.Selected;
        state.bindingRevision=pc.Bindings.FeedbackRevision;state.bindingResult=pc.Bindings.Result;
    }
    const auto& pin=pc.GuestMap.opened ? pc.GuestMap : pc.Pin;
    state.pinOpen=pin.opened;state.pinBusy=pc.Pin.busy;state.pinned=pin.pinned;state.library=pin.showLibrary && pin.opened;
    if (state.pinOpen && state.pinned) {state.lat=pin.latitude();state.lon=pin.longitude();}
    state.pinSelection=pin.selection;state.libraryPage=pin.libraryPage;
    if (!pc.Pin.error.empty()) state.pinError=FCrc::StrCrc32(pc.Pin.error.c_str());
    state.updateModal=pc.Updater.IsModalOpen();
    state.updateRevision=pc.Updater.GetRevision();
    state.updateState=pc.Updater.GetState();
    state.updateManual=pc.Updater.WasManualEvent();
    return update(state,dt);
}

void Tracker::draw(const menu::Canvas& ui) const {
    if (remaining<=0) return;
    const auto view=describe(toast);
    constexpr menu::Rect r{424,10,368,30};
    ui.panelBox(r,menu::SurfaceKind::Toast,view.ink,11.f);
    ui.symbol({r.x+12,r.y+6,18,18},view.icon,view.ink);
    ui.text(r.x+40,r.y+6,14,view.label,I::Paper);
}
}
