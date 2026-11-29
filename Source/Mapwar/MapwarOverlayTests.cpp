#include "DistrictOverlay.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MapwarGame.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDistrictOverlayTest,"Mapwar.Gameplay.DistrictOverlay",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FDistrictOverlayTest::RunTest(const FString&) {
    using namespace district;
    using namespace district::overlay;
    Round Game;
    Game.elev.resize(grid*grid);
    for (int i=0; i<grid*grid; ++i) Game.elev[i] = (i%grid+i/grid)*.03f;
    auto WallsAt = [&](Point P) {
        Game.player = P;
        std::vector<WallQuad> Quads;
        boundary(Game,[&](const WallQuad& Quad) { Quads.push_back(Quad); });
        return Quads;
    };
    TestTrue(TEXT("No boundary at the centre"),WallsAt({0,0,0}).empty());
    TestTrue(TEXT("No boundary at the reveal threshold"),WallsAt({extent-revealDistance,0,0}).empty());
    for (Point Edge : {Point{extent,0,0},Point{-extent,0,0},Point{0,extent,0},Point{0,-extent,0}}) {
        auto Peak = [&](float Fraction) {
            const auto Quads = WallsAt({Edge.x*Fraction,Edge.y*Fraction,0});
            float Opacity = 0;
            bool OnEdge = true, OnTerrain = false;
            for (const auto& Quad : Quads) for (const auto& V : Quad) {
                OnEdge &= Edge.x != 0 ? V.pos.x == Edge.x : V.pos.y == Edge.y;
                OnTerrain |= FMath::IsNearlyEqual(V.pos.z,Game.floorZ(V.pos.x,V.pos.y)-1.f);
                Opacity = std::max(Opacity,V.alpha);
            }
            TestTrue(TEXT("Nearby wall is on the outer edge and follows the ground"),OnEdge && OnTerrain);
            return Opacity;
        };
        const float Far = Peak(.89f), Near = Peak(.98f);
        TestTrue(TEXT("Each wall fades in and stays translucent"),Far>0 && Near>Far && Near<1);
    }
    bool East=false, North=false;
    for (const auto& Quad : WallsAt({245,245,0})) {
        East |= Quad[0].pos.x == extent && Quad[1].pos.x == extent;
        North |= Quad[0].pos.y == extent && Quad[1].pos.y == extent;
    }
    TestTrue(TEXT("Both sides meet at the corner"),East && North);

    const Pixel NE = mapPosition({extent,extent,0}), SW = mapPosition({-extent,-extent,0});
    TestTrue(TEXT("The chart covers the district, north up and east right"),
        NE.x==mapRect.x+mapRect.w && NE.y==mapRect.y && SW.x==mapRect.x && SW.y==mapRect.y+mapRect.h);
    bool Lod3Label=false,Lod4Label=false,Lod3Swatch=false,Lod4Swatch=false;
    bool facade=false,interior=false;
    menu::Canvas UI{[&](menu::Rect Rect,menu::Ink Color) {
        if (Color==menu::Ink::BuildingLod3) Lod3Swatch=Rect.y>=mapRect.y+mapRect.h;
        if (Color==menu::Ink::BuildingLod4) Lod4Swatch=Rect.y>=mapRect.y+mapRect.h;
    },[&](float,float,float,const char* Label,menu::Ink) {
        Lod3Label |= std::strcmp(Label,"LOD3")==0;
        Lod4Label |= std::strcmp(Label,"LOD4")==0;
    },0,0};
    UI.glyph=[&](menu::Rect r,menu::Glyph symbol,menu::Ink) {
        if (r.y<mapRect.y+mapRect.h) return;
        facade|=symbol==menu::Glyph::Building;
        interior|=symbol==menu::Glyph::Room;
    };
    Game.player = {43,-126,10};
    const Pixel Player = mapPosition(Game.player);
    for (Mode ModeToTest : {Mode::FreeForAll,Mode::Explore}) {
        Game.mode = ModeToTest;
        for (float Yaw : {0.f,pi/2}) {
            Game.yaw = Yaw;
            Pixel Tip{};
            bool ChartDrawn=false;
            minimap(UI,Game,true,[&](menu::Rect){ ChartDrawn=true; },[&](Pixel A,Pixel,Pixel,menu::Ink Color){
                if (Color==menu::Ink::Orange && ChartDrawn) Tip=A;
            });
            TestTrue(TEXT("Chart and local heading follow the player in both modes"),ChartDrawn &&
                FMath::IsNearlyEqual(Tip.x,Player.x+(Yaw==0 ? 6.f : 0.f)) &&
                FMath::IsNearlyEqual(Tip.y,Player.y-(Yaw==0 ? 0.f : 6.f)));
        }
    }
    TestTrue(TEXT("Exterior and interior detail can be identified by shape, color and text below the chart"),
        Lod3Label && Lod4Label && Lod3Swatch && Lod4Swatch && facade && interior);
    Lod3Label=Lod4Label=Lod3Swatch=Lod4Swatch=facade=interior=false;
    minimap(UI,Game,false,[](menu::Rect){},[](Pixel,Pixel,Pixel,menu::Ink){});
    TestFalse(TEXT("A legacy district without building LOD data shows no legend"),
        Lod3Label || Lod4Label || Lod3Swatch || Lod4Swatch || facade || interior);
    return true;
}
class FInspectCollisionView final : public IAutomationLatentCommand {
public:
    FInspectCollisionView(AMapwarController& InPC,FAutomationTestBase& InTest)
        : PC(InPC),Test(InTest),SavedRunner(InPC.Game),Screen(InPC.Game.screen),Mode(InPC.Game.mode),
          Elapsed(InPC.Game.elapsed),PreviousView(InPC.CollisionView) {}
    bool Update() override {
        const double Now=FPlatformTime::Seconds();
        if (Now<Next) return false;
        Next=Now+.16;
        auto& G=PC.Game;
        switch (Step++) {
        case 0: {
            G.screen=district::Screen::Play;
            G.mode=district::Mode::Explore;
            G.player=G.roadSpawn(195,47);
            G.crouch=G.verticalSpeed=0;
            G.airborne=false;
            PC.CollisionView=false;
            // Face the closest full-height wall from this road in the packaged district.
            const FVector Eye(G.player.x,G.player.y,G.player.z);
            double Best=12.f*12.f;
            G.collision.nearby(G.player.x,G.player.y,12.f,[&](const auto& Face) {
                auto V=[](district::Point P) { return FVector(P.x,P.y,P.z); };
                const FVector A=V(Face.a),B=V(Face.b),C=V(Face.c);
                if (FMath::Min3(A.Z,B.Z,C.Z)>Eye.Z || FMath::Max3(A.Z,B.Z,C.Z)<Eye.Z) return;
                const auto Nearest=FMath::ClosestPointOnTriangleToPoint(Eye,A,B,C);
                const double D=FVector::DistSquaredXY(Nearest,Eye);
                if (D<.5*.5 || D>=Best) return;
                Best=D;
                G.yaw=FMath::Atan2(Nearest.Y-Eye.Y,Nearest.X-Eye.X);
            });
            G.pitch=-.11f;
            Tap();
            break;
        }
        case 1:
            Test.TestTrue(TEXT("The bound key enables the local collision view"),PC.CollisionView);
            File=FPaths::Combine(FPaths::ScreenShotDir(),TEXT("CollisionView.png"));
            FScreenshotRequest::RequestScreenshot(File,true,false);
            break;
        case 2:
            if (FScreenshotRequest::IsScreenshotRequested()) { --Step; return false; }
            Test.TestTrue(TEXT("Cooked collision overlay was captured"),IFileManager::Get().FileSize(*File)>0);
            Tap();
            break;
        default:
            Test.TestFalse(TEXT("Pressing the same key restores normal rendering"),PC.CollisionView);
            PC.CollisionView=PreviousView;
            static_cast<district::Runner&>(G)=SavedRunner;
            G.screen=Screen; G.mode=Mode; G.elapsed=Elapsed;
            return true;
        }
        return false;
    }
private:
    void Tap() {
        for (auto Event : {IE_Pressed,IE_Released})
            PC.InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                PC.Bindings.Key(EPlayAction::CollisionView),Event,FPlatformTime::Cycles64()));
    }
    AMapwarController& PC;
    FAutomationTestBase& Test;
    district::Runner SavedRunner;
    district::Screen Screen;
    district::Mode Mode;
    float Elapsed;
    bool PreviousView;
    int Step=0;
    double Next=0;
    FString File;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCollisionViewTest,"Mapwar.Gameplay.CollisionView",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FCollisionViewTest::RunTest(const FString&) {
    for (const auto& Context : GEngine->GetWorldContexts()) if (Context.WorldType==EWorldType::Game && Context.World()) {
        if (auto* PC=Cast<AMapwarController>(Context.World()->GetFirstPlayerController()); PC && PC->LoadError.IsEmpty()) {
            ADD_LATENT_AUTOMATION_COMMAND(FInspectCollisionView(*PC,*this));
            return true;
        }
    }
    AddError(TEXT("A cooked district is required for the collision view test"));
    return false;
}
#endif
