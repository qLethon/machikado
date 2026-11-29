#include "MapwarGame.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Widgets/Input/SEditableTextBox.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPlayerProfiles,"Mapwar.Gameplay.PlayerProfiles",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarPlayerProfiles::RunTest(const FString&) {
    using namespace district;
    const auto root=FPaths::ProjectSavedDir()/TEXT("Automation")/FGuid::NewGuid().ToString();
    IFileManager::Get().MakeDirectory(*root,true);
    FMapwarBindings keys;
    keys.Load(root/TEXT("KeyBindings.ini"));
    keys.Assign(EPlayAction::PreviousWeapon,EKeys::H);
    FPlayerProfiles a;
    a.Open(root);
    keys.Load(a.Folder()/TEXT("KeyBindings.ini"));
    TestTrue(TEXT("Upgrade imports the existing bindings"),keys.Key(EPlayAction::PreviousWeapon)==EKeys::H);
    const FString first=a.Current.Id;
    TestTrue(TEXT("Existing profiles start with all seven starter weapons"),a.ReadEquipment()==Loadout{});
    TestTrue(TEXT("Read equipment from a different catalog version"),FFileHelper::SaveStringToFile(
        TEXT("[Equipment]\nMachineGun=Quick\nSpade=Heavy\nRifle=FutureVariant\n"),*(a.Folder()/TEXT("Equipment.ini"))));
    Loadout firstEquipment{};
    firstEquipment[int(Weapon::MachineGun)]=WeaponVariant::Quick;
    TestTrue(TEXT("Unknown and unavailable models fall back per slot"),a.ReadEquipment()==firstEquipment);
    firstEquipment[int(Weapon::Shotgun)]=WeaponVariant::Heavy;
    TestTrue(TEXT("First profile saves its own loadout"),a.SaveEquipment(firstEquipment));
    TestTrue(TEXT("Japanese display names can be saved"),a.SaveName(TEXT("緑 の旅人"),false));
    const FString statsFile=a.Folder()/TEXT("Stats.ini");
    TestTrue(TEXT("Seed a record with a different set of weapon slots"),
        FFileHelper::SaveStringToFile(TEXT("[Weapons]\nShotgun=0,0\nFutureWeapon=8,3\n"),*statsFile));
    a.Record(1,1,0,Weapon::Shotgun,int(Weapon::Rifle));
    a.Record(1,0,1,Weapon::Grenade,int(Weapon::Gatling));
    a.Record(1,1,1,Weapon::Bazooka,int(Weapon::Bazooka));
    a.Record(1,0,2,Weapon::Shotgun,int(Weapon::Rifle));
    FPlayerProfiles simultaneous;
    simultaneous.Open(root);
    simultaneous.Record(1,1,2,Weapon::Shotgun,int(Weapon::Spade));
    a.Record(1,1,2,Weapon::Shotgun,int(Weapon::Spade));
    TestTrue(TEXT("Independent game instances merge kills and deaths without losing updates"),
        a.Total().Kills==3 && a.Total().Deaths==2 && a.Weapons[int(Weapon::Shotgun)].Kills==3 &&
        a.Weapons[int(Weapon::Bazooka)].Deaths==1 && a.Weapons[int(Weapon::Gatling)].Deaths==1);
    FConfigFile savedStats;
    savedStats.Read(statsFile);
    FString future;
    TestTrue(TEXT("Saving preserves other game versions' weapon rows"),
        savedStats.GetString(TEXT("Weapons"),TEXT("FutureWeapon"),future) && future==TEXT("8,3"));
    TestEqual(TEXT("Pre-level profiles start at level one"),playerLevel(a.Experience),1);
    a.Award({90,21}); simultaneous.Award({10,4}); a.Refresh();
    TestTrue(TEXT("Independent awards add across launches and cross the exact level boundary"),
        a.Experience==100 && a.ToyPoints==25 && playerLevel(a.Experience)==2 && playerLevel(99)==1 &&
        playerLevel(levelStart(3))==3 && playerLevel(levelStart(maxPlayerLevel)+100)==maxPlayerLevel);
    if (!TestTrue(TEXT("Create a second player"),a.SaveName(TEXT("ランナー"),true))) return false;
    TestTrue(TEXT("New profiles start with their own equipment"),a.ReadEquipment()==Loadout{});
    Loadout secondEquipment{};
    secondEquipment[int(Weapon::Rifle)]=WeaponVariant::Custom;
    TestTrue(TEXT("Second profile saves a separate model"),a.SaveEquipment(secondEquipment));
    keys.Load(a.Folder()/TEXT("KeyBindings.ini"));
    TestTrue(TEXT("New profile has its own bindings and clean stats"),!keys.Key(EPlayAction::PreviousWeapon).IsValid() && a.Total().Kills==0);
    TestTrue(TEXT("Second profile starts with its own experience and TP"),a.Experience==0 && a.ToyPoints==0);
    keys.Assign(EPlayAction::PreviousWeapon,EKeys::J);
    FPlayerProfiles restart;
    restart.Open(root);
    TestTrue(TEXT("Relaunch restores the selected player's loadout"),restart.ReadEquipment()==secondEquipment);
    TestTrue(TEXT("Relaunch restores the selected profile"),restart.Current.Id==a.Current.Id && restart.Current.Name==TEXT("ランナー"));
    TestFalse(TEXT("Duplicate name cannot obscure another player's data"),restart.SaveName(TEXT("緑 の旅人"),false));
    TestFalse(TEXT("Control characters are rejected"),restart.SaveName(TEXT("A\nB"),false));
    restart.Select(first);
    TestTrue(TEXT("Switching profiles restores all original equipment slots"),restart.ReadEquipment()==firstEquipment);
    TestTrue(TEXT("Rename keeps the profile ID and record"),restart.SaveName(TEXT("ノクス"),false) && restart.Current.Id==first && restart.Total().Kills==3);
    TestTrue(TEXT("Renaming retains earned levels and TP"),restart.Experience==100 && restart.ToyPoints==25);
    keys.Load(restart.Folder()/TEXT("KeyBindings.ini"));
    TestTrue(TEXT("Switching back restores the first layout"),keys.Key(EPlayAction::PreviousWeapon)==EKeys::H);
    return true;
}

class FExerciseProfileMenu final : public IAutomationLatentCommand {
    AMapwarController& PC;
    FAutomationTestBase& Test;
    int Step=0;
    void CheckProfilePictures() {
        auto* hud=Cast<AMapwarHUD>(PC.GetHUD());
        if (!Test.TestNotNull(TEXT("The profile canvas is available"),hud)) return;
        int portrait=INDEX_NONE,pictured=0;
        float killWidth=0,deathWidth=0;
        bool xp=false,coins=false;
        menu::Canvas ui{
            [&](menu::Rect r,menu::Ink ink) {
                if (r.x>650 && r.x+r.w<1100 && r.y>215) {
                    if (ink==menu::Ink::Mint) killWidth+=r.w;
                    if (ink==menu::Ink::Orange) deathWidth+=r.w;
                }
            },[](float,float,float,const char*,menu::Ink){},-1,-1
        };
        ui.portrait=[&](menu::Rect r,int id){if (r.w>100 && r.h>100) portrait=id;};
        ui.weapon=[&](menu::Rect r,int slot,int model) {
            if (r.w>=80 && r.h>=36 && model==int(PC.Game.loadout[slot])) pictured|=1<<slot;
        };
        ui.glyph=[&](menu::Rect,menu::Glyph glyph,menu::Ink) {
            xp|=glyph==menu::Glyph::Experience; coins|=glyph==menu::Glyph::Coin;
        };
        hud->DrawProfile(PC,ui);
        Test.TestEqual(TEXT("Selected character is pictured on the active player card"),portrait,PC.Room.LocalCharacter());
        Test.TestTrue(TEXT("All seven equipped models identify the weapon rows with labels suppressed"),pictured==127);
        Test.TestTrue(TEXT("The 4 kills and 2 deaths use equal-scale opposing bars"),killWidth>0 && FMath::IsNearlyEqual(killWidth,2*deathWidth));
        Test.TestTrue(TEXT("XP and currency have separate symbols"),xp && coins);
    }
public:
    FExerciseProfileMenu(AMapwarController& pc,FAutomationTestBase& test):PC(pc),Test(test) {}
    bool Update() override {
        if (Step==0) {
            PC.Game.screen=district::Screen::Start;
            PC.ProfileInput(menu::profileStart.x+2,menu::profileStart.y+2,true);
            PC.ProfileInput(110,409,true);
            if (!Test.TestTrue(TEXT("Title opens a real editable profile field"),PC.ProfileOpen && PC.ProfileEntry.IsValid())) return true;
            PC.ProfileEntry->SetText(FText::FromString(TEXT("街角ランナー")));
            ++Step;return false;
        }
        if (Step==1) {
            const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/(noText ? TEXT("PlayerNameEntryNoText.png") : TEXT("PlayerNameEntry.png")),true,false);
            ++Step;return false;
        }
        if (FScreenshotRequest::IsScreenshotRequested()) return false;
        if (Step==2) {
            PC.ProfileInput(110,354,true);
            if (!Test.TestTrue(TEXT("Saving the field updates gameplay identity"),PC.Profiles.Current.Name==TEXT("街角ランナー") &&
                FString(UTF8_TO_TCHAR(PC.Room.PlayerName(0,false)))==PC.Profiles.Current.Name)) return true;
            PC.Game.mode=district::Mode::FreeForAll;
            for (int i=1;i<=6;++i) PC.Game.recordElimination(i,i<=4 ? 0 : 1,i<=4 ? 1 : 0,district::Weapon::Shotgun,false,0,int(district::Weapon::Rifle));
            PC.Game.recordElimination(6,1,0,district::Weapon::Shotgun,false,0,int(district::Weapon::Rifle));
            Test.TestTrue(TEXT("Real game events are persisted once per serial"),PC.Profiles.Total().Kills==4 && PC.Profiles.Total().Deaths==2);
            PC.Profiles.Award({175,36});
            PC.Profiles.Refresh();
            CheckProfilePictures();
            ++Step;return false;
        }
        if (Step==3) {
            const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/(noText ? TEXT("PlayerProfileNoText.png") : TEXT("PlayerProfile.png")),true,false);
            ++Step;return false;
        }
        PC.ProfileOpen=false;
        return true;
    }
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarProfileCapture,"Mapwar.Visual.PlayerProfile",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarProfileCapture::RunTest(const FString&) {
    FString isolated;
    if (!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),isolated)) { AddError(TEXT("Profile review needs its own user directory")); return false; }
    for (const auto& world:GEngine->GetWorldContexts()) if (world.WorldType==EWorldType::Game && world.World()) {
        if (auto* pc=Cast<AMapwarController>(world.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseProfileMenu(*pc,*this));return true;
        }
    }
    return false;
}

class FExerciseEquipmentMenu final : public IAutomationLatentCommand {
    AMapwarController& PC;
    FAutomationTestBase& Test;
    district::Loadout Original{};
    int Step=0;
    double Next=0;
    void Click(menu::Rect area) { PC.EquipmentInput(area.x+area.w/2,area.y+area.h/2,true); }
    void Tap(const FKey& key) {
        for (const auto event:{IE_Pressed,IE_Released})
            PC.InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                key,event,FPlatformTime::Cycles64()));
    }
    void CheckEquipmentPictures() {
        auto* hud=Cast<AMapwarHUD>(PC.GetHUD());
        if (!Test.TestNotNull(TEXT("Equipment canvas is available"),hud)) return;
        int categories=0,models=0,badges=0,markedModel=INDEX_NONE;
        menu::Canvas canvas{
            [](menu::Rect,menu::Ink){},[](float,float,float,const char*,menu::Ink){},-1,-1
        };
        canvas.weapon=[&](menu::Rect area,int slot,int variant) {
            const float x=area.x+area.w*.5f,y=area.y+area.h*.5f;
            if (menu::equipmentCategory(slot).contains(x,y)) categories|=1<<slot;
            if (slot==PC.EquipmentSlot && menu::equipmentChoice(variant).contains(x,y)) models|=1<<variant;
        };
        canvas.glyph=[&](menu::Rect area,menu::Glyph icon,menu::Ink) {
            const menu::Glyph classes[]={menu::Glyph::Starter,menu::Glyph::Light,menu::Glyph::Balanced,menu::Glyph::Heavy};
            for (int v=0;v<4;++v) {
                if (!menu::equipmentChoice(v).contains(area.x+area.w*.5f,area.y+area.h*.5f)) continue;
                if (icon==classes[v]) badges|=1<<v;
                if (icon==menu::Glyph::Check) markedModel=v;
            }
        };
        hud->DrawEquipment(PC,canvas);
        Test.TestTrue(TEXT("Every slot and every shotgun option has a hittable picture and each model gets a distinct badge"),
            categories==(1<<int(district::weapons.size()))-1 && models==15 && badges==15);
        Test.TestEqual(TEXT("The equipped check stays on the saved option while another card is selected"),
            markedModel,int(Original[PC.EquipmentSlot]));
    }
public:
    FExerciseEquipmentMenu(AMapwarController& pc,FAutomationTestBase& test):PC(pc),Test(test) {}
    bool Update() override {
        using namespace district;
        if (FPlatformTime::Seconds()<Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        Next=FPlatformTime::Seconds()+.15;
        constexpr int shotgun=int(Weapon::Shotgun), rifle=int(Weapon::Rifle);
        switch (Step++) {
        case 0:
            Original=PC.Room.LocalLoadout();
            PC.Game.screen=Screen::Start;
            Click(menu::equipmentStart);
            Click(menu::equipmentCategory(shotgun));
            Click(menu::equipmentChoice(2));
            Test.TestTrue(TEXT("Title opens the armory and clicking a shotgun only changes the draft"),
                PC.EquipmentOpen && PC.PendingEquipment[shotgun]==WeaponVariant::Custom && PC.Game.loadout==Original);
            CheckEquipmentPictures();
            break;
        case 1:
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("EquipmentSelection.png"),true,false);
            break;
        case 2:
            Click(menu::equipmentCategory(rifle));
            Click(menu::equipmentChoice(1,2));
            Click(menu::equipmentChoice(0,4));
            Test.TestTrue(TEXT("Sparse rifle cards are centered and clicks outside them keep the chosen model"),
                PC.PendingEquipment[rifle]==WeaponVariant::Custom);
            Click(menu::equipmentBack);
            Test.TestTrue(TEXT("Back discards the choice and returns to the title"),
                !PC.EquipmentOpen && PC.Game.screen==Screen::Start && PC.Profiles.ReadEquipment()==Original);
            {
                auto previousRound=Original;
                previousRound[rifle]=Original[rifle]==WeaponVariant::Starter ? WeaponVariant::Custom : WeaponVariant::Starter;
                PC.Game.setLoadout(previousRound);
            }
            Tap(EKeys::Enter);
            break;
        case 3:
            Test.TestTrue(TEXT("Entering solo restores the profile after a different online match loadout"),
                PC.Game.screen==Screen::Map && PC.Game.loadout==Original);
            Tap(EKeys::E);
            break;
        case 4:
            Test.TestTrue(TEXT("Keyboard opens equipment from solo preparation"),PC.EquipmentOpen);
            Tap(EKeys::Four);
            break;
        case 5:
            Test.TestTrue(TEXT("Slot shortcut chooses rifle"),PC.EquipmentSlot==rifle);
            Tap(EKeys::Right);
            break;
        case 6:
            Test.TestTrue(TEXT("Keyboard skips unavailable rifle models"),PC.PendingEquipment[rifle]!=Original[rifle]);
            Tap(EKeys::Enter);
            break;
        case 7: {
            auto expected=Original;
            expected[rifle]=Original[rifle]==WeaponVariant::Starter ? WeaponVariant::Custom : WeaponVariant::Starter;
            Test.TestTrue(TEXT("Confirm persists the same model for solo and room play, then returns to preparation"),
                !PC.EquipmentOpen && PC.Game.screen==Screen::Map && PC.Game.loadout==expected &&
                PC.Room.LocalLoadout()==expected && PC.Profiles.ReadEquipment()==expected);
            PC.Game.setLoadout({});
            PC.Room.SelectLoadout({});
            PC.ApplyProfile();
            Test.TestTrue(TEXT("Applying the saved profile restores both solo and room loadouts"),
                PC.Game.loadout==expected && PC.Room.LocalLoadout()==expected);
            const auto previousMode=PC.Game.mode;
            PC.Room.Stage=ERoomStage::Lobby;
            PC.Game.mode=Mode::CaptureBattery;
            Click(menu::equipmentTeam);
            Test.TestTrue(TEXT("Team room lobby opens equipment from its header"),PC.EquipmentOpen && PC.PendingEquipment==expected);
            Click(menu::equipmentBack);
            PC.Game.mode=Mode::FreeForAll;
            Click(menu::equipmentLobby);
            Test.TestTrue(TEXT("Free-for-all room lobby opens equipment from its header"),PC.EquipmentOpen);
            Click(menu::equipmentBack);
            PC.Game.mode=previousMode;
            PC.Room.Stage=ERoomStage::Offline;
            PC.Game.screen=Screen::Play;
            Click(menu::equipmentLobby);
            Test.TestFalse(TEXT("Equipment cannot be edited during a match"),PC.EquipmentOpen);
            Test.TestTrue(TEXT("Restore test profile equipment"),PC.Profiles.SaveEquipment(Original));
            PC.ApplyProfile();
            PC.Game.screen=Screen::Start;
            PC.SwitchInput();
            return true;
        }
        }
        return false;
    }
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarEquipmentCapture,"Mapwar.Visual.Equipment",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarEquipmentCapture::RunTest(const FString&) {
    FString isolated;
    if (!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),isolated)) { AddError(TEXT("Equipment review needs its own user directory")); return false; }
    for (const auto& world:GEngine->GetWorldContexts()) if (world.WorldType==EWorldType::Game && world.World()) {
        if (auto* pc=Cast<AMapwarController>(world.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseEquipmentMenu(*pc,*this));return true;
        }
    }
    return false;
}
#endif
