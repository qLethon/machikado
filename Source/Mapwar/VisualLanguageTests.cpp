#include "MenuUI.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNonverbalMenus,"Mapwar.Gameplay.NonverbalMenus",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FNonverbalMenus::RunTest(const FString&) {
    using menu::Glyph;
    using menu::Rect;
    using district::Mode;
    struct Mark { Rect rect; Glyph glyph; };
    std::vector<Mark> drawn;
    menu::Canvas ui{
        [](Rect,menu::Ink){},
        [](float,float,float,const char*,menu::Ink){},
        -1,-1,[](Rect,int,menu::Ink){},
        [&](Rect r,Glyph g,menu::Ink){drawn.push_back({r,g});},
        [](Rect,int,int){}
    };
    // Each mark must sit on the control that receives the click, including at its edges.
    const auto inside=[](Rect control,Rect art) {
        return art.w>0 && art.h>0 && control.contains(art.x,art.y)
            && art.x+art.w<=control.x+control.w && art.y+art.h<=control.y+control.h;
    };
    const auto countMarks=[&](Rect control,Glyph glyph) {
        return std::count_if(drawn.begin(),drawn.end(),[&](const Mark& mark) {
            return mark.glyph==glyph && inside(control,mark.rect);
        });
    };
    const auto visible=[&](Rect control,Glyph glyph) { return countMarks(control,glyph)>0; };
    ui.startMenu("","","");
    TestTrue(TEXT("Solo, host and join have distinct symbols inside their entry cards"),
        visible(menu::soloEntry,Glyph::Solo) && visible(menu::hostEntry,Glyph::Host) && visible(menu::joinEntry,Glyph::Join));
    TestTrue(TEXT("Equipment and exit can be located from the title"),
        visible(menu::equipmentStart,Glyph::Equipment) && visible(menu::quitStart,Glyph::Exit));

    const auto lobby=[&](bool solo,bool host,Mode mode,bool ready,bool retry) {
        drawn.clear();
        ui.lobby(solo,host,mode,10,0,"",2,"",ready,retry);
    };
    lobby(true,false,Mode::FreeForAll,true,false);
    TestTrue(TEXT("Solo preparation places rule, character, map and equipment symbols on their buttons"),
        visible(menu::standardLobby.rules,Glyph::Target) && visible(menu::standardLobby.character,Glyph::Person)
        && visible(menu::standardLobby.location,Glyph::Pin) && visible(menu::equipmentLobby,Glyph::Equipment));
    TestTrue(TEXT("Ready solo preparation offers a start arrow"),visible(menu::start,Glyph::Play));
    lobby(false,true,Mode::CaptureBattery,false,false);
    TestTrue(TEXT("The team lobby retains its own character, map and equipment targets"),
        visible(menu::teamLobby.character,Glyph::Person) && visible(menu::teamLobby.location,Glyph::Pin)
        && visible(menu::equipmentTeam,Glyph::Equipment));
    TestTrue(TEXT("A host waiting for city data sees a wait symbol in place of the start arrow"),
        visible(menu::start,Glyph::Waiting) && !visible(menu::start,Glyph::Play));
    lobby(false,false,Mode::FreeForAll,false,true);
    TestTrue(TEXT("A guest can distinguish retry from launching a match"),
        visible(menu::start,Glyph::Retry) && !visible(menu::start,Glyph::Play));
    lobby(false,false,Mode::FreeForAll,true,false);
    TestTrue(TEXT("A ready guest can distinguish waiting for the host from a local start button"),
        visible(menu::start,Glyph::Waiting) && !visible(menu::start,Glyph::Play));

    drawn.clear();
    ui.rules(district::MapKind::City,Mode::FreeForAll,10);
    for (const auto& [mode,glyph]:{std::pair{Mode::FreeForAll,Glyph::Target},
            std::pair{Mode::Explore,Glyph::Walk},std::pair{Mode::CaptureBattery,Glyph::Battery},
            std::pair{Mode::Sabotage,Glyph::Trophy}}) {
        const Rect r=menu::modeButton(mode);
        auto selected=mode==Mode::Explore ? Mode::FreeForAll : Mode::Explore;
        const auto label=FString::Printf(TEXT("The visual button selects mode %d"),int(mode));
        TestTrue(label,visible(r,glyph) && menu::chooseMode(selected,r.x+r.w*.5f,r.y+r.h*.5f,true,false,false)
            && selected==mode);
    }
    TestTrue(TEXT("Apply and cancel use different forms in the rules panel"),
        visible(menu::applyRules,Glyph::Check) && visible(menu::closePanel,Glyph::Back));
    for (int index=0;index<int(district::killLimits.size());++index) {
        int limit=0;
        const Rect r=menu::killButton(index);
        TestTrue(FString::Printf(TEXT("Deathmatch target %d is identifiable without numerals"),district::killLimits[index]),
            countMarks(r,Glyph::Target)==index+1 && menu::chooseKillLimit(limit,r.x+r.w*.5f,r.y+r.h*.5f,true,{})
            && limit==district::killLimits[index]);
    }
    drawn.clear();
    ui.rules(district::MapKind::City,Mode::Explore,10);
    TestTrue(TEXT("The selected mode has its own check even when color and text are ignored"),
        visible(menu::modeButton(Mode::Explore),Glyph::Check)
        && !visible(menu::modeButton(Mode::FreeForAll),Glyph::Check)
        && !visible(menu::modeButton(Mode::CaptureBattery),Glyph::Check));
    drawn.clear();
    ui.location(district::MapKind::City,true);
    TestTrue(TEXT("A location can be chosen by its world or landmark from the city"),
        visible(menu::worldMap,Glyph::Globe) && visible(menu::workshopLocation,Glyph::Telescope)
        && visible(menu::scanLocation,Glyph::Room) && visible(menu::expoLocation,Glyph::Expo)
        && visible(menu::apartmentLocation,Glyph::House) && visible(menu::factoryLocation,Glyph::Building)
        && visible(menu::gardenLocation,Glyph::Fountain)
        && visible(menu::closeLocation,Glyph::Back));
    drawn.clear();
    ui.location(district::MapKind::NightWorkshop,true);
    TestTrue(TEXT("On the workshop map its button represents returning to the city"),
        visible(menu::workshopLocation,Glyph::City) && !visible(menu::workshopLocation,Glyph::Telescope));

    for (int selected=0;selected<int(playable::characters.size());++selected) {
        drawn.clear();
        std::array<bool,playable::characters.size()> portraits{};
        ui.characters(selected,[&](Rect r,int id) {
            if (playable::valid(id)) portraits[id]=inside(menu::characterCard(id),r);
        });
        bool selectionCorrect=true;
        for (int id=0;id<int(portraits.size());++id)
            selectionCorrect&=portraits[id] && visible(menu::characterCard(id),Glyph::Check)==(id==selected);
        TestTrue(FString::Printf(TEXT("Only selected portrait %d carries the selection mark"),selected),selectionCorrect);
    }
    drawn.clear();
    district::Round game;
    game.mode=Mode::FreeForAll;
    ui.solo(game);
    TestTrue(TEXT("Pause distinguishes resume, return to lobby and close application"),
        visible(menu::primary,Glyph::Play) && visible(menu::secondary,Glyph::Back) && visible(menu::quitRound,Glyph::Exit));
    return true;
}
#endif
