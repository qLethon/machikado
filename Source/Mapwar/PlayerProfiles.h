#pragma once
#include "CoreMinimal.h"
#include "MatchProgress.h"

struct FWeaponRecord {
    int64 Kills=0, Deaths=0;
    void Add(const FWeaponRecord& other) { Kills+=other.Kills; Deaths+=other.Deaths; }
};

struct FProfileEntry { FString Id, Name; };
bool ReplacePlayerFile(const FString& Target,const FString& Temporary);

class FPlayerProfiles {
public:
    void Open(const FString& SettingsRoot);
    bool Select(const FString& Id);
    bool SaveName(FString Name,bool Create);
    TArray<FProfileEntry> List() const;
    FString Folder() const { return Root / Current.Id; }
    static bool ValidName(const FString& Name);
    void Record(int Local,int Killer,int Victim,district::Weapon Cause,int VictimWeapon);
    bool Flush();
    void Refresh();
    district::Loadout ReadEquipment() const;
    bool SaveEquipment(const district::Loadout& Equipment) const;
    void Award(district::MatchReward Reward);
    int64 Experience=0, ToyPoints=0;
    FWeaponRecord Total() const;
    FProfileEntry Current;
    std::array<FWeaponRecord,district::weapons.size()> Weapons{};
    FString Notice;
private:
    FString Root;
    static constexpr int Slots=int(district::weapons.size());
    // The final row preserves deaths reported by older hosts without a held weapon.
    using FRecords=std::array<FWeaponRecord,Slots+1>;
    FRecords Pending{};
    int64 UnknownDeaths=0;
    int64 PendingXP=0, PendingTP=0;
    bool Dirty=false;
    void Show(const FRecords& Saved);
};
