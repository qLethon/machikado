#pragma once
#include "CoreMinimal.h"
#include "District.h"

enum class EResultSession { Solo, Host, Guest, DepartedGuest };
struct FMatchResultRow {
    FString Name;
    int Seat=0, Team=-1, Level=0, Kills=0, Deaths=0, Shots=0, Seconds=0, Rank=0;
    district::MatchDetail Detail;
    district::MatchReward Reward;
    bool CPU=false;
};
struct FMatchResult {
    district::Mode Mode=district::Mode::FreeForAll;
    EResultSession Session=EResultSession::Solo;
    int LocalSeat=0, Seconds=0;
    std::array<int,2> TeamScore{};
    int SabotageWinner=district::SabotageMatch::undecided;
    int64 PreviousXP=0, TotalXP=0, TotalTP=0;
    TArray<FMatchResultRow> Rows;
    void RankAndReward();
    int WinningTeam() const;
    const FMatchResultRow* Local() const;
};
