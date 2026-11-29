#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace {
void CheckApartmentJumps(district::Round& game,FAutomationTestBase& test) {
    constexpr float dt=1.f/60;
    test.TestEqual(TEXT("Eight walk-on pads serve the living room and both bedrooms"),int(game.jumpPads.size()),8);
    game.prepareBatteryRoutes();
    const auto floorRoute=[&](int team,district::Point pad) {
        const auto base=district::BatteryMatch::bases[team];
        const int dest=game.index(pad.x,pad.y);
        district::StreetSearch walk(game.nav,game.index(base.x,base.y),dest,game.gridWidth,&game.batteryWalkEdges);
        return dest>=0 && walk.parent[dest]>=0;
    };
    auto accessiblePad=[&](auto matches) {
        return std::any_of(game.jumpPads.begin(),game.jumpPads.end(),[&](const auto& p){return matches(p) && floorRoute(0,p.center);});
    };
    for (int side:{-1,1}) {
        test.TestTrue(TEXT("The mirrored front pads launch onto opposite ends of the television bezel"),accessiblePad(
            [side](const auto& p){return std::abs(p.center.x-(23.6f+side*20.8f))<.05f &&
                std::abs(p.center.y+62.4f)<.05f && std::abs(p.landing.x-(23.6f+side*14.2f))<.05f &&
                std::abs(p.landing.y+75.4f)<.05f && std::abs(p.landing.z-29.8f)<.05f;}));
    }
    test.TestTrue(TEXT("The red bedroom floor pad reaches the dresser top"),accessiblePad(
        [](const auto& p){return p.center.x<-5 && p.center.y<-26 && std::abs(p.landing.x+17.f)<2 && std::abs(p.landing.z-14.2f)<.1f;}));
    for (float targetY:{20.8f,-31.6f}) {
        const district::JumpPad* approaches[2]{};
        for (const auto& pad:game.jumpPads) if (pad.landing.x>0 && std::abs(pad.landing.y-targetY)<7.f)
            approaches[pad.center.y>targetY]=&pad;
        if (!test.TestTrue(TEXT("Kitchen and sofa each have a south and a north approach"),approaches[0] && approaches[1])) continue;
        auto reach=[](const district::JumpPad& p) { return std::hypot(p.landing.x-p.center.x,p.landing.y-p.center.y); };
        test.TestTrue(TEXT("Both sides have equal launch range, landing height and pad size"),
            std::abs(reach(*approaches[0])-reach(*approaches[1]))<.05f &&
            std::abs(approaches[0]->landing.z-approaches[1]->landing.z)<.02f && approaches[0]->radius==approaches[1]->radius);
        for (int team=0;team<2;++team)
            test.TestTrue(TEXT("The team's room has a floor route to its approach"),floorRoute(team,approaches[team]->center));
    }
    for (const auto& pad:game.jumpPads) {
        district::Runner walker;
        walker.yaw=std::atan2(pad.landing.y-pad.center.y,pad.landing.x-pad.center.x);
        const float approach=pad.radius+.65f;
        walker.player={pad.center.x-approach*std::cos(walker.yaw),pad.center.y-approach*std::sin(walker.yaw),
                       district::eyeHeight(0)};
        bool launched=false;
        for (int frame=0;frame<240;++frame) {
            walker.move(game,dt,launched ? 0 : 1,0,false);
            launched|=walker.airborne;
        }
        test.TestTrue(FString::Printf(TEXT("Walk-on pad at %.1f, %.1f lands and stays on its furniture"),
                      pad.center.x,pad.center.y),launched && !walker.airborne &&
                      std::abs(walker.player.z-district::eyeHeight(0)-pad.landing.z)<.1f &&
                      std::hypot(walker.player.x-pad.landing.x,walker.player.y-pad.landing.y)<.5f);
    }
    struct Prop { const TCHAR* Name; district::Point top; float approach; };
    const Prop props[]{
        {TEXT("Bottle"),{10.f,-53.2f,1.54f},1},
        {TEXT("Tissue box"),{1.6f,-80.6f,1.69f},-1},
        {TEXT("Books"),{-20.4f,-39,1.76f},1},
    };
    const auto original=static_cast<const district::Runner&>(game);
    struct Attempt { district::Weapon weapon; bool twice; };
    const Attempt attempts[]{{district::Weapon::Spade,false},{district::Weapon::Spade,true},{district::Weapon::MachineGun,true}};
    for (const auto& prop:props) for (const auto& attempt:attempts) {
        static_cast<district::Runner&>(game)={};
        game.equip(attempt.weapon);
        game.yaw=prop.approach*district::pi*.5f;
        game.player={prop.top.x,prop.top.y-prop.approach*3.05f,district::eyeHeight(0)};
        bool usedSecond=false;
        for (int frame=0;frame<120;++frame) {
            const bool second=attempt.twice && !usedSecond && game.airborne && game.verticalSpeed<.9f;
            usedSecond|=second;
            const float forward=std::clamp((prop.top.y-game.player.y)*prop.approach/(game.movementSpeed(false,false)*dt),0.f,1.f);
            game.update(dt,forward,0,false,frame==0 || second);
        }
        const bool onTop=!game.airborne && std::abs(game.player.y-prop.top.y)<.12f &&
                         std::abs(game.player.z-district::eyeHeight(0)-prop.top.z)<.05f;
        test.TestEqual(FString::Printf(TEXT("%s from the floor with %s and %d jump presses"),prop.Name,
                       UTF8_TO_TCHAR(game.weaponStats().name),attempt.twice ? 2 : 1),
                       onTop,attempt.twice && attempt.weapon==district::Weapon::Spade);
    }
    static_cast<district::Runner&>(game)=original;
}
}

class FCheckApartment final : public IAutomationLatentCommand {
    AMapwarController* PC;
    FAutomationTestBase* Test;
    FString OriginalFolder;
    district::Mode OriginalMode;
    district::Screen OriginalScreen;
    bool OriginalChase, OriginalHUD;
    int Stage=0;
    double Next=0;
public:
    FCheckApartment(AMapwarController* pc,FAutomationTestBase* test)
        : PC(pc),Test(test),OriginalFolder(pc->DistrictFolder),OriginalMode(pc->Game.mode),OriginalScreen(pc->Game.screen),
          OriginalChase(pc->ChaseView),OriginalHUD(pc->GetHUD() && pc->GetHUD()->bShowHUD) {}

    bool Update() override {
        if (FPlatformTime::Seconds()<Next) return false;
        auto& game=PC->Game;
        if (Stage==0) {
            game.screen=district::Screen::Map;
            PC->LobbyPanel=menu::LobbyPanel::Location;
            PC->LobbyInput(menu::apartmentLocation.x+8,menu::apartmentLocation.y+8,true);
            if (!Test->TestTrue(TEXT("The location picker installs the separate 2LDK"),
                game.mapKind==district::MapKind::Apartment && PC->DistrictChart && game.chartExtent()==125.f)) return true;
            Test->TestTrue(TEXT("Apartment selection uses Explore"),game.mode==district::Mode::Explore);
            FBox2D bounds(ForceInit);
            for (const auto& face:game.floor.faces)
                for (const auto p:{face.a,face.b,face.c}) bounds+=FVector2D(p.x,p.y);
            const auto size=bounds.GetSize();
            Test->TestTrue(TEXT("The full-width balcony extends the traced apartment footprint"),
                FMath::IsNearlyEqual(size.X,118.8,.05) && FMath::IsNearlyEqual(size.Y,220.2,.05));
            game.start(game.mapStart.x,game.mapStart.y);
            Test->TestTrue(TEXT("The normal LDK departure is clear"),game.player.x==4 && game.player.y==-56);
            Test->TestFalse(TEXT("Television stands in the LDK with its back to the balcony"),
                            game.bodyFits(23.6f,-75.1f,19.f,district::standingHeight));
            for (float x : {16.2f,33.f})
                Test->TestTrue(TEXT("Both sofa cushions face the picture"),
                               game.clear({x,-37.8f,20.f},{23.6f,-74.6f,20.f}));
            Test->TestFalse(TEXT("The worktop is against the south wall of the scanned bedroom"),
                            game.bodyFits(20,65,13.8f,district::standingHeight));
            // Cast short sight lines between the glass and the bed at curtain height.
            // They end inside the room, before either ray can touch the frame or plaster.
            Test->TestFalse(TEXT("Curtain crosses the inside face of the north window"),
                            game.clear({36,106,27},{36,112.1f,27}));
            Test->TestFalse(TEXT("Curtain crosses the inside face of the east window"),
                            game.clear({43,104,27},{48.9f,104,27}));
            game.prepareBatteryRoutes();
            // Each pair is adjacent navigation cell centres on opposite sides of a marked wall.
            struct Tunnel { district::Point middle, from, to; };
            for (const Tunnel& tunnel : {Tunnel{{-50.8f,92,0},{-52,92,0},{-50,92,0}},
                                         Tunnel{{-50,5.2f,0},{-50,6,0},{-50,4,0}}}) {
                const auto [x,y,z]=tunnel.middle;
                const float nx=(tunnel.to.x-tunnel.from.x)*.5f, ny=(tunnel.to.y-tunnel.from.y)*.5f;
                const float dx=-ny*district::hitRadius, dy=nx*district::hitRadius;
                Test->TestTrue(TEXT("One standing runner fits between the broken wall edges"),
                               game.bodyFits(x,y,z,district::standingHeight));
                Test->TestTrue(TEXT("Two runners cannot fit abreast inside the tunnel"),
                               !game.bodyFits(x+dx,y+dy,0,district::standingHeight) &&
                               !game.bodyFits(x-dx,y-dy,0,district::standingHeight));
                Test->TestFalse(TEXT("Plaster above the tunnel still blocks the line of sight"),
                    game.clear({x-3*nx,y-3*ny,3.f},{x+3*nx,y+3*ny,3.f}));
                const int nearCell=game.index(tunnel.from.x,tunnel.from.y), farCell=game.index(tunnel.to.x,tunnel.to.y);
                district::StreetSearch route(game.nav,nearCell,farCell,game.gridWidth,&game.batteryWalkEdges);
                Test->TestTrue(TEXT("The navigation edge crosses the tunnel directly"),
                               route.parent[farCell]==nearCell);
            }
            district::Runner walker;
            walker.player={-29,-53,district::eyeHeight(0)};
            // Walk through both balcony doors, the bedroom slider, both walk-in closets,
            // the LDK-to-study door and the entry hall, then through washroom to bath.
            for (const auto metres : {district::Point{-1.72f,-2.65f,0},{-1.72f,-4.84f,0},{.55f,-4.84f,0},
                    {.55f,-4.17f,0},{-.16f,-4.17f,0},{-.16f,-3.45f,0},{-1.55f,-3.45f,0},
                    {-1.55f,-1.78f,0},{-2.53f,-1.78f,0},{-2.50f,-.64f,0},{-2.50f,.93f,0},{-2.50f,-.64f,0},
                    {-2.53f,-1.78f,0},{-1.55f,-1.78f,0},{-1.55f,-3.45f,0},{-.04f,-3.45f,0},
                    {-.04f,-1.04f,0},{.24f,-.40f,0},{.15f,1.70f,0},{-.65f,2.49f,0},
                    {-.65f,3.80f,0},{-.65f,4.85f,0},{-1.89f,4.85f,0},{-1.89f,4.60f,0},
                    {-2.98f,4.60f,0},{-1.89f,4.60f,0},{-1.89f,4.85f,0},{-.65f,4.85f,0},
                    {-.65f,2.49f,0},{-2.98f,2.49f,0},{-2.98f,4.96f,0},{-2.98f,3.40f,0},
                    {-2.22f,3.40f,0},{-2.98f,3.40f,0},{-2.98f,2.49f,0},{-2.46f,2.49f,0},
                    {-2.46f,1.42f,0},{-1.69f,1.42f,0}}) {
                const district::Point dest{metres.x*20,metres.y*20,0};
                const auto distance = [&] { return std::hypot(dest.x-walker.player.x,dest.y-walker.player.y); };
                const int maxFrames=FMath::CeilToInt(60.f*(1.f+distance()/4.f));
                for (int frame=0;frame<maxFrames && distance()>.15f;++frame) {
                    walker.yaw=std::atan2(dest.y-walker.player.y,dest.x-walker.player.x);
                    walker.move(game,1.f/60,1,0,false);
                }
                if (!Test->TestTrue(FString::Printf(TEXT("Can walk to (%.1f, %.1f) from (%.1f, %.1f)"),
                    dest.x,dest.y,walker.player.x,walker.player.y),distance()<.2f)) break;
            }
            CheckApartmentJumps(game,*Test);
            PC->SwitchInput();
            PC->UpdateCamera();
            if (FParse::Param(FCommandLine::Get(),TEXT("MapwarScreenshots"))) {
                if (PC->GetHUD()) PC->GetHUD()->bShowHUD=false;
                ++Stage; Next=FPlatformTime::Seconds()+1.; return false;
            }
        } else {
            struct View {
                const TCHAR* File;
                district::Point Eye, Target;
            };
            static constexpr View views[]{
                {TEXT("Apartment-LDK.png"),{5,-18,35},{23,-72,15}},
                {TEXT("Apartment-SofaView.png"),{24,-39,21},{23.6f,-75.4f,20}},
                {TEXT("Apartment-Kitchen.png"),{3,35,30},{31,19,15}},
                {TEXT("Apartment-Study.png"),{-17,64,31},{41,103,18}},
                {TEXT("Apartment-CornerWindows.png"),{11,77,19},{47,111,29}},
                {TEXT("Apartment-Peripherals.png"),{8,78,26},{24,66,15}},
                {TEXT("Apartment-Bedroom.png"),{-14,-41,32},{-53,-68,10}},
                {TEXT("Apartment-Balcony.png"),{-60,-99,29},{40,-91,20}},
                {TEXT("Apartment-Bath.png"),{-37,33,27},{-12,23,7}},
                {TEXT("Apartment-Wash.png"),{-45,21,30},{-63,28,17}},
                {TEXT("Apartment-Counter.png"),{2,1,26},{-18,-22,16}},
                {TEXT("Apartment-Entry.png"),{-44,51,25},{-59,94,18}},
                {TEXT("Apartment-EntryTunnel.png"),{-55.7f,90.9f,1.45f},{-50.8f,92,1.18f}},
                {TEXT("Apartment-WashTunnel.png"),{-51.5f,10.8f,1.45f},{-50,5.2f,1.18f}},
            };
            const int index=(Stage-1)/2;
            if (index<UE_ARRAY_COUNT(views)) {
                if (Stage%2==1) {
                    PC->ChaseView=false;
                    game.setFlight(game,true);
                    game.player=views[index].Eye;
                    game.face(views[index].Target);
                    PC->UpdateCamera();
                } else {
                    FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/views[index].File,false,false);
                }
                ++Stage;
                Next=FPlatformTime::Seconds()+.8;
                return false;
            }
        }
        PC->ChaseView=OriginalChase;
        if (PC->GetHUD()) PC->GetHUD()->bShowHUD=OriginalHUD;
        Test->TestTrue(TEXT("The original district reloads"),PC->InstallDistrict(OriginalFolder));
        PC->Game.mode=OriginalMode;
        PC->Game.screen=OriginalScreen;
        PC->SwitchInput();
        return true;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarApartmentTest,"Mapwar.Gameplay.Apartment",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarApartmentTest::RunTest(const FString&) {
    for (const auto& context:GEngine->GetWorldContexts()) {
        auto* pc=context.World() ? Cast<AMapwarController>(context.World()->GetFirstPlayerController()) : nullptr;
        if (pc && pc->IsLocalController()) {
            ADD_LATENT_AUTOMATION_COMMAND(FCheckApartment(pc,this));
            return true;
        }
    }
    AddError(TEXT("Missing local game controller")); return false;
}
#endif
