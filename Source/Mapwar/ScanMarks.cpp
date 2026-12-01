#include "MapwarGame.h"
#include "DistrictOverlay.h"
#include "VisualUI.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"

// Sabotage antenna marks. They are drawn over the world, so walls never hide them:
// the antenna on the floor floats as a badge, and after a team claims it the
// enemies are marked every five seconds, each mark fading out over one second.
namespace {
const FLinearColor Mint(.28f,.85f,.66f), Shade(.008f,.017f,.021f);
FLinearColor TeamColor(int team) { return FLinearColor(team==0 ? FColor(255,113,125) : FColor(99,185,255)); }
FLinearColor Faded(FLinearColor color,float alpha) { color.A*=FMath::Clamp(alpha,0.f,1.f); return color; }

void FillQuad(UCanvas* Canvas,FVector2D A,FVector2D B,FVector2D C,FVector2D D,FLinearColor Color) {
    TArray<FCanvasUVTri> Triangles;
    for (const auto& [P,Q,R]:{std::tuple{A,B,C},std::tuple{A,C,D}}) {
        auto& T=Triangles.AddDefaulted_GetRef();
        T.V0_Pos=P;T.V1_Pos=Q;T.V2_Pos=R;
        T.V0_Color=T.V1_Color=T.V2_Color=Color;
    }
    FCanvasTriangleItem Item(Triangles,Canvas->DefaultTexture->GetResource());
    Item.BlendMode=SE_BLEND_Translucent;
    Canvas->DrawItem(Item);
}
const FVector2D Corners[4]{{0,-1},{1,0},{0,1},{-1,0}};
void DiamondOutline(UCanvas* Canvas,FVector2D Center,float Radius,float Thickness,FLinearColor Color) {
    const float Inner=FMath::Max(0.f,Radius-Thickness*UE_SQRT_2);
    for (int i=0;i<4;++i) {
        const auto& U=Corners[i];
        const auto& V=Corners[(i+1)%4];
        FillQuad(Canvas,Center+U*Radius,Center+V*Radius,Center+V*Inner,Center+U*Inner,Color);
    }
}
void Badge(UCanvas* Canvas,FVector2D Center,float Radius,FLinearColor Color,float Alpha) {
    FillQuad(Canvas,Center+Corners[0]*Radius,Center+Corners[1]*Radius,Center+Corners[2]*Radius,Center+Corners[3]*Radius,
             Faded(FLinearColor(Shade.R,Shade.G,Shade.B,.82f),Alpha));
    DiamondOutline(Canvas,Center,Radius,FMath::Max(2.f,Radius*.13f),Faded(Color,Alpha));
    const float Side=Radius*1.02f;
    visualui::glyph(Canvas,{float(Center.X)-Side*.5f,float(Center.Y)-Side*.52f,Side,Side},menu::Glyph::Antenna,Faded(Color,Alpha),1,0,0);
}
}

void AMapwarHUD::DrawScanMarks(AMapwarController* PC,float Scale) {
    const auto& Game=PC->Game;
    const auto Party=district::overlay::partyMap(Game,PC->Room,Canvas);
    const double Now=GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.;
    if (!Game.scannerShowsEnemies(Party.local)) ScanStartedAt=ScanSince=-1;
    else {
        if (ScanStartedAt<0) ScanStartedAt=Now;
        ScanSince=float(Now-ScanStartedAt);
    }
    const float W=Canvas->ClipX,H=Canvas->ClipY,Margin=34.f*Scale;
    // Off-screen and behind-camera points stay on the screen edge in their direction.
    auto Place=[&](district::Point P,bool& OnScreen) {
        const FVector S=Canvas->Project(FVector(P.x,-P.y,P.z)*100.);
        FVector2D Pixel(S.X,S.Y);
        OnScreen=S.Z>0 && S.X>=0 && S.X<W && S.Y>=0 && S.Y<H;
        if (OnScreen) return Pixel;
        const FVector2D Middle(W*.5,H*.5);
        FVector2D Direction=Pixel-Middle;
        if (S.Z<=0) Direction=-Direction;
        if (Direction.IsNearlyZero()) Direction={0,1};
        const double Reach=FMath::Min((W*.5-Margin)/FMath::Max(1e-3,FMath::Abs(Direction.X)),
                                      (H*.5-Margin)/FMath::Max(1e-3,FMath::Abs(Direction.Y)));
        return Middle+Direction*Reach;
    };
    if (Game.scannerOnFloor()) {
        const auto Spot=Game.scannerSpot();
        bool OnScreen=false;
        const auto Pixel=Place({Spot.x,Spot.y,Spot.z+1.75f+.08f*float(FMath::Sin(Now*2.4))},OnScreen);
        Badge(Canvas,Pixel,(OnScreen ? 21.f : 16.f)*Scale,Mint,1);
    }
    if (ScanSince<0) return;
    const int Enemy=1-Game.sabotage.scanner;
    const FLinearColor Color=TeamColor(Enemy);
    const float Mark=18.f*Scale;
    for (int Id=0;Id<district::maxPlayers;++Id) {
        if (!Party.scannedEnemies[Id]) continue;
        const auto Eye=*Party.scannedEnemies[Id];
        bool OnScreen=false;
        const FVector2D Target=Place({Eye.x,Eye.y,Eye.z+.55f},OnScreen);
        const float Size=OnScreen ? Mark : Mark*.8f;
        if (ScanSince<district::overlay::scanIntro) {
            // A screen-sized diamond closes on each enemy, eased to land on its mark.
            const float T=1-FMath::Pow(1-ScanSince/district::overlay::scanIntro,3.f);
            const FVector2D Center=FMath::Lerp(FVector2D(W*.5,H*.5),Target,double(T));
            const float Radius=FMath::Lerp((W+H)*.5f,Size,T);
            DiamondOutline(Canvas,Center,Radius,FMath::Lerp(7.f,3.f,T)*Scale,Faded(Color,.55f+.45f*T));
            continue;
        }
        const float Alpha=district::overlay::scanMarkAlpha(ScanSince);
        if (Alpha<=0) continue;
        // Each pulse lands slightly large and settles to the mark size.
        const float Age=1-Alpha;
        const float Pop=1+.3f*FMath::Max(0.f,1-Age/.15f);
        Badge(Canvas,Target,Size*Pop,Color,Alpha);
    }
}
