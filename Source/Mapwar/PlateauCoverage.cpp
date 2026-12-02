#include "PlateauCoverage.h"
#include "PinMap.h"
#include "Algo/BinarySearch.h"
#include "HAL/FileManager.h"
#include "Serialization/Archive.h"
#include "Misc/Paths.h"

namespace pinmap {
namespace {
constexpr int overviewRadius = 4;
}

const PlateauCoverage& PlateauCoverage::get() {
    static const PlateauCoverage Coverage;
    return Coverage;
}

PlateauCoverage::PlateauCoverage() {
    const FString path = FPaths::ProjectContentDir() / TEXT("District/plateau-detail-coverage.bin");
    if (!FPaths::FileExists(path)) return;
    TUniquePtr<FArchive> file(IFileManager::Get().CreateFileReader(*path));
    if (!file || file->TotalSize() < 16) return;
    char magic[4];
    int32 count;
    file->Serialize(magic,4);
    *file << DetailRows << DetailColumns << count;
    static_assert(sizeof(DetailRun)==16);
    if (FMemory::Memcmp(magic,"MPC3",4) || DetailRows <= 0 || DetailRows > 10000 ||
        DetailColumns <= 0 || DetailColumns > 10000 || count <= 0 || count > (MAX_int32-16)/16 ||
        file->TotalSize() != 16 + int64(count)*16) return;
    Details.SetNumUninitialized(count);
    file->Serialize(Details.GetData(),int64(count)*16);
    if (file->IsError()) { Details.Empty(); return; }
    DetailWest = Details[0].West;
    for (int i=0; i<count; ++i) {
        const auto& r = Details[i];
        if (r.Row < 0 || r.Row >= 85*DetailRows || r.West < 0 || r.East > 80*DetailColumns ||
            r.West >= r.East || r.Flags < 1 || r.Flags > 15 ||
            (i && (r.Row < Details[i-1].Row || (r.Row == Details[i-1].Row && r.West < Details[i-1].East)))) {
            Details.Empty();
            return;
        }
        DetailWest = FMath::Min(DetailWest,r.West);
        DetailEast = FMath::Max(DetailEast,r.East);
    }
}

int PlateauCoverage::detailFlagsAt(double lat, double lon) const {
    if (!available()) return -1;
    if (!std::isfinite(lat) || !std::isfinite(lon) || lat < 0 || lat > 85 || lon < 100 || lon > 180) return 0;
    const int row = FMath::FloorToInt(lat*DetailRows + 1.e-10);
    const int col = FMath::FloorToInt((lon-100.)*DetailColumns + 1.e-10);
    for (int i=Algo::LowerBoundBy(Details,row,&DetailRun::Row); i<Details.Num() && Details[i].Row==row; ++i) {
        if (col < Details[i].West) break;
        if (col < Details[i].East) return Details[i].Flags;
    }
    return 0;
}

TArray<FColor> PlateauCoverage::overviewMask(int zoom,int tileX,int tileY,CoverageLayer layer) const {
    // Cluster in global map pixels. Tiles share the same anchors, including dots on their edges.
    constexpr int cell = 16, size = 256;
    auto& overview = Overviews[zoom][int(layer)];
    std::call_once(overview.Init,[&] {
        const double scale = double(size << zoom);
        const int flag = 1 << int(layer);
        struct Hit {
            int Count = 0, Row = 0, Column = 0;
            double Nearest = TNumericLimits<double>::Max();
        };
        TMap<FIntPoint,Hit> hits;
        int lastRow = INDEX_NONE, y = 0;
        double worldY = 0.;
        for (const auto& run : Details) {
            if (!(run.Flags & flag)) continue;
            if (run.Row != lastRow) {
                lastRow = run.Row;
                worldY = mercator((run.Row+.5)/DetailRows)*scale;
                y = FMath::FloorToInt(worldY);
            }
            for (int col=run.West; col<run.East; ++col) {
                const double worldX = ((col+.5)/DetailColumns + 280.) / 360. * scale;
                const int x = FMath::FloorToInt(worldX);
                auto& hit = hits.FindOrAdd(FIntPoint(x,y));
                ++hit.Count;
                const double distance = FMath::Square(worldX-x-.5) + FMath::Square(worldY-y-.5);
                if (distance < hit.Nearest) {
                    hit.Nearest = distance;
                    hit.Row = run.Row;
                    hit.Column = col;
                }
            }
        }
        struct Cluster {
            FVector2D WeightedPosition = FVector2D::ZeroVector;
            int Count = 0;
            double Best = TNumericLimits<double>::Max();
            FIntPoint Anchor = FIntPoint::ZeroValue;
        };
        TMap<FIntPoint,Cluster> clusters;
        for (const auto& hit : hits) {
            auto& cluster = clusters.FindOrAdd(hit.Key/cell);
            cluster.WeightedPosition += FVector2D(hit.Key) * hit.Value.Count;
            cluster.Count += hit.Value.Count;
        }
        for (const auto& hit : hits) {
            auto& cluster = clusters.FindChecked(hit.Key/cell);
            const double distance = FVector2D::DistSquared(FVector2D(hit.Key),cluster.WeightedPosition/cluster.Count);
            if (distance < cluster.Best || (distance == cluster.Best &&
                (hit.Key.Y < cluster.Anchor.Y || (hit.Key.Y == cluster.Anchor.Y && hit.Key.X < cluster.Anchor.X)))) {
                cluster.Best = distance;
                cluster.Anchor = hit.Key;
            }
        }
        TArray<Cluster> candidates;
        clusters.GenerateValueArray(candidates);
        candidates.Sort([](const Cluster& a,const Cluster& b) {
            if (a.Count != b.Count) return a.Count > b.Count;
            return a.Anchor.Y != b.Anchor.Y ? a.Anchor.Y < b.Anchor.Y : a.Anchor.X < b.Anchor.X;
        });
        for (const auto& c : candidates) {
            // Adjacent grid squares can choose nearly the same real location.
            if (overview.Points.ContainsByPredicate([&](const OverviewPoint& p) {
                return (p.Pixel-c.Anchor).SizeSquared() < 9*9;
            })) continue;
            const auto& hit = hits.FindChecked(c.Anchor);
            overview.Points.Add({c.Anchor,hit.Row,hit.Column});
        }
        overview.Ready.store(true,std::memory_order_release);
    });
    TArray<FColor> pixels;
    for (const auto& point : overview.Points) {
        const FIntPoint p = point.Pixel - FIntPoint(tileX*size,tileY*size);
        if (p.X < -overviewRadius || p.Y < -overviewRadius || p.X >= size+overviewRadius || p.Y >= size+overviewRadius) continue;
        if (pixels.IsEmpty()) pixels.Init(FColor::Transparent,size*size);
        for (int y=FMath::Max(0,p.Y-overviewRadius); y<=FMath::Min(size-1,p.Y+overviewRadius); ++y) {
            for (int x=FMath::Max(0,p.X-overviewRadius); x<=FMath::Min(size-1,p.X+overviewRadius); ++x) {
                const int d2 = (x-p.X)*(x-p.X) + (y-p.Y)*(y-p.Y);
                if (d2 > overviewRadius*overviewRadius) continue;
                FColor color = d2<=4 ? FColor(8,174,146) : d2<=8 ? FColor(232,255,247) : FColor(15,61,60);
                color.A = uint8(FMath::RoundToInt(255.f*FMath::Clamp(overviewRadius+.25f-FMath::Sqrt(float(d2)),0.f,1.f)));
                pixels[y*size+x] = color;
            }
        }
    }
    return pixels;
}

bool PlateauCoverage::snapOverview(int zoom,CoverageLayer layer,double& latitude,double& longitude) const {
    if (zoom<0 || zoom>coveragePointZoom || (layer!=CoverageLayer::Lod2 && layer!=CoverageLayer::Lod3) ||
        !std::isfinite(latitude) || !std::isfinite(longitude) || FMath::Abs(latitude)>85. || FMath::Abs(longitude)>180.) return false;
    const auto& overview = Overviews[zoom][int(layer)];
    if (!overview.Ready.load(std::memory_order_acquire)) return false;
    const double scale = double(256<<zoom);
    const FIntPoint pixel(FMath::FloorToInt((longitude+180.)/360.*scale),FMath::FloorToInt(mercator(latitude)*scale));
    for (const auto& point : overview.Points) {
        const FIntPoint delta = point.Pixel-pixel;
        if (FMath::Abs(delta.X)>overviewRadius || FMath::Abs(delta.Y)>overviewRadius ||
            delta.SizeSquared()>overviewRadius*overviewRadius) continue;
        latitude = (point.Row+.5)/DetailRows;
        longitude = 100. + (point.Column+.5)/DetailColumns;
        return true;
    }
    return false;
}

TArray<FColor> PlateauCoverage::tileMask(int zoom, int tileX, int tileY, CoverageLayer layer) const {
    if (!available() || zoom < 0 || zoom > 18) return {};
    constexpr int size = 256;
    const int count = 1 << zoom;
    if (tileX < 0 || tileX >= count || tileY < 0 || tileY >= count) return {};
    if (zoom <= coveragePointZoom) return overviewMask(zoom,tileX,tileY,layer);
    const double west = (double(tileX) / count * 360. - 280.) * DetailColumns;
    const double east = west + 360. / count * DetailColumns;
    if (west >= DetailEast || east <= DetailWest) return {};
    const int south = FMath::FloorToInt(north(double(tileY + 1) / count) * DetailRows);
    const int last = FMath::CeilToInt(north(double(tileY) / count) * DetailRows);
    if (south > Details.Last().Row || last <= Details[0].Row) return {};

    // Accumulate covered pixel area. At country scale several whole rows can fit in one pixel.
    TArray<float> areas;
    int currentRow = INDEX_NONE;
    double top = 0., bottom = 0.;
    const auto pixelY = [&](int row) {
        return std::clamp((mercator(double(row) / DetailRows) * count - tileY) * size, 0., double(size));
    };
    const auto pixelX = [&](int column) {
        return std::clamp((column - west) / (east - west) * size, 0., double(size));
    };
    const int bit = 1 << int(layer);
    for (int i = Algo::LowerBoundBy(Details, south, &DetailRun::Row); i < Details.Num() && Details[i].Row < last; ++i) {
        const DetailRun& r = Details[i];
        if (!(r.Flags & bit) || r.East <= west || r.West >= east) continue;
        if (r.Row != currentRow) {
            currentRow = r.Row;
            top = pixelY(r.Row + 1);
            bottom = pixelY(r.Row);
        }
        const double left = pixelX(r.West), right = pixelX(r.East);
        if (bottom <= top || right <= left) continue;
        if (areas.IsEmpty()) areas.SetNumZeroed(size * size);
        for (int y = FMath::FloorToInt(top); y < FMath::CeilToInt(bottom); ++y) {
            const double height = std::min(y + 1., bottom) - std::max(double(y), top);
            for (int x = FMath::FloorToInt(left); x < FMath::CeilToInt(right); ++x) {
                const double width = std::min(x + 1., right) - std::max(double(x), left);
                areas[y * size + x] += float(width * height);
            }
        }
    }
    TArray<FColor> pixels;
    pixels.SetNumUninitialized(areas.Num());
    for (int i = 0; i < areas.Num(); ++i) {
        pixels[i] = coverageDetailed;
        const float area = FMath::Sqrt(FMath::Min(1.f,areas[i]));
        // A photographed building can be much smaller than one pixel on a national map.
        const float opacity = zoom <= 10 && area > 0 ? 78.f + 70.f*area : 148.f*area;
        pixels[i].A = uint8(FMath::RoundToInt(opacity));
    }
    return pixels;
}

void drawCoverageLegend(const Picker& p, const menu::Canvas& ui) {
    using C = menu::Ink;
    using G = menu::Glyph;
    const bool overview = !p.tiles.empty() && p.tiles.front().z <= coveragePointZoom;
    // Theme 02: Pop Layer Sticker Dock (#FFFDF5 cream dock, active layer = #14121F ink + #C8FF00 lime)
    ui.panelBox({350,521,424,165},menu::SurfaceKind::HudGlass,C::Background,15.f);
    ui.tag({362,529,138,20},"PLATEAU 収録範囲",C::Background,C::Mint);
    ui.text(512,531,12,overview ? "点の周辺に収録あり" : "広域は約30 m区画",C::SubInk);
    const char* names[] = {"LOD2","外壁写真","地形・道路","LOD3以上"};
    const G pictures[]{G::House,G::Facade,G::Terrain,G::City};
    const char* keys[] = {"屋根などを立体化した建物 (最大LOD2)","外壁写真が付いている建物","立体道路 (LOD3)",
                          "外壁の細部を立体化した建物 (LOD3以上)"};
    const int selected = int(p.coverageLayer);
    for (int i=0; i<coverageLayerCount; ++i) {
        const auto button = coverageButton(i);
        const bool hot=button.contains(ui.mouseX,ui.mouseY);
        ui.panelBox(button,i==selected ? menu::SurfaceKind::DarkCard : hot ? menu::SurfaceKind::CardHot : menu::SurfaceKind::Card,
                    i==selected ? C::Pink : C::Seafoam,11.f);
        ui.symbol({button.x+34,button.y+6,30,30},pictures[i],i==selected ? C::Mint : C::CyanInk);
        if (selected==i) ui.symbol({button.x+76,button.y+5,16,16},G::Check,C::Mint);
        ui.centered({button.x+2,button.y+40,button.w-4,19},names[i],12,i==selected ? C::Mint : C::Background);
    }
    ui.box({361,637,13,13}, C::CoverageDetailed);
    ui.text(381,633,14,keys[selected],C::Background);
    if (p.coverageLayer == CoverageLayer::Ground && !overview) {
        ui.box({527,637,13,13}, C::CoverageBasic);
        ui.text(547,633,14,"測量地形 (ピン周辺)",C::Background);
    }
    if (!p.indexAvailable) ui.text(361,667,12,p.indexChecked ? "広域の収録範囲は未確認" : "広域の収録範囲を読込中…",C::SubInk);
    else if (overview) {
        const bool snap = !p.busy && p.use!=Use::RoomGuest && (p.coverageLayer==CoverageLayer::Lod2 || p.coverageLayer==CoverageLayer::Lod3);
        ui.text(361,667,12,snap ? "点を押すと収録地点にピン　拡大で範囲を表示" : "拡大すると収録範囲を表示",C::SubInk);
    }
    else if (p.surveyState == SurveyState::Ready)
        ui.text(361,667,12,"ピンの500 m四方は実形状を表示",C::SubInk);
    if (!p.pinned) return;
    char label[120];
    if (p.surveyState == SurveyState::Ready) {
        if (p.coverageLayer == CoverageLayer::Ground) {
            std::snprintf(label,sizeof(label),"立体道路 %s ／ 測量地形 %s",
                p.roadTriangles>0 ? "あり" : "なし",p.terrainCells>0 ? "あり" : "なし");
        } else if (p.coverageLayer == CoverageLayer::Facade) {
            std::snprintf(label,sizeof(label),"外壁写真あり　%d 棟",p.texturedBuildings);
        } else {
            const bool lod3 = p.coverageLayer == CoverageLayer::Lod3;
            std::snprintf(label,sizeof(label),"%sの建物　%d 棟",lod3 ? "LOD3以上" : "最大LOD2",
                lod3 ? p.lod3Buildings : p.lod2Buildings);
        }
    } else {
        const bool outsideJapan = p.latitude()<20 || p.latitude()>46.5 || p.longitude()<122 || p.longitude()>154.5;
        const char* status = p.surveyState == SurveyState::Checking ? "収録内容を確認中…" :
                             p.surveyState == SurveyState::Failed ? "未確認（取得に失敗）" :
                             outsideJapan ? "PLATEAU 対象地域外" : "収録内容は未確認";
        std::snprintf(label,sizeof(label),"%s",status);
    }
    const bool positive = p.coverageLayer==CoverageLayer::Ground ? p.roadTriangles>0 || p.terrainCells>0 :
                          p.coverageLayer==CoverageLayer::Facade ? p.texturedBuildings>0 :
                          p.coverageLayer==CoverageLayer::Lod3 ? p.lod3Buildings>0 : p.lod2Buildings>0;
    if (p.surveyState==SurveyState::Ready && positive) ui.symbol({50,447,17,17},G::Check,C::Background);
    else if (p.surveyState==SurveyState::Checking) ui.symbol({50,447,17,17},G::Waiting,C::SubInk);
    else if (p.surveyState==SurveyState::Failed) ui.symbol({50,447,17,17},G::Close,C::Orange);
    ui.text(75,448,13,label,C::Background);
}
}
