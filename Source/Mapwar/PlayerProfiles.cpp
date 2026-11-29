#include "PlayerProfiles.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Windows/WindowsHWrapper.h"

bool ReplacePlayerFile(const FString& target,const FString& temporary) {
    auto& files=IFileManager::Get();
    return MoveFileExW(*files.ConvertToAbsolutePathForExternalAppForWrite(*temporary),
        *files.ConvertToAbsolutePathForExternalAppForWrite(*target),MOVEFILE_REPLACE_EXISTING)!=0;
}

namespace {
const TCHAR* const WeaponIds[]={TEXT("Spade"),TEXT("MachineGun"),TEXT("Shotgun"),TEXT("Rifle"),TEXT("Gatling"),TEXT("Bazooka"),TEXT("Grenade"),TEXT("Unknown")};
static_assert(UE_ARRAY_COUNT(WeaponIds)==district::weapons.size()+1);
constexpr const TCHAR* VariantIds[]={TEXT("Starter"),TEXT("Quick"),TEXT("Custom"),TEXT("Heavy")};
bool WriteText(const FString& file,const FString& value) {
    auto& files=IFileManager::Get();
    if (!files.MakeDirectory(*FPaths::GetPath(file),true)) return false;
    const FString temp=file+TEXT(".")+FGuid::NewGuid().ToString()+TEXT(".tmp");
    if (FFileHelper::SaveStringToFile(value,*temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
        ReplacePlayerFile(file,temp)) return true;
    files.Delete(*temp,false);
    return false;
}
bool ValidId(const FString& id) {
    FGuid guid;
    return id==TEXT("Default") || FGuid::ParseExact(id,EGuidFormats::Digits,guid);
}
using FRows=std::array<FWeaponRecord,UE_ARRAY_COUNT(WeaponIds)>;
bool ReadStats(const FString& file,FRows& rows,FConfigFile& data,int64& xp,int64& tp) {
    if (!FPaths::FileExists(file)) return true;
    FString contents;
    if (!FFileHelper::LoadFileToString(contents,*file)) return false;
    data.ProcessInputFileContents(contents,file);
    if (!data.DoesSectionExist(TEXT("Weapons"))) return false;
    for (int i=0;i<UE_ARRAY_COUNT(WeaponIds);++i) {
        FString value,k,d;
        if (!data.GetString(TEXT("Weapons"),WeaponIds[i],value)) continue;
        if (!value.Split(TEXT(","),&k,&d) ||
            !LexTryParseString(rows[i].Kills,*k) || !LexTryParseString(rows[i].Deaths,*d) ||
            rows[i].Kills<0 || rows[i].Deaths<0) return false;
    }
    auto readCounter=[&](const TCHAR* key,int64& number) {
        FString value;
        return !data.GetString(TEXT("Progress"),key,value) || (LexTryParseString(number,*value) && number>=0);
    };
    return readCounter(TEXT("Experience"),xp) && readCounter(TEXT("ToyPoints"),tp);
}
}
district::Loadout FPlayerProfiles::ReadEquipment() const {
    district::Loadout equipment{};
    FConfigFile config;
    config.Read(Folder()/TEXT("Equipment.ini"));
    for (int slot=0;slot<int(equipment.size());++slot) {
        FString selected;
        if (!config.GetString(TEXT("Equipment"),WeaponIds[slot],selected)) continue;
        for (int value=0;value<UE_ARRAY_COUNT(VariantIds);++value) {
            const auto variant=static_cast<district::WeaponVariant>(value);
            if (selected==VariantIds[value] && district::weaponVariantAvailable(static_cast<district::Weapon>(slot),variant)) {
                equipment[slot]=variant;
                break;
            }
        }
    }
    return equipment;
}

bool FPlayerProfiles::SaveEquipment(const district::Loadout& equipment) const {
    const FString file=Folder()/TEXT("Equipment.ini");
    FConfigFile config;
    config.Read(file);
    for (int slot=0;slot<int(equipment.size());++slot) {
        const int value=int(equipment[slot]);
        if (value<0 || value>=UE_ARRAY_COUNT(VariantIds) ||
            !district::weaponVariantAvailable(static_cast<district::Weapon>(slot),equipment[slot])) return false;
        config.SetString(TEXT("Equipment"),WeaponIds[slot],VariantIds[value]);
    }
    FString contents;
    config.WriteToString(contents);
    return WriteText(file,contents);
}

bool FPlayerProfiles::ValidName(const FString& name) {
    if (name.IsEmpty() || name!=name.TrimStartAndEnd()) return false;
    int count=0;
    for (int i=0;i<name.Len();++i) {
        const uint32 c=name[i];
        if (++count>12 || c<32 || (c>=0x7f && c<=0x9f) || (c>=0x200b && c<=0x200f) ||
            (c>=0x2028 && c<=0x202e) || (c>=0x2066 && c<=0x2069) || c==0xfeff) return false;
        if (c>=0xd800 && c<=0xdbff) {
            if (++i>=name.Len() || name[i]<0xdc00 || name[i]>0xdfff) return false;
        } else if (c>=0xdc00 && c<=0xdfff) return false;
    }
    return true;
}
void FPlayerProfiles::Open(const FString& settingsRoot) {
    Root=FPaths::ConvertRelativePathToFull(settingsRoot/TEXT("Profiles"));
    Current={TEXT("Default"),TEXT("プレイヤー")};
    auto& files=IFileManager::Get();
    const FString nameFile=Folder()/TEXT("Name.txt");
    if (!files.FileExists(*nameFile)) {
        bool ok=files.MakeDirectory(*Folder(),true);
        for (const TCHAR* name:{TEXT("KeyBindings.ini"),TEXT("settings.ini"),TEXT("Character.txt")}) {
            const FString from=settingsRoot/name, to=Folder()/name;
            if (files.FileExists(*from) && !files.FileExists(*to)) ok &= files.Copy(*to,*from,false)==COPY_OK;
        }
        if (!ok || !WriteText(nameFile,Current.Name)) Notice=TEXT("既存の設定を引き継げませんでした");
    }
    FString active;
    FFileHelper::LoadFileToString(active,*(Root/TEXT("Active.txt")));
    FString saved;
    if (ValidId(active) && FFileHelper::LoadFileToString(saved,*(Root/active/TEXT("Name.txt"))) && ValidName(saved))
        Current={active,saved};
    else if (FFileHelper::LoadFileToString(saved,*nameFile) && ValidName(saved)) Current.Name=saved;
    Refresh();
}
TArray<FProfileEntry> FPlayerProfiles::List() const {
    TArray<FString> folders;
    IFileManager::Get().FindFiles(folders,*(Root/TEXT("*")),false,true);
    TArray<FProfileEntry> result;
    for (const FString& id:folders) {
        FString name;
        if (ValidId(id) && FFileHelper::LoadFileToString(name,*(Root/id/TEXT("Name.txt"))) && ValidName(name))
            result.Add({id,name});
    }
    result.Sort([](const FProfileEntry& a,const FProfileEntry& b){return a.Name<b.Name;});
    return result;
}
bool FPlayerProfiles::Select(const FString& id) {
    if (!Flush() || !ValidId(id)) return false;
    FString name;
    if (!FFileHelper::LoadFileToString(name,*(Root/id/TEXT("Name.txt"))) || !ValidName(name) ||
        !WriteText(Root/TEXT("Active.txt"),id)) {Notice=TEXT("プロフィールを切り替えられませんでした");return false;}
    Current={id,name};
    Weapons={}; UnknownDeaths=Experience=ToyPoints=0;
    Notice.Reset(); Refresh();
    return true;
}
bool FPlayerProfiles::SaveName(FString name,bool create) {
    name.TrimStartAndEndInline();
    if (!ValidName(name)) {Notice=TEXT("名前は1〜12文字で入力してください");return false;}
    for (const auto& item:List()) if ((create || item.Id!=Current.Id) && item.Name.Equals(name,ESearchCase::IgnoreCase)) {
        Notice=TEXT("同じ名前のプロフィールがあります"); return false;
    }
    if (!Flush()) return false;
    FString id=create ? FGuid::NewGuid().ToString(EGuidFormats::Digits) : Current.Id;
    if (!WriteText(Root/id/TEXT("Name.txt"),name)) {Notice=TEXT("名前を保存できませんでした");return false;}
    if (create) return Select(id);
    Current.Name=name; Notice.Reset(); return true;
}
void FPlayerProfiles::Show(const FRecords& saved) {
    for (int i=0;i<Slots;++i) {Weapons[i]=saved[i]; Weapons[i].Add(Pending[i]);}
    UnknownDeaths=saved[Slots].Deaths+Pending[Slots].Deaths;
}
void FPlayerProfiles::Refresh() {
    if (Dirty) {Flush();return;}
    FRecords saved{};
    FConfigFile data;
    int64 xp=0,tp=0;
    if (ReadStats(Folder()/TEXT("Stats.ini"),saved,data,xp,tp)) {Show(saved); Experience=xp; ToyPoints=tp;}
    else Notice=TEXT("戦績を読み込めませんでした");
}
void FPlayerProfiles::Record(int local,int killer,int victim,district::Weapon cause,int victimWeapon) {
    if (local<0 || (local!=victim && local!=killer)) return;
    if (local==victim) ++Pending[victimWeapon>=0 && victimWeapon<Slots ? victimWeapon : Slots].Deaths;
    else ++Pending[int(cause)].Kills;
    Dirty=true; Flush();
}
void FPlayerProfiles::Award(district::MatchReward reward) {
    if (!reward.xp && !reward.tp) return;
    PendingXP+=reward.xp; PendingTP+=reward.tp;
    Experience+=reward.xp; ToyPoints+=reward.tp;
    Dirty=true; Flush();
}
bool FPlayerProfiles::Flush() {
    if (!Dirty) return true;
    const double started=FPlatformTime::Seconds();
    ON_SCOPE_EXIT {
        const double milliseconds=(FPlatformTime::Seconds()-started)*1000.;
        if (milliseconds>=8.)
            UE_LOG(LogTemp,Warning,TEXT("MAPWAR_PROFILE_SAVE duration_ms=%.2f success=%d"),milliseconds,int(!Dirty));
    };
    const FString file=Folder()/TEXT("Stats.ini");
    UE::FPlatformSystemWideMutex lock(FString::Printf(TEXT("MapwarProfileStats_%08x"),GetTypeHash(file)),FTimespan::FromMilliseconds(50));
    FRecords saved{};
    FConfigFile data;
    int64 xp=0,tp=0;
    if (lock.IsValid() && ReadStats(file,saved,data,xp,tp)) {
        xp+=PendingXP; tp+=PendingTP;
        data.SetString(TEXT("Progress"),TEXT("Experience"),*LexToString(xp));
        data.SetString(TEXT("Progress"),TEXT("ToyPoints"),*LexToString(tp));
        for (int i=0;i<=Slots;++i) {
            saved[i].Add(Pending[i]);
            data.SetString(TEXT("Weapons"),WeaponIds[i],*FString::Printf(TEXT("%lld,%lld"),saved[i].Kills,saved[i].Deaths));
        }
        FString contents;
        data.WriteToString(contents);
        if (WriteText(file,contents)) {Experience=xp; ToyPoints=tp; PendingXP=PendingTP=0; Pending={}; Dirty=false; Show(saved); Notice.Reset();return true;}
    }
    Notice=TEXT("戦績を保存できませんでした。再試行します");
    return false;
}
FWeaponRecord FPlayerProfiles::Total() const {
    FWeaponRecord total{0,UnknownDeaths};
    for (const auto& row:Weapons) total.Add(row);
    return total;
}
