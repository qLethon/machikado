#include "MapwarGame.h"

namespace {
constexpr district::WeaponVariant variants[]={
    district::WeaponVariant::Starter,district::WeaponVariant::Quick,
    district::WeaponVariant::Custom,district::WeaponVariant::Heavy
};
constexpr int slotCount=int(district::weapons.size());

using menu::Glyph;
using menu::Ink;
constexpr Glyph modelIcons[]={Glyph::Starter,Glyph::Light,Glyph::Balanced,Glyph::Heavy};
constexpr Ink modelInks[]={Ink::SubInk,Ink::CyanInk,Ink::Background,Ink::Pink};
struct EquipmentMetric { Glyph icon; const char* name; Ink ink; };
constexpr EquipmentMetric metrics[]={
    {Glyph::Power,"威力",Ink::Orange},{Glyph::Speed,"連射",Ink::LimeInk},
    {Glyph::Control,"取り回し",Ink::Seafoam},{Glyph::Ammo,"装弾数",Ink::Pink}
};

int modelCount(district::Weapon slot) {
    return std::count_if(std::begin(variants),std::end(variants),
        [slot](auto v){ return district::weaponVariantAvailable(slot,v); });
}

float readySeconds(const district::WeaponDefinition& model) {
    return model.stats.drawSeconds()+model.behavior.heat.warmupSeconds;
}

using Scores=std::array<float,UE_ARRAY_COUNT(metrics)>;
Scores comparisonScores(const district::WeaponDefinition& model) {
    return {float(model.stats.damage),1.f/model.stats.interval,1.f/readySeconds(model),float(model.ammo.capacity)};
}

void equipmentAction(const menu::Canvas& ui,menu::Rect r,Glyph glyph,const char* caption,const char* key,bool primary) {
    ui.action(r,glyph,caption,key,primary ? menu::Style::Primary : menu::Style::Quiet);
}
}

bool AMapwarController::EquipmentInput(float x,float y,bool click) {
    using namespace district;
    const bool title=Game.screen==Screen::Start;
    const bool lobby=Game.screen==Screen::Map && (Room.Stage==ERoomStage::Offline || Room.Stage==ERoomStage::Lobby);
    if ((!title && !lobby) || (title && Room.Stage!=ERoomStage::Offline)) { EquipmentOpen=false; return false; }
    const auto pressed=[&](FKey key) { return WasInputKeyJustPressed(key); };
    const auto hit=[&](menu::Rect rect) { return click && rect.contains(x,y); };
    if (!EquipmentOpen) {
        const bool team=!title && Room.Stage==ERoomStage::Lobby && district::teamMode(Game.mode);
        if (!pressed(EKeys::E) && !hit(title ? menu::equipmentStart : team ? menu::equipmentTeam : menu::equipmentLobby)) return false;
        PendingEquipment=Room.LocalLoadout();
        EquipmentSlot=int(Game.weapon);
        EquipmentNotice.Reset();
        EquipmentOpen=true;
        return true;
    }
    if (pressed(EKeys::Escape) || hit(menu::equipmentBack)) { EquipmentOpen=false; return true; }
    if (pressed(EKeys::Enter) || hit(menu::equipmentApply)) {
        if (PendingEquipment!=Room.LocalLoadout()) {
            if (!Profiles.SaveEquipment(PendingEquipment)) {
                EquipmentNotice=TEXT("装備を保存できませんでした。もう一度お試しください。");
                MenuFeedback.report(menufeedback::Event::Rejected);
                return true;
            }
            Game.setLoadout(PendingEquipment);
            Room.SelectLoadout(PendingEquipment);
            MenuFeedback.report(menufeedback::Event::Saved);
        } else MenuFeedback.report(menufeedback::Event::Applied);
        EquipmentOpen=false;
        return true;
    }
    const FKey categoryKeys[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,EKeys::Six,EKeys::Seven};
    static_assert(UE_ARRAY_COUNT(categoryKeys)==slotCount);
    for (int slot=0;slot<slotCount;++slot) {
        if (pressed(categoryKeys[slot]) || hit(menu::equipmentCategory(slot))) { EquipmentSlot=slot; return true; }
    }
    if (pressed(EKeys::Up)) EquipmentSlot=(EquipmentSlot+slotCount-1)%slotCount;
    if (pressed(EKeys::Down)) EquipmentSlot=(EquipmentSlot+1)%slotCount;
    const auto weapon=static_cast<Weapon>(EquipmentSlot);
    auto& choice=PendingEquipment[EquipmentSlot];
    const int step=int(pressed(EKeys::Right))-int(pressed(EKeys::Left));
    if (step) {
        int index=int(choice);
        do { index=(index+step+UE_ARRAY_COUNT(variants))%UE_ARRAY_COUNT(variants); }
        while (!weaponVariantAvailable(weapon,variants[index]));
        choice=variants[index];
    }
    const int count=modelCount(weapon);
    int row=0;
    for (const auto variant:variants) {
        if (!weaponVariantAvailable(weapon,variant)) continue;
        if (hit(menu::equipmentChoice(row,count))) choice=variant;
        ++row;
    }
    return true;
}

void AMapwarHUD::DrawEquipment(const AMapwarController& pc,const menu::Canvas& ui) {
    using namespace district;
    using menu::SurfaceKind;
    const auto slot=static_cast<Weapon>(pc.EquipmentSlot);
    const auto active=pc.Room.LocalLoadout()[pc.EquipmentSlot];
    const auto pending=pc.PendingEquipment[pc.EquipmentSlot];

    // Theme 02: Pop Street Armory Top Bar (Electric Lime Title Box + Dark TP Pill)
    ui.panelBox({96,16,332,56},SurfaceKind::Primary,Ink::Background,14.f);
    ui.tag({110,33,92,22},"TOY ARMORY",Ink::Background,Ink::Mint);
    ui.text(212,26,25,"そうびセレクト！",Ink::Background);
    ui.panelBox({916,24,308,40},SurfaceKind::Keycap,Ink::Background,20.f);
    ui.symbol({932,34,20,20},Glyph::Person,Ink::Mint);
    const FString playerBanner=FString::Printf(TEXT("%s  ・  %lld TP"),*pc.Profiles.Current.Name,pc.Profiles.ToyPoints);
    ui.text(960,34,15,TCHAR_TO_UTF8(*playerBanner),Ink::Mint);

    // 7 Toy Cassette Category Tabs (02-pop-armory.png)
    for (int i=0;i<slotCount;++i) {
        const auto r=menu::equipmentCategory(i);
        const bool selected=pc.EquipmentSlot==i;
        const bool hover=r.contains(ui.mouseX,ui.mouseY);
        ui.panelBox(r,selected ? SurfaceKind::CardActive : hover ? SurfaceKind::CardHot : SurfaceKind::Card,
                    selected ? Ink::Pink : Ink::Seafoam,13.f);
        const char shortcut[]={char('1'+i),0};
        ui.text(r.x+8,r.y+5,12,shortcut,Ink::Pink);
        ui.weaponArt({r.x+20,r.y+6,r.w-28,54},i,int(pc.PendingEquipment[i]));
        ui.centered({r.x+4,r.y+63,r.w-8,22},weapons[i].categoryName,13,Ink::Background);
    }

    // Category Title & Metric Legend on Deep Plum Backdrop
    ui.tag({56,188,150,24},weapons[pc.EquipmentSlot].categoryName,Ink::Seafoam,Ink::Background);
    for (int i=0;i<UE_ARRAY_COUNT(metrics);++i) {
        const auto& metric=metrics[i];
        const float x=658.f+i*145.f;
        ui.panelBox({x-6,186,134,26},SurfaceKind::Keycap,Ink::Background,13.f);
        ui.symbol({x+2,190,18,18},metric.icon,metric.ink==Ink::LimeInk ? Ink::Mint : metric.ink);
        ui.text(x+26,190,13,metric.name,Ink::Paper);
    }

    Scores best{};
    for (const auto v:variants) {
        if (!weaponVariantAvailable(slot,v)) continue;
        const auto value=comparisonScores(weaponDefinition(slot,v));
        for (size_t i=0;i<best.size();++i) best[i]=std::max(best[i],value[i]);
    }
    const int count=modelCount(slot);
    int index=0;
    for (const auto v:variants) {
        if (!weaponVariantAvailable(slot,v)) continue;
        const auto r=menu::equipmentChoice(index++,count);
        const auto& model=weaponDefinition(slot,v);
        const bool selected=v==pending;
        const bool hover=r.contains(ui.mouseX,ui.mouseY);
        // Theme 02: Pop Variant Sticker (Cream unselected, Electric Lime + Hot Pink hard shadow selected!)
        ui.panelBox(r,selected ? SurfaceKind::CardActive : hover ? SurfaceKind::CardHot : SurfaceKind::Card,
                    selected ? Ink::Pink : Ink::Seafoam,16.f);
        ui.symbol({r.x+16,r.y+13,24,24},modelIcons[int(v)],selected ? Ink::Background : modelInks[int(v)]);
        const FString name=UTF8_TO_TCHAR(model.stats.name);
        const int separator=name.Find(TEXT("・"));
        const FString family=separator==INDEX_NONE ? name : name.Left(separator);
        ui.text(r.x+46,r.y+13,19,TCHAR_TO_UTF8(*family),Ink::Background);
        if (v==active) {
            ui.panelBox({r.x+r.w-70,r.y+12,58,24},SurfaceKind::Keycap,Ink::Background,12.f);
            ui.symbol({r.x+r.w-64,r.y+15,18,18},Glyph::Check,Ink::Mint);
            ui.text(r.x+r.w-42,r.y+16,11,"OK!",Ink::Mint);
        }
        // Dark Plum Showcase Box inside card (02-pop-armory.png: .pop-vs-art)
        ui.panelBox({r.x+12,r.y+44,r.w-24,96},SurfaceKind::DarkPanel,Ink::Background,11.f);
        ui.weaponArt({r.x+18,r.y+48,r.w-36,88},pc.EquipmentSlot,int(v));
        const auto values=comparisonScores(model);
        for (int i=0;i<UE_ARRAY_COUNT(metrics);++i) {
            const float y=r.y+152+i*26.f;
            const auto& metric=metrics[i];
            ui.symbol({r.x+16,y,18,18},metric.icon,selected && metric.ink==Ink::Seafoam ? Ink::CyanInk : metric.ink);
            if (best[i]>0)
                ui.meter({r.x+44,y+4,r.w-60,10},values[i]/best[i],metric.ink,1);
            else ui.text(r.x+44,y,14,"—",Ink::SubInk);
        }
    }

    // Bottom Specs Cream Sticker Bar (02-pop-armory.png: .pop-armory-foot + stat bubbles)
    const auto& model=weaponDefinition(slot,pending);
    ui.panelBox({56,505,1168,97},SurfaceKind::Panel,Ink::Background,16.f);
    ui.tag({74,515,72,20},"SPECS",Ink::Pink,Ink::Paper);
    ui.text(156,513,22,model.stats.name,Ink::Background);
    const char* damageLabel=isLauncher(slot) ? "爆風中心" : slot==Weapon::Rifle ? "スコープ胴" :
        slot==Weapon::Shotgun || slot==Weapon::Gatling ? "胴・全粒" : "胴";
    const FString values[]={
        FString::Printf(TEXT("%s %d"),UTF8_TO_TCHAR(damageLabel),model.stats.damage),
        FString::Printf(TEXT("%.2f 秒間隔"),model.stats.interval),
        FString::Printf(TEXT("%s %.2f 秒"),slot==Weapon::Spade ? TEXT("攻撃まで") : TEXT("初弾まで"),readySeconds(model)),
        slot==Weapon::Spade ? FString(TEXT("弾薬不要")) : FString::Printf(TEXT("%d / %d"),model.ammo.capacity,model.ammo.reserve)
    };
    for (int i=0;i<UE_ARRAY_COUNT(metrics);++i) {
        const float x=436.f+i*192.f;
        ui.panelBox({x-8,512,182,34},SurfaceKind::Recessed,Ink::Background,10.f);
        ui.symbol({x,518,20,20},metrics[i].icon,metrics[i].ink==Ink::Seafoam ? Ink::CyanInk : metrics[i].ink);
        ui.text(x+26,520,14,TCHAR_TO_UTF8(*values[i]),Ink::Background);
    }

    FString detail=FString::Printf(TEXT("取り出し %.2f 秒"),model.stats.drawSeconds());
    if (model.ammo.reloadSeconds>0)
        detail+=FString::Printf(TEXT("   装填 %.2f 秒"),model.ammo.reloadSeconds);
    if (slot==Weapon::Gatling) {
        detail+=FString::Printf(TEXT("   予熱 %.2f 秒   回転中 %.2f m/s"),
            model.behavior.heat.warmupSeconds,model.stats.movement.activeSpeedCap);
    } else if (isLauncher(slot)) {
        detail+=FString::Printf(TEXT("   直撃 %d   爆風半径 %.2f m"),directHitDamage(slot,pending),model.stats.radius);
        if (slot==Weapon::Grenade)
            detail+=FString::Printf(TEXT("   地形接触後 %.2f 秒で起爆（直撃は即時）"),model.behavior.projectile.fuseSeconds);
        else detail+=TEXT("   着弾時に起爆");
    } else if (slot==Weapon::Rifle || slot==Weapon::MachineGun) {
        detail+=FString::Printf(TEXT("   頭部威力 %d"),model.stats.headDamage());
    } else if (slot==Weapon::Shotgun) {
        detail+=FString::Printf(TEXT("   散弾 %d 粒"),model.behavior.pellets);
    } else if (slot==Weapon::Spade) {
        detail+=FString::Printf(TEXT("   強攻撃 %d"),model.behavior.heavyDamage);
    }
    ui.text(74,562,15,pc.EquipmentNotice.IsEmpty() ? TCHAR_TO_UTF8(*detail) : TCHAR_TO_UTF8(*pc.EquipmentNotice),
            pc.EquipmentNotice.IsEmpty() ? Ink::SubInk : Ink::Orange);
    equipmentAction(ui,menu::equipmentBack,Glyph::Back,"もどる","Esc",false);
    ui.panelBox({352,636,304,32},SurfaceKind::Keycap,Ink::Background,16.f);
    ui.centered({352,636,304,32},"1–7  武器種     ← →  型番",13,Ink::Mint);
    equipmentAction(ui,menu::equipmentApply,Glyph::Check,"これで決定！","Enter",true);
}
