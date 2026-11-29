#include "MapwarGame.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SScaleBox.h"

namespace profilemenu {
class SProfileNameBox final : public SEditableTextBox {
public:
    void Construct(const FArguments& args) {
        SEditableTextBox::Construct(args);
        if (FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"))) {
            EditableText->SetColorAndOpacity(FLinearColor::Transparent);
            EditableText->SetHintTextOpacity(0.f);
        }
    }
};
constexpr menu::Rect prev{100,278,141,43},next{251,278,141,43};
constexpr menu::Rect rename{100,341,292,43},create{100,395,292,43};
constexpr menu::Rect entry{100,270,292,46},save{100,340,292,46},cancel{100,400,292,42};
constexpr menu::Rect back{1044,48,148,42};
}
void AMapwarController::ApplyProfile() {
    Room.SetPlayerName(Profiles.Current.Name);
    Room.SetPlayerLevel(district::playerLevel(Profiles.Experience));
    const FString dir=Profiles.Folder();
    const auto equipment=Profiles.ReadEquipment();
    Game.setLoadout(equipment);
    Room.SelectLoadout(equipment);
    Bindings.Close();
    Bindings.Load(dir/TEXT("KeyBindings.ini"));
    MouseSettings.load(dir/TEXT("settings.ini"));
    CharacterFile=dir/TEXT("Character.txt");
    FString saved;
    FFileHelper::LoadFileToString(saved,*CharacterFile);
    saved.TrimStartAndEndInline();
    int selected=0;
    for (int i=0;i<int(playable::characters.size());++i)
        if (saved==UTF8_TO_TCHAR(playable::characters[i].id)) selected=i;
    if (!LocalBody) Room.SelectCharacter(selected);
    else if (selected!=Room.LocalCharacter()) ChooseCharacter(selected);
}
void AMapwarController::EditProfileName(bool createNew) {
    auto* viewport=GetWorld()->GetGameViewport();
    if (!viewport || ProfileLayer) return;
    NewProfile=createNew;
    auto font=RoomFont->GetLegacySlateFontInfo();
    font.Size=20;
    ProfileLayer=SNew(SScaleBox).Stretch(EStretch::ScaleToFit).Visibility(EVisibility::SelfHitTestInvisible)
        .HAlign(HAlign_Center).VAlign(VAlign_Center)[
        SNew(SBox).WidthOverride(1280).HeightOverride(720).Visibility(EVisibility::SelfHitTestInvisible)[
        SNew(SConstraintCanvas).Visibility(EVisibility::SelfHitTestInvisible)
        +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset(FMargin(profilemenu::entry.x,profilemenu::entry.y,profilemenu::entry.w,profilemenu::entry.h))[
            SAssignNew(ProfileEntry,profilemenu::SProfileNameBox)
            .Font(font).Text(createNew ? FText::GetEmpty() : FText::FromString(Profiles.Current.Name))
            .HintText(FText::FromString(TEXT("1〜12文字"))).SelectAllTextWhenFocused(true)
            .OnTextCommitted_Lambda([this](const FText&,ETextCommit::Type why){if (why==ETextCommit::OnEnter) SaveProfileName();})
        ]]];
    viewport->AddViewportWidgetContent(ProfileLayer.ToSharedRef(),20);
    FSlateApplication::Get().SetKeyboardFocus(ProfileEntry);
}
void AMapwarController::EndProfileEdit() {
    if (!ProfileLayer) return;
    if (auto* viewport=GetWorld()->GetGameViewport()) viewport->RemoveViewportWidgetContent(ProfileLayer.ToSharedRef());
    ProfileLayer.Reset(); ProfileEntry.Reset();
    FSlateApplication::Get().SetUserFocusToGameViewport(0);
}
void AMapwarController::SaveProfileName() {
    if (!ProfileEntry) return;
    if (!Profiles.SaveName(ProfileEntry->GetText().ToString(),NewProfile)) {
        MenuFeedback.report(menufeedback::Event::Rejected);
        return;
    }
    ApplyProfile();
    ProfileList=Profiles.List();
    EndProfileEdit();
    MenuFeedback.report(menufeedback::Event::Saved);
}
bool AMapwarController::ProfileInput(float x,float y,bool click) {
    if (GFrameCounter<=IgnoreProfileKeysUntil) return true;
    const auto hit=[&](menu::Rect r){return click && r.contains(x,y);};
    if (!ProfileOpen) {
        if (!hit(menu::profileStart) && !WasInputKeyJustPressed(EKeys::P)) return false;
        ProfileOpen=true;
        Profiles.Refresh(); ProfileList=Profiles.List(); return true;
    }
    if (ProfileEntry) {
        if (hit(profilemenu::save)) SaveProfileName();
        else if (hit(profilemenu::cancel) || WasInputKeyJustPressed(EKeys::Escape)) EndProfileEdit();
    } else if (hit(profilemenu::back) || WasInputKeyJustPressed(EKeys::Escape)) {
        ProfileOpen=false;
        IgnoreProfileKeysUntil=GFrameCounter+1;
    } else if (hit(profilemenu::rename) || hit(profilemenu::create)) EditProfileName(hit(profilemenu::create));
    else if (ProfileList.Num()>1 && (hit(profilemenu::prev) || hit(profilemenu::next))) {
        const int current=ProfileList.IndexOfByPredicate([&](const FProfileEntry& item){return item.Id==Profiles.Current.Id;});
        const int index=(current+ProfileList.Num()+(hit(profilemenu::next) ? 1 : -1))%ProfileList.Num();
        if (Profiles.Select(ProfileList[index].Id)) ApplyProfile();
        else MenuFeedback.report(menufeedback::Event::Rejected);
    }
    return true;
}
void AMapwarHUD::DrawProfile(const AMapwarController& pc,const menu::Canvas& ui) {
    using menu::Glyph;
    using menu::Ink;
    using menu::Style;
    const auto& profiles=pc.Profiles;
    auto label=[&](float x,float y,float size,const FString& value,Ink ink) {ui.text(x,y,size,TCHAR_TO_UTF8(*value),ink);};
    auto count=[&](float x,float y,float size,int64 value,Ink ink) {label(x,y,size,FString::Printf(TEXT("%lld"),value),ink);};
    ui.symbol({70,37,45,45},Glyph::Person,Ink::Mint);
    ui.text(130,39,31,"プロフィール・戦績",Ink::Paper);
    if (!pc.ProfileEntry) ui.action(profilemenu::back,Glyph::Back,"戻る","Esc",Style::Quiet);

    ui.box({74,100,344,563},Ink::Panel);
    ui.box({85,112,152,150},Ink::Grid);
    ui.characterArt({87,114,148,146},pc.Room.LocalCharacter());
    const int level=district::playerLevel(profiles.Experience);
    ui.symbol({253,126,50,50},Glyph::Medal,Ink::Orange);
    label(305,139,21,FString::Printf(TEXT("Lv. %d"),level),Ink::Paper);
    ui.symbol({253,200,20,20},Glyph::Person,Ink::Mint);
    ui.text(280,199,15,"プレイヤー",Ink::Muted);
    label(250,227,FMath::Min(22.f,158.f/FMath::Max(1,profiles.Current.Name.Len())),profiles.Current.Name,Ink::Paper);
    ui.box({89,267,313,181},Ink::Background);
    if (pc.ProfileEntry) {
        ui.action(profilemenu::save,pc.NewProfile ? Glyph::Plus : Glyph::Save,pc.NewProfile ? "作成して使う" : "名前を保存","Enter",Style::Primary);
        ui.action(profilemenu::cancel,Glyph::Close,"キャンセル","Esc",Style::Quiet);
    } else {
        const auto paging=pc.ProfileList.Num()>1 ? Style::Quiet : Style::Disabled;
        ui.action(profilemenu::prev,Glyph::ChevronLeft,"前の人","",paging);
        ui.action(profilemenu::next,Glyph::ChevronRight,"次の人","",paging);
        ui.action(profilemenu::rename,Glyph::Keyboard,"名前を変更");
        ui.action(profilemenu::create,Glyph::Plus,"新しいプレイヤー");
    }
    if (!profiles.Notice.IsEmpty()) {
        ui.symbol({94,450,18,18},Glyph::Close,Ink::Orange);
        label(119,451,13,profiles.Notice,Ink::Orange);
    }
    ui.box({96,483,300,1},Ink::Grid);
    ui.symbol({101,500,39,39},Glyph::Experience,Ink::Mint);
    label(151,501,24,FString::Printf(TEXT("%lld XP"),profiles.Experience),Ink::Paper);
    const int64 start=district::levelStart(level),next=district::levelStart(level+1);
    const bool max=level==district::maxPlayerLevel;
    ui.meter({101,548,289,12},max ? 1.f : float(profiles.Experience-start)/float(next-start),Ink::Mint,10);
    label(101,567,13,max ? TEXT("最高レベル") : FString::Printf(TEXT("次のレベルまで %lld XP"),next-profiles.Experience),Ink::Muted);
    ui.symbol({101,605,37,37},Glyph::Coin,Ink::Orange);
    label(151,607,23,FString::Printf(TEXT("%lld TP"),profiles.ToyPoints),Ink::Paper);

    const auto total=profiles.Total();
    ui.box({438,100,766,77},Ink::Panel);
    ui.text(457,121,25,"通算戦績",Ink::Paper);
    ui.symbol({651,122,32,32},Glyph::Target,Ink::Mint); count(693,116,28,total.Kills,Ink::Paper);
    ui.symbol({831,122,32,32},Glyph::Skull,Ink::Orange); count(873,116,28,total.Deaths,Ink::Paper);
    ui.text(1018,128,16,"K/D",Ink::Muted);
    label(1069,117,26,FString::Printf(TEXT("%.2f"),double(total.Kills)/std::max<int64>(1,total.Deaths)),Ink::Paper);
    ui.text(458,190,16,"武器別",Ink::Muted);
    ui.symbol({751,187,21,21},Glyph::Target,Ink::Mint); ui.text(782,187,15,"キル",Ink::Paper);
    ui.symbol({935,187,21,21},Glyph::Skull,Ink::Orange); ui.text(966,187,15,"デス",Ink::Paper);
    ui.text(1118,188,15,"K/D",Ink::Muted);
    int64 largest=1;
    for (const auto& record:profiles.Weapons) largest=std::max({largest,record.Kills,record.Deaths});
    for (int slot=0;slot<int(profiles.Weapons.size());++slot) {
        const auto& record=profiles.Weapons[slot];
        const float y=220+59.f*slot;
        ui.box({438,y,766,55},Ink::Panel);
        ui.weaponArt({451,y+3,98,49},slot,int(pc.Game.loadout[slot]));
        ui.text(560,y+17,16,district::weapons[slot].categoryName,Ink::Paper);
        count(681,y+18,15,record.Kills,Ink::Mint);
        count(1027,y+18,15,record.Deaths,Ink::Orange);
        constexpr float center=875,span=144;
        ui.box({center-span,y+24,2*span,7},Ink::Grid);
        const float kills=span*float(record.Kills)/float(largest),deaths=span*float(record.Deaths)/float(largest);
        if (kills>0) ui.box({center-kills,y+20,kills,15},Ink::Mint);
        if (deaths>0) ui.box({center,y+23,deaths,9},Ink::Orange);
        ui.box({center-1,y+16,2,23},Ink::Muted);
        label(1118,y+17,17,FString::Printf(TEXT("%.2f"),double(record.Kills)/std::max<int64>(1,record.Deaths)),Ink::Paper);
    }
    ui.text(447,647,13,"キルは倒した武器、デスは倒されたときに装備していた武器で集計。",Ink::Muted);
}
