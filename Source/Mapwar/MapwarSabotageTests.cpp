#include "District.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarSabotageRulesTest,"Mapwar.Gameplay.SabotageRules",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarSabotageRulesTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.gridWidth=60;
    game.nav.assign(60*60,2);
    game.elev.assign(60*60,0);
    game.mapKind=MapKind::Factory;
    game.mode=Mode::Sabotage;
    game.start(0,0);
    const auto solo=game.soloPlayers();
    TestTrue(TEXT("The factory starts round one with even sides and mirrored positions"),
        game.sabotage.round==1 && game.seconds==120 && game.soloBotCount()==1 &&
        game.battery.teams[0]==0 && game.battery.teams[1]==1 &&
        game.player.x==-solo[1]->player.x && game.player.y==solo[1]->player.y);
    const auto before=solo[1]->player;
    for (int i=0;i<60;++i) game.update(1.f/60,0,0,false);
    TestTrue(TEXT("The solo opponent participates in the live round"),
        std::hypot(solo[1]->player.x-before.x,solo[1]->player.y-before.y)>.05f);
    game.start(0,0);

    // Four seats exercise a surviving teammate, an unequal timeout and simultaneous eliminations.
    Runner red,blue;
    Participants players{&game,&game.bots[0],&red,&blue};
    game.battery.join(2); game.battery.join(3);
    game.sabotage={};
    game.beginSabotageRound(players);
    TestTrue(TEXT("Teammates start in separate mirrored slots"),red.player.x==-blue.player.x &&
        red.player.y==blue.player.y && red.player.y!=game.player.y);
    Round::Damage damage{};
    damage[1].amount=maxHealth;
    damage[2].amount=maxHealth;
    game.applyDamage(game,damage,players,game.weapon);
    game.updateSabotage(.05f,players);
    game.advanceLifeTimers(10.f,players);
    TestTrue(TEXT("One opponent stays out while teammates live; friendly damage and pickup drops are disabled"),
        game.bots[0].health==0 && red.health==maxHealth && game.sabotage.playing() && game.pickups.empty());
    TestEqual(TEXT("A sidelined player follows a surviving teammate"),game.bots[0].deathCameraSeat,3);
    game.updateSabotage(120.f,players);
    TestTrue(TEXT("Time-out with two red and one blue remaining draws"),
        game.sabotage.winner==SabotageMatch::draw && game.sabotage.wins[0]==0 && game.sabotage.wins[1]==0);
    const auto shots=game.shots;
    game.pulse(game,players);
    TestTrue(TEXT("Intermission suppresses fire"),game.shots==shots);
    game.updateSabotage(SabotageMatch::intermissionSeconds,players);
    TestTrue(TEXT("A fresh round restores lives and keeps match totals"),
        game.sabotage.round==2 && game.sabotage.playing() && game.bots[0].health==maxHealth &&
        game.bots[0].respawns==1 && game.score==1 && game.lastElimination==1);
    for (auto* p:players) if (p) p->health=0;
    game.updateSabotage(.01f,players);
    TestTrue(TEXT("Both sides out together draw"),game.sabotage.winner==SabotageMatch::draw);
    for (int win=1;win<=SabotageMatch::target;++win) {
        game.updateSabotage(SabotageMatch::intermissionSeconds,players);
        players[1]->health=players[3]->health=0;
        game.updateSabotage(.01f,players);
        TestEqual(TEXT("One round point for each team elimination"),game.sabotage.wins[0],win);
        TestTrue(TEXT("The match continues until the fifth win"),(game.screen==Screen::Result)==(win==5));
    }
    game.start(0,0);
    TestTrue(TEXT("A rematch clears the previous result"),game.sabotage.round==1 && game.sabotage.wins[0]==0 && game.screen==Screen::Play);
    auto remaining=game.soloPlayers();
    game.sabotage.wins={0,4};
    game.sabotage.winner=1;
    remaining[1]=nullptr;
    game.updateSabotage(.01f,remaining);
    TestTrue(TEXT("An empty team forfeits even between rounds, preserving the rounds actually won"),
        game.screen==Screen::Result && game.sabotage.winner==0 && game.sabotage.wins[0]==0 && game.sabotage.wins[1]==4);
    TestTrue(TEXT("Free choice stays available outside the dedicated arena"),
        mapMode(MapKind::City,Mode::Sabotage)==Mode::FreeForAll && mapMode(MapKind::Factory,Mode::Explore)==Mode::Explore &&
        mapMode(MapKind::Apartment,Mode::CaptureBattery)==Mode::CaptureBattery);
    return true;
}
#endif
