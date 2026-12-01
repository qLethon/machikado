#include "MapwarGame.h"
#include "GameHudVisual.h"
#include "DistrictOverlay.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSabotageScannerVisibility,"Mapwar.Gameplay.SabotageScanner",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FSabotageScannerVisibility::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.mapKind=MapKind::Factory;game.mode=Mode::Sabotage;
    game.gridWidth=60;game.nav.assign(3600,2);game.elev.assign(3600,0);
    game.start(0,0);
    auto players=game.soloPlayers();
    game.seconds=60.25f;
    game.updateSabotage(.125f,players);
    TestFalse(TEXT("The scanner is absent before one minute"),game.scannerOnFloor());
    game.updateSabotage(.125f,players);
    TestTrue(TEXT("The unclaimed scanner appears at exactly 1:00"),game.scannerOnFloor());
    const float eye=eyeHeight(0);
    const auto spot=game.scannerSpot();
    // Place an opaque wall away from the central scanner spot to verify wall-through position markers.
    const Point wallCam{6,0,eye}, behindWall{18,0,0}, openEnemy{10,0,0};
    for (int y=-6;y<=6;++y) game.nav[game.index(12,float(y))]=0;
    const auto inView=[](Point){return true;};
    const auto outOfView=[](Point){return false;};
    TestFalse(TEXT("The test wall blocks direct sight"),game.clear(wallCam,{behindWall.x,behindWall.y,eye}));
    TestTrue(TEXT("An unclaimed scanner does not show a hidden enemy through a wall"),
        overlay::playerMarker(game,0,1,wallCam,behindWall,0,inView)==overlay::PlayerMarker::None);
    game.player={spot.x,spot.y,eye};
    game.updateSabotage(.1f,players);
    TestTrue(TEXT("Walking underneath the high platform cannot claim its scanner"),game.scannerOnFloor());
    game.player={spot.x-1,spot.y,spot.z+eye};game.bots[0].player={spot.x+1,spot.y,spot.z+eye};
    game.updateSabotage(.1f,players);
    TestTrue(TEXT("Equidistant opposing contacts have no seat-order advantage"),game.scannerOnFloor());
    game.player.x=-.5f;
    game.updateSabotage(.1f,players);
    TestTrue(TEXT("Only the closest team receives the scanner"),!game.scannerOnFloor() &&
        game.scannerShowsEnemies(0) && !game.scannerShowsEnemies(1));
    TestTrue(TEXT("The scanner reveals a walled-off enemy as a position marker to the owning team"),
        overlay::playerMarker(game,0,1,wallCam,behindWall,0,inView)==overlay::PlayerMarker::ScannedEnemy &&
        overlay::playerMarker(game,0,1,wallCam,behindWall,1,inView)==overlay::PlayerMarker::ScannedEnemy);
    TestEqual(TEXT("The scanned position marker uses a fixed height independent of crouch posture"),
        overlay::scanMarkerPoint(behindWall).z,behindWall.z+.5f*standingHeight);
    TestTrue(TEXT("A directly visible enemy still uses the normal sight marker"),
        overlay::playerMarker(game,0,1,wallCam,openEnemy,0,inView)==overlay::PlayerMarker::EnemyTriangle);
    TestTrue(TEXT("An off-camera enemy produces no 3D screen scan marker"),
        overlay::playerMarker(game,0,1,wallCam,behindWall,0,outOfView)==overlay::PlayerMarker::None);
    TestTrue(TEXT("The rival team does not see wall-through scan markers"),
        overlay::playerMarker(game,1,0,{18,0,eye},{6,0,0},0,inView)==overlay::PlayerMarker::None);
    game.bots[0].player.x=0;
    game.updateSabotage(.1f,players);
    const auto offscreen=[](Point,float){return false;};
    FMapwarRoom room;
    TestTrue(TEXT("A solo scanner keeps a hidden rival visible to its owner"),
        overlay::partyMap(game,room,offscreen).scannedEnemies[1].has_value());
    room.Stage=ERoomStage::Playing;room.LocalId=0;
    for (int id=0;id<2;++id) {
        auto& state=room.Seats.Add(id);state.Health=maxHealth;state.Position=players[id]->player;
    }
    TestTrue(TEXT("The owner's network map shows off-camera living rivals"),
        overlay::partyMap(game,room,offscreen).scannedEnemies[1].has_value());
    room.LocalId=1;
    TestFalse(TEXT("The opposite team gets no radar contacts"),
        overlay::partyMap(game,room,offscreen).scannedEnemies[0].has_value());
    room.LocalId=0;room.Seats[1].Health=0;
    TestFalse(TEXT("Eliminated seats disappear from radar"),
        overlay::partyMap(game,room,offscreen).scannedEnemies[1].has_value());
    game.bots[0].health=0;game.updateSabotage(.1f,players);
    TestFalse(TEXT("Intermission turns radar off"),game.scannerShowsEnemies(0));
    TestTrue(TEXT("Intermission hides wall-through scan markers"),
        overlay::playerMarker(game,0,1,wallCam,behindWall,0,inView)==overlay::PlayerMarker::None);
    game.updateSabotage(SabotageMatch::intermissionSeconds,players);
    TestTrue(TEXT("Next round starts with a fresh, pending scanner"),
        game.sabotage.scanner==SabotageMatch::scannerPending && !game.scannerOnFloor() && !game.scannerShowsEnemies(0) &&
        overlay::playerMarker(game,0,1,wallCam,behindWall,0,inView)==overlay::PlayerMarker::None);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTeamVisualSignals,"Mapwar.Gameplay.TeamVisualSignals",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FTeamVisualSignals::RunTest(const FString&) {
    using namespace district;
    using menu::Glyph; using menu::Rect;
    struct Mark { Rect rect; Glyph glyph; };
    std::vector<Mark> marks;
    menu::Canvas ui{[](Rect,menu::Ink){},[](float,float,float,const char*,menu::Ink){},-1,-1};
    ui.glyph=[&](Rect r,Glyph g,menu::Ink){ marks.push_back({r,g}); };
    const auto count=[&](Rect r,Glyph glyph) {
        return std::count_if(marks.begin(),marks.end(),[&](const Mark& m) {
            return m.glyph==glyph && r.contains(m.rect.x+m.rect.w/2,m.rect.y+m.rect.h/2);
        });
    };
    Round game;
    game.mode=Mode::CaptureBattery;game.mapKind=MapKind::Apartment;
    game.battery.teams[0]=0;game.battery.teams[1]=0;game.battery.teams[2]=1;
    FMapwarBindings bindings;
    const Rect ours{36,40,282,34},theirs{36,76,282,34},goal{36,117,282,48};
    const auto inspect=[&]() { marks.clear();gamehud::draw(ui,game,bindings,0); };
    inspect();
    TestTrue(TEXT("The home and visiting batteries have distinct emblems and are docked"),
        count(ours,Glyph::Sun)==1 && count(theirs,Glyph::Moon)==1 && count(ours,Glyph::House)==1 && count(theirs,Glyph::House)==1);
    game.battery.cells[1]={BatteryPlace::Carried,0};inspect();
    TestTrue(TEXT("The self carrier returns to their own dock"),count(theirs,Glyph::Pointer)==1 && count(goal,Glyph::House)==1);
    game.battery.cells[1].carrier=1;inspect();
    TestTrue(TEXT("A teammate carrying a battery is escorted"),count(theirs,Glyph::People)==1 && count(goal,Glyph::Shield)==1);
    game.battery.cells[0]={BatteryPlace::Carried,2};inspect();
    TestTrue(TEXT("An opponent holding our battery changes the objective to recovery"),
        count(ours,Glyph::Target)==1 && count(goal,Glyph::Reload)==1 && count(goal,Glyph::Shield)==0);
    game.battery.cells[0]={BatteryPlace::Dropped,-1,{15,6,0}};inspect();
    TestTrue(TEXT("A dropped friendly battery has its own location and recovery cue"),
        count(ours,Glyph::Pin)==1 && count(goal,Glyph::Pin)==1 && count(goal,Glyph::Reload)==1);

    FMapwarRoom room;
    room.Stage=ERoomStage::Playing;room.LocalId=0;
    for (int i=0;i<3;++i) room.Seats.Add(i).Position={10.f*i,5.f*i,0};
    const auto visible=[](Point,float){return true;};
    auto party=overlay::partyMap(game,room,visible);
    TestTrue(TEXT("Only a live teammate is exposed on the global chart"),party.allies[1].has_value() && !party.allies[0] && !party.allies[2]);
    TestFalse(TEXT("An ally outside the existing nameplate view is not newly revealed on the map"),
        overlay::partyMap(game,room,[](Point,float){return false;}).allies[1].has_value());
    marks.clear();
    overlay::minimap(ui,game,false,[](Rect){},[](overlay::Pixel,overlay::Pixel,overlay::Pixel,menu::Ink){},party);
    TestTrue(TEXT("The chart identifies both docks, the dropped cell, the teammate and their carried battery"),
        count(overlay::mapRect,Glyph::House)==2 && count(overlay::mapRect,Glyph::Sun)==1 && count(overlay::mapRect,Glyph::Moon)==1
        && count(overlay::mapRect,Glyph::People)==1 && count(overlay::mapRect,Glyph::Battery)==2);
    room.Seats[1].Health=0;
    TestFalse(TEXT("A defeated teammate is no longer a map contact"),overlay::partyMap(game,room,visible).allies[1].has_value());
    game.mode=Mode::Explore;game.flying=true;marks.clear();gamehud::draw(ui,game,bindings,0);
    TestTrue(TEXT("Flight mode uses wings and separate ascent/descent shapes"),
        count({30,30,105,48},Glyph::Fly)==1 && count({36,570,600,56},Glyph::Upload)==1 && count({36,570,600,56},Glyph::Download)==1);
    marks.clear();gamehud::drawRespawn(ui,game);
    TestTrue(TEXT("The respawn display shows defeat, a timer and return"),count({490,564,300,69},Glyph::Skull)==1
        && count({490,564,300,69},Glyph::Timer)==1 && count({490,564,300,69},Glyph::Retry)==1);
    return true;
}

class FReviewPlayStates final : public IAutomationLatentCommand {
    AMapwarController& pc;
    FAutomationTestBase& test;
    const district::Round original;
    const FString districtFolder;
    const decltype(FMapwarRoom::SeatNames) names;
    const decltype(FMapwarRoom::SeatCharacters) characters;
    const decltype(FMapwarRoom::TeamChoices) choices;
    const decltype(FMapwarRoom::DistrictStates) districtStates;
    const FRoomDistrict originalRoomDistrict;
    const ERoomDistrictState localState;
    int frame=0;
    bool posed=false;
    double next=0;
    FString file;
    void clearRoom() {
        auto& room=pc.Room;
        room.Stage=ERoomStage::Offline;room.LocalId=-1;room.Master=false;
        room.SeatNames=names;room.SeatCharacters=characters;room.TeamChoices=choices;
        room.DistrictStates=districtStates;room.LocalDistrictStatus=localState;
        room.District=originalRoomDistrict;
    }
    void restore() {
        clearRoom();
        if (pc.DistrictFolder!=districtFolder) pc.InstallDistrict(districtFolder);
        pc.Game=original;pc.SwitchInput();pc.UpdatePlayers(0);pc.UpdateCamera();
    }
    bool pose() {
        using namespace district;
        auto& g=pc.Game;auto& room=pc.Room;
        switch (frame) {
        case 0:
            g.screen=Screen::Map;room.Stage=ERoomStage::Connecting;room.LocalId=-1;
            pc.SwitchInput();
            break;
        case 1: {
            room.Stage=ERoomStage::Lobby;room.Master=true;room.LocalId=0;
            g.mode=Mode::CaptureBattery;room.LocalDistrictStatus=ERoomDistrictState::Ready;
            pc.PublishDistrictSelection();
            const ERoomDistrictState states[]={ERoomDistrictState::Ready,ERoomDistrictState::Loading,ERoomDistrictState::Failed,ERoomDistrictState::Mismatch};
            for (int id=0;id<4;++id) {
                room.DistrictStates.Add(id,states[id]);
                room.SeatCharacters[id]=id%int(playable::characters.size());
                room.TeamChoices[id]=id==0 ? ERoomTeam::Auto : id==2 ? ERoomTeam::Red : ERoomTeam::Blue;
            }
            room.SeatNames[1]="Haru";room.SeatNames[2]="Mio";room.SeatNames[3]="Kai";
            // Read the same roster draw as the live HUD, without rendering any name or status text.
            int occupied=0,empty=0,markedLocal=0,ready=0,waiting=0,mismatch=0,failed=0;
            menu::Canvas preview{[](menu::Rect,menu::Ink){},[](float,float,float,const char*,menu::Ink){},-1,-1};
            preview.portrait=[&](menu::Rect,int id){ if (playable::valid(id)) ++occupied; };
            preview.glyph=[&](menu::Rect r,menu::Glyph icon,menu::Ink ink) {
                const float x=r.x+r.w*.5f,y=r.y+r.h*.5f;
                if (!menu::redRoster.contains(x,y) && !menu::blueRoster.contains(x,y)) return;
                if (y<menu::redRoster.y+48) return;
                if (icon==menu::Glyph::Plus) ++empty;
                if (icon==menu::Glyph::Pointer) ++markedLocal;
                if (icon==menu::Glyph::Check && ink==menu::Ink::Mint) ++ready;
                if (icon==menu::Glyph::Waiting) ++waiting;
                if (icon==menu::Glyph::Link) ++mismatch;
                if (icon==menu::Glyph::Close && r.w>15) ++failed;
            };
            gamehud::drawTeamRoster(room,preview);
            test.TestTrue(TEXT("Both teams expose their free seats and four player portraits with one marked local"),
                occupied==4 && empty==2 && markedLocal==1);
            test.TestTrue(TEXT("Ready, loading, failed and incompatible players are individually distinguishable without text"),
                ready==1 && waiting==1 && mismatch==1 && failed==1);
            break;
        }
        case 2:
            clearRoom();g.mode=Mode::Explore;g.start(g.mapStart.x,g.mapStart.y);pc.SwitchInput();
            break;
        case 3:
            g.setFlight(g,true);
            break;
        case 4:
            if (!pc.InstallDistrict(FPaths::ProjectContentDir()/TEXT("District/Primavera"))) return false;
            g.mode=Mode::CaptureBattery;g.start(0,0);g.elapsed=15;
            break;
        case 5:
            g.battery.cells[1]={BatteryPlace::Carried,0};
            break;
        case 6:
            g.battery.cells[0]={BatteryPlace::Dropped,-1,{10,12,0}};
            break;
        case 7:
            g.health=0;g.respawnRemaining=5;g.deathCameraSeat=1;
            break;
        }
        return true;
    }
public:
    FReviewPlayStates(AMapwarController& controller,FAutomationTestBase& checks)
        :pc(controller),test(checks),original(controller.Game),districtFolder(controller.DistrictFolder),
         names(controller.Room.SeatNames),characters(controller.Room.SeatCharacters),choices(controller.Room.TeamChoices),
         districtStates(controller.Room.DistrictStates),originalRoomDistrict(controller.Room.District),
         localState(controller.Room.LocalDistrictStatus) {}
    bool Update() override {
        static const TCHAR* const shots[]={TEXT("Connecting"),TEXT("Teams"),TEXT("Walking"),TEXT("Flight"),
            TEXT("Battery-Docks"),TEXT("Battery-Carry"),TEXT("Battery-Recovery"),TEXT("Respawn")};
        const double now=FPlatformTime::Seconds();
        if (!posed) {
            if (!pose()) {test.AddError(TEXT("Could not load the capture apartment"));restore();return true;}
            posed=true;next=now+.35;return false;
        }
        if (now<next) return false;
        if (file.IsEmpty()) {
            file=FPaths::ScreenShotDir()/FString::Printf(TEXT("PlayStates-%s.png"),shots[frame]);
            FScreenshotRequest::RequestScreenshot(file,true,false);next=now+.1;return false;
        }
        if (FScreenshotRequest::IsScreenshotRequested()) {
            if (now-next<5.) return false;
            test.AddError(TEXT("Play-state screenshot did not finish: ")+file);restore();return true;
        }
        test.TestTrue(file,IFileManager::Get().FileSize(*file)>0);
        if (frame==1) {
            const auto& room=pc.Room;
            test.TestTrue(TEXT("All four roster states persisted through the screenshot"),
                room.DistrictState(0)==ERoomDistrictState::Ready && room.DistrictState(1)==ERoomDistrictState::Loading &&
                room.DistrictState(2)==ERoomDistrictState::Failed && room.DistrictState(3)==ERoomDistrictState::Mismatch);
        }
        file.Reset();posed=false;
        if (++frame<UE_ARRAY_COUNT(shots)) return false;
        restore();return true;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayStatesCapture,"Mapwar.Visual.PlayStates",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FPlayStatesCapture::RunTest(const FString&) {
    for (const auto& world:GEngine->GetWorldContexts()) {
        if (world.WorldType!=EWorldType::Game || !world.World()) continue;
        auto* pc=Cast<AMapwarController>(world.World()->GetFirstPlayerController());
        if (pc && pc->Room.Stage==ERoomStage::Offline && pc->LoadError.IsEmpty()) {
            ADD_LATENT_AUTOMATION_COMMAND(FReviewPlayStates(*pc,*this));
            return true;
        }
    }
    AddError(TEXT("An offline staged game is required for the play HUD captures"));return false;
}
#endif
