#include "KeyBindings.h"
#include "PlayerProfiles.h"
#include "ToyWeapons.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include <algorithm>

namespace {
using Action=EPlayAction;
struct FActionDef { const TCHAR* Id; const char* Name; FKey Default; };
const std::array<FActionDef,FMapwarBindings::Count>& Definitions() {
    static const std::array<FActionDef,FMapwarBindings::Count> Table{{
        {TEXT("Forward"),"前進",EKeys::W},{TEXT("Back"),"後退",EKeys::S},
        {TEXT("Left"),"左移動",EKeys::A},{TEXT("Right"),"右移動",EKeys::D},
        {TEXT("Sprint"),"ダッシュ",EKeys::LeftShift},{TEXT("Jump"),"ジャンプ",EKeys::SpaceBar},
        {TEXT("Crouch"),"しゃがむ",EKeys::LeftControl},{TEXT("View"),"視点切替",EKeys::V},
        {TEXT("LookBack"),"後方確認",EKeys::MiddleMouseButton},{TEXT("ExploreFlight"),"散策の飛行切替",EKeys::F},
        {TEXT("Scoreboard"),"スコアボード",EKeys::Tab},{TEXT("CollisionView"),"当たり判定を表示",EKeys::F8},
        {TEXT("Fire"),"攻撃",EKeys::LeftMouseButton},{TEXT("Zoom"),"ズーム / 強攻撃",EKeys::RightMouseButton},
        {TEXT("Reload"),"リロード",EKeys::R},
        {TEXT("PreviousWeapon"),"前の武器に戻す",EKeys::Invalid},
        {TEXT("Weapon1"),nullptr,EKeys::One},{TEXT("Weapon2"),nullptr,EKeys::Two},
        {TEXT("Weapon3"),nullptr,EKeys::Three},{TEXT("Weapon4"),nullptr,EKeys::Four},
        {TEXT("Weapon5"),nullptr,EKeys::Five},{TEXT("Weapon6"),nullptr,EKeys::Six},
        {TEXT("Weapon7"),nullptr,EKeys::Seven},
        {TEXT("Voice"),"呼びかけ",EKeys::B},{TEXT("BuilderCursor"),"ビルダー：歩く / 編集",EKeys::G}
    }};
    return Table;
}
FMapwarBindings::FLayout Defaults() {
    FMapwarBindings::FLayout Result;
    for (int i=0;i<FMapwarBindings::Count;++i) Result[i]=Definitions()[i].Default;
    return Result;
}
FKey Canonical(FKey K) {
    if (K==EKeys::RightShift) return EKeys::LeftShift;
    if (K==EKeys::RightControl) return EKeys::LeftControl;
    if (K==EKeys::RightAlt) return EKeys::LeftAlt;
    return K;
}
FKey OtherSide(FKey K) {
    if (K==EKeys::LeftShift) return EKeys::RightShift;
    if (K==EKeys::LeftControl) return EKeys::RightControl;
    if (K==EKeys::LeftAlt) return EKeys::RightAlt;
    return EKeys::Invalid;
}
bool Supported(Action A,FKey K) {
    if (!K.IsValid() || K==EKeys::Escape || K==EKeys::Tilde || K==EKeys::AnyKey ||
        K==EKeys::LeftCommand || K==EKeys::RightCommand || K.IsAnalog() || !K.IsBindableToActions()) return false;
    if (K==EKeys::MouseScrollUp || K==EKeys::MouseScrollDown)
        return A==Action::Jump || A==Action::View || A==Action::ExploreFlight || A>=Action::PreviousWeapon;
    return K.GetMenuCategory()==EKeys::NAME_KeyboardCategory || K.GetMenuCategory()==EKeys::NAME_MouseCategory;
}
std::string KeyLabel(FKey K) {
    if (!K.IsValid()) return "未設定";
    if (K==EKeys::LeftMouseButton) return "M1";
    if (K==EKeys::RightMouseButton) return "M2";
    if (K==EKeys::MiddleMouseButton) return "M3";
    if (K==EKeys::ThumbMouseButton) return "M4";
    if (K==EKeys::ThumbMouseButton2) return "M5";
    if (K==EKeys::MouseScrollUp) return "Wheel+";
    if (K==EKeys::MouseScrollDown) return "Wheel-";
    if (K==EKeys::LeftShift) return "Shift";
    if (K==EKeys::LeftControl) return "Ctrl";
    if (K==EKeys::LeftAlt) return "Alt";
    if (K==EKeys::SpaceBar) return "Space";
    const FString Label=K.GetDisplayName(false).ToString();
    return TCHAR_TO_UTF8(*Label);
}
}

FMapwarBindings::FMapwarBindings() { Apply(Defaults()); }
void FMapwarBindings::Apply(const FLayout& Layout) {
    Keys=Layout;
    for (int i=0;i<Count;++i) Labels[i]=KeyLabel(Keys[i]);
}
const char* FMapwarBindings::ActionName(EPlayAction A) {
    return A>=Action::Weapon1 && A<=Action::Weapon7 ? district::weapons[int(A)-int(Action::Weapon1)].categoryName : Definitions()[int(A)].Name;
}
void FMapwarBindings::Load(const FString& File) {
    Filename=File;
    FLayout Layout{};
    FConfigFile Config;
    if (FPaths::FileExists(File)) Config.Read(File);
    TSet<FKey> Used;
    std::array<bool,Count> Unbound{};
    for (int i=0;i<Count;++i) {
        FString Value;
        if (!Config.GetString(TEXT("Gameplay"),Definitions()[i].Id,Value)) continue;
        if (Value==TEXT("None")) { Unbound[i]=true; continue; }
        const FKey K=Canonical(FKey(FName(*Value)));
        if (Supported(Action(i),K) && !Used.Contains(K)) { Layout[i]=K; Used.Add(K); }
    }
    // Preserve explicit assignments, then fill missing actions with available defaults.
    auto needsDefault=[&](int i) { return !Unbound[i] && !Layout[i].IsValid() && Definitions()[i].Default.IsValid(); };
    for (int i=0;i<Count;++i) if (needsDefault(i) && !Used.Contains(Definitions()[i].Default)) {
        Layout[i]=Definitions()[i].Default;
        Used.Add(Layout[i]);
    }
    for (int i=0;i<Count;++i) if (needsDefault(i)) {
        for (const auto& Def : Definitions()) if (Supported(Action(i),Def.Default) && !Used.Contains(Def.Default)) {
            Layout[i]=Def.Default; Used.Add(Def.Default); break;
        }
    }
    Apply(Layout);
}
bool FMapwarBindings::Store(const FLayout& Layout) {
    if (!Filename.IsEmpty()) {
        FConfigFile Config;
        for (int i=0;i<Count;++i) Config.SetString(TEXT("Gameplay"),Definitions()[i].Id,*Layout[i].ToString());
        const FString Temp=Filename+TEXT(".")+FGuid::NewGuid().ToString()+TEXT(".tmp");
        auto& Files=IFileManager::Get();
        if (!Files.MakeDirectory(*FPaths::GetPath(Filename),true) || !Config.Write(Temp,false) ||
            !ReplacePlayerFile(Filename,Temp)) {
            Files.Delete(*Temp,false);
            Notice="設定を保存できませんでした";
            Result=Feedback::Failed;
            return false;
        }
    }
    Apply(Layout);
    if(Result==Feedback::None) Result=Feedback::Saved;
    return true;
}
bool FMapwarBindings::Assign(EPlayAction A,FKey Input) {
    ++FeedbackRevision;
    const FKey K=Canonical(Input);
    if (!Supported(A,K)) { Notice="この操作には割り当てられません";Result=Feedback::Failed; return false; }
    FLayout Next=Keys;
    Notice.clear();
    Result=Feedback::None;
    for (int i=0;i<Count;++i) if (i!=int(A) && Keys[i]==K) {
        if (Keys[int(A)].IsValid() && !Supported(Action(i),Keys[int(A)])) { Notice="この組み合わせは入れ替えできません";Result=Feedback::Failed; return false; }
        Next[i]=Keys[int(A)];
        Notice=std::string(ActionName(Action(i)))+" と入れ替えました";
        Result=Feedback::Swapped;
    }
    Next[int(A)]=K;
    return Store(Next);
}
bool FMapwarBindings::Clear(EPlayAction A) {
    ++FeedbackRevision;
    auto next=Keys;
    next[int(A)]=EKeys::Invalid;
    Notice.clear();
    Result=Feedback::Cleared;
    return Store(next);
}
bool FMapwarBindings::Reset() {
    ++FeedbackRevision;
    Notice="標準に戻しました";
    Result=Feedback::Reset;
    return Store(Defaults());
}
bool FMapwarBindings::Uses(FKey Input) const {
    return Input.IsValid() && std::find(Keys.begin(),Keys.end(),Canonical(Input))!=Keys.end();
}
bool FMapwarBindings::Down(const APlayerController& PC,Action A) const {
    FKey K=Key(A),Other=OtherSide(K);
    return K.IsValid() && (PC.IsInputKeyDown(K) || (Other.IsValid() && PC.IsInputKeyDown(Other)));
}
bool FMapwarBindings::Pressed(const APlayerController& PC,Action A) const {
    FKey K=Key(A),Other=OtherSide(K);
    return K.IsValid() && (PC.WasInputKeyJustPressed(K) || (Other.IsValid() && PC.WasInputKeyJustPressed(Other)));
}
