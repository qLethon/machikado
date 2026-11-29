#include "PinPlaceSearch.h"

#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "PlatformHttp.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace pinmap {
namespace {
constexpr int32 MaxPlaces = 6;

bool OnMap(double Latitude, double Longitude) {
    return FMath::IsFinite(Latitude) && FMath::Abs(Latitude) <= 85.0 &&
           FMath::IsFinite(Longitude) && FMath::Abs(Longitude) <= 180.0;
}

FString Normalize(FString Text) {
    for (int32 Index = 0; Index < Text.Len(); ++Index) {
        TCHAR& C = Text[Index];
        if (C >= 0xff01 && C <= 0xff5e) C -= 0xfee0;
        else if (C == 0x2212) C = '-';
        else if (C == 0x3001) C = ',';
        else if (C == 0x3000 || FChar::IsWhitespace(C)) C = ' ';
    }
    return Text.TrimStartAndEnd();
}

bool Decimal(const FString& S, double& Value) {
    bool HasDigit = false, HasPoint = false;
    for (int32 I = 0; I < S.Len(); ++I) {
        const TCHAR C = S[I];
        if (C >= '0' && C <= '9') HasDigit = true;
        else if (C == '.' && !HasPoint) HasPoint = true;
        else if (I != 0 || (C != '-' && C != '+')) return false;
    }
    if (HasDigit) Value = FCString::Atod(*S);
    return HasDigit;
}

enum class ECoordinate { PlaceName, Valid, Invalid };
ECoordinate Coordinate(const FString& S, double& Lat, double& Lon) {
    if (!S.Contains(TEXT(",")) && !S.Contains(TEXT(" "))) return ECoordinate::PlaceName;
    for (TCHAR C : S) {
        if ((C < '0' || C > '9') && C != '.' && C != '+' && C != '-' && C != ',' && C != ' ')
            return ECoordinate::PlaceName;
    }
    FString A, B;
    if (!S.Split(TEXT(","), &A, &B) && !S.Split(TEXT(" "), &A, &B)) return ECoordinate::Invalid;
    return Decimal(A.TrimStartAndEnd(), Lat) && Decimal(B.TrimStartAndEnd(), Lon) && OnMap(Lat, Lon)
        ? ECoordinate::Valid : ECoordinate::Invalid;
}

bool JapaneseText(const FString& Text) {
    for (TCHAR C : Text) {
        if ((C >= 0x3040 && C <= 0x30ff) || (C >= 0x3400 && C <= 0x9fff)) return true;
    }
    return false;
}

bool PreferGsi(const FString& Text) {
    // Street addresses often contain ward/block names that a global POI index tokenizes separately.
    if (Text.EndsWith(TEXT("駅"))) return false;
    for (TCHAR C : Text) {
        if ((C >= '0' && C <= '9') || FCString::Strchr(TEXT("都道府県市区町村丁"), C)) return true;
    }
    return false;
}

FString SearchUrl(const FString& Query, bool UseGsi) {
    if (UseGsi) return TEXT("https://msearch.gsi.go.jp/address-search/AddressSearch?q=") + FPlatformHttp::UrlEncode(Query);
    FString Name = Query;
    FString Filter;
    if (Name.Len() > 1 && Name.RemoveFromEnd(TEXT("駅"))) {
        // OSM's Japanese railway names omit 駅. Searching with it often puts the adjacent bus stop first.
        Filter = TEXT("&osm_tag=railway:station&osm_tag=railway:halt&osm_tag=railway:tram_stop");
    }
    return TEXT("https://photon.komoot.io/api/?limit=8&q=") + FPlatformHttp::UrlEncode(Name) + Filter;
}

FString Field(const FJsonObject& Object, const TCHAR* Key) {
    FString Text;
    Object.TryGetStringField(Key, Text);
    return Text.TrimStartAndEnd();
}

FString PhotonLabel(const FJsonObject& Properties) {
    const FString Name = Field(Properties, TEXT("name"));
    const FString Street = Field(Properties, TEXT("street"));
    const FString House = Field(Properties, TEXT("housenumber"));
    FString Title = Name.IsEmpty() ? (Street + TEXT(" ") + House).TrimStartAndEnd() : Name;
    if (Title.IsEmpty()) return {};
    const FString Value = Field(Properties, TEXT("osm_value"));
    const bool InJapan = Field(Properties, TEXT("countrycode")) == TEXT("JP");
    if (InJapan && Field(Properties, TEXT("osm_key")) == TEXT("railway") &&
        (Value == TEXT("station") || Value == TEXT("halt") || Value == TEXT("tram_stop")) && !Title.EndsWith(TEXT("駅"))) {
        Title += TEXT("駅");
    }
    TArray<FString> Region;
    for (const TCHAR* Key : { TEXT("city"), TEXT("state"), TEXT("country") }) {
        FString Part = Field(Properties, Key);
        if (!Part.IsEmpty() && Part != Name && !(InJapan && FCString::Strcmp(Key, TEXT("country")) == 0))
            Region.AddUnique(MoveTemp(Part));
    }
    return Region.IsEmpty() ? Title : Title + TEXT("（") + FString::Join(Region, TEXT("・")) + TEXT("）");
}

bool ReadPlaces(const FString& Body, bool UseGsi, const FString& Query, TArray<FPlaceResult>& Places) {
    using FValues = TArray<TSharedPtr<FJsonValue>>;
    TSharedPtr<FJsonValue> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Root) || !Root) return false;
    const FValues* Features = nullptr;
    if (UseGsi) {
        if (!Root->TryGetArray(Features)) return false;
    } else {
        const TSharedPtr<FJsonObject>* Collection = nullptr;
        if (!Root->TryGetObject(Collection) || !(*Collection)->TryGetArrayField(TEXT("features"), Features)) return false;
    }
    struct FRanked { FPlaceResult Place; int32 Rank; };
    TArray<FRanked> Ranked;
    for (const auto& Feature : *Features) {
        const TSharedPtr<FJsonObject> *Object = nullptr, *Geometry = nullptr, *Properties = nullptr;
        const FValues* Coords = nullptr;
        double Lat = 0, Lon = 0;
        if (!Feature || !Feature->TryGetObject(Object) || !(*Object)->TryGetObjectField(TEXT("geometry"), Geometry) ||
            !(*Object)->TryGetObjectField(TEXT("properties"), Properties) || Field(**Geometry, TEXT("type")) != TEXT("Point") ||
            !(*Geometry)->TryGetArrayField(TEXT("coordinates"), Coords) || Coords->Num() < 2 ||
            !(*Coords)[0]->TryGetNumber(Lon) || !(*Coords)[1]->TryGetNumber(Lat) || !OnMap(Lat, Lon)) continue;
        FString Label = UseGsi ? Field(**Properties, TEXT("title")) : PhotonLabel(**Properties);
        if (Label.IsEmpty()) continue;
        // GSI may return a police station, post office or whole municipality for a railway station query.
        if (UseGsi && Query.EndsWith(TEXT("駅")) && !Label.Equals(Query)) continue;
        int32 Rank = 0;
        if (UseGsi) Rank = Label == Query ? 0 : Label.EndsWith(Query) ? 1 : 2;
        else if (Field(**Properties, TEXT("osm_key")) == TEXT("public_transport") &&
                 Field(**Properties, TEXT("osm_value")) == TEXT("stop")) Rank = 1;
        Ranked.Add({ { MoveTemp(Label), Lat, Lon, UseGsi ? EPlaceSource::Gsi : EPlaceSource::Photon }, Rank });
    }
    Ranked.StableSort([](const FRanked& A, const FRanked& B) { return A.Rank < B.Rank; });
    for (FRanked& Result : Ranked) {
        if (Places.ContainsByPredicate([&](const FPlaceResult& Other) {
            return Other.Label == Result.Place.Label && FMath::Abs(Other.Latitude - Result.Place.Latitude) < .00001 &&
                   FMath::Abs(Other.Longitude - Result.Place.Longitude) < .00001;
        })) continue;
        Places.Add(MoveTemp(Result.Place));
        if (Places.Num() == MaxPlaces) break;
    }
    // Distinguish nearby branches or same-named towns even when the source omits a postal address.
    TMap<FString, int> Counts;
    for (const FPlaceResult& P : Places) ++Counts.FindOrAdd(P.Label);
    for (FPlaceResult& P : Places) {
        if (Counts.FindChecked(P.Label) > 1) P.Label += FString::Printf(TEXT("  %.5f, %.5f"), P.Latitude, P.Longitude);
    }
    return true;
}
}

FPlaceSearch::~FPlaceSearch() { Cancel(); }

void FPlaceSearch::Cancel() {
    if (Active) {
        Active->OnProcessRequestComplete().Unbind();
        Active->CancelRequest();
        Active.Reset();
    }
    State = EPlaceSearchState::Idle;
    Query.Reset();
    Results.Reset();
    Message.Reset();
}

void FPlaceSearch::Submit(const FString& Text) {
    const FString NewQuery = Normalize(Text);
    if (State == EPlaceSearchState::Loading && Query == NewQuery) return;
    Cancel();
    Query = NewQuery;
    if (Query.IsEmpty()) return;
    if (Query.Len() > 200) {
        State = EPlaceSearchState::Invalid;
        Message = TEXT("検索語は200文字以内で入力してください");
        return;
    }
    double Lat = 0, Lon = 0;
    const ECoordinate Kind = Coordinate(Query, Lat, Lon);
    if (Kind == ECoordinate::Invalid) {
        State = EPlaceSearchState::Invalid;
        Message = TEXT("緯度（−85～85）, 経度（−180～180）の順に入力してください");
        return;
    }
    if (Kind == ECoordinate::Valid) {
        Results.Add({ FString::Printf(TEXT("%.6f, %.6f"), Lat, Lon), Lat, Lon });
        State = EPlaceSearchState::Ready;
        Message = TEXT("座標を選んで地図に表示");
        return;
    }
    if (const FCached* Hit = Cache.FindByPredicate([&](const FCached& C) { return C.Query == Query; })) {
        Finish(Hit->Places);
        return;
    }
    State = EPlaceSearchState::Loading;
    Message = TEXT("検索中…");
    const bool Japanese = JapaneseText(Query);
    StartRequest(Japanese && PreferGsi(Query), Japanese, false);
}

void FPlaceSearch::StartRequest(bool UseGsi, bool CanFallback, bool PreviousFailure) {
    const auto Request = FHttpModule::Get().CreateRequest();
    Active = Request;
    Request->SetVerb(TEXT("GET"));
    Request->SetURL(SearchUrl(Query, UseGsi));
    Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
    Request->SetHeader(TEXT("User-Agent"), TEXT("Mapwar/1.0 (pin map place search)"));
    Request->SetTimeout(8.0f);
    Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
    const auto Complete = [this, UseGsi, CanFallback, PreviousFailure](FHttpRequestPtr Sent, FHttpResponsePtr Response, bool Ok) {
        if (Sent != Active) return;
        Active.Reset();
        TArray<FPlaceResult> Places;
        const bool Read = Ok && Response && Response->GetResponseCode() == 200 &&
                          ReadPlaces(Response->GetContentAsString(), UseGsi, Query, Places);
        if (Places.IsEmpty() && CanFallback) {
            StartRequest(!UseGsi, false, !Read);
        } else if (Places.IsEmpty() && (!Read || PreviousFailure)) {
            State = EPlaceSearchState::Failed;
            Message = TEXT("検索サービスに接続できません。もう一度検索してください");
        } else {
            if (Cache.Num() == 32) Cache.RemoveAt(0);
            Cache.Add({ Query, Places });
            Finish(MoveTemp(Places));
        }
    };
    Request->OnProcessRequestComplete().BindLambda(Complete);
    if (!Request->ProcessRequest()) {
        Request->OnProcessRequestComplete().Unbind();
        Complete(Request, nullptr, false);
    }
}

void FPlaceSearch::Finish(TArray<FPlaceResult> Places) {
    Results = MoveTemp(Places);
    State = Results.IsEmpty() ? EPlaceSearchState::Empty : EPlaceSearchState::Ready;
    Message = Results.IsEmpty() ? TEXT("該当する場所がありません") : FString::Printf(TEXT("検索結果 %d 件"), Results.Num());
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPlaceSearchTest, "Mapwar.Gameplay.PinPlaceSearch",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarPlaceSearchTest::RunTest(const FString&) {
    FPlaceSearch Search;
    Search.Submit(TEXT(" ３５．４７０４，　１３９．４８２５ "));
    if (!TestTrue(TEXT("Full-width pasted coordinates resolve immediately offline"),
        Search.GetState() == EPlaceSearchState::Ready && Search.GetResults().Num() == 1)) return false;
    TestEqual(TEXT("Latitude comes first"), Search.GetResults()[0].Latitude, 35.4704);
    TestEqual(TEXT("Longitude comes second"), Search.GetResults()[0].Longitude, 139.4825);
    TestTrue(TEXT("Typed coordinates have no provider"), Search.GetResults()[0].Source == EPlaceSource::Coordinates);
    Search.Submit(TEXT("-34.25   -58.5"));
    TestTrue(TEXT("Space separated southern/western coordinates work"), Search.GetState() == EPlaceSearchState::Ready);
    for (const TCHAR* Input : { TEXT("90, 1"), TEXT("12, 181"), TEXT("12,,1"), TEXT(".,2") }) {
        Search.Submit(Input);
        TestTrue(TEXT("Malformed/out-of-map coordinates clear the old result and stay offline"),
            Search.GetState() == EPlaceSearchState::Invalid && Search.GetResults().IsEmpty());
    }
    Search.Cancel();
    TestTrue(TEXT("Cancel resets display"), Search.GetState() == EPlaceSearchState::Idle && Search.GetMessage().IsEmpty());
    const FString Url = SearchUrl(TEXT("瀬谷駅"), false);
    TestTrue(TEXT("Station search encodes Japanese and targets railways"), Url.Contains(TEXT("q=%E7%80%AC%E8%B0%B7&")) &&
        Url.Contains(TEXT("osm_tag=railway:station")));
    TestTrue(TEXT("Search terms cannot inject URL parameters"), SearchUrl(TEXT("A&B"), false).Contains(TEXT("A%26B")));

    TArray<FPlaceResult> Places;
    const FString Photon = TEXT(R"({"features":[{"geometry":{"type":"Point","coordinates":[139.4825295,35.4703958]},"properties":{"name":"瀬谷","osm_key":"railway","osm_value":"station","city":"横浜市","state":"神奈川県","countrycode":"JP"}},{"geometry":null,"properties":{}}]})");
    if (!TestTrue(TEXT("GeoJSON station becomes a single place"), ReadPlaces(Photon, false, TEXT("瀬谷駅"), Places) &&
        Places.Num() == 1)) return false;
    TestTrue(TEXT("Results identify the station and municipality"), Places[0].Label.Contains(TEXT("瀬谷駅")) &&
        Places[0].Label.Contains(TEXT("横浜市")));
    TestEqual(TEXT("GeoJSON x is longitude"), Places[0].Longitude, 139.4825295);
    TestTrue(TEXT("OSM search results carry Photon attribution"), Places[0].Source == EPlaceSource::Photon);
    Places.Reset();
    const FString Gsi = TEXT(R"([{"geometry":{"type":"Point","coordinates":[141.38,38.45]},"properties":{"title":"宮城県石巻市沼津"}},{"geometry":{"type":"Point","coordinates":[138.86,35.10]},"properties":{"title":"沼津駅"}}])");
    TestTrue(TEXT("A postal locality is not offered as the station"), ReadPlaces(Gsi, true, TEXT("沼津駅"), Places) &&
        Places.Num() == 1 && Places[0].Label == TEXT("沼津駅") && Places[0].Source == EPlaceSource::Gsi);
    Places.Reset();
    TestTrue(TEXT("Valid empty results differ from provider errors"), ReadPlaces(TEXT("{\"features\":[]}"), false, TEXT("x"), Places) &&
        Places.IsEmpty() && !ReadPlaces(TEXT("{\"message\":\"Unavailable\"}"), false, TEXT("x"), Places));
    return true;
}
#endif
}
