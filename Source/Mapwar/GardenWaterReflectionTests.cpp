#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MapwarRunner.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GPUProfiler.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "RenderUtils.h"
#include "RHIGlobals.h"
#include "UnrealClient.h"

namespace {
// The test runner fixes the output viewport to 1280x720. Keep the render resolution,
// indirect lighting and exposure identical as the water reflection method changes.
struct FWaterView {
    const TCHAR* Name;
    district::Point Eye, Target;
};
constexpr FWaterView WaterViews[] = {
    // The palace's clock and mansard roof are above the top of this view. Both can
    // still appear in the water below windows that are in the primary view.
    {TEXT("Palace"), {1.5f,21.94f,1.33f}, {0.f,29.90f,-1.78f}},
    {TEXT("Lilies"), {-1.80f,22.1f,4.20f}, {.35f,24.15f,.22f}},
    // Look diagonally across the long axis to fit the reflecting pool and the
    // glazed palace wings in the same wide shot from a standing player's height.
    {TEXT("AcrossPond"), {4.15f,22.5f,district::standingHeight-district::eyeToCrown}, {-12.5f,31.1f,2.1f}}
};
struct FWaterTechnique {
    const TCHAR* Name;
    int32 WaterReflection, ScreenTraces, ProceduralRT;
};
constexpr FWaterTechnique WaterTechniques[] = {
    {TEXT("SSR"),3,1,1},
    {TEXT("HWRT"),1,1,1},
    {TEXT("HWRT-WorldRays"),1,0,1},
    {TEXT("HWRT-NoProceduralMeshes"),1,0,0}
};

int32 WaterCVar(const TCHAR* Name) {
    const auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name);
    return Variable ? Variable->GetInt() : INDEX_NONE;
}
}

class FMeasureGardenWater final : public IAutomationLatentCommand {
    AMapwarController& PC;
    FAutomationTestBase& Test;
    const district::Round OriginalRound;
    const FString OriginalFolder;
    const menu::LobbyPanel OriginalPanel;
    const bool OriginalChase, OriginalHUD, HandWasHidden;
    const float OriginalTimeDilation;
    TMap<IConsoleVariable*,FString> SavedCVars;
    FIntPoint ViewportSize=FIntPoint::ZeroValue;
    FRHIGPUFrameTimeHistory::FState GPUHistory;
    TArray<double> GPUTimes;
    int32 View=0, Technique=0, Frame=0;
    bool Hardware=false, Started=false;
    bool AwaitingCapture=false;

    bool SetCVar(const TCHAR* Name, int32 Value) {
        auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name);
        if (!Test.TestNotNull(Name,Variable)) return false;
        if (!SavedCVars.Contains(Variable)) SavedCVars.Add(Variable,Variable->GetString());
        if (Variable->GetInt()!=Value) Variable->SetWithCurrentPriority(Value);
        return Test.TestEqual(Name,Variable->GetInt(),Value);
    }

    bool Start() {
        if (!Test.TestTrue(TEXT("Packaged garden installs through the runtime district loader"),
            PC.InstallDistrict(FPaths::ProjectContentDir()/TEXT("District/FountainGarden")) &&
            PC.Game.mapKind==district::MapKind::FountainGarden)) return false;
        const auto* Water=FindObjectFast<UProceduralMeshComponent>(PC.DistrictActor,TEXT("RiverSurface"));
        if (!Test.TestTrue(TEXT("Water section uses the cooked Single Layer Water shading model"),
            Water && Water->GetMaterial(0) && Water->GetMaterial(0)->GetShadingModels().HasShadingModel(MSM_SingleLayerWater))) return false;
        if (!GEngine->GameViewport || !GEngine->GameViewport->Viewport) {
            Test.AddError(TEXT("Water rendering requires a live viewport"));
            return false;
        }
        ViewportSize=GEngine->GameViewport->Viewport->GetSizeXY();
        if (!Test.TestTrue(TEXT("Water test has a nonempty viewport"),ViewportSize.X>0 && ViewportSize.Y>0)) return false;

        PC.Game.mode=district::Mode::Explore;
        PC.Game.start(PC.Game.mapStart.x,PC.Game.mapStart.y);
        PC.Game.setFlight(PC.Game,true);
        PC.ChaseView=false;
        if (PC.GetHUD()) PC.GetHUD()->bShowHUD=false;
        PC.HiddenActors.AddUnique(PC.HandMarker.Get());
        PC.SwitchInput();
        // The shader reads game time. Hold the ripples almost still for the mesh on/off
        // pair while the render thread keeps accumulating fresh ray/denoiser samples.
        PC.GetWorld()->GetWorldSettings()->SetTimeDilation(.0001f);
        if (!SetCVar(TEXT("r.ScreenPercentage"),100) || !SetCVar(TEXT("r.DynamicRes.OperationMode"),0) ||
            !SetCVar(TEXT("r.VSync"),0) || !SetCVar(TEXT("t.MaxFPS"),0) || !SetCVar(TEXT("r.SSR.Quality"),3)) return false;
        Hardware=IsRayTracingEnabled() && GRHISupportsRayTracingShaders &&
            WaterCVar(TEXT("r.Lumen.Supported"))==1 && !FParse::Param(FCommandLine::Get(),TEXT("MapwarLowGpu"));
        if (Hardware) {
            if (!SetCVar(TEXT("r.ReflectionMethod"),int32(EReflectionMethod::Lumen)) ||
                !SetCVar(TEXT("r.Lumen.Reflections.Allow"),1) || !SetCVar(TEXT("r.Lumen.HardwareRayTracing"),1) ||
                !SetCVar(TEXT("r.Lumen.Reflections.HardwareRayTracing"),1)) return false;
            const auto& Post=PC.DistrictCamera->GetCameraComponent()->PostProcessSettings;
            if (!Test.TestTrue(TEXT("Garden camera requests hit lighting on off-screen reflected geometry"),
                Post.bOverride_LumenRayLightingMode && Post.LumenRayLightingMode==ELumenRayLightingModeOverride::HitLightingForReflections)) return false;
        } else {
            Test.AddInfo(TEXT("Hardware reflection test unavailable on this RHI/profile. Capturing SSR only."));
            if (FParse::Param(FCommandLine::Get(),TEXT("MapwarWaterRequireRT"))) {
                Test.AddError(TEXT("Hardware ray tracing was requested and is unavailable"));
                return false;
            }
        }
        return true;
    }

    bool Configure() {
        const auto& Mode=WaterTechniques[Technique];
        if (!SetCVar(TEXT("r.Water.SingleLayer.Reflection"),Mode.WaterReflection)) return false;
        if (Hardware && (!SetCVar(TEXT("r.Lumen.Reflections.ScreenTraces"),Mode.ScreenTraces) ||
            !SetCVar(TEXT("r.RayTracing.Geometry.ProceduralMeshes"),Mode.ProceduralRT))) return false;
        PC.Game.player=WaterViews[View].Eye;
        PC.Game.face(WaterViews[View].Target);
        PC.UpdateCamera();
        PC.PlayerCameraManager->SetGameCameraCutThisFrame();
        Frame=0;
        GPUTimes.Reset();
        return true;
    }

    void Capture() {
        const auto& Mode=WaterTechniques[Technique];
        const FString File=FString::Printf(TEXT("GardenWater-%s-%s.png"),WaterViews[View].Name,Mode.Name);
        // The camera matrix and primary geometry stay identical for the last two palace
        // frames. Only membership of procedural meshes in the ray scene changes.
        FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/File,false,false);
        AwaitingCapture=true;
        double Median=0, P95=0;
        if (!GPUTimes.IsEmpty()) {
            GPUTimes.Sort();
            const int32 Count=GPUTimes.Num();
            Median=.5*(GPUTimes[(Count-1)/2]+GPUTimes[Count/2]);
            P95=GPUTimes[FMath::CeilToInt(.95*Count)-1];
        }
        Test.AddInfo(FString::Printf(TEXT("GARDEN_WATER view=%s technique=%s adapter=\"%s\" viewport=%dx%d render_pct=%d vsync=%d cap=%d gpu_samples=%d gpu_median_ms=%.3f gpu_p95_ms=%.3f ray_enabled=%d lumen_hw=%d reflection_hw=%d lumen_reflections=%d water_method=%d screen_traces=%d proc_rt=%d gi=%d"),
            WaterViews[View].Name,Mode.Name,*GRHIGlobals.GpuInfo.AdapterName,ViewportSize.X,ViewportSize.Y,
            WaterCVar(TEXT("r.ScreenPercentage")),WaterCVar(TEXT("r.VSync")),WaterCVar(TEXT("t.MaxFPS")),
            GPUTimes.Num(),Median,P95,int32(IsRayTracingEnabled()),WaterCVar(TEXT("r.Lumen.HardwareRayTracing")),
            WaterCVar(TEXT("r.Lumen.Reflections.HardwareRayTracing")),WaterCVar(TEXT("r.Lumen.Reflections.Allow")),
            WaterCVar(TEXT("r.Water.SingleLayer.Reflection")),WaterCVar(TEXT("r.Lumen.Reflections.ScreenTraces")),
            WaterCVar(TEXT("r.RayTracing.Geometry.ProceduralMeshes")),WaterCVar(TEXT("r.Lumen.DiffuseIndirect.Allow"))));
    }

    bool Finish() {
        for (const auto& Pair:SavedCVars) {
            if (Pair.Key->GetString()!=Pair.Value) Pair.Key->SetWithCurrentPriority(*Pair.Value);
        }
        PC.GetWorld()->GetWorldSettings()->SetTimeDilation(OriginalTimeDilation);
        if (!HandWasHidden) PC.HiddenActors.RemoveSingle(PC.HandMarker.Get());
        if (PC.GetHUD()) PC.GetHUD()->bShowHUD=OriginalHUD;
        PC.ChaseView=OriginalChase;
        if (PC.DistrictFolder!=OriginalFolder)
            Test.TestTrue(TEXT("Restore the previous district"),PC.InstallDistrict(OriginalFolder));
        PC.Game=OriginalRound;
        PC.LobbyPanel=OriginalPanel;
        PC.SwitchInput();
        PC.UpdateCamera();
        return true;
    }

public:
    FMeasureGardenWater(AMapwarController& InPC, FAutomationTestBase& InTest)
        :PC(InPC),Test(InTest),OriginalRound(PC.Game),OriginalFolder(PC.DistrictFolder),OriginalPanel(PC.LobbyPanel),
         OriginalChase(PC.ChaseView),OriginalHUD(PC.GetHUD() && PC.GetHUD()->bShowHUD),
         HandWasHidden(PC.HiddenActors.Contains(PC.HandMarker.Get())),OriginalTimeDilation(PC.GetWorld()->GetWorldSettings()->TimeDilation) {}

    bool Update() override {
        if (!Started) {
            Started=true;
            if (!Start() || !Configure()) return Finish();
            return false;
        }
        if (AwaitingCapture) {
            if (FScreenshotRequest::IsScreenshotRequested()) return false;
            AwaitingCapture=false;
            const int32 Methods=Hardware ? (View==0 ? 4 : 3) : 1;
            if (++Technique>=Methods) { Technique=0; ++View; }
            if (View>=UE_ARRAY_COUNT(WaterViews)) return Finish();
            if (!Configure()) return Finish();
            return false;
        }
        ++Frame;
        if (View==0) {
            // GPU completion is asynchronous. Drain each completed timing only once,
            // including during warmup, so slow frames and repeated reads aren't overcounted.
            uint64 Cycles=0;
            while (GPUHistory.PopFrameCycles(Cycles)!=FRHIGPUFrameTimeHistory::EResult::Empty) {
                if (Frame>72 && Cycles>0 && GPUTimes.Num()<96) GPUTimes.Add(FPlatformTime::ToMilliseconds64(Cycles));
            }
            if (GPUTimes.Num()<96 && Frame<72+144) return false;
            Test.TestTrue(TEXT("At least 60 valid GPU frame timings"),GPUTimes.Num()>=60);
        } else if (Frame<=72) return false;
        Capture();
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarGardenWaterTest,"Mapwar.Live.GardenWater",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarGardenWaterTest::RunTest(const FString&) {
    for (const auto& Context:GEngine->GetWorldContexts()) if (Context.WorldType==EWorldType::Game && Context.World()) {
        if (auto* PC=Cast<AMapwarController>(Context.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FMeasureGardenWater(*PC,*this));
            return true;
        }
    }
    AddError(TEXT("The water rendering test requires a game controller"));
    return false;
}
#endif
