#include "MapwarGame.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "TextureResource.h"

namespace {
enum class Medal { Battery, Target, Crown };
constexpr float KillSeconds=1.55f;

// Theme 02 Pop Comic Splash Banner (#FF2E93 / #C8FF00 / #00C8FF + thick #14121F outline & hard shadow)
void DrawSticker(UCanvas& canvas,UFont& font,FVector2D origin,float unit,Medal medal,
                 const FString& label,FColor paint,float age,float duration) {
    const float enter=FMath::Clamp(age/.22f,0.f,1.f);
    const float scale=unit*(1.f-.19f*(1.f-enter)+.14f*FMath::Sin(PI*enter));
    origin.Y-=(1.f-enter)*12.f*unit;
    const float alpha=FMath::Clamp((duration-age)/.32f,0.f,1.f);
    auto ink=[alpha](FColor color) { FLinearColor c(color); c.A=alpha; return c; };
    const auto dark=ink(FColor(20,18,31)),cream=ink(FColor(255,253,245)),lime=ink(FColor(200,255,0)),accent=ink(paint);
    TArray<FCanvasUVTri> tris;
    auto tri=[&](FVector2D a,FVector2D b,FVector2D c,FLinearColor color) {
        auto& t=tris.AddDefaulted_GetRef();
        t.V0_Pos=origin+a*scale; t.V1_Pos=origin+b*scale; t.V2_Pos=origin+c*scale;
        t.V0_Color=t.V1_Color=t.V2_Color=color;
    };
    auto quad=[&](FVector2D a,FVector2D b,FVector2D c,FVector2D d,FLinearColor color) {
        tri(a,b,c,color); tri(a,c,d,color);
    };
    auto disc=[&](FVector2D center,double radius,int sides,FLinearColor color) {
        FVector2D last(radius,0);
        for (int i=1;i<=sides;++i) {
            const double angle=2.*PI*i/sides;
            const FVector2D next(radius*FMath::Cos(angle),radius*FMath::Sin(angle));
            tri(center,center+last,center+next,color);
            last=next;
        }
    };
    // Hard offset pop shadow (#14121F)
    quad({-84,-14},{112,-14},{103,24},{-90,24},dark);
    // Thick black outline frame
    quad({-90,-22},{108,-22},{99,19},{-96,19},dark);
    // Vivid splash body (Hot Pink / Cyan / Lime)
    quad({-86,-18},{103,-18},{95,15},{-91,15},accent);
    // Electric lime speed stripe on right end
    quad({83,-18},{95,-18},{88,15},{76,15},lime);
    const FVector2D hub(-80,-2);
    disc(hub,27,12,dark); disc(hub,23,12,lime);
    if (medal==Medal::Battery) {
        tri(hub+FVector2D(5,-15),hub+FVector2D(-11,2),hub+FVector2D(4,2),dark);
        tri(hub+FVector2D(-3,-2),hub+FVector2D(11,-2),hub+FVector2D(-5,15),dark);
    } else if (medal==Medal::Target) {
        disc(hub,15,32,dark); disc(hub,11,32,cream); disc(hub,7,32,accent); disc(hub,3.5,16,dark);
    } else {
        tri({-94,-11},{-90,6},{-79,6},dark); tri({-91,6},{-80,-16},{-69,6},dark);
        tri({-81,6},{-70,6},{-66,-11},dark);
        quad({-90,8},{-70,8},{-71,11},{-89,11},dark);
    }
    if (age<.65f) {
        const float travel=age/.65f;
        for (int i=0;i<10;++i) {
            const float side=i%2 ? 1.f : -1.f;
            const float lane=float(i/2)-2.f;
            const FVector2D p(side*(105.f+travel*(25.f+4.f*i)),lane*(6.f+16.f*travel)+20.f*travel*travel);
            const float angle=i*1.75f+side*travel*3.f;
            const FVector2D a=FVector2D(FMath::Cos(angle),FMath::Sin(angle))*(4.5f-2.f*travel);
            const FVector2D b(-a.Y*.58,a.X*.58);
            auto color=i%2 ? lime : cream; color.A*=1.f-travel;
            quad(p-a,p+b,p+a,p-b,color);
        }
    }
    FCanvasTriangleItem shape(tris,canvas.DefaultTexture->GetResource());
    shape.BlendMode=SE_BLEND_Translucent;
    canvas.DrawItem(shape);
    static const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
    if (noText) return;
    auto face=font.GetLegacySlateFontInfo();
    face.Size=FMath::Max(1,FMath::RoundToInt(17.f*scale));
    const FLinearColor textCol=(paint.R>180 && paint.G>220) || (paint.G>180 && paint.B>220) ? dark : cream;
    FCanvasTextItem title(origin+FVector2D(12,-2)*scale,FText::FromString(label),face,textCol);
    title.bCentreX=title.bCentreY=true;
    if (textCol==cream) title.EnableShadow(dark,FVector2D(FMath::Max(1.f,1.4f*scale),FMath::Max(1.f,1.4f*scale)));
    canvas.DrawItem(title);
}
}

void AMapwarHUD::DrawBattleAwards(const district::Round& game,int local,UFont* font) {
    if (!font) return;
    const float unit=FMath::Min(Canvas->ClipX/1280.f,Canvas->ClipY/720.f);
    const bool result=game.screen==district::Screen::Result;
    const float x=Canvas->ClipX*.5f-(result ? 280.f*unit : 0.f);
    float y=(Canvas->ClipY-720.f*unit)*.5f+(result ? 125.f : 112.f)*unit;
    auto show=[&](Medal medal,const FString& label,FColor color,float age,float duration) {
        DrawSticker(*Canvas,*font,{x,y},unit,medal,label,color,age,duration);
        y+=59.f*unit;
    };
    for (int side=0;side<2;++side) if (game.captureEffect[side]>0) {
        show(Medal::Battery,side==0 ? TEXT("赤チーム  +1") : TEXT("青チーム  +1"),
             side==0 ? FColor(255,46,147) : FColor(0,200,255),
             game.captureEffectDuration-game.captureEffect[side],game.captureEffectDuration);
    }
    const district::Elimination* head=nullptr;
    const district::Elimination* streak=nullptr;
    for (auto it=game.eliminations.rbegin();it!=game.eliminations.rend();++it) {
        if (district::Elimination::duration-it->remaining>=KillSeconds) break;
        if (it->killer!=local || it->victim==local) continue;
        if (!head && it->headshot) head=&*it;
        if (!streak && it->lifeKills>=2) streak=&*it;
    }
    if (head) show(Medal::Target,TEXT("HEADSHOT!!"),FColor(255,46,147),
                   district::Elimination::duration-head->remaining,KillSeconds);
    if (streak) show(Medal::Crown,FString::Printf(TEXT("STREAK x%d!!"),streak->lifeKills),
                     FColor(200,255,0),district::Elimination::duration-streak->remaining,KillSeconds);
}
