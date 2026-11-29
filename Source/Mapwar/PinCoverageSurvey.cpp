#include "PinCoverageSurvey.h"
#include "PlateauCoverage.h"
#include "HudTexture.h"
#include "Async/Async.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
// A preceding source file in a Windows unity build can leave WinUser's LoadImage macro defined.
#pragma push_macro("LoadImage")
#undef LoadImage
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/StrongObjectPtr.h"

namespace pinmap {
namespace {
constexpr int SurveySize = 256;
struct SurveyResult {
    FString Key;
    double Left, Top, Right, Bottom;
    int Lod2Buildings, Lod3Buildings, TexturedBuildings, RoadTriangles, TerrainCells;
    TArray<FColor> Samples;
    TStrongObjectPtr<UTexture2D> Textures[coverageLayerCount];

    UTexture2D* texture(CoverageLayer layer) {
        auto& texturePtr = Textures[static_cast<int>(layer)];
        if (texturePtr) return texturePtr.Get();
        FImage image(SurveySize,SurveySize,ERawImageFormat::BGRA8,EGammaSpace::sRGB);
        auto* pixels = reinterpret_cast<FColor*>(image.RawData.GetData());
        for (const FColor& sample : Samples) {
            // R packs the footprints of the two mutually exclusive building classes. Both can touch one pixel.
            uint8 value = 0;
            switch (layer) {
                case CoverageLayer::Lod2:   value = sample.R == 85 || sample.R == 255 ? 255 : 0; break;
                case CoverageLayer::Lod3:   value = sample.R == 170 || sample.R == 255 ? 255 : 0; break;
                case CoverageLayer::Facade: value = sample.G; break;
                case CoverageLayer::Ground: value = sample.B; break;
            }
            FColor color = coverageDetailed;
            color.A = uint8(value * 184 / 255);
            if (layer == CoverageLayer::Ground && value == 0 && sample.A > 0) {
                color = coverageBasic;
                color.A = uint8(sample.A * 74 / 255);
            }
            *pixels++ = color;
        }
        texturePtr.Reset(CreateFilteredHudTexture(image));
        return texturePtr.Get();
    }

    bool load(const FString& path, double lat, double lon) {
        FImage image;
        TSharedPtr<FJsonObject> metadata;
        FString json;
        if (!FImageUtils::LoadImage(*path,image) || image.SizeX != SurveySize || image.SizeY != SurveySize ||
            !FFileHelper::LoadFileToString(json,*FPaths::ChangeExtension(path,TEXT("json"))) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(json),metadata) || !metadata ||
            !metadata->TryGetNumberField(TEXT("lod2_buildings"),Lod2Buildings) ||
            !metadata->TryGetNumberField(TEXT("lod3_buildings"),Lod3Buildings) ||
            !metadata->TryGetNumberField(TEXT("texturedBuildings"),TexturedBuildings) ||
            !metadata->TryGetNumberField(TEXT("roadTriangles"),RoadTriangles) ||
            !metadata->TryGetNumberField(TEXT("terrainCells"),TerrainCells)) return false;
        image.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
        Samples.Append(reinterpret_cast<const FColor*>(image.RawData.GetData()), SurveySize*SurveySize);
        const double dLon = 250. / (111320. * std::cos(FMath::DegreesToRadians(lat)));
        Left = (lon - dLon + 180.) / 360.;
        Right = (lon + dLon + 180.) / 360.;
        Top = mercator(lat + 250. / 110950.);
        Bottom = mercator(lat - 250. / 110950.);
        return true;
    }
};
}

struct CoverageSurvey::State {
    FString Folder, Key, Output;
    double StartAfter = 0;
    FProcHandle Process;
    SurveyState Status = SurveyState::Idle;
    TArray<TSharedPtr<SurveyResult>> Results;
    TArray<TFuture<void>> Cleanups;

    void cancel() {
        if (Process.IsValid()) {
            if (FPlatformProcess::IsProcRunning(Process)) {
                FPlatformProcess::TerminateProc(Process,true);
                FPlatformProcess::WaitForProc(Process);
            }
            FPlatformProcess::CloseProc(Process);
        }
        Key.Reset();
        Status = SurveyState::Idle;
    }

    void releaseFolder() {
        if (Folder.IsEmpty()) return;
        Cleanups.RemoveAll([](const TFuture<void>& task) { return task.IsReady(); });
        Cleanups.Add(Async(EAsyncExecution::ThreadPool,[owned = MoveTemp(Folder)] {
            IFileManager::Get().DeleteDirectory(*owned,false,true);
        }));
    }
};

CoverageSurvey::CoverageSurvey() : state(std::make_unique<State>()) {}
CoverageSurvey::~CoverageSurvey() { close(); }
void CoverageSurvey::close() {
    state->cancel();
    state->Results.Empty();
    state->releaseFolder();
    for (auto& task : state->Cleanups) task.Wait();
    state->Cleanups.Empty();
}

std::filesystem::path CoverageSurvey::prepareSourcesForGeneration() {
    state->cancel();
    if (state->Folder.IsEmpty()) return {};
    return std::filesystem::path(*state->Folder) / "sources";
}

void CoverageSurvey::update(Picker* picker, const std::filesystem::path& session) {
    auto& s = *state;
    if (!picker || !picker->pinned) {
        if (!s.Key.IsEmpty()) s.cancel();
        if (picker) picker->surveyState = SurveyState::Idle;
        else s.releaseFolder();
        return;
    }
    const double lat = picker->latitude(), lon = picker->longitude();
    const FString key = FString::Printf(TEXT("%.7f_%.7f"),lat,lon);
    if (s.Key != key || (s.Status == SurveyState::Failed && picker->surveyState == SurveyState::Idle)) {
        s.cancel();
        s.Key = key;
        s.StartAfter = FPlatformTime::Seconds() + .45;
    }
    for (int i=s.Results.Num()-1; i>=0; --i) {
        if (s.Results[i]->Key != key) continue;
        auto result = s.Results[i];
        if (i != s.Results.Num()-1) {
            s.Results.RemoveAt(i);
            s.Results.Add(result);
        }
        picker->surveyState = SurveyState::Ready;
        picker->lod2Buildings = result->Lod2Buildings;
        picker->lod3Buildings = result->Lod3Buildings;
        picker->texturedBuildings = result->TexturedBuildings;
        picker->roadTriangles = result->RoadTriangles;
        picker->terrainCells = result->TerrainCells;
        return;
    }
    if (lat < 20 || lat > 46.5 || lon < 122 || lon > 154.5 || picker->busy) {
        if (s.Process.IsValid()) s.cancel();
        picker->surveyState = SurveyState::Idle;
        return;
    }
    if (s.Process.IsValid()) {
        int32 exitCode;
        if (FPlatformProcess::GetProcReturnCode(s.Process,&exitCode)) {
            FPlatformProcess::CloseProc(s.Process);
            auto result = MakeShared<SurveyResult>();
            if (exitCode == 0 && result->load(s.Output,lat,lon)) {
                result->Key = key;
                if (s.Results.Num() == 8) s.Results.RemoveAt(0);
                s.Results.Add(result);
                UE_LOG(LogTemp,Display,TEXT("Mapwar coverage survey ready %s: %d LOD2 buildings, %d LOD3+ buildings, %d photographed buildings, %d road triangles, %d terrain cells"),
                    *key,result->Lod2Buildings,result->Lod3Buildings,result->TexturedBuildings,result->RoadTriangles,result->TerrainCells);
            } else {
                s.Status = SurveyState::Failed;
                UE_LOG(LogTemp,Warning,TEXT("Mapwar coverage survey unavailable %s (exit %d)"),*key,exitCode);
            }
        }
    } else if (s.Status != SurveyState::Failed && FPlatformTime::Seconds() >= s.StartAfter) {
        if (s.Folder.IsEmpty()) {
            if (session.empty()) {
                s.Status = picker->surveyState = SurveyState::Failed;
                return;
            }
            const FString parent(session.c_str());
            s.Folder = parent / (TEXT("Coverage-") + FGuid::NewGuid().ToString());
            if (!IFileManager::Get().MakeDirectory(*s.Folder,true)) {
                s.Status = picker->surveyState = SurveyState::Failed;
                s.Folder.Reset();
                return;
            }
        }
        s.Output = s.Folder / (key + TEXT(".png"));
        const auto exe = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Binaries/DistrictBuilder/DistrictBuilder.exe"));
        const FString args = FString::Printf(TEXT("--coverage %.7f %.7f \"%s\""),lat,lon,*s.Output);
        s.Process = FPlatformProcess::CreateProc(*exe,*args,false,true,true,nullptr,-1,nullptr,nullptr);
        if (!s.Process.IsValid()) s.Status = SurveyState::Failed;
    }
    picker->surveyState = s.Status == SurveyState::Failed ? SurveyState::Failed : SurveyState::Checking;
}

void CoverageSurvey::patches(const Tile& tile, CoverageLayer layer, TFunctionRef<void(UTexture2D*,Rect,Rect,Rect)> draw) {
    if (tile.z <= coveragePointZoom) return;
    const double count = double(1 << tile.z);
    for (const auto& result : state->Results) {
        const double left = result->Left*count-tile.x, right = result->Right*count-tile.x;
        const double top = result->Top*count-tile.y, bottom = result->Bottom*count-tile.y;
        const double x0 = std::max(left,double(tile.uv.x)), x1 = std::min(right,double(tile.uv.x+tile.uv.w));
        const double y0 = std::max(top,double(tile.uv.y)), y1 = std::min(bottom,double(tile.uv.y+tile.uv.h));
        if (x1 <= x0 || y1 <= y0) continue;
        auto* texture = result->texture(layer);
        if (!texture) continue;
        const Rect dest{tile.dest.x+float(x0-tile.uv.x)*256,tile.dest.y+float(y0-tile.uv.y)*256,
                        float(x1-x0)*256,float(y1-y0)*256};
        const Rect mapUV{float(x0),float(y0),float(x1-x0),float(y1-y0)};
        const Rect dataUV{float((x0-left)/(right-left)),float((y0-top)/(bottom-top)),
                          float((x1-x0)/(right-left)),float((y1-y0)/(bottom-top))};
        draw(texture,dest,mapUV,dataUV);
    }
}
}
#pragma pop_macro("LoadImage")
