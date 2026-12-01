#pragma once
#include "InputCoreTypes.h"
#include <array>
#include <string>

class APlayerController;
enum class EPlayAction {
    Forward, Back, Left, Right, Sprint, Jump, Crouch, View, LookBack, ExploreFlight, Scoreboard, CollisionView, Fire, Zoom, Reload,
    PreviousWeapon, Weapon1, Weapon2, Weapon3, Weapon4, Weapon5, Weapon6, Weapon7, Voice, BuilderCursor, Count
};

struct FMapwarBindings {
    enum class Feedback { None,Saved,Swapped,Reset,Cleared,Failed };
    static constexpr int Count=int(EPlayAction::Count);
    using FLayout=std::array<FKey,Count>;
    FMapwarBindings();
    void Load(const FString& File);
    bool Assign(EPlayAction Action,FKey Input);
    bool Clear(EPlayAction Action);
    bool Reset();
    bool Down(const APlayerController& PC,EPlayAction Action) const;
    bool Pressed(const APlayerController& PC,EPlayAction Action) const;
    bool Uses(FKey Input) const;
    const char* Label(EPlayAction Action) const { return Labels[int(Action)].c_str(); }
    static const char* ActionName(EPlayAction Action);
    static EPlayAction Weapon(int Slot) { return EPlayAction(int(EPlayAction::Weapon1)+Slot); }
    const FKey& Key(EPlayAction Action) const { return Keys[int(Action)]; }

    bool Open=false, Listening=false;
    int Selected=0;
    std::string Notice;
    Feedback Result=Feedback::None;
    uint32 FeedbackRevision=0;
    void Close() { Open=Listening=false; Notice.clear();Result=Feedback::None; }
private:
    FLayout Keys;
    std::array<std::string,Count> Labels;
    FString Filename;
    void Apply(const FLayout& Layout);
    bool Store(const FLayout& Layout);
};
