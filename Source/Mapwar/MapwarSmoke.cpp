#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MapwarRunner.h"
#include "MapwarBodyMesh.h"
#include "ProceduralMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Sound/SoundBase.h"
#include "UnrealClient.h"

// Exercise cooked resources on a real game world; the portable tests cannot detect missing UFS files.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarDistrictSmoke, "Mapwar.Gameplay.District",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

class FMapwarCaptureStreet : public IAutomationLatentCommand {
public:
    explicit FMapwarCaptureStreet(AMapwarRunner* PreviewRunner = nullptr) : Runner(PreviewRunner) {}
    bool Update() override {
        if (FPlatformTime::Seconds() < Due) return false;
        if (!Requested) {
            FScreenshotRequest::RequestScreenshot(
                FPaths::Combine(FPaths::ScreenShotDir(), Runner.IsValid() ? TEXT("Runner.png") : TEXT("District.png")), true, false);
            Requested = true;
            Due = FPlatformTime::Seconds() + 2;
            return false;
        }
        if (Runner.IsValid()) Runner->Destroy();
        return true;
    }
private:
    TWeakObjectPtr<AMapwarRunner> Runner;
    double Due = FPlatformTime::Seconds() + 4;
    bool Requested = false;
};

bool FMapwarDistrictSmoke::RunTest(const FString& Parameters) {
    AMapwarController* Controller = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts()) {
        if (Context.WorldType == EWorldType::Game && Context.World()) {
            Controller = Cast<AMapwarController>(Context.World()->GetFirstPlayerController());
            if (Controller) break;
        }
    }
    if (!TestNotNull(TEXT("Runtime game mode created the district controller"), Controller)) return false;
    if (!TestTrue(TEXT("Scene and selector loaded"), Controller->LoadError.IsEmpty() && Controller->Selector != nullptr)) return false;
    for (int i=0;i<int(playable::characters.size());++i) {
        if (!TestTrue(TEXT("Playable character has a body, hands, textures and result art"),
            Controller->EnsureCharacter(i) && Controller->CharacterModels[i] && Controller->MarkerModels[i] && Controller->CharacterTextures[i] &&
            Controller->MarkerTextures[i] && Controller->ResultPostcards[i] && Controller->CharacterModels[i]->bones.size()>=15)) return false;
    }
    TestNotNull(TEXT("Cooked district material"), LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_District.M_District")));
    TestNotNull(TEXT("Cooked translucent boundary material"),LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_DistrictBoundary.M_DistrictBoundary")));
    if (Controller->DistrictFolder.IsEmpty()) {
        TestNotNull(TEXT("Bundled minimap chart"),Controller->DistrictChart.Get());
        TestNotNull(TEXT("Bundled building LOD overlay"),Controller->MinimapBuildingLod.Get());
    }
    TestNotNull(TEXT("Bundled seven-slot weapon icon atlas"),Controller->WeaponIcons.Get());
    for (int Index=0; Index<gameaudio::Silent; ++Index) {
        const auto Name = gameaudio::assetName(static_cast<gameaudio::Effect>(Index));
        const FString AssetName(UTF8_TO_TCHAR(Name.c_str()));
        TestNotNull(*AssetName, LoadObject<USoundBase>(nullptr, *FString::Printf(TEXT("/Game/Generated/%s.%s"), *AssetName, *AssetName)));
    }
    auto& Game = Controller->Game;
    if (!TestTrue(TEXT("Click the centre of the map"),Game.clickMap(district::panelX + district::panelSize/2, district::panelY + district::panelSize/2))) return false;
    TestTrue(TEXT("Spawn is on the road"),Game.nav[Game.index(Game.player.x, Game.player.y)] == 2);
    TestTrue(TEXT("Rival spawns on walkable ground"),Game.free(Game.bots[0].player.x,Game.bots[0].player.y));
    for (const auto* Player : Game.soloPlayers()) if (Player)
        TestTrue(TEXT("Players and bots spawn at standing eye height"),
            FMath::IsNearlyEqual(Player->player.z-Game.floorZ(Player->player.x,Player->player.y),district::eyeHeight(0),.001f));
    auto Simulation = Game;
    Simulation.bots[0].player = Simulation.player;
    Simulation.bots[0].player.x += .75f;
    Simulation.face(Simulation.bots[0].player);
    TestTrue(TEXT("Centred shot damages without scoring"),Simulation.shoot() && Simulation.hits == 1 &&
             Simulation.score == 0 && Simulation.bots[0].health == district::maxHealth-Simulation.weaponStats().headDamage());
    if (!TestEqual(TEXT("One accepted shot leaves one trail"),int(Simulation.trails.size()),1)) return false;
    const auto HitEnd=Simulation.trails.front().end;
    TestTrue(TEXT("Trail ends at the tag before the rival respawns"),
             HitEnd.x>Simulation.player.x && HitEnd.x<Simulation.player.x+.75f);
    Simulation.shoot();
    TestEqual(TEXT("Cooldown adds no trail"),int(Simulation.trails.size()),1);
    TestEqual(TEXT("Solo starts with fifteen minutes"),Simulation.seconds,900.f);
    Simulation.nextBotShot={901,901};
    Simulation.update(899,0,0,false);
    TestTrue(TEXT("FFA remains in play until the deadline"),Simulation.screen==district::Screen::Play && Simulation.seconds==1.f);
    Simulation.update(1,0,0,false);
    TestTrue(TEXT("Expired trails are removed"),Simulation.trails.empty());
    TestTrue(TEXT("Round ends on time"),Simulation.screen == district::Screen::Result);
    const bool CaptureRunner = FParse::Param(FCommandLine::Get(), TEXT("MapwarRunnerScreenshots"));
    if (CaptureRunner || FParse::Param(FCommandLine::Get(), TEXT("MapwarScreenshots"))) {
        float East, North, Heading;
        if (FParse::Param(FCommandLine::Get(),TEXT("MapwarExplore"))) Game.mode = district::Mode::Explore;
        if (FParse::Value(FCommandLine::Get(), TEXT("MapwarEast="), East) &&
            FParse::Value(FCommandLine::Get(), TEXT("MapwarNorth="), North))
            Game.start(East, North);
        if (FParse::Value(FCommandLine::Get(), TEXT("MapwarHeading="), Heading))
            Game.yaw = FMath::DegreesToRadians(Heading);
    }
    auto* Runner = Controller->GetWorld()->SpawnActor<AMapwarRunner>();
    Runner->SetModel(Controller->CharacterModels[0],Controller->CharacterTextures[0]);
    auto* Mesh = Runner->BodyComponent();
    Runner->PoseAt(FVector::ZeroVector,37,0,false,.1f);
    auto Bounds=FBox(Mesh->SamplePositions());
    TestTrue(TEXT("Standing avatar is 155 cm tall with its soles at the origin"),
        FMath::Abs(Bounds.Min.Z)<.05 && FMath::Abs(Bounds.Max.Z-155.)<.05 &&
        Bounds.GetSize().X>20 && Bounds.GetSize().Y>30);
    TestTrue(TEXT("Body faces the player's continuous heading"),FMath::IsNearlyEqual(Runner->GetActorRotation().Yaw,37.,.01));
    for (float Crouch : {0.f,.25f,.5f,.75f,1.f}) {
        Runner->PoseAt(FVector::ZeroVector,37,Crouch,false,.1f);
        const auto Box=FBox(Mesh->SamplePositions());
        const float Height=district::bodyHeight(Crouch);
        TestTrue(TEXT("Crouch keeps soles grounded and crown aligned to the capsule"),
            FMath::Abs(Box.Min.Z)<.1 && FMath::Abs(Box.Max.Z-100.f*Height)<1.);
        district::Runner Target;
        Target.crouch=Crouch;
        Target.player={0,0,district::eyeHeight(Crouch)};
        auto Hit=[&](float Y,float Z) {
            return std::isfinite(district::Round::hitDistance({-2.f,Y,Z},{1.f,0,0},Target));
        };
        TestTrue(TEXT("Target covers the shoe-to-crown interval at this stance"),
            Hit(0,.002f) && !Hit(0,-.002f) && Hit(0,Height-.002f) && !Hit(0,Height+.002f));
        TestTrue(TEXT("Target stays 72 cm wide in every stance"),Hit(.359f,Height*.5f) && !Hit(.361f,Height*.5f));
    }
    if (CaptureRunner) {
        const FVector Eye(Game.player.x*100,-Game.player.y*100,Game.player.z*100);
        const FVector Bearing = FVector(Game.bots[0].player.x-Game.player.x,Game.player.y-Game.bots[0].player.y,0).GetSafeNormal();
        const FVector Feet = Eye + Bearing*340 - FVector(0,0,100.f*district::eyeHeight(Game.crouch));
        float Angle=22;
        FParse::Value(FCommandLine::Get(),TEXT("MapwarRunnerAngle="),Angle);
        Runner->PoseAt(Feet,(-Bearing).Rotation().Yaw+Angle,FParse::Param(FCommandLine::Get(),TEXT("MapwarCrouch"))?1.f:0.f,false,.1f);
        ADD_LATENT_AUTOMATION_COMMAND(FMapwarCaptureStreet(Runner));
    } else {
        Runner->Destroy();
        if (FParse::Param(FCommandLine::Get(), TEXT("MapwarScreenshots")))
            ADD_LATENT_AUTOMATION_COMMAND(FMapwarCaptureStreet());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarStreetFloorTest,"Mapwar.Gameplay.StreetFloor",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarStreetFloorTest::RunTest(const FString&) {
    district::Round map;
    map.nav.assign(district::grid*district::grid,2);
    map.elev.assign(map.nav.size(),0);
    std::vector<district::Vertex> street;
    auto strip = [&](float left,float right,float nearZ,float farZ) {
        district::Vertex a{left,-1,nearZ}, b{right,-1,nearZ}, c{right,1,farZ}, d{left,1,farZ};
        street.insert(street.end(),{a,b,c,a,c,d});
    };
    strip(-2,.1f,0,0);
    strip(.1f,2,.15f,0);
    strip(-2,2,5.f,5.f);
    map.floor.build(street);
    TestTrue(TEXT("Curb top within one DEM cell"), FMath::IsNearlyEqual(map.floorZ(.11f,-.9f),.1425f,.001f));
    TestTrue(TEXT("Lowered crossing follows the measured slope"), FMath::IsNearlyEqual(map.floorZ(.11f,.9f),.0075f,.001f));
    TestEqual(TEXT("Upper deck remains accessible from its own level"),map.floorZ(.11f,0,5.f),5.f);
    map.player={0.f,-.9f,district::eyeHeight(0)};
    map.move(map,.05f,1,0,false);
    TestTrue(TEXT("Walking across curb steps onto the same rendered triangle"),
        FMath::IsNearlyEqual(map.player.z-district::eyeHeight(0),.1425f,.001f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPulseAudioTest,"Mapwar.Gameplay.PulseAudio",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarPulseAudioTest::RunTest(const FString&) {
    district::Round G;
    G.nav.assign(district::grid*district::grid,2);
    G.elev.assign(G.nav.size(),0);
    G.player = {1,1,1.7f};
    TestEqual(TEXT("An open plaza has no wall return"), gameaudio::wallReturn(G,G.player,G.player).gain,0.f);
    G.tracePulse(0,G,{});
    TestFalse(TEXT("No impact at the playable map edge"),gameaudio::surfaceHit(G,G.trails.back()));
    const int wall = G.index(9,1);
    G.nav[wall] = 0;
    const auto echo = gameaudio::wallReturn(G,G.player,G.player);
    TestTrue(TEXT("The return comes from the wall after the outward and return flight"),
        echo.position.x>6 && echo.gain>0 && echo.delay>.032f && echo.delay<.05f);
    G.tracePulse(0,G,{});
    TestTrue(TEXT("Wall contact plays the impact"),gameaudio::surfaceHit(G,G.trails.back()));
    G.look(0,-1);
    G.tracePulse(0,G,{});
    TestTrue(TEXT("Street contact plays the impact"),gameaudio::surfaceHit(G,G.trails.back()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarTrailTest,"Mapwar.Gameplay.PulseTrail",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarTrailTest::RunTest(const FString&) {
    district::Round G;
    G.nav.assign(district::grid*district::grid,2);
    G.elev.assign(G.nav.size(),0);
    G.player={1,1,1.7f};
    G.nav[G.index(5,1)]=0;
    G.tracePulse(0,G,{});
    auto& Trail=G.trails.back();
    TestTrue(TEXT("Miss stops at the first wall"),FMath::IsNearlyEqual(Trail.end.x,4.f,.01f));
    Trail.bindMuzzle({1.5f,.85f,1.6f});
    G.look(1,-1);
    G.ageTrails(.15f);
    TestTrue(TEXT("Afterimage remains at the original world positions after looking away"),
             Trail.start.x==1.5f && FMath::IsNearlyEqual(Trail.end.x,4.f,.01f) && Trail.remaining>0);
    G.tracePulse(0,G,{});
    TestTrue(TEXT("Second shot overlaps the first and stops on the ground"),
             G.trails.size()==2 && FMath::IsNearlyZero(G.trails.back().end.z,.01f));
    G.ageTrails(.16f);
    TestEqual(TEXT("Each shot expires independently"),int(G.trails.size()),1);
    return true;
}
#endif
