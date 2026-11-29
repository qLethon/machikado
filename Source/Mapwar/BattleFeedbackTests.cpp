#include "BattleFeedback.h"
#include "MapwarRoom.h"
#include "MatchResult.h"
#include "MenuUI.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"

namespace {
using battlefeedback::Kind;
using battlefeedback::Event;
district::Round apartment() {
    district::Round game;
    game.gridWidth=128;game.nav.assign(128*128,1);game.elev.assign(128*128,0);
    game.mapKind=district::MapKind::Apartment;game.mode=district::Mode::CaptureBattery;
    return game;
}
void stand(district::Runner& runner,district::Point feet) {
    feet.z+=district::eyeHeight(runner.crouch);
    runner.player=feet;
}
int total(const std::vector<Event>& events,Kind kind) {
    int n=0;
    for (const auto& e:events) if (e.kind==kind) n+=e.count;
    return n;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarBattleFeedbackTest,"Mapwar.Gameplay.BattleFeedback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarBattleFeedbackTest::RunTest(const FString&) {
    using namespace district;
    auto game=apartment();
    battlefeedback::Tracker tracker;
    auto poll=[&](const FMatchResult* result=nullptr){return tracker.update(game,0,1,.016f,result);};
    poll(); game.start(0,0);
    TestEqual(TEXT("Fresh match transition sounds once"),total(poll(),Kind::MatchStart),1);
    TestTrue(TEXT("An unchanged frame is silent"),poll().empty());
    auto seats=game.soloPlayers();
    const auto red=BatteryMatch::bases[0],blue=BatteryMatch::bases[1];
    stand(*seats[1],{15,15,0});stand(game,blue);
    game.updateBatteries(.016f,seats);
    const auto selfTake=poll();
    TestTrue(TEXT("Picking up the opposing cell identifies its owner and the local carrier"),selfTake.size()==1 &&
        selfTake.front().kind==Kind::BatteryTake && selfTake.front().team==1 && selfTake.front().actor==0);
    battlefeedback::Tracker joining;
    TestTrue(TEXT("Joining while a cell is already carried does not replay a theft"),joining.update(game,0,9,.016f).empty());
    stand(*seats[1],red);game.updateBatteries(.016f,seats);
    TestEqual(TEXT("Confirmed enemy theft produces the warning"),total(poll(),Kind::BatteryStolen),1);
    std::vector<menu::Glyph> marks;
    menu::Canvas ui{[](menu::Rect,menu::Ink){},[](float,float,float,const char*,menu::Ink){},-1,-1};
    ui.glyph=[&](menu::Rect r,menu::Glyph g,menu::Ink) {
        TestTrue(TEXT("The transient notification stays outside the reticle"),r.y+r.h<300);
        marks.push_back(g);
    };
    battlefeedback::draw(ui,tracker);
    TestTrue(TEXT("Stealing our cell takes priority and has a warning shape without text"),std::count(marks.begin(),marks.end(),menu::Glyph::Warning)==1);
    stand(*seats[1],{20,20,0});
    game.hurt(game,seats[1],maxHealth,seats,Weapon::Rifle,seats[1]->player);
    const auto killed=poll();
    TestTrue(TEXT("A confirmed kill drops the cell and only the killer receives a kill cue"),
        total(killed,Kind::Kill)==1 && total(killed,Kind::BatteryDrop)==1 && total(killed,Kind::Death)==0);
    TestTrue(TEXT("The solo shooter's first kill carries the authoritative life streak"),
        std::any_of(killed.begin(),killed.end(),[](const Event& e){return e.kind==Kind::Kill && e.streak==1;}));
    game.updateBatteries(30.f,seats);
    TestEqual(TEXT("The dropped cell returning home is not a score"),total(poll(),Kind::BatteryReturn),1);
    marks.clear();battlefeedback::draw(ui,tracker);
    TestTrue(TEXT("Recovery immediately replaces the stale theft alarm for that cell"),
        std::count(marks.begin(),marks.end(),menu::Glyph::House)==1 && std::count(marks.begin(),marks.end(),menu::Glyph::Warning)==0);
    stand(game,red);game.updateBatteries(.016f,seats);
    const auto scored=poll();
    TestTrue(TEXT("Delivering a cell is a score without a false return cue"),total(scored,Kind::BatteryScore)==1 && total(scored,Kind::BatteryReturn)==0);
    game.advanceLifeTimers(8.f,seats);
    stand(*seats[1],{15,15,0});game.protection=0;
    game.hurt(*seats[1],&game,maxHealth,seats,Weapon::Rifle,game.player);
    TestEqual(TEXT("A local elimination reports death once"),total(poll(),Kind::Death),1);
    game.advanceLifeTimers(8.f,seats);
    const auto respawned=poll();
    TestTrue(TEXT("The real respawn reports recovery without a pickup cue"),total(respawned,Kind::Respawn)==1 &&
        !total(respawned,Kind::HealthPickup) && !total(respawned,Kind::AmmoPickup));
    game.screen=Screen::Pause;poll();
    stand(game,blue);game.updateBatteries(.016f,seats);
    TestEqual(TEXT("Live team updates sound once while the local menu is open"),total(poll(),Kind::BatteryTake),1);
    game.screen=Screen::Play;TestTrue(TEXT("Resuming does not replay changes from the menu"),poll().empty());
    game.screen=Screen::Result;
    TestTrue(TEXT("Wait for the actual result before picking a winner"),poll().empty());
    FMatchResult result;result.Mode=game.mode;result.LocalSeat=0;result.TeamScore=game.battery.captures;
    auto& row=result.Rows.AddDefaulted_GetRef();row.Team=0;row.Seat=0;result.RankAndReward();
    TestEqual(TEXT("The team with the confirmed leading score wins"),total(poll(&result),Kind::Victory),1);
    TestTrue(TEXT("Rendering the same final score cannot replay the reward"),poll(&result).empty());

    game.start(0,0);
    battlefeedback::Tracker teammateView;
    teammateView.update(game,0,2,0);
    Runner ally;
    seats=game.soloPlayers();seats[2]=&ally;game.battery.teams[2]=0;
    stand(game,{1,1,0});stand(*seats[1],{20,20,0});stand(ally,blue);
    game.updateBatteries(.016f,seats);
    const auto escort=teammateView.update(game,0,2,.016f);
    TestTrue(TEXT("Another teammate taking the cell is identified as an ally"),
        escort.size()==1 && escort.front().kind==Kind::BatteryTake && escort.front().actor==2);
    marks.clear();battlefeedback::draw(ui,teammateView);
    TestTrue(TEXT("The escort cue shows teammates instead of the local cursor"),
        std::count(marks.begin(),marks.end(),menu::Glyph::People)==1);
    stand(ally,{5,5,0});game.dropBattery(2,ally);game.updateBatteries(30.f,seats);
    teammateView.update(game,0,2,.016f);
    stand(*seats[1],red);game.updateBatteries(.016f,seats);
    teammateView.update(game,0,2,.016f);
    stand(*seats[1],blue);game.updateBatteries(.016f,seats);
    const auto against=teammateView.update(game,0,2,.016f);
    TestTrue(TEXT("The other team's real delivery produces one opponent score"),
        total(against,Kind::EnemyScore)==1 && !total(against,Kind::BatteryReturn));

    for (int place:{0,1,2}) {
        auto ffa=apartment();ffa.mode=Mode::FreeForAll;ffa.screen=Screen::Play;
        battlefeedback::Tracker t;t.update(ffa,0,1,0);
        FMatchResult ranked;ranked.LocalSeat=0;ranked.Mode=Mode::FreeForAll;
        ranked.Rows.AddDefaulted(2);ranked.Rows[0].Seat=0;ranked.Rows[1].Seat=1;
        ranked.Rows[0].Kills=place;ranked.Rows[1].Kills=1;ranked.RankAndReward();
        ffa.screen=Screen::Result;
        const Kind expected=place==0 ? Kind::Defeat : place==1 ? Kind::Draw : Kind::Victory;
        TestEqual(TEXT("FFA results agree with the ranked report, including tied first place"),total(t.update(ffa,0,1,0,&ranked),expected),1);
    }

    auto arena=apartment();arena.mapKind=MapKind::Factory;arena.mode=Mode::Sabotage;
    battlefeedback::Tracker rounds;
    int generation=51;
    auto listen=[&](const FMatchResult* result=nullptr){return rounds.update(arena,0,generation,.016f,result);};
    listen();arena.start(0,0);
    TestEqual(TEXT("Sabotage emits the real start of a 120-second match"),total(listen(),Kind::MatchStart),1);
    auto sides=arena.soloPlayers();
    arena.seconds=SabotageMatch::scannerSeconds+.25f;
    arena.updateSabotage(.5f,sides);
    TestTrue(TEXT("The confirmed scanner appearance is announced once"),total(listen(),Kind::ScannerAvailable)==1 && listen().empty());
    arena.player=arena.scannerSpot();arena.player.z+=eyeHeight(0);
    arena.updateSabotage(.01f,sides);
    TestTrue(TEXT("The capturing side's scanner confirmation is announced once"),total(listen(),Kind::ScannerTaken)==1 && listen().empty());
    arena.screen=Screen::Pause;listen();arena.screen=Screen::Play;
    TestTrue(TEXT("Reopening the match with an owned scanner stays quiet"),listen().empty());
    battlefeedback::Tracker resyncedScanner;
    TestTrue(TEXT("A late snapshot with an owned scanner is not a new pickup"),resyncedScanner.update(arena,0,generation,.01f).empty());
    arena.hurt(*sides[1],&arena,maxHealth,sides,Weapon::Rifle,arena.player);
    arena.updateSabotage(.016f,sides);
    auto loss=listen();
    TestTrue(TEXT("A lost round gives death and outcome once without announcing a respawn"),
        total(loss,Kind::RoundLost)==1 && total(loss,Kind::Death)==1 && !total(loss,Kind::Respawn) && listen().empty());
    marks.clear();battlefeedback::draw(ui,rounds);
    TestTrue(TEXT("A personal round defeat uses the local team's sun, rather than the winner's moon"),
        std::count(marks.begin(),marks.end(),menu::Glyph::Sun)==1 && std::count(marks.begin(),marks.end(),menu::Glyph::Moon)==0);
    battlefeedback::Tracker rejoining;
    TestTrue(TEXT("Resynchronising during intermission is silent"),rejoining.update(arena,0,generation,0).empty());
    arena.updateSabotage(SabotageMatch::intermissionSeconds,sides);++generation;
    const auto next=listen();
    TestTrue(TEXT("An advancing network round announces the round start once"),next.size()==1 && total(next,Kind::RoundStart)==1 && listen().empty());
    sides[1]->player=arena.scannerSpot();sides[1]->player.z+=eyeHeight(0);
    arena.seconds=SabotageMatch::scannerSeconds;
    arena.updateSabotage(.01f,sides);
    const auto takenByOpponent=listen();
    TestTrue(TEXT("Immediate enemy capture plays only its confirmed outcome once"),
        takenByOpponent.size()==1 && total(takenByOpponent,Kind::ScannerLost)==1 && listen().empty());
    arena.updateSabotage(SabotageMatch::roundSeconds,sides);
    TestTrue(TEXT("A timed-out round emits its draw once"),total(listen(),Kind::RoundDrawn)==1 && listen().empty());
    marks.clear();battlefeedback::draw(ui,rounds);
    TestTrue(TEXT("A round draw shows the balance mark without a team emblem"),
        std::count(marks.begin(),marks.end(),menu::Glyph::Balanced)==1 &&
        std::count(marks.begin(),marks.end(),menu::Glyph::Sun)==0 && std::count(marks.begin(),marks.end(),menu::Glyph::Moon)==0);
    arena.updateSabotage(SabotageMatch::intermissionSeconds,sides);
    TestEqual(TEXT("Offline round starts work without a transport generation change"),total(listen(),Kind::RoundStart),1);
    arena.hurt(arena,sides[1],maxHealth,sides,Weapon::Rifle,sides[1]->player);
    arena.updateSabotage(.016f,sides);
    TestTrue(TEXT("Closing out a round gives the winning side its point cue once"),
        total(listen(),Kind::RoundWon)==1 && listen().empty());
    arena.sabotage.wins={1,4};sides[1]=nullptr;arena.updateSabotage(.01f,sides);
    FMatchResult forfeit;forfeit.Mode=Mode::Sabotage;forfeit.SabotageWinner=arena.sabotage.winner;
    forfeit.TeamScore=arena.sabotage.wins;forfeit.Rows.AddDefaulted(2);
    forfeit.Rows[0].Seat=0;forfeit.Rows[0].Team=0;forfeit.Rows[1].Seat=1;forfeit.Rows[1].Team=1;forfeit.RankAndReward();
    const auto ending=listen(&forfeit);
    TestTrue(TEXT("Award and final sound follow the authoritative match result on forfeit with no duplicate round result"),
        forfeit.WinningTeam()==0 && forfeit.Local()->Reward.xp==combatReward(0,{},true).xp &&
        ending.size()==1 && total(ending,Kind::Victory)==1 && listen(&forfeit).empty());

    auto supplies=apartment();supplies.start(0,0);
    auto people=supplies.soloPlayers();
    battlefeedback::Tracker supplyTracker;supplyTracker.update(supplies,0,1,0);
    const Point spot{4,4,0};stand(supplies,spot);stand(*people[1],{20,20,0});
    supplies.pickups.emplace(1,Pickup{PickupKind::Health,spot});
    supplies.pickups.emplace(2,Pickup{PickupKind::Ammo,spot});
    supplies.collectPickups(people);
    TestTrue(TEXT("Full supplies stay on the floor without a notification"),supplies.pickups.size()==2 && supplyTracker.update(supplies,0,1,0).empty());
    stand(supplies,blue);supplies.updateBatteries(.016f,people);
    stand(supplies,red);supplies.updateBatteries(.016f,people);stand(supplies,spot);
    supplies.health=200;supplies.ammo[int(Weapon::Rifle)].loaded=0;
    supplies.pickups.emplace(3,Pickup{PickupKind::Health,spot});supplies.collectPickups(people);
    const auto collected=supplyTracker.update(supplies,0,1,0);
    TestTrue(TEXT("Two real health kits and one ammo pack in one update keep their counts"),
        supplies.health==1800 && total(collected,Kind::HealthPickup)==2 && total(collected,Kind::AmmoPickup)==1);
    bool pulseHealth=false,pulseAmmo=false;
    ui.box=[&](menu::Rect r,menu::Ink ink) {
        pulseHealth|=r.x==36 && r.y==631 && r.w>0 && ink==menu::Ink::Mint;
        pulseAmmo|=r.x==798 && r.y==614 && r.w>0 && ink==menu::Ink::Mint;
    };
    marks.clear();battlefeedback::draw(ui,supplyTracker);
    TestTrue(TEXT("The score toast and both supply bars can respond in the same rendered frame"),
        std::count(marks.begin(),marks.end(),menu::Glyph::Trophy)==1 && pulseHealth && pulseAmmo);
    supplies.ammo[int(Weapon::MachineGun)].loaded=1;
    supplies.reload(Weapon::MachineGun);supplies.advanceFireCooldown(10.f);
    TestTrue(TEXT("Reloading is not collecting new ammunition"),supplyTracker.update(supplies,0,1,0).empty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarFeedbackSupplyTest,"Mapwar.Gameplay.BattleFeedbackRoom",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarFeedbackSupplyTest::RunTest(const FString&) {
    using namespace district;
    auto game=apartment();game.start(0,0);
    FMapwarRoom host,guest;
    host.LocalId=0;host.Master=true;host.Stage=ERoomStage::Playing;host.RoundId=7;
    host.Deadline=FPlatformTime::Seconds()+ffaSeconds;
    guest.LocalId=1;guest.Stage=ERoomStage::Lobby;guest.District.Kind=game.mapKind;
    guest.LocalDistrictStatus=ERoomDistrictState::Ready;
    for (int id=0;id<3;++id) {
        game.battery.join(id);stand(host.Runners.Add(id).Sim,{10.f*id,0,0});
    }
    void *read=nullptr,*write=nullptr;
    if (!TestTrue(TEXT("Open room feedback stream"),FPlatformProcess::CreatePipe(read,write))) return false;
    auto snapshot=[&](bool fresh=false){
        host.WritePipe=write;host.Snapshot(game,fresh);host.WritePipe=nullptr;
        TArray<FString> packets;FPlatformProcess::ReadPipe(read).ParseIntoArrayLines(packets);
        return packets;
    };
    auto local=apartment();
    auto deliver=[&](FString packet) {
        if (packet.RemoveFromStart(TEXT("SEND 1 "))) guest.Line(TEXT("DATA 0 ")+packet,local);
    };
    battlefeedback::Tracker client;
    game.pickupCounts[1]={3,4};
    const auto baseline=snapshot(true);
    for (const auto& p:baseline) if (!p.Contains(TEXT("SUPPLY"))) deliver(p);
    TestTrue(TEXT("A newly arrived guest waits for their own baseline"),local.pickupCounts[1][0]<0 &&
        client.update(local,1,7,0).empty());
    for (const auto& p:baseline) if (p.Contains(TEXT("SUPPLY"))) deliver(p);
    TestTrue(TEXT("The first cumulative packet cannot sound historical pickups"),local.pickupCounts[1][0]==3 && client.update(local,1,7,0).empty());
    Participants players{};for (auto& pair:host.Runners) players[pair.Key]=&pair.Value.Sim;
    const auto position=game.dropPosition(*players[1]);players[1]->health=300;
    game.pickups.emplace(1,Pickup{PickupKind::Health,position});game.collectPickups(players);
    const auto changed=snapshot();
    TestTrue(TEXT("Only the actual recipient receives changed cumulative counts"),
        changed.Contains(TEXT("SEND 1 SUPPLY 7 4 4")) && !changed.ContainsByPredicate([](const FString& p){return p.StartsWith(TEXT("SEND 2 SUPPLY"));}));
    for (const auto& p:changed) deliver(p);
    TestEqual(TEXT("One confirmed guest kit produces a single notification"),total(client.update(local,1,7,.016f),Kind::HealthPickup),1);
    for (const auto& p:changed) deliver(p);
    guest.Line(TEXT("DATA 2 SUPPLY 7 55 55"),local);
    guest.Line(TEXT("DATA 0 SUPPLY 6 55 55"),local);
    guest.Line(TEXT("DATA 0 SUPPLY 7 3 44"),local);
    guest.Line(TEXT("DATA 0 SUPPLY 7 4 -1"),local);
    TestTrue(TEXT("Duplicates, wrong sender, wrong round and partially decreasing messages are silent and atomic"),
        local.pickupCounts[1][0]==4 && local.pickupCounts[1][1]==4 && client.update(local,1,7,0).empty());

    std::vector<int> hostStreaks,guestStreaks;
    game.onElimination=[&](const Round&,const Elimination& e){hostStreaks.push_back(e.lifeKills);};
    local.onElimination=[&](const Round&,const Elimination& e){guestStreaks.push_back(e.lifeKills);};
    auto eliminate=[&](int victim,Weapon weapon) {
        game.hurt(*players[1],players[victim],maxHealth,players,weapon,players[victim]->player);
    };
    auto receive=[&](const TArray<FString>& packets){
        for (const auto& p:packets) deliver(p);
        return client.update(local,1,7,.016f);
    };
    eliminate(0,Weapon::Bazooka);eliminate(2,Weapon::Bazooka);
    const auto multi=snapshot();
    const auto kills=receive(multi);
    TestTrue(TEXT("Two eliminations in one guest update keep the host's victim order and individual streaks"),
        kills.size()==2 && kills[0].kind==Kind::Kill && kills[0].actor==0 && kills[0].count==1 && kills[0].streak==1 &&
        kills[1].kind==Kind::Kill && kills[1].actor==2 && kills[1].count==1 && kills[1].streak==2);
    TestTrue(TEXT("Replayed authoritative kill packets cannot award another streak cue"),receive(multi).empty());
    battlefeedback::Tracker late;
    TestTrue(TEXT("A new tracker does not announce kills already in the synchronized feed"),late.update(local,1,7,0).empty());
    eliminate(1,Weapon::Grenade);
    const auto suicide=receive(snapshot());
    TestTrue(TEXT("Self-elimination ends the streak and produces only the death cue"),
        total(suicide,Kind::Kill)==0 && total(suicide,Kind::Death)==1 && players[1]->lifeKills==0);
    game.advanceLifeTimers(float(batteryRespawnSeconds+spawnProtectionSeconds),players);
    receive(snapshot());
    eliminate(0,Weapon::Rifle);
    const auto nextLife=receive(snapshot());
    TestTrue(TEXT("A kill after respawn starts at one on both sides of the connection"),
        nextLife.size()==1 && nextLife.front().kind==Kind::Kill && nextLife.front().streak==1 &&
        hostStreaks==std::vector<int>{1,2,0,1} && guestStreaks==hostStreaks);
    ToyProjectile oldShot{};oldShot.ownerLife=players[1]->respawns-1;
    game.hurt(*players[1],players[2],maxHealth,players,Weapon::Grenade,players[2]->player,&oldShot);
    const auto posthumous=receive(snapshot());
    TestTrue(TEXT("An explosive fired in a previous life confirms the kill without raising the current streak"),
        posthumous.size()==1 && posthumous.front().kind==Kind::Kill && posthumous.front().streak==0 && players[1]->lifeKills==1);
    FPlatformProcess::ClosePipe(read,write);
    return true;
}
#endif
