#include "DistrictPrepared.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObservatoryTeamLayout,"Mapwar.Gameplay.ObservatoryTeamLayout",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FObservatoryTeamLayout::RunTest(const FString&) {
    using namespace district;
    const FString folder=FPaths::ProjectContentDir()/TEXT("District/NightWorkshop");
    TArray<uint8> nav,geometry;
    Mesh mesh;
    Round game;
    if (!TestTrue(TEXT("Load the packaged observatory navigation and mesh"),
        FFileHelper::LoadFileToArray(nav,*(folder/TEXT("district.nav"))) && game.load(nav.GetData(),nav.Num()) &&
        FFileHelper::LoadFileToArray(geometry,*(folder/TEXT("district.mesh"))) &&
        readMesh(geometry.GetData(),geometry.Num(),mesh))) return false;
    PreparedDistrict prepared;
    prepared.build(mesh,game.gridWidth,game.meshFloor,{});
    game.collision=std::move(prepared.collision);
    game.floor=std::move(prepared.floor);
    game.mapKind=MapKind::NightWorkshop;
    game.mode=Mode::CaptureBattery;
    game.start(0,0);
    const auto near=[](Point a,Point b) { return std::hypot(a.x-b.x,a.y-b.y)<.01f && std::abs(a.z-b.z)<.01f; };
    std::array<Point,maxPlayers> red{};
    for (int side:{0,1}) {
        game.battery.teams.fill(side);
        const Point base=game.batteryBase(side);
        const int baseCell=game.index(base.x,base.y);
        if (!TestTrue(TEXT("The dock has standing room on an accessible floor cell"),
            baseCell>=0 && game.nav[baseCell]==2 && game.bodyFits(base.x,base.y,base.z,standingHeight))) return false;
        const Point gate=game.sabotageGate(side);
        TestTrue(TEXT("The gate is behind the desk and faces into the room"),
            std::abs(gate.y)>std::abs(base.y) && std::sin(game.sabotageYaw(side))*(base.y-gate.y)>0);
        StreetSearch routes(game.nav,baseCell,-1,game.gridWidth,&game.batteryWalkEdges);
        std::array<Runner,maxPlayers> runners;
        Participants players{};
        for (int id=0;id<maxPlayers;++id) {
            const Point eye=game.batterySpawn(id);
            const int cell=game.index(eye.x,eye.y);
            TestTrue(TEXT("Each battle spawn is connected to its dock and fits a standing capsule"),
                cell>=0 && routes.parent[cell]>=0 && game.bodyFits(eye.x,eye.y,eye.z-eyeHeight(0),standingHeight) &&
                near(eye,game.sabotageSpawn(id)));
            for (int other=0;other<id;++other)
                TestTrue(TEXT("No two seats overlap"),std::hypot(eye.x-runners[other].player.x,eye.y-runners[other].player.y)>2*hitRadius);
            if (side==0) red[id]=eye;
            else TestTrue(TEXT("Corresponding seats match under a half-turn"),near(eye,{-red[id].x,-red[id].y,red[id].z}));
            runners[id].player=eye;
            players[id]=&runners[id];
        }
        // Put a live teammate in the eliminated player's preferred slot.
        const Point vacant=runners[3].player;
        runners[3].player=runners[0].player;
        runners[0].health=0;
        TestTrue(TEXT("Respawn uses the remaining free slot on the player's side"),near(game.batteryRespawn(0,players),vacant));
    }
    for (Mode mode:{Mode::CaptureBattery,Mode::Sabotage}) {
        game.mode=mode;
        game.start(0,0);
        const auto won=[&]{return mode==Mode::CaptureBattery ? game.battery.captures[1]>0 : game.sabotage.wins[1]>0;};
        bool carried=false;
        // The defending player stands at spawn; the CPU must move and score through ordinary gameplay.
        for (int tick=0;tick<60*60 && !won();++tick) {
            game.update(1.f/60,0,0,false);
            carried|=game.battery.cells[0].carrier==1;
        }
        TestTrue(TEXT("The selected team mode stays in the observatory"),game.nightWorkshop() && game.mode==mode);
        if (mode==Mode::CaptureBattery)
            TestTrue(TEXT("The CPU steals a battery and returns it through the room"),carried && won());
        else TestTrue(TEXT("The CPU can reach the opposition and finish an elimination round"),won());
    }
    return true;
}
#endif
