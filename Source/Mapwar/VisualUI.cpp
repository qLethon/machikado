#include "VisualUI.h"
#include "ToyArmory.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RHIUtilities.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

namespace visualui {
namespace {
struct Pen {
    UCanvas* canvas;
    FVector2D origin;
    float size;
    FLinearColor color;
    FVector2D p(float x,float y) const { return origin+FVector2D(x,y)*size; }
    void line(float x,float y,float xx,float yy,float width=.055f) const {
        FCanvasLineItem item(p(x,y),p(xx,yy));item.SetColor(color);item.LineThickness=FMath::Max(1.f,width*size);
        item.BlendMode=SE_BLEND_Translucent; // faded glyphs keep their alpha
        canvas->DrawItem(item);
    }
    void fill(std::initializer_list<FVector2D> points) const {
        TArray<FVector2D> vertices(points);
        TArray<FCanvasUVTri> triangles;
        for (int i=1;i+1<vertices.Num();++i) {
            auto& t=triangles.AddDefaulted_GetRef();
            t.V0_Pos=p(vertices[0].X,vertices[0].Y);t.V1_Pos=p(vertices[i].X,vertices[i].Y);t.V2_Pos=p(vertices[i+1].X,vertices[i+1].Y);
            t.V0_Color=t.V1_Color=t.V2_Color=color;
        }
        FCanvasTriangleItem item(triangles,canvas->DefaultTexture->GetResource());item.BlendMode=SE_BLEND_Translucent;
        canvas->DrawItem(item);
    }
    void arc(float x,float y,float r,float start,float sweep,float width=.055f) const {
        const int steps=FMath::Max(1,FMath::CeilToInt(FMath::Abs(sweep)/10));
        for (int i=0;i<steps;++i) {
            const float a=FMath::DegreesToRadians(start+sweep*i/steps),b=FMath::DegreesToRadians(start+sweep*(i+1)/steps);
            line(x+std::cos(a)*r,y+std::sin(a)*r,x+std::cos(b)*r,y+std::sin(b)*r,width);
        }
    }
    void circle(float x,float y,float r,float width=.055f) const { arc(x,y,r,0,360,width); }
    void dot(float x,float y,float r) const {
        for (int i=0;i<24;++i) {
            const float a=i*PI/12,b=(i+1)*PI/12;
            fill({{x,y},{x+std::cos(a)*r,y+std::sin(a)*r},{x+std::cos(b)*r,y+std::sin(b)*r}});
        }
    }
    void rect(float x,float y,float w,float h,float width=.055f) const {
        line(x,y,x+w,y,width);line(x+w,y,x+w,y+h,width);line(x+w,y+h,x,y+h,width);line(x,y+h,x,y,width);
    }
    void arrow(float x,float y,float xx,float yy) const {
        line(x,y,xx,yy);
        const FVector2D v=(FVector2D(xx,yy)-FVector2D(x,y)).GetSafeNormal(),s(-v.Y,v.X);
        const FVector2D tip(xx,yy),base=tip-v*.18f;
        fill({tip,base+s*.13f,base-s*.13f});
    }
    void person(float x,float y,float scale=1) const {
        circle(x,y,.13f*scale,.055f*scale);
        arc(x,y+.40f*scale,.25f*scale,185,170,.075f*scale);
        line(x-.25f*scale,y+.40f*scale,x+.25f*scale,y+.40f*scale,.075f*scale);
    }
};

struct PortraitTriangle { FCanvasUVTri triangle; float depth; };
struct Portrait { TArray<FCanvasUVTri> triangles; FVector2D minimum,maximum; };
const Portrait& portrait(int slot,int variant) {
    const auto weapon=static_cast<district::Weapon>(slot);
    auto model=static_cast<district::WeaponVariant>(variant);
    if (!district::weaponVariantAvailable(weapon,model)) model=district::WeaponVariant::Starter;
    const auto type=int(model);
    static std::array<std::array<Portrait,4>,district::weapons.size()> cache;
    static std::array<std::array<bool,4>,district::weapons.size()> ready{};
    auto& out=cache[slot][type];
    if (ready[slot][type]) return out;
    ready[slot][type]=true;
    TArray<PortraitTriangle> faces;
    out.minimum=FVector2D(1.e9,1.e9);out.maximum=FVector2D(-1.e9,-1.e9);
    // Keep the authored mesh, full UV atlas and surfaces. Only its UI camera is projected.
    const FVector right(.94,-.34,0),up(.09,.25,.96),towards(-.326,-.903,.266);
    const FVector light=FVector(-.2,-.6,1).GetSafeNormal();
    auto part=[&](const toyarmory::Part& mesh) {
        for (int i=0;i+2<mesh.indices.Num();i+=3) {
            PortraitTriangle face{};
            FVector2D* positions[]={&face.triangle.V0_Pos,&face.triangle.V1_Pos,&face.triangle.V2_Pos};
            FVector2D* uv[]={&face.triangle.V0_UV,&face.triangle.V1_UV,&face.triangle.V2_UV};
            FLinearColor* colors[]={&face.triangle.V0_Color,&face.triangle.V1_Color,&face.triangle.V2_Color};
            for (int j=0;j<3;++j) {
                const int index=mesh.indices[i+j];
                const FVector v=mesh.positions[index];
                *positions[j]={FVector::DotProduct(v,right),-FVector::DotProduct(v,up)};
                *uv[j]=mesh.uv[index];
                const float shade=.60f+.40f*FMath::Max(0.,FVector::DotProduct(mesh.normals[index],light));
                *colors[j]=FLinearColor(shade,shade,shade,1);
                face.depth+=FVector::DotProduct(v,towards)/3;
                out.minimum.X=FMath::Min(out.minimum.X,positions[j]->X);out.minimum.Y=FMath::Min(out.minimum.Y,positions[j]->Y);
                out.maximum.X=FMath::Max(out.maximum.X,positions[j]->X);out.maximum.Y=FMath::Max(out.maximum.Y,positions[j]->Y);
            }
            faces.Add(face);
        }
    };
    const auto& prop=toyarmory::get(weapon,model);
    part(prop.body);part(prop.rotor);
    faces.Sort([](const PortraitTriangle& a,const PortraitTriangle& b){return a.depth<b.depth;});
    for (const auto& face:faces) out.triangles.Add(face.triangle);
    return out;
}
const FVector2D& familySize(int slot) {
    static std::array<FVector2D,district::weapons.size()> bounds;
    static std::array<bool,district::weapons.size()> ready{};
    if (!ready[slot]) {
        const auto weapon=static_cast<district::Weapon>(slot);
        for (int type=0;type<4;++type) {
            if (!district::weaponVariantAvailable(weapon,static_cast<district::WeaponVariant>(type))) continue;
            const auto& art=portrait(slot,type);
            const auto extent=art.maximum-art.minimum;
            bounds[slot].X=FMath::Max(bounds[slot].X,extent.X);
            bounds[slot].Y=FMath::Max(bounds[slot].Y,extent.Y);
        }
        ready[slot]=true;
    }
    return bounds[slot];
}

using PortraitTargets=TMap<FIntPoint,TStrongObjectPtr<UTextureRenderTarget2D>>;
bool drawPortraitMesh(FCanvas& canvas,int slot,int type,FVector2D origin,FVector2D size,ESimpleElementBlendMode blend) {
    const auto& art=portrait(slot,type);
    static TStrongObjectPtr<UTexture2D> enamel(toyarmory::enamel());
    if (art.triangles.IsEmpty() || !enamel.IsValid() || !enamel->GetResource()) return false;
    const auto bounds=familySize(slot);
    const double fit=FMath::Min(size.X*.90/FMath::Max(1.,bounds.X),size.Y*.82/FMath::Max(1.,bounds.Y));
    const FVector2D center=(art.minimum+art.maximum)*.5;
    FCanvasTriangleItem mesh(art.triangles,enamel->GetResource());
    for (auto& t:mesh.TriangleList) {
        t.V0_Pos=origin+(t.V0_Pos-center)*fit;
        t.V1_Pos=origin+(t.V1_Pos-center)*fit;
        t.V2_Pos=origin+(t.V2_Pos-center)*fit;
    }
    mesh.BlendMode=blend;
    canvas.DrawItem(mesh);
    return true;
}

UTextureRenderTarget2D* renderedPortrait(FCanvas& screen,int slot,int variant,FIntPoint pixels,float scale) {
    static std::array<std::array<PortraitTargets,4>,district::weapons.size()> targets;
    static float lastScale=0;
    if (scale!=lastScale) {
        // Release old viewport sizes on resize. Submitted draws and releases share the render queue.
        for (auto& family:targets) for (auto& sizes:family) {
            for (auto& entry:sizes) entry.Value->ReleaseResource();
            sizes.Reset();
        }
        lastScale=scale;
    }
    const auto family=static_cast<district::Weapon>(slot);
    const auto model=static_cast<district::WeaponVariant>(variant);
    const int type=district::weaponVariantAvailable(family,model) ? variant : int(district::WeaponVariant::Starter);
    auto& sizes=targets[slot][type];
    if (const auto* found=sizes.Find(pixels)) return found->Get();

    TStrongObjectPtr<UTextureRenderTarget2D> target(NewObject<UTextureRenderTarget2D>());
    target->ClearColor=FLinearColor::Transparent;
    target->Filter=TF_Bilinear;
    target->AddressX=target->AddressY=TA_Clamp;
    target->InitCustomFormat(pixels.X,pixels.Y,PF_FloatRGBA,true);
    target->UpdateResourceImmediate(true);
    auto* surface=target->GameThread_GetRenderTargetResource();
    FCanvas projection(surface,nullptr,screen.GetTime(),screen.GetFeatureLevel());
    // The normal translucent canvas blend writes RGB only. Store alpha and premultiplied colour in the cache.
    const FVector2D size(pixels.X,pixels.Y);
    if (!drawPortraitMesh(projection,slot,type,size*.5,size,SE_BLEND_AlphaBlend)) return nullptr;
    projection.Flush_GameThread();
    ENQUEUE_RENDER_COMMAND(ResolveToyPortrait)([surface](FRHICommandListImmediate& cmd) {
        TransitionAndCopyTexture(cmd,surface->GetRenderTargetTexture(),surface->TextureRHI,{});
    });
    auto* result=target.Get();
    sizes.Add(pixels,MoveTemp(target));
    return result;
}
}

void glyph(UCanvas* canvas,menu::Rect area,menu::Glyph glyph,FLinearColor color,float scale,float x,float y) {
    using G=menu::Glyph;
    if (!canvas || glyph==G::None || area.w<=0 || area.h<=0) return;
    const float side=FMath::Min(area.w,area.h);
    Pen p{canvas,{x+(area.x+(area.w-side)*.5f)*scale,y+(area.y+(area.h-side)*.5f)*scale},side*scale,color};
    switch (glyph) {
    case G::Play: p.fill({{.27f,.14f},{.86f,.5f},{.27f,.86f}});break;
    case G::Solo: p.person(.40f,.27f,.95f);p.fill({{.67f,.61f},{.94f,.79f},{.67f,.96f}});break;
    case G::People: p.person(.33f,.32f,.70f);p.person(.70f,.27f,.70f);break;
    case G::Host: p.person(.28f,.30f,.70f);p.person(.65f,.25f,.70f);p.line(.74f,.72f,.98f,.72f);p.line(.86f,.60f,.86f,.84f);break;
    case G::Join: p.person(.35f,.25f,.70f);p.person(.73f,.25f,.70f);p.arrow(.08f,.86f,.68f,.86f);break;
    case G::Person: p.person(.5f,.29f,1.2f);break;
    case G::Back: p.arrow(.85f,.50f,.16f,.50f);p.line(.64f,.25f,.85f,.25f);p.line(.85f,.25f,.85f,.50f);break;
    case G::Exit: p.arc(.5f,.52f,.34f,-60,300);p.line(.5f,.10f,.5f,.50f);break;
    case G::Check: p.line(.16f,.51f,.40f,.75f,.09f);p.line(.40f,.75f,.86f,.22f,.09f);break;
    case G::Close: p.line(.2f,.2f,.8f,.8f);p.line(.8f,.2f,.2f,.8f);break;
    case G::Settings:
        p.circle(.5f,.5f,.23f,.09f);
        for (int i=0;i<8;++i) { const float a=i*PI/4;p.line(.5f+cos(a)*.30f,.5f+sin(a)*.30f,.5f+cos(a)*.43f,.5f+sin(a)*.43f,.11f); }break;
    case G::Equipment: p.rect(.13f,.35f,.74f,.48f);p.rect(.34f,.16f,.32f,.19f);p.line(.13f,.56f,.87f,.56f);p.line(.46f,.52f,.54f,.52f,.13f);break;
    case G::Pin: p.circle(.5f,.34f,.22f);p.dot(.5f,.34f,.065f);p.line(.30f,.45f,.5f,.90f);p.line(.70f,.45f,.5f,.90f);break;
    case G::Target: case G::Balanced:
        p.circle(.5f,.5f,.31f);p.circle(.5f,.5f,.12f);p.line(.5f,.06f,.5f,.28f);p.line(.5f,.72f,.5f,.94f);p.line(.06f,.5f,.28f,.5f);p.line(.72f,.5f,.94f,.5f);break;
    case G::Walk: {
        const auto foot=[&](float cx,float cy,float angle) {
            const float a=FMath::DegreesToRadians(angle),c=std::cos(a),s=std::sin(a);
            const auto q=[&](float u,float v) {return FVector2D(cx+c*u-s*v,cy+s*u+c*v);};
            p.fill({q(-.09f,.10f),q(-.12f,-.04f),q(-.06f,-.21f),q(.04f,-.23f),q(.12f,-.12f),q(.11f,.04f),q(.07f,.10f)});
            p.fill({q(-.065f,.16f),q(.065f,.16f),q(.065f,.27f),q(-.065f,.27f)});
        };
        foot(.29f,.29f,20);foot(.70f,.64f,-20);break;
    }
    case G::Battery: p.rect(.16f,.30f,.67f,.43f);p.line(.85f,.43f,.91f,.43f,.08f);p.line(.85f,.59f,.91f,.59f,.08f);p.fill({{.48f,.34f},{.32f,.54f},{.48f,.54f},{.43f,.70f},{.66f,.46f},{.50f,.46f}});break;
    case G::Timer: p.circle(.5f,.53f,.34f);p.line(.5f,.53f,.5f,.29f);p.line(.5f,.53f,.69f,.61f);p.line(.39f,.09f,.61f,.09f);break;
    case G::Ammo:
        for (int i=0;i<3;++i) {float a=.15f+i*.25f;p.rect(a,.36f,.17f,.48f);p.arc(a+.085f,.36f,.085f,180,180);p.line(a,.73f,a+.17f,.73f);}break;
    case G::Reload: case G::Retry: p.arc(.5f,.5f,.33f,45,285);p.fill({{.79f,.15f},{.92f,.50f},{.61f,.38f}});break;
    case G::Heat: p.circle(.39f,.76f,.14f);p.rect(.32f,.14f,.14f,.52f);p.line(.61f,.65f,.68f,.49f);p.line(.68f,.49f,.60f,.34f);p.line(.79f,.64f,.86f,.47f);p.line(.86f,.47f,.79f,.28f);break;
    case G::Power: {const FVector2D outline[]={{.16f,.48f},{.45f,.42f},{.53f,.09f},{.62f,.42f},{.91f,.49f},{.63f,.58f},{.56f,.90f},{.44f,.59f}};for(int i=0;i<8;++i)p.fill({{.53f,.50f},outline[i],outline[(i+1)%8]});break;}
    case G::Control: p.line(.35f,.55f,.35f,.22f);p.line(.35f,.22f,.47f,.22f);p.line(.47f,.22f,.47f,.45f);p.line(.47f,.34f,.73f,.34f);p.line(.73f,.34f,.78f,.67f);p.line(.78f,.67f,.63f,.88f);p.line(.63f,.88f,.38f,.88f);p.line(.38f,.88f,.17f,.58f);p.line(.17f,.58f,.23f,.47f);p.line(.23f,.47f,.35f,.58f);p.line(.58f,.35f,.58f,.53f);p.line(.68f,.35f,.68f,.53f);break;
    case G::Speed: p.arrow(.12f,.34f,.84f,.34f);p.arrow(.12f,.66f,.84f,.66f);break;
    case G::Starter: {
        TArray<FVector2D> points;for(int i=0;i<10;++i){const float a=(i*36-90)*PI/180;const float r=i%2?.19f:.39f;points.Add({.5f+cos(a)*r,.5f+sin(a)*r});}
        for(int i=0;i<10;++i)p.fill({{.5f,.5f},points[i],points[(i+1)%10]});break; }
    case G::Light: p.line(.25f,.79f,.76f,.18f);p.line(.30f,.56f,.22f,.31f);p.line(.44f,.43f,.42f,.17f);p.line(.43f,.59f,.72f,.57f);p.line(.59f,.38f,.86f,.35f);break;
    case G::Heavy: p.circle(.5f,.23f,.12f);p.fill({{.25f,.35f},{.75f,.35f},{.90f,.84f},{.10f,.84f}});break;
    case G::Mouse: p.arc(.5f,.35f,.23f,180,180);p.line(.27f,.35f,.27f,.68f);p.line(.73f,.35f,.73f,.68f);p.arc(.5f,.68f,.23f,0,180);p.line(.27f,.43f,.73f,.43f);p.line(.5f,.12f,.5f,.43f);p.line(.5f,.25f,.5f,.34f,.035f);break;
    case G::Move: p.arrow(.5f,.5f,.5f,.10f);p.arrow(.5f,.5f,.90f,.5f);p.arrow(.5f,.5f,.5f,.90f);p.arrow(.5f,.5f,.10f,.5f);break;
    case G::Jump: p.arrow(.5f,.80f,.5f,.13f);p.line(.17f,.88f,.83f,.88f);break;
    case G::View: p.arc(.5f,.50f,.34f,205,130);p.arc(.5f,.50f,.34f,25,130);p.circle(.5f,.50f,.12f);break;
    case G::Link: p.arc(.35f,.36f,.20f,90,270);p.arc(.65f,.64f,.20f,270,270);p.line(.32f,.68f,.69f,.31f);break;
    case G::Copy: p.rect(.34f,.30f,.47f,.56f);p.line(.20f,.64f,.20f,.15f);p.line(.20f,.15f,.65f,.15f);break;
    case G::Lock: p.rect(.22f,.44f,.56f,.42f);p.arc(.5f,.43f,.20f,180,180);p.line(.5f,.59f,.5f,.73f);break;
    case G::Search: p.circle(.43f,.40f,.27f);p.line(.64f,.61f,.89f,.89f,.09f);break;
    case G::ChevronLeft: p.line(.68f,.17f,.32f,.50f);p.line(.32f,.50f,.68f,.83f);break;
    case G::ChevronRight: p.line(.32f,.17f,.68f,.50f);p.line(.68f,.50f,.32f,.83f);break;
    case G::Health: p.fill({{.37f,.15f},{.63f,.15f},{.63f,.85f},{.37f,.85f}});p.fill({{.15f,.37f},{.85f,.37f},{.85f,.63f},{.15f,.63f}});break;
    case G::Shield: p.line(.16f,.20f,.5f,.11f);p.line(.5f,.11f,.84f,.20f);p.line(.84f,.20f,.75f,.67f);p.line(.75f,.67f,.5f,.90f);p.line(.5f,.90f,.25f,.67f);p.line(.25f,.67f,.16f,.20f);break;
    case G::Waiting: p.line(.23f,.16f,.77f,.16f);p.line(.23f,.84f,.77f,.84f);p.line(.27f,.18f,.70f,.80f);p.line(.73f,.18f,.30f,.80f);break;
    case G::Sound: p.fill({{.12f,.38f},{.33f,.38f},{.58f,.18f},{.58f,.82f},{.33f,.62f},{.12f,.62f}});p.arc(.57f,.5f,.25f,-55,110);p.arc(.57f,.5f,.40f,-55,110);break;
    case G::City:
        p.rect(.12f,.40f,.22f,.47f);p.rect(.40f,.17f,.22f,.70f);p.rect(.68f,.33f,.22f,.54f);
        for(float a:{.20f,.48f,.76f})for(float b:{.48f,.63f,.77f})p.line(a,b,a+.05f,b,.04f);break;
    case G::Radar:
        p.arc(.5f,.5f,.40f,0,360,.075f);
        p.arc(.5f,.5f,.23f,0,360,.045f);
        p.line(.5f,.5f,.79f,.22f,.075f);
        p.rect(.28f,.59f,.11f,.11f);break;
    case G::Telescope: p.fill({{.17f,.38f},{.75f,.17f},{.85f,.40f},{.27f,.60f}});p.line(.53f,.49f,.53f,.70f);p.line(.53f,.61f,.27f,.92f);p.line(.53f,.61f,.80f,.92f);break;
    case G::Room: p.rect(.17f,.22f,.66f,.62f);p.line(.17f,.22f,.43f,.45f);p.line(.43f,.45f,.83f,.22f);p.line(.43f,.45f,.43f,.84f);break;
    case G::Expo: p.arc(.5f,.51f,.37f,0,360,.13f);p.line(.23f,.75f,.18f,.91f);p.line(.76f,.75f,.81f,.91f);p.line(.18f,.24f,.26f,.09f);p.line(.77f,.24f,.83f,.09f);break;
    case G::House: p.line(.10f,.44f,.5f,.11f);p.line(.5f,.11f,.90f,.44f);p.rect(.24f,.43f,.52f,.43f);p.rect(.43f,.62f,.15f,.24f);break;
    case G::Fountain:
        p.arc(.32f,.40f,.18f,180,180);p.arc(.68f,.40f,.18f,180,180);
        p.line(.5f,.08f,.5f,.56f);p.line(.16f,.51f,.84f,.51f);
        p.fill({{.16f,.51f},{.84f,.51f},{.69f,.66f},{.31f,.66f}});
        p.line(.5f,.65f,.5f,.84f,.09f);p.line(.24f,.86f,.76f,.86f,.08f);break;
    case G::Antenna: {
        // Parabolic dish facing up-right: filled bowl, feed arm to the focus, mast and foot.
        constexpr float cx=.40f,cy=.50f,ax=.7071f,ay=-.7071f,bx=.7071f,by=.7071f,half=.34f,deep=.30f;
        auto rim=[&](float s) {
            const float depth=deep*(1-(s/half)*(s/half));
            return FVector2D(cx+bx*s-ax*depth,cy+by*s-ay*depth);
        };
        for (int i=0;i<16;++i) p.fill({FVector2D(cx,cy),rim(-half+2*half*i/16),rim(-half+2*half*(i+1)/16)});
        p.line(cx,cy,cx+ax*.26f,cy+ay*.26f,.07f);p.dot(cx+ax*.29f,cy+ay*.29f,.07f);
        p.line(cx-ax*deep,cy-ay*deep,.44f,.86f,.09f);p.line(.24f,.88f,.66f,.88f,.10f);break;
    }
    case G::Globe: p.circle(.5f,.5f,.38f);p.arc(.5f,.5f,.21f,0,360);p.line(.12f,.5f,.88f,.5f);p.line(.22f,.30f,.78f,.30f);p.line(.22f,.70f,.78f,.70f);break;
    case G::Flag: p.line(.24f,.90f,.24f,.12f);p.fill({{.25f,.14f},{.83f,.14f},{.65f,.35f},{.83f,.55f},{.25f,.55f}});break;
    case G::Trophy: p.line(.27f,.15f,.73f,.15f);p.line(.27f,.15f,.27f,.34f);p.line(.73f,.15f,.73f,.34f);p.arc(.5f,.34f,.23f,0,180,.09f);p.arc(.25f,.27f,.15f,90,180);p.arc(.75f,.27f,.15f,270,180);p.line(.5f,.58f,.5f,.82f,.09f);p.line(.28f,.85f,.72f,.85f,.09f);break;
    case G::Medal: p.fill({{.23f,.1f},{.43f,.1f},{.55f,.42f},{.36f,.48f}});p.fill({{.57f,.1f},{.77f,.1f},{.64f,.48f},{.45f,.42f}});p.circle(.5f,.64f,.25f,.09f);p.circle(.5f,.64f,.13f,.05f);break;
    case G::Coin: p.circle(.5f,.5f,.37f,.09f);p.arc(.5f,.5f,.25f,70,220,.04f);p.line(.47f,.30f,.47f,.70f,.09f);p.line(.47f,.34f,.65f,.34f);p.line(.47f,.52f,.61f,.52f);break;
    case G::Experience: p.rect(.13f,.62f,.16f,.25f);p.rect(.42f,.44f,.16f,.43f);p.rect(.71f,.23f,.16f,.64f);p.arrow(.12f,.43f,.79f,.10f);break;
    case G::Accuracy: p.circle(.5f,.5f,.32f);p.circle(.5f,.5f,.16f);p.arrow(.86f,.14f,.53f,.47f);break;
    case G::Headshot: p.circle(.5f,.46f,.23f);p.line(.19f,.46f,.37f,.46f);p.line(.63f,.46f,.81f,.46f);p.line(.5f,.13f,.5f,.3f);p.line(.5f,.62f,.5f,.81f);break;
    case G::Skull: p.arc(.5f,.43f,.31f,155,230);p.line(.22f,.55f,.34f,.66f);p.line(.78f,.55f,.66f,.66f);p.rect(.34f,.65f,.32f,.20f);p.dot(.37f,.43f,.075f);p.dot(.63f,.43f,.075f);p.line(.45f,.75f,.45f,.85f);p.line(.55f,.75f,.55f,.85f);break;
    case G::Keyboard: p.rect(.08f,.27f,.84f,.49f);for(int row=0;row<2;++row)for(int col=0;col<5;++col)p.rect(.16f+.14f*col,.36f+.13f*row,.07f,.06f,.025f);p.line(.33f,.66f,.69f,.66f);break;
    case G::Monitor: p.rect(.10f,.15f,.80f,.56f);p.line(.5f,.72f,.5f,.86f);p.line(.28f,.87f,.72f,.87f);break;
    case G::Cursor: case G::Pointer: p.fill({{.19f,.10f},{.83f,.59f},{.19f,.80f}});p.fill({{.42f,.54f},{.56f,.48f},{.75f,.88f},{.60f,.95f}});break;
    case G::Blur: p.person(.67f,.27f,.8f);p.line(.10f,.37f,.35f,.37f);p.line(.16f,.53f,.40f,.53f);p.line(.08f,.69f,.34f,.69f);break;
    case G::Infinity: for(int i=0;i<48;++i){const float a=i*PI/24,b=(i+1)*PI/24;p.line(.5f+.40f*cos(a),.5f+.20f*sin(2*a),.5f+.40f*cos(b),.5f+.20f*sin(2*b),.07f);}break;
    case G::Save: p.rect(.15f,.12f,.70f,.76f);p.rect(.29f,.12f,.38f,.27f);p.rect(.29f,.57f,.42f,.31f);break;
    case G::Trash: p.line(.18f,.28f,.82f,.28f);p.rect(.38f,.12f,.24f,.16f);p.line(.26f,.29f,.31f,.86f);p.line(.74f,.29f,.69f,.86f);p.line(.31f,.86f,.69f,.86f);p.line(.43f,.42f,.43f,.73f);p.line(.57f,.42f,.57f,.73f);break;
    case G::Plus: p.line(.18f,.5f,.82f,.5f,.09f);p.line(.5f,.18f,.5f,.82f,.09f);break;
    case G::Minus: p.line(.18f,.5f,.82f,.5f,.09f);break;
    case G::Upload: case G::Download: p.line(.16f,.65f,.16f,.86f);p.line(.16f,.86f,.84f,.86f);p.line(.84f,.86f,.84f,.65f);if(glyph==G::Upload)p.arrow(.5f,.68f,.5f,.14f);else p.arrow(.5f,.14f,.5f,.68f);break;
    case G::Folder: p.line(.11f,.26f,.11f,.82f);p.line(.11f,.82f,.89f,.82f);p.line(.89f,.82f,.89f,.30f);p.line(.89f,.30f,.49f,.30f);p.line(.49f,.30f,.40f,.17f);p.line(.40f,.17f,.11f,.17f);p.line(.11f,.17f,.11f,.26f);p.line(.11f,.38f,.89f,.38f);break;
    case G::Network: p.circle(.5f,.21f,.12f);p.circle(.20f,.77f,.12f);p.circle(.80f,.77f,.12f);p.line(.44f,.32f,.25f,.65f);p.line(.56f,.32f,.75f,.65f);p.line(.34f,.77f,.66f,.77f);break;
    case G::Pause: p.fill({{.27f,.16f},{.42f,.16f},{.42f,.84f},{.27f,.84f}});p.fill({{.58f,.16f},{.73f,.16f},{.73f,.84f},{.58f,.84f}});break;
    case G::Photo: p.rect(.12f,.18f,.76f,.64f);p.dot(.69f,.35f,.075f);p.line(.15f,.72f,.37f,.43f);p.line(.37f,.43f,.58f,.67f);p.line(.58f,.67f,.72f,.52f);p.line(.72f,.52f,.86f,.72f);break;
    case G::Road: p.line(.34f,.1f,.13f,.91f,.09f);p.line(.66f,.1f,.87f,.91f,.09f);for(int i=0;i<3;++i)p.line(.5f,.16f+.27f*i,.5f,.28f+.27f*i);break;
    case G::Terrain: p.line(.08f,.79f,.36f,.20f);p.line(.36f,.20f,.59f,.62f);p.line(.59f,.62f,.72f,.37f);p.line(.72f,.37f,.94f,.79f);p.line(.08f,.79f,.94f,.79f);p.line(.25f,.42f,.36f,.48f);p.line(.36f,.48f,.48f,.42f);break;
    case G::Building: p.rect(.21f,.12f,.58f,.76f);for(float a:{.34f,.58f})for(float b:{.27f,.46f,.65f})p.rect(a,b,.08f,.07f,.03f);break;
    case G::Facade: p.rect(.16f,.12f,.68f,.76f);p.line(.5f,.12f,.5f,.88f);p.line(.16f,.40f,.84f,.40f);p.line(.16f,.65f,.84f,.65f);p.fill({{.24f,.20f},{.39f,.20f},{.39f,.32f},{.24f,.32f}});p.line(.6f,.75f,.74f,.75f,.08f);break;
    case G::Compass: p.circle(.5f,.5f,.38f);p.fill({{.62f,.18f},{.55f,.57f},{.39f,.44f}});p.line(.39f,.44f,.37f,.81f);p.line(.37f,.81f,.55f,.57f);break;
    case G::Expand: p.arrow(.41f,.41f,.15f,.15f);p.arrow(.59f,.41f,.85f,.15f);p.arrow(.41f,.59f,.15f,.85f);p.arrow(.59f,.59f,.85f,.85f);break;
    case G::Fly: p.circle(.5f,.2f,.1f);p.line(.5f,.33f,.5f,.66f,.08f);p.line(.5f,.44f,.16f,.28f);p.line(.5f,.44f,.84f,.28f);p.line(.5f,.65f,.29f,.88f);p.line(.5f,.65f,.71f,.88f);break;
    case G::ZoomIn: case G::ZoomOut: p.circle(.41f,.40f,.27f);p.line(.63f,.63f,.88f,.88f,.09f);p.line(.25f,.40f,.57f,.40f);if(glyph==G::ZoomIn)p.line(.41f,.24f,.41f,.56f);break;
    case G::Sun: p.circle(.5f,.5f,.21f,.08f);for(int i=0;i<8;++i){const float a=i*PI/4;p.line(.5f+cos(a)*.31f,.5f+sin(a)*.31f,.5f+cos(a)*.44f,.5f+sin(a)*.44f,.07f);}break;
    case G::Moon: p.arc(.5f,.5f,.33f,60,240,.15f);break;
    case G::Warning: p.line(.5f,.12f,.08f,.87f,.07f);p.line(.08f,.87f,.92f,.87f,.07f);p.line(.92f,.87f,.5f,.12f,.07f);p.line(.5f,.38f,.5f,.59f,.07f);p.dot(.5f,.72f,.04f);break;
    case G::ArrowUp: p.arrow(.5f,.88f,.5f,.12f);break;
    case G::ArrowDown: p.arrow(.5f,.12f,.5f,.88f);break;
    case G::Crouch: p.circle(.41f,.21f,.1f);p.line(.43f,.34f,.62f,.58f,.08f);p.line(.62f,.58f,.32f,.62f,.08f);p.line(.32f,.62f,.24f,.87f,.08f);p.line(.49f,.41f,.76f,.43f);p.line(.62f,.58f,.76f,.81f);p.line(.76f,.81f,.91f,.81f);break;
    case G::LookBack: p.person(.5f,.37f,.9f);p.arc(.5f,.42f,.35f,200,200);p.arrow(.81f,.57f,.89f,.31f);break;
    case G::Swap: p.arrow(.12f,.32f,.86f,.32f);p.arrow(.86f,.68f,.12f,.68f);break;
    case G::EyeClosed: p.arc(.5f,.50f,.34f,25,130);p.line(.18f,.17f,.84f,.83f);break;
    default: break;
    }
}

void weapon(UCanvas* canvas,menu::Rect area,int slot,int variant,float scale,float x,float y) {
    if (!canvas || !canvas->Canvas || slot<0 || slot>=int(district::weapons.size())) return;
    const FVector2D size(area.w*scale,area.h*scale);
    if (size.X<=0 || size.Y<=0) return;
    static const bool direct=FParse::Param(FCommandLine::Get(),TEXT("MapwarDirectWeaponArt"));
    static const bool measure=FParse::Param(FCommandLine::Get(),TEXT("MapwarWeaponArtTiming"));
    const uint64 start=measure ? FPlatformTime::Cycles64() : 0;
    const FVector2D position(x+area.x*scale,y+area.y*scale);
    if (direct) {
        drawPortraitMesh(*canvas->Canvas,slot,variant,position+size*.5,size,SE_BLEND_Translucent);
    } else {
        const FIntPoint pixels(FMath::CeilToInt(size.X),FMath::CeilToInt(size.Y));
        if (auto* target=renderedPortrait(*canvas->Canvas,slot,variant,pixels,scale)) {
            FCanvasTileItem tile(position,target->GetResource(),size,FLinearColor::White);
            tile.BlendMode=SE_BLEND_AlphaComposite;
            canvas->DrawItem(tile);
        }
    }
    if (measure) {
        static uint64 cycles=0,calls=0;
        cycles+=FPlatformTime::Cycles64()-start;
        if (++calls%256==0) {
            UE_LOG(LogTemp,Display,TEXT("MapwarWeaponArtTiming mode=%s calls=%llu mean_us=%.3f"),
                direct ? TEXT("direct") : TEXT("cached"),calls,FPlatformTime::ToSeconds64(cycles)*1.e6/256.);
            cycles=0;
        }
    }
}

namespace {
struct ShapeBatch {
    TArray<FCanvasUVTri> tris;

    void tri(FVector2D a,FVector2D b,FVector2D c,FLinearColor ca,FLinearColor cb,FLinearColor cc) {
        auto& t=tris.AddDefaulted_GetRef();
        t.V0_Pos=a; t.V1_Pos=b; t.V2_Pos=c;
        t.V0_Color=ca; t.V1_Color=cb; t.V2_Color=cc;
    }
    void quad(FVector2D a,FVector2D b,FVector2D c,FVector2D d,FLinearColor ca,FLinearColor cb,FLinearColor cc,FLinearColor cd) {
        tri(a,b,c,ca,cb,cc);
        tri(a,c,d,ca,cc,cd);
    }
    void rectGrad(float x,float y,float w,float h,FLinearColor top,FLinearColor bot) {
        if (w<=0 || h<=0) return;
        quad({x,y},{x+w,y},{x+w,y+h},{x,y+h},top,top,bot,bot);
    }
    void rectSolid(float x,float y,float w,float h,FLinearColor col) {
        rectGrad(x,y,w,h,col,col);
    }
    static void roundedPerimeter(float x,float y,float w,float h,float r,TArray<FVector2D>& out) {
        out.Reset();
        r=FMath::Clamp(r,0.f,FMath::Min(w,h)*.48f);
        if (r<0.75f) {
            out.Reserve(4);
            out.Add({x,y}); out.Add({x+w,y}); out.Add({x+w,y+h}); out.Add({x,y+h});
            return;
        }
        constexpr int segs=4;
        out.Reserve((segs+1)*4);
        const FVector2D centers[4]={
            {x+w-r,y+r},   // TR
            {x+w-r,y+h-r}, // BR
            {x+r,y+h-r},   // BL
            {x+r,y+r}      // TL
        };
        const float startDeg[4]={-90.f,0.f,90.f,180.f};
        for (int c=0;c<4;++c) {
            for (int s=0;s<=segs;++s) {
                const float rad=FMath::DegreesToRadians(startDeg[c]+90.f*s/segs);
                out.Add(centers[c]+FVector2D(FMath::Cos(rad),FMath::Sin(rad))*r);
            }
        }
    }
    void roundedGrad(float x,float y,float w,float h,float r,FLinearColor top,FLinearColor bot) {
        if (w<=0 || h<=0) return;
        TArray<FVector2D> ring;
        roundedPerimeter(x,y,w,h,r,ring);
        const FVector2D center(x+w*.5f,y+h*.5f);
        const FLinearColor mid=FMath::Lerp(top,bot,.5f);
        const auto colorAt=[&](const FVector2D& p) {
            const float t=FMath::Clamp((float(p.Y)-y)/FMath::Max(1.f,h),0.f,1.f);
            return FMath::Lerp(top,bot,t);
        };
        const int n=ring.Num();
        for (int i=0;i<n;++i) {
            const auto& a=ring[i];
            const auto& b=ring[(i+1)%n];
            tri(center,a,b,mid,colorAt(a),colorAt(b));
        }
    }
    void roundedOutline(float x,float y,float w,float h,float r,float thickness,FLinearColor top,FLinearColor bot) {
        if (w<=0 || h<=0 || thickness<=0) return;
        TArray<FVector2D> outer,inner;
        roundedPerimeter(x,y,w,h,r,outer);
        const float ix=x+thickness, iy=y+thickness, iw=FMath::Max(0.f,w-thickness*2), ih=FMath::Max(0.f,h-thickness*2);
        roundedPerimeter(ix,iy,iw,ih,FMath::Max(0.f,r-thickness),inner);
        if (outer.Num()!=inner.Num()) return;
        const auto colorAt=[&](const FVector2D& p) {
            const float t=FMath::Clamp((float(p.Y)-y)/FMath::Max(1.f,h),0.f,1.f);
            return FMath::Lerp(top,bot,t);
        };
        const int n=outer.Num();
        for (int i=0;i<n;++i) {
            const int j=(i+1)%n;
            const FLinearColor ca=colorAt(outer[i]), cb=colorAt(outer[j]);
            quad(outer[i],outer[j],inner[j],inner[i],ca,cb,cb,ca);
        }
    }
    void dropShadow(float x,float y,float w,float h,float r,float spread,float offsetY,float alpha) {
        if (w<=0 || h<=0 || spread<=0 || alpha<=0) return;
        TArray<FVector2D> inner,outer;
        const float sy=y+offsetY;
        roundedPerimeter(x,sy,w,h,r,inner);
        roundedPerimeter(x-spread,sy-spread*.55f,w+spread*2.f,h+spread*1.75f,r+spread*.8f,outer);
        if (inner.Num()!=outer.Num()) return;
        const FLinearColor dark(0.f,0.f,0.f,alpha);
        const FLinearColor clear(0.f,0.f,0.f,0.f);
        // Core shadow behind the card
        roundedGrad(x,sy,w,h,r,dark,dark);
        // Soft feathered skirt
        const int n=inner.Num();
        for (int i=0;i<n;++i) {
            const int j=(i+1)%n;
            quad(inner[i],inner[j],outer[j],outer[i],dark,dark,clear,clear);
        }
    }
    void flush(UCanvas* canvas) {
        if (!canvas || tris.IsEmpty()) return;
        FCanvasTriangleItem item(tris,canvas->DefaultTexture->GetResource());
        item.BlendMode=SE_BLEND_Translucent;
        canvas->DrawItem(item);
        tris.Reset();
    }
};

FLinearColor srgb(uint8 r,uint8 g,uint8 b,uint8 a=255) {
    FLinearColor c(FColor(r,g,b,a));
    c.A=a/255.f;
    return c;
}
FLinearColor withAlpha(FLinearColor c,float a) { c.A=a; return c; }
}

void surface(UCanvas* canvas,menu::Rect area,menu::SurfaceKind kind,FLinearColor accent,float radius,float scale,float ox,float oy) {
    using K=menu::SurfaceKind;
    if (!canvas || area.w<=0 || area.h<=0) return;
    const float x=ox+area.x*scale, y=oy+area.y*scale, w=area.w*scale, h=area.h*scale;
    float baseR=radius>0.f ? radius :
        (kind==K::Modal || kind==K::Panel) ? 9.f :
        (kind==K::Keycap || kind==K::KeycapPrimary || kind==K::Recessed) ? 4.f :
        (kind==K::Toast || kind==K::HudGlass || kind==K::HudActive) ? 6.f : 7.f;
    const float r=FMath::Min(baseR*scale,FMath::Min(w,h)*.44f);
    const float px=FMath::Max(1.f,scale);

    ShapeBatch b;
    FLinearColor top{},bot{},borderTop{},borderBot{},sheen(1.f,1.f,1.f,0.f);
    float borderW=px;
    float shadowSpread=0.f, shadowOff=0.f, shadowAlpha=0.f;
    bool topAccentBar=false, leftAccentBar=false, bottomBevel=false;
    FLinearColor barColor=accent;

    switch (kind) {
    case K::Panel:
        top=srgb(15,23,33,238); bot=srgb(10,16,24,244);
        borderTop=srgb(148,195,220,46); borderBot=srgb(70,104,128,28);
        sheen=srgb(220,242,255,14);
        shadowSpread=10.f*scale; shadowOff=4.f*scale; shadowAlpha=.42f;
        break;
    case K::Modal:
        top=srgb(16,25,36,246); bot=srgb(10,16,24,250);
        borderTop=withAlpha(accent,.42f); borderBot=srgb(88,125,152,48);
        sheen=srgb(225,248,255,18);
        shadowSpread=16.f*scale; shadowOff=7.f*scale; shadowAlpha=.56f;
        topAccentBar=true;
        break;
    case K::Card:
        top=srgb(24,36,50,242); bot=srgb(18,27,38,246);
        borderTop=srgb(150,192,216,44); borderBot=srgb(72,98,120,30);
        sheen=srgb(225,245,255,14);
        shadowSpread=5.f*scale; shadowOff=2.f*scale; shadowAlpha=.26f;
        break;
    case K::CardHot:
        top=srgb(30,50,64,248); bot=srgb(21,36,48,250);
        borderTop=withAlpha(accent,.88f); borderBot=withAlpha(accent,.46f);
        sheen=withAlpha(accent,.12f);
        borderW=1.35f*px;
        shadowSpread=8.f*scale; shadowOff=3.f*scale; shadowAlpha=.36f;
        break;
    case K::CardActive:
        top=srgb(20,66,72,248); bot=srgb(14,44,52,250);
        borderTop=withAlpha(accent,.95f); borderBot=withAlpha(accent,.52f);
        sheen=withAlpha(accent,.15f);
        borderW=1.5f*px;
        shadowSpread=7.f*scale; shadowOff=2.5f*scale; shadowAlpha=.32f;
        break;
    case K::Primary:
        top=srgb(66,238,194,255); bot=srgb(32,196,154,255);
        borderTop=srgb(188,255,238,160); borderBot=srgb(20,140,112,180);
        sheen=srgb(255,255,255,45);
        shadowSpread=8.f*scale; shadowOff=3.f*scale; shadowAlpha=.34f;
        break;
    case K::PrimaryHot:
        top=srgb(112,250,214,255); bot=srgb(52,220,178,255);
        borderTop=srgb(235,255,248,220); borderBot=srgb(52,215,172,200);
        sheen=srgb(255,255,255,70);
        borderW=1.4f*px;
        shadowSpread=11.f*scale; shadowOff=3.f*scale; shadowAlpha=.42f;
        break;
    case K::Quiet:
        top=srgb(22,33,46,216); bot=srgb(16,25,36,226);
        borderTop=srgb(140,176,204,38); borderBot=srgb(76,102,126,26);
        sheen=srgb(220,240,255,10);
        break;
    case K::QuietHot:
        top=srgb(31,48,64,238); bot=srgb(23,36,50,244);
        borderTop=withAlpha(accent,.82f); borderBot=withAlpha(accent,.42f);
        sheen=withAlpha(accent,.11f);
        borderW=1.25f*px;
        break;
    case K::Disabled:
        top=srgb(19,27,36,200); bot=srgb(15,22,30,208);
        borderTop=srgb(90,112,132,26); borderBot=srgb(64,82,98,20);
        break;
    case K::HudGlass:
        top=srgb(13,20,30,214); bot=srgb(8,13,20,224);
        borderTop=srgb(176,214,236,44); borderBot=srgb(86,118,142,26);
        sheen=srgb(235,248,255,15);
        shadowSpread=6.f*scale; shadowOff=2.f*scale; shadowAlpha=.36f;
        break;
    case K::HudActive:
        top=srgb(19,56,64,234); bot=srgb(12,32,42,240);
        borderTop=withAlpha(accent,.90f); borderBot=withAlpha(accent,.44f);
        sheen=withAlpha(accent,.14f);
        shadowSpread=7.f*scale; shadowOff=2.f*scale; shadowAlpha=.40f;
        topAccentBar=true;
        break;
    case K::Keycap:
        top=srgb(16,24,34,242); bot=srgb(11,17,25,248);
        borderTop=srgb(142,174,200,56); borderBot=srgb(52,70,88,60);
        bottomBevel=true;
        break;
    case K::KeycapPrimary:
        top=srgb(10,30,30,232); bot=srgb(6,20,22,242);
        borderTop=srgb(32,96,86,90); borderBot=srgb(4,12,14,130);
        bottomBevel=true;
        break;
    case K::Recessed:
        top=srgb(10,16,24,230); bot=srgb(14,21,31,236);
        borderTop=srgb(40,56,74,56); borderBot=srgb(118,150,176,32);
        break;
    case K::RedHeader:
        top=srgb(132,30,48,242); bot=srgb(74,18,32,248);
        borderTop=srgb(255,112,130,150); borderBot=srgb(255,88,108,58);
        sheen=srgb(255,180,190,22);
        topAccentBar=true;
        barColor=srgb(255,88,108,255);
        break;
    case K::BlueHeader:
        top=srgb(22,76,128,242); bot=srgb(14,44,78,248);
        borderTop=srgb(112,196,255,150); borderBot=srgb(74,178,255,58);
        sheen=srgb(185,228,255,22);
        topAccentBar=true;
        barColor=srgb(74,178,255,255);
        break;
    case K::Toast:
        top=srgb(14,22,32,232); bot=srgb(9,15,23,238);
        borderTop=withAlpha(accent,.56f); borderBot=srgb(94,126,152,38);
        sheen=srgb(235,248,255,16);
        shadowSpread=7.f*scale; shadowOff=3.f*scale; shadowAlpha=.42f;
        leftAccentBar=true;
        break;
    }

    if (shadowSpread>0.f) b.dropShadow(x,y,w,h,r,shadowSpread,shadowOff,shadowAlpha);
    b.roundedGrad(x,y,w,h,r,top,bot);
    if (sheen.A>0.f && h>6.f*scale) {
        const float sheenH=FMath::Min(h*.42f,24.f*scale);
        b.rectGrad(x+FMath::Max(r*.5f,px),y+px,FMath::Max(0.f,w-FMath::Max(r,px*2.f)),sheenH,sheen,withAlpha(sheen,0.f));
    }
    b.roundedOutline(x,y,w,h,r,borderW,borderTop,borderBot);
    if (bottomBevel && h>6.f*scale) {
        b.rectSolid(x+r*.6f,y+h-2.f*px,FMath::Max(0.f,w-r*1.2f),2.f*px,FLinearColor(0.f,0.f,0.f,.36f));
    }
    if (topAccentBar && w>8.f*scale) {
        const float barH=FMath::Max(2.f,2.5f*scale);
        const float inset=FMath::Min(r*.55f,w*.15f);
        b.rectGrad(x+inset,y,w-inset*2.f,barH,barColor,withAlpha(barColor,.75f));
    }
    if (leftAccentBar && h>8.f*scale) {
        const float barW=FMath::Max(2.5f,3.f*scale);
        const float inset=FMath::Min(r*.55f,h*.2f);
        b.rectGrad(x,y+inset,barW,h-inset*2.f,barColor,withAlpha(barColor,.7f));
    }
    b.flush(canvas);
}

void frame(UCanvas* canvas,menu::Rect area,FLinearColor color,bool brackets,float scale,float ox,float oy) {
    if (!canvas || area.w<=0 || area.h<=0) return;
    const float x=ox+area.x*scale, y=oy+area.y*scale, w=area.w*scale, h=area.h*scale;
    const float px=FMath::Max(1.f,scale);
    ShapeBatch b;
    if (!brackets) {
        b.roundedOutline(x,y,w,h,6.f*scale,1.5f*px,color,withAlpha(color,.55f));
    } else {
        const float len=FMath::Min(12.f*scale,FMath::Min(w,h)*.24f);
        const float t=FMath::Max(1.5f,2.f*scale);
        // Top-left
        b.rectSolid(x,y,len,t,color); b.rectSolid(x,y,t,len,color);
        // Top-right
        b.rectSolid(x+w-len,y,len,t,color); b.rectSolid(x+w-t,y,t,len,color);
        // Bottom-left
        b.rectSolid(x,y+h-t,len,t,color); b.rectSolid(x,y+h-len,t,len,color);
        // Bottom-right
        b.rectSolid(x+w-len,y+h-t,len,t,color); b.rectSolid(x+w-t,y+h-len,t,len,color);
    }
    b.flush(canvas);
}

void progressBar(UCanvas* canvas,menu::Rect area,float amount,FLinearColor color,int steps,float scale,float ox,float oy) {
    if (!canvas || area.w<=0 || area.h<=0) return;
    amount=FMath::Clamp(amount,0.f,1.f);
    steps=FMath::Max(1,steps);
    const float x=ox+area.x*scale, y=oy+area.y*scale, w=area.w*scale, h=area.h*scale;
    const float gap=steps>1 ? FMath::Clamp(3.f*scale,1.5f,w/(steps*3.f)) : 0.f;
    const float cell=(w-gap*(steps-1))/steps;
    const float r=FMath::Min(2.5f*scale,h*.45f);
    const FLinearColor troughTop=srgb(12,18,27,220);
    const FLinearColor troughBot=srgb(24,35,48,220);
    const FLinearColor troughRim=srgb(90,120,145,38);
    const FLinearColor fillTop=FMath::Lerp(color,FLinearColor::White,.22f);
    const FLinearColor fillBot=FMath::Lerp(color,FLinearColor::Black,.18f);
    ShapeBatch b;
    for (int i=0;i<steps;++i) {
        const float cx=x+i*(cell+gap);
        b.roundedGrad(cx,y,cell,h,r,troughTop,troughBot);
        if (h>=4.f*scale) b.roundedOutline(cx,y,cell,h,r,FMath::Max(1.f,.75f*scale),troughRim,troughRim);
        const float val=FMath::Clamp(amount*steps-i,0.f,1.f);
        if (val>0.001f) {
            const float fw=cell*val;
            b.roundedGrad(cx,y,fw,h,FMath::Min(r,fw*.45f),fillTop,fillBot);
            if (fw>3.f*scale && h>=4.f*scale) {
                b.rectSolid(cx+1.f,y,FMath::Max(0.f,fw-2.f),FMath::Max(1.f,scale*.9f),FLinearColor(1.f,1.f,1.f,.28f));
            }
        }
    }
    b.flush(canvas);
}

void backdrop(UCanvas* canvas,float clipW,float clipH,float scale,float ox,float oy,double seconds) {
    if (!canvas || clipW<=0 || clipH<=0) return;
    ShapeBatch b;
    // Rich obsidian-navy base gradient
    b.quad({0,0},{clipW,0},{clipW,clipH},{0,clipH},
           srgb(10,17,26,255),srgb(12,22,32,255),srgb(7,12,18,255),srgb(9,15,22,255));
    // Soft ambient teal-mint wash in upper-left & subtle azure glow in lower-right
    const float pulse=float(.88+.12*std::sin(seconds*.6));
    const FLinearColor mintGlow=srgb(38,216,174,uint8(24*pulse));
    const FLinearColor clearMint=srgb(38,216,174,0);
    b.quad({0,0},{clipW*.62f,0},{clipW*.35f,clipH*.58f},{0,clipH*.65f},mintGlow,clearMint,clearMint,clearMint);
    const FLinearColor blueGlow=srgb(56,144,230,uint8(18*pulse));
    const FLinearColor clearBlue=srgb(56,144,230,0);
    b.quad({clipW,clipH},{clipW*.45f,clipH},{clipW*.65f,clipH*.42f},{clipW,clipH*.35f},blueGlow,clearBlue,clearBlue,clearBlue);

    // Subtle tactical map coordinate grid inside 1280x720 safe region
    const float step=64.f*scale;
    const FLinearColor gridLine=srgb(138,188,212,12);
    const FLinearColor tickCol=srgb(88,218,188,24);
    const float lineW=FMath::Max(1.f,.85f*scale);
    for (float gx=ox; gx<=ox+1280.f*scale+.5f; gx+=step)
        b.rectSolid(gx,0,lineW,clipH,gridLine);
    for (float gy=oy; gy<=oy+720.f*scale+.5f; gy+=step)
        b.rectSolid(0,gy,clipW,lineW,gridLine);
    const float tick=3.5f*scale;
    for (float gy=oy+step; gy<oy+720.f*scale-1.f; gy+=step*2.f) {
        for (float gx=ox+step; gx<ox+1280.f*scale-1.f; gx+=step*2.f) {
            b.rectSolid(gx-tick,gy,tick*2.f+lineW,lineW,tickCol);
            b.rectSolid(gx,gy-tick,lineW,tick*2.f+lineW,tickCol);
        }
    }
    b.flush(canvas);
}

void heroScrim(UCanvas* canvas,float clipW,float clipH,float scale,float ox,float oy,float darkness) {
    if (!canvas || clipW<=0 || clipH<=0) return;
    darkness=FMath::Clamp(darkness,0.f,1.f);
    ShapeBatch b;
    // Top bar atmospheric fade
    b.rectGrad(0,0,clipW,FMath::Max(145.f*scale,oy+135.f*scale),
               srgb(7,12,19,uint8(232*darkness)),srgb(7,12,19,uint8(120*darkness)));
    // Full cinematic dark veil (lighter on upper-right where hero art breathes, deeper on left/bottom for text contrast)
    const FLinearColor tl=srgb(8,14,22,uint8(186*darkness));
    const FLinearColor tr=srgb(8,15,24,uint8(142*darkness));
    const FLinearColor bl=srgb(6,11,18,uint8(232*darkness));
    const FLinearColor br=srgb(7,13,20,uint8(216*darkness));
    b.quad({0,0},{clipW,0},{clipW,clipH},{0,clipH},tl,tr,br,bl);
    // Soft aqua-mint bottom-left ambient rim
    const FLinearColor accent=srgb(42,226,180,uint8(22*darkness));
    const FLinearColor zero=srgb(42,226,180,0);
    b.quad({0,clipH},{clipW*.55f,clipH},{clipW*.3f,clipH*.62f},{0,clipH*.58f},accent,zero,zero,zero);
    // Faint tactical coordinate grid overlay
    const float step=80.f*scale;
    const FLinearColor gridLine=srgb(170,216,236,9);
    const float lineW=FMath::Max(1.f,.85f*scale);
    for (float gx=ox; gx<=ox+1280.f*scale+.5f; gx+=step) b.rectSolid(gx,0,lineW,clipH,gridLine);
    for (float gy=oy; gy<=oy+720.f*scale+.5f; gy+=step) b.rectSolid(0,gy,clipW,lineW,gridLine);
    b.flush(canvas);
}

void centeredText(UCanvas* canvas,UFont* font,menu::Rect area,const char* str,float size,FLinearColor color,bool shadow,float scale,float ox,float oy) {
    static const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
    if (noText || !canvas || !font || !str || !*str) return;
    auto fontInfo=font->GetLegacySlateFontInfo();
    fontInfo.Size=FMath::Max(1.f,fontInfo.Size*size*scale/21.f);
    const FVector2D center(ox+(area.x+area.w*.5f)*scale,oy+(area.y+area.h*.5f)*scale);
    FCanvasTextItem item(center,FText::FromString(UTF8_TO_TCHAR(str)),fontInfo,color);
    item.bCentreX=true;
    item.bCentreY=true;
    if (shadow) item.EnableShadow(FLinearColor(0.f,0.f,0.f,.62f),FVector2D(FMath::Max(1.f,scale),FMath::Max(1.f,scale)));
    canvas->DrawItem(item);
}
}
