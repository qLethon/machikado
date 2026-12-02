#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace {
bool spawnExposed(const district::Round& game, district::Point shooter, district::Point target) {
    using namespace district;
    const float bearing=std::atan2(target.y-shooter.y,target.x-shooter.x);
    const float lateralX=-std::sin(bearing), lateralY=std::cos(bearing);
    const float floorZ=shooter.z;
    for (float shooterCrouch:{0.f,1.f}) {
        shooter.z=floorZ+eyeHeight(shooterCrouch);
        for (float targetCrouch:{0.f,1.f}) {
            // Sample the legs, chest and head on the centre line and both sides of the capsule.
            const float height=bodyHeight(targetCrouch);
            for (float z:{.17f,height*.5f,height-.09f})
                for (float offset:{-.20f,0.f,.20f})
                    if (game.clear(shooter,{target.x+lateralX*offset,target.y+lateralY*offset,target.z+z}))
                        return true;
        }
    }
    return false;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarHandmadeSpawnCover,"Mapwar.Live.HandmadeSpawnCover",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarHandmadeSpawnCover::RunTest(const FString&) {
    using namespace district;
    AMapwarController* controller=nullptr;
    if (GEngine) for (const auto& context:GEngine->GetWorldContexts()) {
        if (context.WorldType!=EWorldType::Game || !context.World()) continue;
        auto* player=Cast<AMapwarController>(context.World()->GetFirstPlayerController());
        if (player && player->IsLocalController()) {
            controller=player;
            break;
        }
    }
    if (!TestNotNull(TEXT("The test has a local game controller"),controller)) return false;

    const FString originalFolder=controller->DistrictFolder;
    const auto originalMode=controller->Game.mode;
    const auto originalScreen=controller->Game.screen;
    const auto originalPreferredMode=controller->PreferredMapMode;
    struct Arena { const TCHAR* folder; MapKind kind; };
    constexpr Arena arenas[]{
        {TEXT("PrintShop"),MapKind::PrintShop}, {TEXT("RecordRoom"),MapKind::RecordRoom},
        {TEXT("BlockStation"),MapKind::BlockStation}, {TEXT("Bindery"),MapKind::Bindery},
        {TEXT("RadioBench"),MapKind::RadioBench},
    };
    for (const auto& arena:arenas) {
        const FString folder=FPaths::Combine(FPaths::ProjectContentDir(),TEXT("District"),arena.folder);
        if (!TestTrue(FString::Printf(TEXT("%s loads the authored arena"),arena.folder),
            controller->InstallDistrict(folder) && controller->Game.mapKind==arena.kind)) continue;
        const auto& game=controller->Game;
        const auto& red=game.authoredSpawns[0];
        const auto& blue=game.authoredSpawns[1];
        if (!TestTrue(FString::Printf(TEXT("%s loads ten seat positions for each team"),arena.folder),
            red.size()==maxPlayers && blue.size()==maxPlayers)) continue;
        for (int r=0;r<maxPlayers;++r) for (int b=0;b<maxPlayers;++b) {
            TestFalse(FString::Printf(TEXT("%s: red seat %d and blue seat %d are screened in both directions"),arena.folder,r,b),
                spawnExposed(game,red[r].feet,blue[b].feet) || spawnExposed(game,blue[b].feet,red[r].feet));
        }
        if (arena.kind==MapKind::BlockStation) {
            constexpr Point observers[]{{0,0,0},{0,-26,0},{0,26,0},{0,0,10.8f},{7,4,10.8f},{-7,-4,10.8f}};
            for (float side : {-1.f,1.f}) for (float x : {-40.f,-24.f,0.f,24.f,40.f}) {
                const Point feet{x,25.f*side,-3};
                TestTrue(TEXT("The underground route has standing room"),game.bodyFits(feet.x,feet.y,feet.z,standingHeight));
                for (Point observer : observers)
                    TestFalse(TEXT("The side route is screened from the yard, roof and signal deck"),
                        spawnExposed(game,observer,feet));
            }
            // This diagonal crosses the seam between the roof triangles.
            TestFalse(TEXT("A ray along a roof seam cannot reach the tunnel"),
                game.clear({0,-26,eyeHeight(0)},{-24,-25,-1.6f}));
        }
    }
    TestTrue(TEXT("The original district reloads"),controller->InstallDistrict(originalFolder));
    controller->Game.mode=originalMode;
    controller->Game.screen=originalScreen;
    controller->PreferredMapMode=originalPreferredMode;
    controller->SwitchInput();
    return true;
}
#endif
