#pragma once

#include "District.h"
#include "Misc/AutomationTest.h"

namespace arena_test {
struct Landing {
    float x,y,z;
    int jumps=0;
};

inline int reach(const district::Round& game,district::Runner& runner,Landing target,FAutomationTestBase& test) {
    const auto heading=std::atan2(target.y-runner.player.y,target.x-runner.player.x);
    runner.yaw=heading;
    if (target.jumps) runner.jump();
    bool boosted=false;
    for (int frame=1;frame<=1200;++frame) {
        if (target.jumps==2 && !boosted && runner.airborne && runner.verticalSpeed<.55f) {
            runner.jump();
            boosted=true;
        }
        const float remaining=(target.x-runner.player.x)*std::cos(heading)+(target.y-runner.player.y)*std::sin(heading);
        const bool forward=remaining>.035f;
        runner.move(game,1.f/120,forward ? 1.f : 0.f,0,true);
        if (!forward && !runner.airborne && std::hypot(target.x-runner.player.x,target.y-runner.player.y)<.16f &&
            FMath::IsNearlyEqual(runner.player.z-district::eyeHeight(0),target.z,.09f) && (target.jumps!=2 || boosted)) return frame;
    }
    test.AddError(FString::Printf(TEXT("Arena landing (%.2f, %.2f, %.2f) after %d jumps; actual feet (%.2f, %.2f, %.2f)"),
        target.x,target.y,target.z,target.jumps,runner.player.x,runner.player.y,runner.player.z-district::eyeHeight(0)));
    return 0;
}
}
