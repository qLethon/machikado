#include "District.h"
#include "DistrictCollisionInput.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarCollisionInputTest, "Mapwar.Gameplay.DistrictCollisionInput",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarCollisionInputTest::RunTest(const FString&) {
    using namespace district::collisionInput;
    district::Mesh mesh;
    mesh.batch.resize(13);
    mesh.batch[0].resize(9);
    mesh.batch[0][0].u=mesh.batch[0][3].u=-2.f;
    mesh.batch[9].resize(6); // Building photo sheet before the two road triangles.
    mesh.batch[10].resize(3);
    mesh.batch[12].resize(3);
    TestTrue(TEXT("Legacy contact markers distinguish photographed streets from buildings"),
             firstRoadPhotoBatch(mesh)==10 && firstRoadPhotoBatch(mesh,2)==10);
    TestTrue(TEXT("A map without photographed streets keeps all facade batches"),
             firstRoadPhotoBatch(mesh,0)==mesh.batch.size());
    TestTrue(TEXT("An invalid road count cannot silently remove facade batches"),
             firstRoadPhotoBatch(mesh,5)==mesh.batch.size());

    std::vector<uint8_t> chart(4*4*4);
    auto waterPixel=[](uint8_t* pixel) { pixel[0]=191; pixel[1]=182; pixel[2]=139; pixel[3]=255; };
    waterPixel(&chart[4*(1*4+3)]);
    const std::vector<uint8_t> expected{0,1,0,0};
    TestTrue(TEXT("Water uses the chart cell centre and keeps road pixels open"),
             waterCells(chart.data(),chart.size(),4,4,2)==expected);
    std::vector<uint8_t> selector(1280*720*4);
    waterPixel(&selector[4*((72+146)*1280+(574+438))]);
    TestTrue(TEXT("Older selectors sample the same chart orientation and bounds"),
             waterCells(selector.data(),selector.size(),1280,720,2,true)==expected);
    TestTrue(TEXT("Truncated maps request the fallback"),
             waterCells(chart.data(),1,4,4,2).empty());

    auto& foliage=mesh.batch[7];
    foliage.resize(12);
    foliage[0]={-4,2,1,0,1,0,1,0};
    foliage[1]={4,2,1,.5,1,0,1,0};
    foliage[2]={4,2,11,.5,0,0,1,0};
    foliage[6]={0,-2,1,.5,1,1,0,0};
    foliage[7]={0,6,1,1,1,1,0,0};
    int trunks=0;
    auto trunk=[&](float x,float y,float foot,float top,float radius) {
        ++trunks;
        TestTrue(TEXT("The two canopy cards give one narrow centered trunk"),
                 x==0 && y==2 && foot==1 && top==4 && radius < .11f && radius > .09f);
    };
    forEachTreeTrunk(foliage,trunk);
    foliage[6].u=0; // Unrecognized foliage must not block the canopy quad.
    forEachTreeTrunk(foliage,trunk);
    TestEqual(TEXT("One trunk for a recognized card pair"),trunks,1);
    return true;
}
#endif
