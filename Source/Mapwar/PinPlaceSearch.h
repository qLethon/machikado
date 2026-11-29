#pragma once

#include "CoreMinimal.h"
#include "HttpFwd.h"

namespace pinmap {

enum class EPlaceSource { Coordinates, Gsi, Photon };

struct FPlaceResult {
    FString Label;
    double Latitude;
    double Longitude;
    EPlaceSource Source = EPlaceSource::Coordinates;
};

enum class EPlaceSearchState { Idle, Loading, Ready, Empty, Failed, Invalid };

// Submit, cancellation and HTTP completion all run on the game thread.
class FPlaceSearch {
public:
    FPlaceSearch() = default;
    ~FPlaceSearch();
    FPlaceSearch(const FPlaceSearch&) = delete;
    FPlaceSearch& operator=(const FPlaceSearch&) = delete;

    void Submit(const FString& Query);
    void Cancel();
    EPlaceSearchState GetState() const { return State; }
    const TArray<FPlaceResult>& GetResults() const { return Results; }
    const FString& GetMessage() const { return Message; }

private:
    struct FCached { FString Query; TArray<FPlaceResult> Places; };
    TArray<FCached> Cache;
    TArray<FPlaceResult> Results;
    EPlaceSearchState State = EPlaceSearchState::Idle;
    FString Query, Message;
    FHttpRequestPtr Active;
    void StartRequest(bool UseGsi, bool CanFallback, bool PreviousFailure);
    void Finish(TArray<FPlaceResult> Places);
};
}
