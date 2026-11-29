#include "RunnerModel.h"
#include "PlayableCharacters.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"
#include <cmath>

#if WITH_DEV_AUTOMATION_TESTS
namespace {
float Distance(runner::Vec a,runner::Vec b) {
    return FVector(a.x-b.x,a.y-b.y,a.z-b.z).Size();
}
float MainLockWeight(const runner::Model& mesh,const runner::Vertex& v) {
    using Lock=runner::HairLock;
    float weight=0;
    for (int j=0;j<4;++j) {
        const Lock lock=mesh.bones[v.joints[j]].hair;
        if (lock==Lock::BobLeft || lock==Lock::BobRight || lock==Lock::BobBack ||
            lock==Lock::Ponytail || lock==Lock::Long) weight+=v.weights[j];
    }
    return weight;
}
runner::HairPose JumpAt(float fps,float duration) {
    runner::HairDynamics spring;
    runner::HairPose pose{};
    float previous=0;
    for (int i=1;i<=FMath::RoundToInt(fps*duration);++i) {
        const float t=i/fps, height=FMath::Max(0.f,6.2f*t-9.f*t*t);
        spring.advance({0,height-previous,0},0,0,1.f/fps,pose,true,height>.045f);
        previous=height;
    }
    return pose;
}

struct LongHairJump {
    float middleLift=0, tipLift=0, tipSideExcursion=0;
    float middlePeakTime=0, tipPeakTime=0;
    bool tipHungWhileMiddleRose=false, tipTurnedUp=false;
};

bool HasWeightedLongHairChains(const runner::Model& mesh) {
    std::vector<float> maxWeight(mesh.bones.size());
    for (const auto& v:mesh.vertices)
        for (int j=0;j<4;++j)
            maxWeight[v.joints[j]]=FMath::Max(maxWeight[v.joints[j]],v.weights[j]);
    int roots=0,ends=0;
    float tiedRoots=0,looseRoots=0;
    for (size_t i=0;i<mesh.bones.size();++i) {
        const auto& b=mesh.bones[i];
        if (b.hair!=runner::HairLock::Long && b.hair!=runner::HairLock::Wisp) continue;
        if (maxWeight[i]<.01f) return false;
        if (b.section==0) {
            if (b.parent<0 || mesh.bones[b.parent].name!="Head") return false;
            ++roots;
            if (b.name=="Hair.L.01" || b.name=="Hair.R.01") tiedRoots+=b.pivot.y;
            if (b.hair==runner::HairLock::Wisp) looseRoots+=b.pivot.y;
            continue;
        }
        if (b.parent<0) return false;
        const auto& parent=mesh.bones[b.parent];
        if (parent.hair!=b.hair || parent.section+1!=b.section || Distance(b.pivot,parent.pivot)>.055f)
            return false;
        if (b.section==23) ++ends;
    }
    return roots==5 && ends==roots && (looseRoots-tiedRoots)/2>.025f;
}

LongHairJump SampleLongHairJump(const runner::Model& mesh,int fps,float forwardSpeed) {
    // Skin the same narrow bands for every frame in head space. Tracking the drawn
    // hem as well as the middle distinguishes a travelling bend from a rigid swing.
    runner::Model bands;
    bands.bones=mesh.bones;
    bands.articulatedHair=mesh.articulatedHair;
    enum { Middle, Lower, Tip, LeftTip, RightTip, BandCount };
    std::array<int,BandCount> counts{};
    std::vector<int> groups;
    for (const auto& v:mesh.vertices) {
        float central=0,wisp=0;
        for (int j=0;j<4;++j) {
            const auto& joint=mesh.bones[v.joints[j]];
            if (joint.name.compare(0,12,"Hair.Center.")==0) central+=v.weights[j];
            if (joint.hair==runner::HairLock::Wisp) wisp+=v.weights[j];
        }
        const float y=v.position.y;
        int group=-1;
        if (central>.5f) {
            if (FMath::Abs(y-.98f)<.02f) group=Middle;
            else if (FMath::Abs(y-.72f)<.02f) group=Lower;
            else if (y<.60f) group=Tip;
        } else if (wisp>.5f && y<.65f) group=v.position.x<0 ? LeftTip : RightTip;
        if (group<0) continue;
        bands.vertices.push_back(v);
        groups.push_back(group);
        ++counts[group];
    }
    for (auto count:counts) if (!count) return {};
    std::vector<runner::Sample> posed;
    const auto centres=[&](const runner::Pose& p) {
        runner::deform(bands,p,posed);
        std::array<runner::Vec,BandCount> mean{};
        for (size_t i=0;i<posed.size();++i) {
            auto& centre=mean[groups[i]];
            centre.x+=posed[i].position.x;
            centre.y+=posed[i].position.y;
        }
        for (int g=0;g<BandCount;++g) {
            mean[g].x/=counts[g];
            mean[g].y/=counts[g];
        }
        return mean;
    };
    LongHairJump motion;
    runner::HairDynamics dynamics;
    runner::Pose pose;
    const auto rest=centres(pose);
    const float dt=1.f/fps;
    float previousHeight=0;
    for (int f=-fps/2;f<=fps*3/2;++f) {
        const float t=f*dt;
        const float h=FMath::Max(0.f,6.2f*t-9.f*t*t);
        pose.speed=forwardSpeed;
        dynamics.advance({0,h-previousHeight,forwardSpeed*dt},0,0,dt,pose.hair,true,h>.045f);
        previousHeight=h;
        if (f<0) continue;
        const auto now=centres(pose);
        const float midLift=now[Middle].y-rest[Middle].y;
        const float tipLift=now[Tip].y-rest[Tip].y;
        if (midLift>motion.middleLift) { motion.middleLift=midLift; motion.middlePeakTime=t; }
        if (tipLift>motion.tipLift) { motion.tipLift=tipLift; motion.tipPeakTime=t; }
        if (midLift>.07f && now[Tip].y<now[Lower].y-.035f) motion.tipHungWhileMiddleRose=true;
        if (motion.tipHungWhileMiddleRose && now[Tip].y>now[Lower].y+.01f) motion.tipTurnedUp=true;
        for (int g:{Tip,LeftTip,RightTip})
            motion.tipSideExcursion=FMath::Max(motion.tipSideExcursion,FMath::Abs(now[g].x-rest[g].x));
    }
    return motion;
}

// Follow one central strip in the side view. Subtract its resting angles so a rigidly
// rotating section cannot pass the curvature check just because it was modelled curved.
struct HairSlice {
    float restY=0, restZ=0, posedY=0, posedZ=0;
    int count=0;
    void add(runner::Vec rest,runner::Vec posed) {
        restY+=rest.y; restZ+=rest.z; posedY+=posed.y; posedZ+=posed.z; ++count;
    }
    float bendTo(const HairSlice& next) const {
        const float resting=std::atan2(restZ/count-next.restZ/next.count,restY/count-next.restY/next.count);
        const float posed=std::atan2(posedZ/count-next.posedZ/next.count,posedY/count-next.posedY/next.count);
        return posed-resting;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarHairMotion,"Mapwar.Gameplay.HairMotion",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarHairMotion::RunTest(const FString&) {
    runner::Pose jump,turn;
    jump.hair=JumpAt(60,.5f);
    const auto slow=JumpAt(30,.5f),fast=JumpAt(120,.5f);
    TestTrue(TEXT("Hair lifts during descent at 30, 60 and 120 Hz"),slow.back().offset.y>.025f &&
        jump.hair.back().offset.y>.025f && fast.back().offset.y>.025f &&
        FMath::Abs(slow.back().offset.y-fast.back().offset.y)<.008f);
    runner::HairDynamics spring;
    float heading=0;
    for (int i=0;i<4;++i) {
        heading+=.18f;
        spring.advance({},.18f,heading,1.f/60,turn.hair);
    }
    const runner::Pose turning=turn;
    TestTrue(TEXT("Hair lags a stationary turn"),turning.hair.back().turn<-.05f);
    for (int i=0;i<150;++i) spring.advance({},0,heading,1.f/60,turn.hair);
    TestTrue(TEXT("Stationary hair settles and stops requesting mesh updates"),
        !spring.advance({},0,heading,1.f/60,turn.hair) && turn.hair.back().turn==0);
    spring.advance({.08f,0,0},0,0,1.f/60,turn.hair);
    spring.advance({8,0,0},0,0,1.f/60,turn.hair);
    TestTrue(TEXT("A respawn discards old hair momentum"),turn.hair.back().offset.x==0 &&
        !spring.advance({},0,0,1.f/60,turn.hair));
    // A 6.2 m/s jump lands at 0.689 s. Sample the pose just before contact and 0.21 s later.
    runner::Pose descent,landed,settled;
    descent.hair=JumpAt(60,2.f/3.f);
    landed.hair=JumpAt(60,.9f);
    settled.hair=JumpAt(60,4.f);
    const float loft30=JumpAt(30,.9f).back().loft,loft120=JumpAt(120,.9f).back().loft;
    TestTrue(TEXT("Frame rate preserves the lingering lift after landing"),
             loft30>.1f && loft120>.1f && FMath::Abs(loft30-loft120)<.04f);
    for (const auto& character:playable::characters) {
        const FString file=FPaths::Combine(FPaths::ProjectContentDir(),TEXT("District/FPS"),UTF8_TO_TCHAR(character.model));
        TArray<uint8> data;
        runner::Model mesh;
        if (!TestTrue(*file,FFileHelper::LoadFileToArray(data,*file) && mesh.load(data.GetData(),data.Num()) &&
                                mesh.hasHair && mesh.fitStandingHeight(1.55f))) return false;
        const FString id=UTF8_TO_TCHAR(character.id);
        std::vector<runner::Sample> rest,air,rotated,after,still;
        runner::deform(mesh,{},rest);
        runner::deform(mesh,descent,air);
        runner::deform(mesh,turning,rotated);
        {
            FScopedCVar<int32> serial(TEXT("mapwar.ParallelCharacterVertices"),0);
            std::vector<runner::Sample> reference;
            runner::deform(mesh,turning,reference);
            TestTrue(*FString::Printf(TEXT("%s: turning preserves every vertex position and normal"),*id),
                reference.size()==rotated.size() && FMemory::Memcmp(reference.data(),rotated.data(),rotated.size()*sizeof(runner::Sample))==0);
        }
        runner::deform(mesh,landed,after);
        runner::deform(mesh,settled,still);
        float low=MAX_flt,high=-MAX_flt;
        for (size_t i=0;i<rest.size();++i) {
            if (MainLockWeight(mesh,mesh.vertices[i])<=.45f) continue;
            low=FMath::Min(low,rest[i].position.y);
            high=FMath::Max(high,rest[i].position.y);
        }
        if (!TestTrue(*FString::Printf(TEXT("%s: main locks include a free length"),*id),high>low)) return false;
        float lift=0,hairTurn=0,hang=0,fixed=0,residual=0,fringe=0,cheek=0;
        int upperCount=0,upperMoved=0,midCount=0,midMoved=0;
        std::array<float,3> centreSweep{};
        std::array<int,3> centreCount{};
        constexpr std::array<float,6> sliceHeights{1.22f,1.09f,.96f,.83f,.64f,.57f};
        std::array<HairSlice,sliceHeights.size()> slices{};
        for (size_t i=0;i<rest.size();++i) {
            const auto& v=mesh.vertices[i];
            bool hair=false;
            for (int j=0;j<4;++j)
                hair|=v.weights[j]>0 && mesh.bones[v.joints[j]].hair!=runner::HairLock::Fixed;
            const float jumped=Distance(air[i].position,rest[i].position);
            const float turned=Distance(rotated[i].position,rest[i].position);
            residual=FMath::Max(residual,Distance(still[i].position,rest[i].position));
            if (!hair) {
                fixed=FMath::Max(fixed,FMath::Max(jumped,turned));
                continue;
            }
            hairTurn=FMath::Max(hairTurn,turned);
            for (int j=0;j<4;++j) {
                if (v.weights[j]<.15f) continue;
                const auto lock=mesh.bones[v.joints[j]].hair;
                if (lock==runner::HairLock::Fringe) fringe=FMath::Max(fringe,jumped);
                if (lock==runner::HairLock::Cheek) cheek=FMath::Max(cheek,jumped);
            }
            if (MainLockWeight(mesh,v)<=.45f) continue;
            if (id==TEXT("nox") && FMath::Abs(rest[i].position.x)<.035f) {
                for (size_t s=0;s<slices.size();++s)
                    if (FMath::Abs(rest[i].position.y-sliceHeights[s])<.019f)
                        slices[s].add(rest[i].position,air[i].position);
            }
            lift=FMath::Max(lift,air[i].position.y-rest[i].position.y);
            hang=FMath::Max(hang,Distance(after[i].position,rest[i].position));
            const float fraction=(rest[i].position.y-low)/(high-low);
            if (fraction>.55f && fraction<.8f) { ++upperCount; upperMoved+=jumped>.03f; }
            if (fraction>.3f && fraction<=.55f) { ++midCount; midMoved+=jumped>.045f; }
            // Follow the same central strip across the long hair's upper two joints.
            const int band=int((1.f-fraction)*12.f);
            if (id==TEXT("nox") && FMath::Abs(rest[i].position.x)<.035f && (band==1 || band==3 || band==5)) {
                centreSweep[band/2]+=rest[i].position.z-air[i].position.z;
                ++centreCount[band/2];
            }
        }
        const float freeLength=high-low;
        TestTrue(*FString::Printf(TEXT("%s: the silhouette lifts vertically and trails after landing"),*id),
                 lift>(id==TEXT("nox") ? .17f : .22f)*freeLength && hang>.28f*freeLength && residual<.0001f);
        TestTrue(*FString::Printf(TEXT("%s: motion reaches the middle and upper lengths"),*id),
                 upperMoved>upperCount/4 && midMoved>midCount/4);
        if (id==TEXT("nox")) {
            TestTrue(TEXT("All five long locks carry skin weights and the loose side locks start above the tied locks"),
                     HasWeightedLongHairChains(mesh));
            for (const auto& slice:slices)
                if (!TestTrue(TEXT("The central hair has vertices at each sampled height"),slice.count>0)) return false;
            TestTrue(TEXT("The upper and middle lengths bend independently in flight"),
                     FMath::Abs(slices[2].bendTo(slices[3])-slices[0].bendTo(slices[1]))>.14f);
            const auto standing=SampleLongHairJump(mesh,60,0);
            TestTrue(TEXT("A standing jump lifts the middle without spreading the outer tips"),
                     standing.middleLift>.07f && standing.tipSideExcursion<.02f);
            const auto running=SampleLongHairJump(mesh,30,4.7f);
            const auto runningFast=SampleLongHairJump(mesh,120,4.7f);
            for (const auto& motion : {running,runningFast}) {
                TestTrue(TEXT("In a moving jump the middle rises while the hem still hangs, then the tips curl upward"),
                         motion.tipHungWhileMiddleRose && motion.tipTurnedUp);
                TestTrue(TEXT("The tip peaks after the middle of the same lock"),
                         motion.tipPeakTime>motion.middlePeakTime+.025f);
            }
            TestTrue(TEXT("The moving silhouette agrees at 30 and 120 Hz"),
                     FMath::Abs(running.tipLift-runningFast.tipLift)<.06f &&
                     FMath::Abs(running.tipPeakTime-runningFast.tipPeakTime)<.07f);
            const auto sprinting=SampleLongHairJump(mesh,30,8.f);
            TestTrue(TEXT("During a sprint jump the hem turns up and stays below the crown"),
                     sprinting.tipTurnedUp && sprinting.tipLift<.92f);
            if (!TestTrue(TEXT("The central curtain spans all three heights"),centreCount[0] && centreCount[1] && centreCount[2])) return false;
            for (size_t b=0;b<centreSweep.size();++b) centreSweep[b]/=centreCount[b];
            TestTrue(TEXT("The long hair sweeps farther back from top to middle without folding in"),
                     centreSweep[0]+.005f<centreSweep[1] && centreSweep[1]+.005f<centreSweep[2]);
        }
        TestTrue(*FString::Printf(TEXT("%s: the fringe and loose cheek locks move with the head"),*id),
                 fringe>.002f && (id==TEXT("runner") || cheek>.002f));
        TestTrue(*FString::Printf(TEXT("%s: a turn moves hair and leaves the fixed weights in place"),*id),
                 hairTurn>.0008f && fixed<.00001f);
    }
    return true;
}
#endif
