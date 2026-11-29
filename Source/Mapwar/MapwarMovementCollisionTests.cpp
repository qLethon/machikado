#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarMovementCollisionTest, "Mapwar.Gameplay.MovementCollision",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarMovementCollisionTest::RunTest(const FString&) {
    using namespace district;
    Round testMap;
    testMap.elev.assign(grid*grid,0);
    testMap.nav.assign(grid*grid,2);
    Mesh scene;
    scene.batch.resize(materialCount);
    auto addQuad=[&](Point a,Point b,Point c,Point d) {
        for (Point p : {a,b,c,a,c,d}) scene.batch[2].push_back({p.x,p.y,p.z,0,0,0,0,0});
    };
    // Two solid panels separated by a 1 m doorway, and a canopy at crouching height.
    addQuad({0,-3,0},{0,-.5f,0},{0,-.5f,3},{0,-3,3});
    addQuad({0,.5f,0},{0,3,0},{0,3,3},{0,.5f,3});
    addQuad({2,-2,1.25f},{4,-2,1.25f},{4,2,1.25f},{2,2,1.25f});
    std::vector<uint8_t> water(grid*grid,0);
    water[testMap.index(10,10)]=1;
    testMap.collision.build(scene,scene.batch.size(),std::move(water));
    auto walk=[&](const Round& map,float x,float y,float yaw,bool crouch,int steps) {
        Runner runner;
        runner.crouch=crouch ? 1.f : 0.f;
        runner.player={x,y,map.floorZ(x,y)+eyeHeight(runner.crouch)};
        runner.yaw=yaw;
        for (int i=0;i<steps;++i) runner.move(map,.1f,1,0,true,crouch);
        return runner;
    };
    const auto atWall=walk(testMap,-2,2,0,false,8);
    TestTrue(TEXT("A sprint stops at the panel within one body radius"),atWall.player.x<=-hitRadius+.02f && atWall.player.x>-.46f);
    TestTrue(TEXT("The opening between the panels admits the body"),walk(testMap,-2,0,0,false,5).player.x>1.f);
    TestTrue(TEXT("The canopy blocks a standing head"),walk(testMap,1,0,0,false,6).player.x<2.f);
    auto under=walk(testMap,1,0,0,true,9);
    TestTrue(TEXT("The same canopy leaves space for crouched movement"),under.player.x>2.4f && under.player.x<3.8f);
    under.move(testMap,.1f,0,0,false,false);
    TestTrue(TEXT("Trying to stand below the canopy does not push the head through it"),bodyHeight(under.crouch)<=1.26f);
    under.jump();
    for (int i=0;i<12;++i) under.move(testMap,1.f/60,0,0,false,true);
    TestTrue(TEXT("A jump below the canopy cannot pass through its underside"),
             under.player.z-eyeHeight(under.crouch)+bodyHeight(under.crouch)<=1.26f);
    Runner landing;
    landing.player={3,0,2.4f+eyeHeight(0)};
    landing.airborne=true;
    for (int i=0;i<90;++i) landing.move(testMap,1.f/60,0,0,false);
    TestTrue(TEXT("The top of the canopy supports a landing at its rendered height"),
             !landing.airborne && std::abs(landing.player.z-eyeHeight(landing.crouch)-1.25f)<.02f);
    TestFalse(TEXT("Water remains closed"),testMap.free(10,10));
    TestFalse(TEXT("The outer map boundary remains closed"),testMap.free(extent+.1f,0.f));

    for (const auto& context : GEngine->GetWorldContexts()) {
        if (!context.World()) continue;
        auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController());
        if (!pc) continue;
        const auto& loaded=pc->Game;
        if (!TestTrue(TEXT("The installed map has physical contact data"),loaded.collision.active())) return false;
        if (pc->DistrictFolder.IsEmpty() && pc->Pin.atLoadedPin(35.4466,139.6345)) {
            TestEqual(TEXT("Known false wall in Kannai's old navigation mask"),int(loaded.nav[loaded.index(195,47)]),0);
            const auto recovered=walk(loaded,197,47,pi,false,3);
            TestTrue(TEXT("Walk from the street into the previously blocked open cell in Kannai"),
                     recovered.player.x<195.1f && std::abs(recovered.player.y-47.f)<.05f);
        }
        return true;
    }
    AddError(TEXT("Missing active district controller"));
    return false;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarExploreFlightTest, "Mapwar.Gameplay.ExploreFlight",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarExploreFlightTest::RunTest(const FString&) {
    using namespace district;
    Round map;
    map.nav.assign(grid*grid,2);
    map.elev.assign(grid*grid,0);
    Mesh mesh;
    mesh.batch.resize(materialCount);
    auto quad=[&](Point a,Point b,Point c,Point d) {
        for (Point p : {a,b,c,a,c,d}) mesh.batch[2].push_back({p.x,p.y,p.z,0,0,0,0,0});
    };
    quad({0,-4,0},{0,4,0},{0,4,5},{0,-4,5});
    quad({3,-3,5},{12,-3,5},{12,3,5},{3,3,5});
    std::vector<uint8_t> water(grid*grid,0);
    water[map.index(18,0)]=1;
    map.collision.build(mesh,mesh.batch.size(),std::move(water));

    map.start(-3,0);
    map.setFlight(map,true);
    TestFalse(TEXT("Combat rounds reject flight"),map.flying);
    map.mode=Mode::Explore;
    map.start(-3,0);
    map.player={-2.4f,0,eyeHeight(0)};
    map.yaw=0;
    map.setFlight(map,true);
    map.update(.1f,1,0,false);
    const Point beforeWall=map.player;
    map.update(.1f,1,0,false);
    TestTrue(TEXT("An explorer can hover inside a solid wall"),std::abs(map.player.x)<.001f);
    map.setFlight(map,false);
    TestTrue(TEXT("Returning to walk in a wall restores the most recent clear pose"),
        !map.flying && !map.airborne && std::abs(map.player.x-beforeWall.x)<.001f);
    map.update(.1f,1,0,true);
    TestTrue(TEXT("The wall collides again immediately"),map.player.x<=-hitRadius+.002f);
    map.setFlight(map,true);
    map.update(.1f,1,0,true);
    TestTrue(TEXT("Boosted flight crosses the entire wall"),map.player.x>3);
    const float base=map.player.z;
    const float walked=map.distanceWalked;
    for (int i=0;i<4;++i) map.update(.1f,0,0,true,true,false,true);
    const Point high=map.player;
    map.update(.1f,0,0,false);
    TestTrue(TEXT("Holding jump flies through a roof and releasing it hovers without footfalls"),
        high.z>base+15 && map.player.z==high.z && map.player.x==high.x && map.distanceWalked==walked);
    map.update(.1f,0,0,false,false,true);
    TestTrue(TEXT("Holding crouch lowers altitude without ducking"),map.player.z<high.z-1 && map.crouch==0);
    map.setFlight(map,false);
    TestTrue(TEXT("Leaving flight in open air keeps the current position"),map.airborne && map.player.z>high.z-2);
    for (int i=0;i<150;++i) map.update(1.f/60,0,0,false);
    TestTrue(TEXT("Walking physics lands on the first roof below"),!map.airborne && std::abs(map.player.z-eyeHeight(0)-5)<.02f);

    map.setFlight(map,true);
    map.update(.1f,1,0,false);
    const float straight=map.player.x-high.x;
    const Point origin=map.player;
    map.update(.1f,1,1,false,false,false,true);
    const Point diagonal=difference(map.player,origin);
    TestTrue(TEXT("Vertical and diagonal flight share one speed budget"),std::abs(straight-std::sqrt(dot(diagonal,diagonal)))<.001f);
    for (int i=0;i<400;++i) map.update(.1f,1,0,true,false,false,true);
    TestTrue(TEXT("Free flight reaches and stops at the district and network height bounds"),
        std::abs(map.player.x-(extent-hitRadius))<.001f && map.player.z==1000.f);

    // Water exclusions cover the entire column, so switching off above water must recover land.
    map.player={14,0,eyeHeight(0)};
    map.update(.1f,1,0,false);
    const Point riverBank=map.player;
    map.update(.1f,1,0,true);
    TestTrue(TEXT("Flight crosses the blocked water column"),!map.free(map.player.x,map.player.y));
    map.setFlight(map,false);
    TestTrue(TEXT("Leaving flight above water recovers the bank"),std::abs(map.player.x-riverBank.x)<.001f && !map.airborne);
    map.setFlight(map,true);
    map.update(.1f,0,0,true,false,true);
    TestTrue(TEXT("An explorer can pass below terrain"),map.player.z<0);
    const Point undergroundCamera=chaseEye(map,0,viewDirection(0,0));
    TestTrue(TEXT("Chase view stays third person below the terrain"),undergroundCamera.x<map.player.x-2);
    map.setFlight(map,false);
    TestTrue(TEXT("Walking from underground returns to a clear pose above terrain"),map.player.z>=eyeHeight(0) && !map.airborne);
    map.setFlight(map,true);
    map.mode=Mode::FreeForAll;
    map.move(map,.1f,0,0,false,false,true);
    TestFalse(TEXT("Changing to combat clears an existing flight state"),map.flying);
    map.mode=Mode::Explore;
    map.setFlight(map,true);
    map.start(0,0);
    TestFalse(TEXT("Starting another walk resets free flight"),map.flying);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarIndoorWalkTest, "Mapwar.Gameplay.IndoorWalk",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarIndoorWalkTest::RunTest(const FString&) {
    using namespace district;
    Round map;
    map.nav.assign(grid*grid,2);
    map.elev.assign(grid*grid,0.f);
    Mesh mesh;
    const size_t room=materialCount,door=room+1;
    mesh.batch.resize(door+1);
    auto quad=[&](size_t section,Point a,Point b,Point c,Point d) {
        for (const auto& p : {a,b,c,a,c,d}) mesh.batch[section].push_back({p.x,p.y,p.z,0,0,0,0,0});
    };
    auto wall=[&](size_t section,float x,float y0,float y1,float bottom,float top) {
        quad(section,{x,y0,bottom},{x,y1,bottom},{x,y1,top},{x,y0,top});
    };
    auto slab=[&](float x0,float x1,float y0,float y1,float z) {
        quad(room,{x0,y0,z},{x1,y0,z},{x1,y1,z},{x0,y1,z});
    };
    wall(2,0,-3,-.6f,0,4); wall(2,0,.6f,3,0,4);
    wall(door,0,-.6f,.6f,0,2);
    wall(2,0,-.6f,.6f,2,4);
    slab(0,1,-1,1,.10f);
    for (int i=0;i<12;++i) {
        const float x=1+i*.44f,z=.1f+i*.18f;
        wall(room,x,-1,1,z,z+.18f);
        slab(x,x+.44f,-1,1,z+.18f);
    }
    slab(6.28f,10,-3,3,2.26f);
    slab(0,10,-3,3,4.1f);
    wall(room,9,-3,3,2.26f,4.1f);
    // The test also has a low doorway with a sill. Standing cannot step through the lintel.
    wall(room,-3,-5,-3,1.68f,3);
    wall(room,-3,-5,-3,0,.24f);
    slab(-3,-1,-5,-3,.24f);
    std::vector<SurfaceUse> roles(mesh.batch.size(),SurfaceUse::Always);
    roles[room]=SurfaceUse::Indoor;
    roles[door]=SurfaceUse::ClosedDoor;
    map.collision.build(mesh,mesh.batch.size(),{},roles);
    auto walk=[&](Runner& person,float seconds,int hz) {
        for(int frame=0;frame<int(seconds*hz);++frame) person.move(map,1.f/hz,1,0,false);
    };
    auto feet=[](const Runner& r){return r.player.z-eyeHeight(r.crouch);};
    for (int hz : {20,60,120}) {
        Runner walker;
        walker.player={-1,0,eyeHeight(0)};
        map.mode=Mode::FreeForAll;
        walk(walker,.55f,hz);
        TestTrue(TEXT("The exterior door still blocks other modes"),walker.player.x<0);
        map.mode=Mode::Explore;
        walk(walker,3,hz);
        TestTrue(TEXT("Walk through the open door and up measured treads without jumping"),
            walker.player.x>8.f && walker.player.x<=9-hitRadius+.002f && std::abs(feet(walker)-2.26f)<.02f);
        walker.yaw=pi;
        walk(walker,2.5f,hz);
        TestTrue(TEXT("Walk back down and out to street level"),walker.player.x<-.5f && std::abs(feet(walker))<.02f);
        Runner blocked;
        blocked.player={-4,-4,eyeHeight(0)};
        walk(blocked,1,hz);
        TestTrue(TEXT("A low lintel stops a standing body from stepping onto a high threshold"),blocked.player.x<-3);
    }
    Runner belowLanding;
    belowLanding.player={7,0,eyeHeight(0)};
    belowLanding.jump();
    float high=0;
    for (int i=0;i<80;++i) {
        belowLanding.move(map,1.f/60,0,0,false);
        high=std::max(high,feet(belowLanding)+standingHeight);
    }
    TestTrue(TEXT("A jump on the lower floor stops at the upper floor's underside"),high>2.15f && high<2.265f);
    const Point standing{9-hitRadius-.002f,0,2.26f+eyeHeight(0)+.035f};
    TestFalse(TEXT("A bobbing avatar on the upper floor stays grounded while the displayed body interpolates"),
        map.poseAirborne(standing,0,2.45f));
    const Point jumping{standing.x,standing.y,2.41f+eyeHeight(0)};
    TestTrue(TEXT("A jump above the upper floor is airborne even beside a wall"),map.poseAirborne(jumping,0,2.41f));
    TestTrue(TEXT("Outdoor avatars keep their existing ground clearance threshold"),
        map.poseAirborne({-15,0,eyeHeight(0)},0,.05f));
    map.elev.assign(grid*grid,3.f);
    TestTrue(TEXT("An enclosed floor below street elevation supports the player at the measured level"),
        std::abs(map.floorZ(.5f,0,.10f)-.10f)<.002f);
    TestTrue(TEXT("The street outside the measured room keeps its surveyed elevation"),
        std::abs(map.floorZ(-12,0,.10f)-3.f)<.002f);
    return true;
}
#endif
