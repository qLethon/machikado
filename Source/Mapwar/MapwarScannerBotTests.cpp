#include "DistrictPrepared.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScannerBotRoutes,"Mapwar.Gameplay.ScannerBotRoutes",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FScannerBotRoutes::RunTest(const FString&) {
    using namespace district;
    for (auto kind:{MapKind::NightWorkshop,MapKind::Factory,MapKind::FountainGarden}) {
        const FString name=kind==MapKind::NightWorkshop ? TEXT("NightWorkshop") :
            kind==MapKind::Factory ? TEXT("Factory") : TEXT("FountainGarden");
        const FString folder=FPaths::ProjectContentDir()/TEXT("District")/name;
        TArray<uint8> nav,geometry;
        Mesh mesh;
        Round game;
        if (!TestTrue(name+TEXT(" loads its packaged navigation and geometry"),
            FFileHelper::LoadFileToArray(nav,*(folder/TEXT("district.nav"))) && game.load(nav.GetData(),nav.Num()) &&
            FFileHelper::LoadFileToArray(geometry,*(folder/TEXT("district.mesh"))) && readMesh(geometry.GetData(),geometry.Num(),mesh))) return false;
        PreparedDistrict prepared;
        prepared.build(mesh,game.gridWidth,game.meshFloor,{});
        game.floor=std::move(prepared.floor);
        game.collision=std::move(prepared.collision);
        game.mapKind=kind;
        game.mode=Mode::Sabotage;
        for (int team:{0,1}) {
            const FString side=FString::Printf(TEXT("%s team %d"),*name,team);
            auto start=[&] {
                game.start(0,0);
                game.battery.teams[0]=1-team;
                game.battery.teams[1]=team;
                game.player=game.sabotageSpawn(0);
                game.bots[0].player=game.sabotageSpawn(1);
                game.bots[0].yaw=game.sabotageYaw(team);
            };
            start();
            const auto& bot=game.bots[0];
            const float from=kind==MapKind::NightWorkshop ? bot.player.y : bot.player.x;
            const int crossingFrames=kind==MapKind::FountainGarden ? 900 : 480;
            for (int frame=0;frame<crossingFrames;++frame) game.update(1.f/60,0,0,false);
            const float to=kind==MapKind::NightWorkshop ? bot.player.y : bot.player.x;
            TestTrue(side+TEXT(" exits its gate and crosses midfield while the opponent stays at spawn"),
                from*to<0 && game.sabotage.scanner==SabotageMatch::scannerPending);

            const Point spot=game.scannerSpot();
            for (bool alreadyUpstairs:{false,true}) {
                start();
                game.protection=600;
                game.seconds=60.05f;
                if (alreadyUpstairs) game.bots[0].player={spot.x-2.5f,spot.y,spot.z+eyeHeight(0)};
                const int limit=alreadyUpstairs ? 60 : 1200;
                for (int frame=0;frame<limit && game.sabotage.scanner<0;++frame) game.update(1.f/60,0,0,false);
                const auto feet=bot.player.z-eyeHeight(bot.crouch);
                TestTrue(side+(alreadyUpstairs ? TEXT(" collects directly from the same deck") : TEXT(" walks up the stairs to collect")),
                    game.sabotage.scanner==team && std::abs(feet-spot.z)<.10f);
            }
        }
    }
    return true;
}
#endif
