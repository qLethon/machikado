#include "District.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarHazardTest, "Mapwar.Gameplay.HazardFloor",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

// A tabletop stage: the 20 x 20 m top stands 9 m above a room floor that is a
// hazard. Touching the floor eliminates at once and returns the body to the top.
bool FMapwarHazardTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.mode=Mode::FreeForAll;
    game.screen=Screen::Play;
    game.elev.assign(grid*grid,0);
    game.nav.assign(grid*grid,0);
    for (int cell=0;cell<grid*grid;++cell) {
        const Point p=game.cellCenter(cell);
        if (std::abs(p.x)<10 && std::abs(p.y)<10) { game.nav[cell]=2; game.elev[cell]=9; }
    }
    game.hazards.push_back({{-60,-60,-2},{60,60,.3f}});
    game.prepareArena({0,0,0});
    auto& bot=game.bots[0];
    bot.player={1,1,9+eyeHeight(0)};
    game.bots[1].player={-1,-1,9+eyeHeight(0)};
    const auto players=game.soloPlayers();

    game.player={30,0,eyeHeight(0)};  // Standing on the room floor beside the table.
    game.protection=spawnProtectionSeconds;
    game.score=3;
    game.touchHazards(players);
    TestEqual(TEXT("Touching the floor counts one elimination, spawn protection included"),game.respawns,1);
    TestEqual(TEXT("The body returns at full health"),game.health,maxHealth);
    TestEqual(TEXT("A fall costs no points"),game.score,3);
    TestTrue(TEXT("The body returns to the tabletop, clear of the floor"),
             game.player.z-eyeHeight(game.crouch)>8.9f && !Round::touchesHazard(game,game.hazards[0]));
    TestEqual(TEXT("The bot on the tabletop is untouched"),bot.respawns,0);
    if (TestEqual(TEXT("One elimination is recorded"),int(game.eliminations.size()),1)) {
        const auto& fall=game.eliminations.back();
        TestTrue(TEXT("The feed records a fall by the same body, not a weapon kill"),
                 fall.hazard && fall.killer==0 && fall.victim==0);
    }
    TestEqual(TEXT("The bot earns nothing from the fall"),bot.score,0);

    game.touchHazards(players);
    TestEqual(TEXT("Standing on the tabletop afterwards does not eliminate again"),game.respawns,1);

    Runner falling;
    falling.player={30,0,.29f+eyeHeight(0)};
    TestTrue(TEXT("Feet within the hazard's top touch it"),Round::touchesHazard(falling,game.hazards[0]));
    falling.player.z=.31f+eyeHeight(0);
    TestFalse(TEXT("Feet just above it do not"),Round::touchesHazard(falling,game.hazards[0]));
    falling.player={60+hitRadius+.01f,0,eyeHeight(0)};
    TestFalse(TEXT("A body beyond the box's side, wider than its radius, does not touch it"),
              Round::touchesHazard(falling,game.hazards[0]));
    return true;
}
#endif
