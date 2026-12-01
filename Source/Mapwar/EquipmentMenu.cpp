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
constexpr Ink modelInks[]={Ink::Paper,Ink::Mint,Ink::Seafoam,Ink::Orange};
struct EquipmentMetric { Glyph icon; const char* name; Ink ink; };
constexpr EquipmentMetric metrics[]={
    {Glyph::Power,"威力",Ink::Orange},{Glyph::Speed,"連射",Ink::Mint},
    {Glyph::Control,"取り回し",Ink::Seafoam},{Glyph::Ammo,"装弾数",Ink::Paper}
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
    ui.panelBox({0,0,1280,80},SurfaceKind::HudGlass,Ink::Mint,0.f);
    ui.box({56,34,4,28},Ink::Mint);
    ui.symbol({70,31,34,34},Glyph::Equipment,Ink::Mint);
    ui.text(114,31,29,"装備",Ink::Paper);
    ui.panelBox({942,30,282,36},SurfaceKind::Recessed,Ink::Mint,7.f);
    ui.symbol({956,38,20,20},Glyph::Person,Ink::Mint);
    ui.text(986,38,15,TCHAR_TO_UTF8(*pc.Profiles.Current.Name),Ink::Paper);

    for (int i=0;i<slotCount;++i) {
        const auto r=menu::equipmentCategory(i);
        const bool selected=pc.EquipmentSlot==i;
        const bool hover=r.contains(ui.mouseX,ui.mouseY);
        ui.panelBox(r,selected ? SurfaceKind::CardActive : hover ? SurfaceKind::CardHot : SurfaceKind::Card,Ink::Mint,7.f);
        if (selected) ui.box({r.x+8,r.y+r.h-4,r.w-16,4},Ink::Mint);
        const char shortcut[]={char('1'+i),0};
        ui.badge({r.x+7,r.y+6,20,18},shortcut,false);
        ui.weaponArt({r.x+20,r.y+6,r.w-28,52},i,int(pc.PendingEquipment[i]));
        ui.centered({r.x+4,r.y+62,r.w-8,22},weapons[i].categoryName,14,selected ? Ink::Mint : Ink::Muted);
    }

    ui.box({56,191,4,22},Ink::Mint);
    ui.text(68,187,22,weapons[pc.EquipmentSlot].categoryName,Ink::Paper);
    for (int i=0;i<UE_ARRAY_COUNT(metrics);++i) {
        const auto& metric=metrics[i];
        const float x=658.f+i*145.f;
        ui.symbol({x,192,19,19},metric.icon,metric.ink);
        ui.text(x+27,192,14,metric.name,Ink::Muted);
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
        ui.panelBox(r,selected ? SurfaceKind::CardActive : hover ? SurfaceKind::CardHot : SurfaceKind::Card,Ink::Mint,9.f);
        if (selected) {
            ui.box({r.x+10,r.y,r.w-20,3},Ink::Mint);
            ui.frameAccent({r.x+4,r.y+4,r.w-8,r.h-8},Ink::Mint,true);
        }
        ui.panelBox({r.x+8,r.y+8,r.w-16,136},SurfaceKind::Recessed,selected ? Ink::Mint : Ink::Grid,7.f);
        ui.symbol({r.x+16,r.y+15,26,26},modelIcons[int(v)],modelInks[int(v)]);
        const FString name=UTF8_TO_TCHAR(model.stats.name);
        const int separator=name.Find(TEXT("・"));
        const FString family=separator==INDEX_NONE ? name : name.Left(separator);
        ui.text(r.x+49,r.y+15,19,TCHAR_TO_UTF8(*family),selected ? Ink::Mint : Ink::Paper);
        if (v==active) {
            ui.panelBox({r.x+r.w-44,r.y+13,30,30},SurfaceKind::Primary,Ink::Mint,6.f);
            ui.symbol({r.x+r.w-40,r.y+17,22,22},Glyph::Check,Ink::Background);
        }
        ui.weaponArt({r.x+18,r.y+46,r.w-36,94},pc.EquipmentSlot,int(v));
        const auto values=comparisonScores(model);
        for (int i=0;i<UE_ARRAY_COUNT(metrics);++i) {
            const float y=r.y+155+i*25.f;
            const auto& metric=metrics[i];
            ui.symbol({r.x+17,y,18,18},metric.icon,metric.ink);
            if (best[i]>0)
                ui.meter({r.x+49,y+5,r.w-68,8},values[i]/best[i],metric.ink);
            else ui.text(r.x+49,y,14,"—",Ink::Muted);
        }
    }

    const auto& model=weaponDefinition(slot,pending);
    ui.panelBox({56,505,1168,97},SurfaceKind::Panel,Ink::Mint,9.f);
    ui.box({56,513,4,81},Ink::Mint);
    ui.text(76,516,22,model.stats.name,Ink::Paper);
    const char* damageLabel=isLauncher(slot) ? "爆風中心" : slot==Weapon::Rifle ? "スコープ胴" :
        slot==Weapon::Shotgun || slot==Weapon::Gatling ? "胴・全粒" : "胴";
    const FString values[]={
        FString::Printf(TEXT("%s %d"),UTF8_TO_TCHAR(damageLabel),model.stats.damage),
        FString::Printf(TEXT("%.2f 秒間隔"),model.stats.interval),
        FString::Printf(TEXT("%s %.2f 秒"),slot==Weapon::Spade ? TEXT("攻撃まで") : TEXT("初弾まで"),readySeconds(model)),
        slot==Weapon::Spade ? FString(TEXT("弾薬不要")) : FString::Printf(TEXT("%d ／ %d"),model.ammo.capacity,model.ammo.reserve)
    };
    for (int i=0;i<UE_ARRAY_COUNT(metrics);++i) {
        const float x=429.f+i*194.f;
        ui.panelBox({x-8,514,184,32},SurfaceKind::Recessed,metrics[i].ink,6.f);
        ui.symbol({x,519,21,21},metrics[i].icon,metrics[i].ink);
        ui.text(x+28,521,15,TCHAR_TO_UTF8(*values[i]),Ink::Paper);
    }

    FString detail=FString::Printf(TEXT("取り出し %.2f 秒"),model.stats.drawSeconds());
    if (model.ammo.reloadSeconds>0)
        detail+=FString::Printf(TEXT("　　装填 %.2f 秒"),model.ammo.reloadSeconds);
    if (slot==Weapon::Gatling) {
        detail+=FString::Printf(TEXT("　　予熱 %.2f 秒　　回転中 %.2f m/s"),
            model.behavior.heat.warmupSeconds,model.stats.movement.activeSpeedCap);
    } else if (isLauncher(slot)) {
        detail+=FString::Printf(TEXT("　　直撃 %d　　爆風半径 %.2f m"),directHitDamage(slot,pending),model.stats.radius);
        if (slot==Weapon::Grenade)
            detail+=FString::Printf(TEXT("　　地形接触後 %.2f 秒で起爆（直撃は即時）"),model.behavior.projectile.fuseSeconds);
        else detail+=TEXT("　　着弾時に起爆");
    } else if (slot==Weapon::Rifle || slot==Weapon::MachineGun) {
        detail+=FString::Printf(TEXT("　　頭部威力 %d"),model.stats.headDamage());
    } else if (slot==Weapon::Shotgun) {
        detail+=FString::Printf(TEXT("　　散弾 %d 粒"),model.behavior.pellets);
    } else if (slot==Weapon::Spade) {
        detail+=FString::Printf(TEXT("　　強攻撃 %d"),model.behavior.heavyDamage);
    }
    ui.text(76,560,15,pc.EquipmentNotice.IsEmpty() ? TCHAR_TO_UTF8(*detail) : TCHAR_TO_UTF8(*pc.EquipmentNotice),
            pc.EquipmentNotice.IsEmpty() ? Ink::Muted : Ink::Orange);
    equipmentAction(ui,menu::equipmentBack,Glyph::Back,"戻る","Esc",false);
    ui.text(364,644,15,"1–7  武器種　　　← →  型番",Ink::Muted);
    equipmentAction(ui,menu::equipmentApply,Glyph::Check,"装備を確定","Enter",true);
}
