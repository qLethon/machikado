#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DistrictSky.h"
#include "DistrictWater.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

namespace {
struct FRiverSite {
    FVector2f Channel,Bridge,From,To,View,Direction;
    const TCHAR* Image;
};
const FRiverSite Ooka{{-183,183},{-203,147.5f},{-216,166},{-190,129},{-196.5f,156.5f},{27,30},TEXT("KannaiRiver.png")};
const FRiverSite Seine{{-153,-4},{-135,-10},{-142,-29},{-128,9},{-136,-10},{31,-12},TEXT("ParisRiver.png")};

// Index the displayed triangles rather than inferring water from the collision mask.
district::StreetFloor ReadSurface(const FProcMeshSection& Section) {
    std::vector<district::Vertex> Triangles;
    Triangles.reserve(Section.ProcIndexBuffer.Num());
    for (uint32 I:Section.ProcIndexBuffer) {
        const FVector& P=Section.ProcVertexBuffer[I].Position;
        Triangles.push_back({float(P.X*.01),float(-P.Y*.01),float(P.Z*.01),0,0,0,0,1});
    }
    district::StreetFloor Water;
    Water.build(Triangles);
    return Water;
}

class FCaptureRiver final : public IAutomationLatentCommand {
public:
    FCaptureRiver(AMapwarController& Controller,bool& Chase,FAutomationTestBase& Test,const FRiverSite& InSite)
        : PC(Controller),ChaseView(Chase),Automation(Test),SavedRunner(Controller.Game),
          Screen(Controller.Game.screen),Mode(Controller.Game.mode),Elapsed(Controller.Game.elapsed),
          PreviousChase(Chase),Site(InSite) {}
    bool Update() override {
        auto& G=PC.Game;
        if (!Started) {
            Started=true;
            G.screen=district::Screen::Play; G.mode=district::Mode::Explore;
            G.crouch=G.verticalSpeed=0;
            G.airborne=false;
            const float X=Site.View.X,Y=Site.View.Y;
            G.player={X,Y,G.floorZ(X,Y)+district::eyeHeight(0)};
            G.yaw=std::atan2(Site.Direction.Y,Site.Direction.X);
            G.pitch=-.22f;
            ChaseView=false;
            ReadyAt=FPlatformTime::Seconds()+.7;
            return false;
        }
        if (FPlatformTime::Seconds()<ReadyAt) return false;
        if (File.IsEmpty()) {
            const FString Name=LookingUp ? FString(Site.Image).Replace(TEXT("River.png"),TEXT("SummerStreet.png")) : FString(Site.Image);
            File=FPaths::Combine(FPaths::ScreenShotDir(),Name);
            FScreenshotRequest::RequestScreenshot(File,true,false);
            return false;
        }
        if (FScreenshotRequest::IsScreenshotRequested()) return false;
        Automation.TestTrue(TEXT("Captured the outdoor view from the bridge"),IFileManager::Get().FileSize(*File)>0);
        if (!LookingUp) {
            LookingUp=true;
            G.pitch=.115f;
            ReadyAt=FPlatformTime::Seconds()+1.;
            File.Reset();
            return false;
        }
        static_cast<district::Runner&>(G)=SavedRunner;
        G.screen=Screen; G.mode=Mode; G.elapsed=Elapsed;
        ChaseView=PreviousChase;
        return true;
    }
private:
    AMapwarController& PC;
    bool& ChaseView;
    FAutomationTestBase& Automation;
    district::Runner SavedRunner;
    district::Screen Screen;
    district::Mode Mode;
    float Elapsed;
    bool PreviousChase,Started=false,LookingUp=false;
    const FRiverSite& Site;
    double ReadyAt=0;
    FString File;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarWaterFileTest,"Mapwar.Gameplay.RiverFile",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarWaterFileTest::RunTest(const FString&) {
    district::Mesh Banks;
    Banks.batch.resize(district::materialCount);
    for (float U:{district::collisionInput::riverBankUV,district::collisionInput::bridgeBankUV}) {
        const float X=U==district::collisionInput::riverBankUV ? 0.f : 2.f;
        Banks.batch[2].insert(Banks.batch[2].end(),{{X,-1,1,U,0,1,0,0},{X,1,1,U,0,1,0,0},{X,0,2,U,0,1,0,0}});
    }
    district::WorldCollision Contacts;
    Contacts.build(Banks,Banks.batch.size(),{});
    TestTrue(TEXT("A quay remains solid while the visible bank beneath a bridge admits movement"),
             !Contacts.fits(0,0,1,2,.3f) && Contacts.fits(2,0,1,2,.3f));
    UWorld* World=nullptr;
    for (const auto& Context:GEngine->GetWorldContexts()) if (Context.WorldType==EWorldType::Game) World=Context.World();
    if (!TestNotNull(TEXT("Game world for a saved district"),World)) return false;
    auto* Actor=World->SpawnActor<AActor>();
    const auto Dir=FPaths::ProjectSavedDir()/TEXT("Automation")/FGuid::NewGuid().ToString();
    const auto File=Dir/TEXT("water.mesh");
    IFileManager::Get().MakeDirectory(*Dir,true);
    district::Round Map;
    Map.elev.assign(district::grid*district::grid,1.f);
    Map.collision.blocked.assign(Map.elev.size(),0);
    Map.collision.blocked[Map.index(1,1)]=1;
    TArray<uint8> Bytes{'M','W','W','1',0,0,0,0};
    TestTrue(TEXT("Write empty water sidecar"),FFileHelper::SaveArrayToFile(Bytes,*File));
    TestTrue(TEXT("An explicit dry district loads"),InstallDistrictWater(*Actor,Dir,Map,true));
    TestNull(TEXT("A dry district leaves no water mesh"),FindObjectFast<UProceduralMeshComponent>(Actor,TEXT("RiverSurface")));
    Bytes[4]=3;
    TestTrue(TEXT("Write truncated water sidecar"),FFileHelper::SaveArrayToFile(Bytes,*File));
    TestFalse(TEXT("Truncated current data fails even when a chart is available"),InstallDistrictWater(*Actor,Dir,Map,true));
    IFileManager::Get().Delete(*File);
    TestTrue(TEXT("An older saved district loads using its existing mapped water"),InstallDistrictWater(*Actor,Dir,Map,true));
    TestNotNull(TEXT("The old river cells produce a visible surface"),FindObjectFast<UProceduralMeshComponent>(Actor,TEXT("RiverSurface")));
    Actor->Destroy();
    IFileManager::Get().DeleteDirectory(*Dir);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarRiverTest,"Mapwar.Gameplay.River",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarRiverTest::RunTest(const FString&) {
    using namespace district;
    for (const auto& Context:GEngine->GetWorldContexts()) {
        if (Context.WorldType!=EWorldType::Game || !Context.World()) continue;
        auto* PC=Cast<AMapwarController>(Context.World()->GetFirstPlayerController());
        if (!PC || !PC->DistrictActor) continue;
        if (PC->Game.mapKind==MapKind::City || PC->Game.mapKind==MapKind::Pin) {
            auto* Clouds=PC->DistrictSky ? PC->DistrictSky->FindComponentByClass<UVolumetricCloudComponent>() : nullptr;
            auto* Sun=PC->DistrictSky ? PC->DistrictSky->FindComponentByClass<UDirectionalLightComponent>() : nullptr;
            TestTrue(TEXT("Bundled and saved cities use the same summer cloud layer"),
                Clouds && Clouds->IsVisible() && Clouds->GetMaterial() && Clouds->GetMaterial()->GetFName()==TEXT("MI_SummerClouds"));
            TestTrue(TEXT("The outdoor sun casts short world-space contact shadows"),
                Sun && Sun->IsUsedAsAtmosphereSunLight() && Sun->GetContactShadowLengthInWS() && Sun->ContactShadowLength>0);
            TInlineComponentArray<UProceduralMeshComponent*> Parts(PC->DistrictActor);
            for (const auto* Part:Parts) {
                if (Part->ComponentHasTag(FName(TEXT("DistrictBatch"),7)))
                    TestTrue(TEXT("Footprint walls use the cooked matte finish"),Part->GetMaterial(0) &&
                        Part->GetMaterial(0)->GetFName()==TEXT("M_UntexturedWall"));
                if (Part->ComponentHasTag(FName(TEXT("DistrictBatch"),8))) {
                    auto* Leaves=Part->GetMaterial(0);
                    TestTrue(TEXT("Sunlight passes through the outdoor leaf material"),Leaves && Leaves->GetMaterial() &&
                        Leaves->GetMaterial()->GetFName()==TEXT("M_SummerFoliage"));
                }
            }
        }
        auto* Mesh=FindObjectFast<UProceduralMeshComponent>(PC->DistrictActor,TEXT("RiverSurface"));
        const bool Kannai=PC->DistrictFolder.IsEmpty() && PC->Pin.atLoadedPin(35.4466,139.6345);
        const bool Paris=PC->Pin.atLoadedPin(48.8534,2.3488) &&
                         FPaths::FileExists(FPaths::Combine(PC->DistrictFolder,TEXT("water.mesh")));
        if (!Mesh && !Kannai && !Paris) return true;
        if (!TestNotNull(TEXT("The loaded district has a river surface"),Mesh)) return false;
        const TCHAR* waterMaterial=PC->Game.mapKind==MapKind::FountainGarden ? TEXT("M_GardenWater") : TEXT("M_RiverWater");
        TestTrue(TEXT("The water material is assigned and the surface has no solid collision"),
                 Mesh->GetMaterial(0) && Mesh->GetMaterial(0)->GetName()==waterMaterial &&
                 Mesh->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
        const auto* Section=Mesh->GetProcMeshSection(0);
        if (!TestNotNull(TEXT("Water was submitted to the renderer"),Section)) return false;
        if (!Kannai && !Paris) return true;
        auto* Backdrop=FindObjectFast<UProceduralMeshComponent>(PC->DistrictActor,TEXT("CityBackdrop"));
        if (!TestNotNull(TEXT("The city's background buildings stand on a terrain surround"),Backdrop)) return false;
        const auto* Land=Backdrop->GetProcMeshSection(0);
        TestTrue(TEXT("Distant ground reaches the skyline without changing the walking area"),
            Land && Land->SectionLocalBox.Max.X>50000 && Backdrop->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
        TestNotNull(TEXT("The mapped river continues through the edge of the backdrop"),Backdrop->GetProcMeshSection(1));
        const auto& G=PC->Game;
        const auto Water=ReadSurface(*Section);
        auto WaterZ=[&](float X,float Y) {
            return Water.height(X,Y,std::numeric_limits<float>::quiet_NaN(),0);
        };
        const FRiverSite& Site=Paris ? Seine : Ooka;
        const float RiverX=Site.Channel.X,RiverY=Site.Channel.Y;
        TestTrue(TEXT("The mapped channel has water at an exposed point"),
                 std::isfinite(WaterZ(RiverX,RiverY)) && !G.free(RiverX,RiverY));
        const float BridgeX=Site.Bridge.X,BridgeY=Site.Bridge.Y;
        const float UnderDeck=WaterZ(BridgeX,BridgeY);
        TestTrue(TEXT("The water continues under the crossing, below the walking deck"),
                 std::isfinite(UnderDeck) && G.free(BridgeX,BridgeY) && UnderDeck+.10f<G.floorZ(BridgeX,BridgeY));
        const auto Delta=Site.To-Site.From;
        Runner R;
        R.player={Site.From.X,Site.From.Y,G.floorZ(Site.From.X,Site.From.Y)+eyeHeight(0)};
        R.yaw=std::atan2(Delta.Y,Delta.X);
        const float Dt=Delta.Size()/(8.f*180);
        for (int I=0;I<180;++I) R.move(G,Dt,1,0,true);
        TestTrue(TEXT("A character crosses the river from bank to bank on the bridge"),
                 std::hypot(R.player.x-Site.To.X,R.player.y-Site.To.Y)<.15f && !R.airborne);
        ADD_LATENT_AUTOMATION_COMMAND(FCaptureRiver(*PC,PC->ChaseView,*this,Site));
        return true;
    }
    AddError(TEXT("Missing active district controller"));
    return false;
}
#endif
