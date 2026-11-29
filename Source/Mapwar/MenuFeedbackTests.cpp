#include "MenuFeedback.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "PinPlaceSearch.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarMenuFeedback,"Mapwar.Gameplay.MenuFeedback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarMenuFeedback::RunTest(const FString&) {
    using namespace menufeedback;
    using A=gameaudio::Effect;
    Tracker tracker;
    Snapshot s;
    auto step=[&](A sound,const TCHAR* description,float dt=.2f) {
        TestEqual(description,int(tracker.update(s,dt)),int(sound));
    };
    step(A::Silent,TEXT("Initial observation does not confirm an action"));
    s.equipment=true;step(A::UiSelect,TEXT("Opening equipment makes a navigation sound"));
    step(A::Silent,TEXT("Resting or hovering cannot repeat the navigation sound"));
    s.draft[int(district::Weapon::Shotgun)]=district::WeaponVariant::Heavy;
    step(A::UiSelect,TEXT("Previewing a different model acknowledges selection"));
    TestTrue(TEXT("Previewing does not display a save notification"),tracker.visible()==Event::None);
    s.equipment=false;step(A::UiBack,TEXT("Discarding a draft is a return, never a save"));
    s.equipment=true;step(A::UiSelect,TEXT("Equipment reopens"));
    tracker.report(Event::Rejected);
    tracker.report(Event::Saved);
    step(A::UiReject,TEXT("A failed operation wins over coincident positive or navigation events"));
    TestTrue(TEXT("A rejected save has a visible error"),tracker.visible()==Event::Rejected);
    step(A::Silent,TEXT("A stationary error does not repeat each frame"));
    tracker.report(Event::Saved);s.equipment=false;
    step(A::UiConfirm,TEXT("A completed save takes precedence over closing the dialog"));
    TestTrue(TEXT("Save feedback remains after the panel has closed"),tracker.visible()==Event::Saved);
    step(A::Silent,TEXT("Notification expiry plays no sound"),3.f);
    TestTrue(TEXT("The notification expires"),tracker.visible()==Event::None);
    tracker.report(Event::Copied);step(A::UiConfirm,TEXT("Repeated explicit clipboard actions acknowledge success"));
    tracker.report(Event::Copied);step(A::UiConfirm,TEXT("The same successful action can be acknowledged again"));
    tracker.report(Event::NotReady);step(A::UiReject,TEXT("Blocked start attempts receive failure feedback"));

    s.settings=true;step(A::UiSelect,TEXT("Open settings"));
    s.dragging=true;s.sensitivity=130;step(A::Silent,TEXT("Dragging the sensitivity slider is quiet"));
    s.sensitivity=155;step(A::Silent,TEXT("Changes within the same drag do not repeat audio"));
    s.dragging=false;step(A::UiConfirm,TEXT("Releasing a changed slider confirms it once"));
    s.hold=true;s.settingsFailed=true;step(A::UiReject,TEXT("A live scope change with a failed write is not confirmed"));
    s.displayFailed=true;++s.displayRevision;step(A::UiReject,TEXT("Display persistence failure has its own negative result"));
    s.displayFailed=false;++s.displayRevision;step(A::UiConfirm,TEXT("The next successfully applied display setting confirms"));
    s.bindings=true;step(A::UiSelect,TEXT("Open key assignments"));
    s.listening=true;step(A::UiSelect,TEXT("Waiting for a new key is a selection"));
    s.listening=false;++s.bindingRevision;s.bindingResult=FMapwarBindings::Feedback::Swapped;
    step(A::UiConfirm,TEXT("Committed swap outranks leaving listening mode"));
    TestTrue(TEXT("The message identifies a key swap"),tracker.visible()==Event::BindSwapped);
    step(A::Silent,TEXT("Unchanged assignment state cannot double-confirm"));
    ++s.bindingRevision;s.bindingResult=FMapwarBindings::Feedback::Failed;step(A::UiReject,TEXT("Invalid key is rejected"));
    ++s.bindingRevision;step(A::UiReject,TEXT("A second actual rejected attempt is reported even with the same error"));

    s.settings=s.bindings=false;step(A::UiBack,TEXT("Dismiss settings"));
    s.stage=ERoomStage::Connecting;step(A::UiSelect,TEXT("Connecting is a pending operation"));
    s.stage=ERoomStage::Lobby;s.seats=1;step(A::Connected,TEXT("Actual lobby entry confirms connection"));
    s.seats=2;step(A::Connected,TEXT("New lobby member is announced"));
    s.roomReady=true;step(A::Ready,TEXT("All district data ready is a single ready signal"));
    step(A::Silent,TEXT("Ready state is quiet on subsequent observations"));
    s.seats=1;step(A::Disconnected,TEXT("A departing lobby member is announced"));
    s.stage=ERoomStage::Offline;step(A::Disconnected,TEXT("Leaving the connected room returns disconnect feedback"));
    s.stage=ERoomStage::Connecting;step(A::UiSelect,TEXT("A later connection attempt starts separately"));
    s.stage=ERoomStage::Offline;s.roomNotice=1;
    step(A::UiReject,TEXT("A failed connection cannot masquerade as a successful join"));

    s.pinOpen=true;step(A::UiSelect,TEXT("Open map"));
    s.pinned=true;s.lat=35.45;s.lon=139.63;step(A::UiSelect,TEXT("A placed pin has feedback"));
    TestTrue(TEXT("Pin confirmation identifies the placed pin"),tracker.visible()==Event::PinSelected);
    s.pinBusy=true;step(A::UiSelect,TEXT("District preparation is pending until loading is verified"));
    s.pinBusy=false;s.pinError=42;step(A::UiReject,TEXT("The end of a failed map job is not readiness"));
    s.pinError=0;s.pinBusy=true;step(A::UiSelect,TEXT("Retrying starts another pending operation"));
    s.pinBusy=false;step(A::UiBack,TEXT("A canceled job never reports map-ready"));
    tracker.report(Event::MapReady);step(A::TaskComplete,TEXT("Verified installation confirms completion"));
    tracker.search(pinmap::EPlaceSearchState::Loading);step(A::UiSelect,TEXT("An asynchronous place search starts"));
    tracker.search(pinmap::EPlaceSearchState::Ready);step(A::SearchFound,TEXT("Actual search results arrive"));
    step(A::Silent,TEXT("Visible results do not repeat"));
    tracker.search(pinmap::EPlaceSearchState::Ready);step(A::SearchFound,TEXT("A second synchronous cached submission still resolves"));
    tracker.search(pinmap::EPlaceSearchState::Empty);step(A::UiReject,TEXT("A search with no matches has its own outcome"));
    TestTrue(TEXT("Empty result is distinguished from a network error"),tracker.visible()==Event::SearchEmpty);
    tracker.search(pinmap::EPlaceSearchState::Failed);step(A::UiReject,TEXT("A failed search is rejected"));
    bool warning=false,caption=false;
    menu::Canvas ui{[](menu::Rect,menu::Ink){},[&](float,float,float,const char* text,menu::Ink){caption=*text!=0;},-1,-1};
    ui.glyph=[&](menu::Rect r,menu::Glyph g,menu::Ink ink) {
        warning=g==menu::Glyph::Warning && ink==menu::Ink::Orange && r.y+r.h<=720;
    };
    tracker.draw(ui);
    TestTrue(TEXT("Error notification has a readable caption and a separate warning symbol"),warning && caption);
    return true;
}
#endif
