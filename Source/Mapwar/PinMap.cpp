#include "PinMap.h"
#include "PlateauCoverage.h"
#include "HAL/PlatformProcess.h"
#if defined(PLATFORM_WINDOWS)
#include "Windows/WindowsHWrapper.h"
#else
#define NOMINMAX
#include <windows.h>
#endif
#include <wininet.h>
#include <condition_variable>
#include <charconv>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#pragma comment(lib, "wininet.lib")

namespace pinmap {
namespace fs = std::filesystem;
constexpr double pi = 3.14159265358979323846;
double wrap(double x) { return x-std::floor(x); }
double mercator(double lat) { return (1.-std::asinh(std::tan(lat*pi/180.))/pi)*.5; }
double north(double y) { return std::atan(std::sinh(pi*(1.-2.*y)))*180./pi; }
std::string Progress::remainingLabel(Clock::time_point now) const {
    if (estimatedFinish == Clock::time_point{}) return "残り時間を計算中";
    if (now >= estimatedFinish) return "残り時間を再計算中";
    const auto seconds = std::chrono::ceil<std::chrono::seconds>(estimatedFinish - now).count();
    const int step = seconds > 60 ? 15 : seconds > 10 ? 5 : 1;
    const auto rounded = ((seconds + step - 1) / step) * step;
    std::string remaining = "残り 約 ";
    if (rounded >= 60) remaining += std::to_string(rounded / 60) + " 分";
    if (rounded % 60) {
        if (rounded >= 60) remaining += " ";
        remaining += std::to_string(rounded % 60) + " 秒";
    }
    return remaining;
}

void Progress::update(const std::string& phase, int permille) {
    static constexpr struct { const char* key; const char* label; } steps[] = {
        {"sources","地図データを取得中"}, {"terrain","地形を生成中"}, {"buildings","建物と外壁を生成中"},
        {"objects","樹木・信号を配置中"}, {"surfaces","街並みと路面を描画中"},
        {"navigation","歩行できる範囲を計算中"}, {"save","街を保存中"}
    };
    if (phase == "cached" || phase == "load") {
        stage = int(std::size(steps));
        percent = 100;
        label = phase == "cached" ? "生成済みの街を読み込み中" : "街を読み込み中";
        return;
    }
    for (int i=0; i<static_cast<int>(std::size(steps)); ++i) {
        if (phase != steps[i].key) continue;
        stage = i;
        percent = static_cast<int>((1000*i + std::clamp(permille,0,1000)) / (10*std::size(steps)));
        label = steps[i].label;
        return;
    }
}
namespace {
using G = menu::Glyph;
using C = menu::Ink;
using S = menu::Style;

void drawInstructions(const menu::Canvas& ui,bool guest,bool pinned) {
    const G icons[]{G::Move,guest ? G::Globe : G::Pin,guest ? G::Lock : G::Play};
    const char* labels[]{"ドラッグ",guest ? "地図" : "ピンを置く",guest ? "部屋の街" : "出発"};
    for (int i=0;i<3;++i) {
        const float x=36.f+94.f*i;
        const bool current=!guest && i==(pinned ? 2 : 1);
        ui.panelBox({x,166,78,86},current ? menu::SurfaceKind::CyanCard : menu::SurfaceKind::Card,C::Background,12.f);
        ui.symbol({x+20,174,38,38},icons[i],C::Background);
        ui.centered({x+2,222,74,22},labels[i],12,C::Background);
        if (i<2) ui.symbol({x+79,197,15,16},G::ChevronRight,C::SubInk);
    }
    ui.text(36,266,13,"ホイールで拡大・縮小",C::SubInk);
}

void drawProgress(const Progress& p,const menu::Canvas& ui) {
    const auto now=Progress::Clock::now();
    const auto seconds=std::chrono::duration_cast<std::chrono::seconds>(now-p.started).count();
    char amount[12],timer[40];
    std::snprintf(amount,sizeof(amount),"%d%%",p.percent);
    std::snprintf(timer,sizeof(timer),"%lld:%02lld",static_cast<long long>(seconds/60),static_cast<long long>(seconds%60));
    ui.panelBox({36,154,270,125},menu::SurfaceKind::Card,C::Background,13.f);
    if (p.stage<0 || p.stage==7) {
        ui.symbol({50,163,42,40},G::Folder,C::CyanInk);
        ui.symbol({99,173,22,22},G::ChevronRight,C::SubInk);
        ui.symbol({129,163,42,40},p.stage<0 ? G::Waiting : G::City,C::Pink);
    } else {
        const G icons[]{G::Globe,G::Terrain,G::City,G::Save};
        const int group=p.stage<1 ? 0 : p.stage<2 ? 1 : p.stage<6 ? 2 : 3;
        for (int i=0;i<4;++i) {
            const float x=50.f+i*62;
            ui.panelBox({x,165,40,38},i==group ? menu::SurfaceKind::Primary : i<group ? menu::SurfaceKind::Keycap : menu::SurfaceKind::Recessed,C::Background,10.f);
            ui.symbol({x+6,169,28,28},i<group ? G::Check : icons[i],
                      i==group ? C::Background : i<group ? C::Mint : C::SubInk);
            if (i<3) ui.symbol({x+43,177,15,15},G::ChevronRight,C::SubInk);
        }
    }
    ui.text(50,212,15,p.label,C::Background);
    ui.meter({50,241,178,10},p.percent/100.f,C::Pink,8);
    ui.text(241,234,18,amount,C::Pink);
    ui.symbol({194,304,22,22},G::Timer,C::SubInk);
    ui.text(223,306,16,timer,C::Background);
    if (p.percent<100) ui.text(36,348,13,p.remainingLabel(now).c_str(),C::SubInk);
}

void drawLibrary(const Picker& p,const menu::Canvas& ui) {
    ui.panelBox(libraryPanel,menu::SurfaceKind::Modal,C::Background,16.f);
    ui.symbol({372,99,26,26},G::Folder,C::Pink);
    ui.text(407,103,17,"保存した街",C::Background);
    char count[32];
    std::snprintf(count,sizeof(count),"%zu",p.saved.size());
    ui.panelBox({694,99,52,26},menu::SurfaceKind::Keycap,C::Background,13.f);
    ui.centered({694,99,52,26},count,15,C::Mint);
    if (p.saved.empty()) {
        ui.symbol({521,196,82,82},G::Folder,C::SubInk);
        ui.text(473,300,16,"保存した街はありません",C::SubInk);
        return;
    }
    for (int i=0;i<libraryPageSize;++i) {
        const int index=p.libraryPage*libraryPageSize+i;
        if (index>=int(p.saved.size())) break;
        const auto& m=p.saved[index];
        const Rect r=libraryRow(i);
        const bool loaded=p.atLoadedPin(m.lat,m.lon), hot=r.contains(ui.mouseX,ui.mouseY);
        ui.panelBox(r,loaded ? menu::SurfaceKind::CyanCard : hot ? menu::SurfaceKind::CardHot : menu::SurfaceKind::Card,C::Pink,11.f);
        ui.symbol({r.x+10,r.y+8,30,30},G::Pin,loaded ? C::Background : C::Pink);
        char coordinates[72];
        std::snprintf(coordinates,sizeof(coordinates),"%.7f, %.7f",m.lat,m.lon);
        ui.text(r.x+52,r.y+13,16,coordinates,C::Background);
        ui.symbol({r.x+r.w-38,r.y+11,24,24},loaded ? G::Check : G::Play,loaded ? C::Background : C::SubInk);
    }
    if (p.libraryPage>0) ui.action(libraryPrev,G::ChevronLeft,"前へ");
    if ((p.libraryPage+1)*libraryPageSize<int(p.saved.size())) ui.action(libraryNext,G::ChevronRight,"次へ");
    char page[32];
    std::snprintf(page,sizeof(page),"%d / %d",p.libraryPage+1,(int(p.saved.size())+libraryPageSize-1)/libraryPageSize);
    ui.text(672,439,15,page,C::SubInk);
}
}

void drawPickerControls(const Picker& p,const menu::Canvas& ui) {
    const bool guest=p.use==Use::RoomGuest;
    const bool saveFailed=!p.error.empty() && p.lastRequest==Action::Save;
    ui.panelBox({1002,664,248,28},menu::SurfaceKind::HudGlass,C::Background,10.f);
    ui.centered({1002,664,248,28},"© OpenStreetMap contributors",11,C::SubInk);
    ui.panelBox({36,36,40,40},menu::SurfaceKind::CyanCard,C::Background,11.f);
    ui.symbol({42,42,28,28},G::Globe,C::Background);
    ui.tag({36,84,100,20},"STREET GUIDE",C::Pink,C::Paper);
    ui.text(36,108,26,guest ? "部屋の地図" : p.busy ? "街を準備中" : "どこで遊ぶ？",C::Background);
    if (p.busy) drawProgress(p.progress,ui);
    else drawInstructions(ui,guest,p.pinned);
    ui.action(minusButton,G::ZoomOut,"縮小");
    ui.action(plusButton,G::ZoomIn,"拡大");
    // Theme 02 Selected Pin Highlight Card (#C8FF00 Lime when pinned!)
    ui.panelBox({36,378,270,100},p.pinned ? menu::SurfaceKind::Primary : menu::SurfaceKind::Recessed,C::Background,14.f);
    ui.symbol({49,391,33,36},p.pinned ? G::Pin : G::Target,p.pinned ? C::Pink : C::SubInk);
    if (p.pinned) {
        char coords[72];
        std::snprintf(coords,sizeof(coords),"%.5f, %.5f",p.latitude(),p.longitude());
        ui.text(91,391,15,coords,C::Pink);
        ui.text(91,417,13,"500 m × 500 m",C::Background);
    } else ui.text(91,402,15,guest ? "選択を待っています" : "地図上の地点を選択",C::Background);
    drawCoverageLegend(p,ui);
    if (!p.busy && !guest) {
        const bool retry=!p.error.empty() && !saveFailed;
        ui.action(goButton,retry ? G::Retry : p.use==Use::RoomHost ? G::Pin : G::Play,
                  retry ? "再試行" : p.use==Use::RoomHost ? "部屋に設定" : "ここから出発！","Enter",
                  p.pinned ? S::Primary : S::Disabled);
        if (p.canSave) ui.action(saveButton,saveFailed ? G::Retry : G::Save,saveFailed ? "もう一度保存" : "プレイ中の街を保存");
        else if (p.loadedCitySaved()) ui.action(saveButton,G::Check,"保存済み","",S::Disabled);
        ui.action(libraryButton,p.showLibrary ? G::Close : G::Folder,p.showLibrary ? "一覧を閉じる" : "保存した街");
        if (p.showLibrary) drawLibrary(p,ui);
    } else if (guest) ui.action(goButton,G::Lock,"マスターが選択","",S::Disabled);
    ui.action(backButton,p.busy ? G::Close : G::Back,p.busy ? "生成を中止" : "戻る","Esc",S::Quiet);
    ui.quit(menu::quitPicker);
    if (!p.error.empty() || p.tileFailed) {
        ui.symbol({36,644,22,22},G::Warning,C::Orange);
        ui.text(63,647,14,!p.error.empty() ? p.error.c_str() : "地図の通信を確認してください",C::Orange);
    }
}

Picker::Picker() { centerOn(35.4466,139.6345); }
void Picker::centerOn(double lat,double lon) {
    cx=wrap((lon+180.)/360.); cy=mercator(std::clamp(lat,-85.,85.));
}
void Picker::centerFromManifest(const std::string& json) {
    auto number=[&](const char* key,double& value) {
        auto k=json.find(key);
        if (k==std::string::npos) return false;
        auto colon=json.find(':',k);
        if (colon==std::string::npos) return false;
        const char* begin=json.c_str()+colon+1;
        char* end=nullptr;
        value=std::strtod(begin,&end);
        return end!=begin && std::isfinite(value);
    };
    double lat,lon;
    loadedLat = loadedLon = 1000;
    if (number("\"latitude\"",lat) && number("\"longitude\"",lon) && std::abs(lat)<=85. && std::abs(lon)<=180.) {
        loadedLat=lat; loadedLon=lon;
        centerOn(lat,lon);
    }
    appearance.clear();
    double photos;
    if (number("\"textured_buildings\"", photos)) {
        appearance = photos > 0 ? std::string("現地の外壁写真　") + std::to_string(int(photos)) + " 棟"
                                : "この範囲の外壁写真は未収録";
    }
}
bool Picker::atLoadedPin(double lat,double lon) const {
    return std::llround(lat*1e7)==std::llround(loadedLat*1e7) && std::llround(lon*1e7)==std::llround(loadedLon*1e7);
}
bool Picker::loadedCitySaved() const {
    return hasLoadedLocation() && std::any_of(saved.begin(),saved.end(),[&](const SavedMap& m){ return atLoadedPin(m.lat,m.lon); });
}
void Picker::open(Use mapUse) { use=mapUse; opened=true; pressed=showLibrary=false; libraryPage=0; lastRequest=Action::None; error.clear(); layout(); }
void Picker::showLocation(double lat,double lon) {
    centerOn(lat,lon);
    px=cx; py=cy; pinned=true; surveyState=SurveyState::Idle;
    layout();
}
void Picker::selectSearchResult(double lat,double lon) {
    if (!opened || busy || !std::isfinite(lat) || !std::isfinite(lon) ||
        std::abs(lat)>85. || std::abs(lon)>180.) return;
    zoom=16;
    pressed=showLibrary=false;
    if (use==Use::RoomGuest) {
        centerOn(lat,lon);
        layout();
    } else {
        error.clear();
        showLocation(lat,lon);
    }
}
double Picker::latitude() const { return north(py); }
float Picker::halfWidth() const { return float(250.*scale()/(40075016.7*std::cos(latitude()*pi/180.))); }
std::pair<float,float> Picker::marker() const {
    return {float(view.x+view.w/2+std::remainder(px-cx,1.)*scale()),float(view.y+view.h/2+(py-cy)*scale())};
}
void Picker::zoomAt(int amount,float x,float y) {
    double before=scale();
    zoom=std::clamp(zoom+amount,2,18);
    cx=wrap(cx+(x-view.x-view.w/2)*(1./before-1./scale()));
    cy=std::clamp(cy+(y-view.y-view.h/2)*(1./before-1./scale()),mercator(85.),mercator(-85.));
}
void Picker::layout() {
    tiles.clear();
    double left=cx*scale()-view.w/2, top=cy*scale()-view.h/2;
    int count=1<<zoom;
    for(int y=std::max(0,int(std::floor(top/256))); y<count && y*256<top+view.h; ++y) {
        for(int x=int(std::floor(left/256)); x*256<left+view.w; ++x) {
            float l=float(x*256-left), t=float(y*256-top);
            float x0=std::max(0.f,l), y0=std::max(0.f,t);
            float w=std::min(view.w,l+256)-x0, h=std::min(view.h,t+256)-y0;
            int tx=(x%count+count)%count;
            auto key=std::to_string(zoom)+"/"+std::to_string(tx)+"/"+std::to_string(y);
            tiles.push_back({key,zoom,tx,y,{view.x+x0,view.y+y0,w,h},{(x0-l)/256,(y0-t)/256,w/256,h/256}});
        }
    }
}
Action Picker::input(const Input& in) {
    const bool canEdit=!busy && use!=Use::RoomGuest;
    if (!canEdit) canPlaceOnRelease=false;
    if (!busy && showLibrary && in.escape) { showLibrary=pressed=false; return Action::None; }
    if (in.escape || (in.press && backButton.contains(in.x,in.y))) {
        pressed=false;
        if (busy) return Action::CancelGeneration;
        opened=false;
        return Action::Back;
    }
    if (!pressed && in.press) {
        for (int i=0; i<coverageLayerCount; ++i) {
            if (coverageButton(i).contains(in.x,in.y)) {
                coverageLayer = static_cast<CoverageLayer>(i);
                return Action::None;
            }
        }
    }
    if (canEdit && !pressed) {
        if (libraryButton.contains(in.x,in.y)) {
            if (in.press) { showLibrary=!showLibrary; libraryPage=0; }
            if (in.press || in.wheel) return Action::None;
        }
        if (saveButton.contains(in.x,in.y) && (canSave || loadedCitySaved())) {
            if (in.press) {
                if (canSave) return lastRequest=Action::Save;
                return Action::None;
            }
            if (in.wheel) return Action::None;
        }
        if (showLibrary && libraryPanel.contains(in.x,in.y)) {
            if (!in.press) return Action::None;
            if (libraryPage>0 && libraryPrev.contains(in.x,in.y)) --libraryPage;
            else if ((libraryPage+1)*libraryPageSize<int(saved.size()) && libraryNext.contains(in.x,in.y)) ++libraryPage;
            else for (int i=0;i<libraryPageSize && libraryPage*libraryPageSize+i<int(saved.size());++i) {
                if (libraryRow(i).contains(in.x,in.y)) {
                    selection=libraryPage*libraryPageSize+i; showLibrary=false; error.clear();
                    showLocation(saved[selection].lat,saved[selection].lon);
                    return lastRequest=Action::Load;
                }
            }
            return Action::None;
        }
        if (in.press) showLibrary=false;
    }
    bool over=view.contains(in.x,in.y), changed=false;
    if (canEdit && !showLibrary && pinned && (in.enter || (in.press && goButton.contains(in.x,in.y)))) {
        pressed=false; error.clear();
        return lastRequest=Action::Generate;
    }
    if (over && in.wheel) {
        zoomAt(in.wheel,in.x,in.y); changed=true;
    } else if (in.press && (plusButton.contains(in.x,in.y) || minusButton.contains(in.x,in.y))) {
        zoomAt(plusButton.contains(in.x,in.y)?1:-1,view.x+view.w/2,view.y+view.h/2); changed=true;
    }
    if (in.press && over) {
        pressed=true; dragged=false; canPlaceOnRelease=canEdit;
        lastX=originX=in.x; lastY=originY=in.y;
    }
    if (pressed && (in.down || in.release)) {
        if (std::hypot(in.x-originX,in.y-originY)>4) dragged=true;
        if (dragged) {
            cx=wrap(cx-(in.x-lastX)/scale());
            cy=std::clamp(cy-(in.y-lastY)/scale(),mercator(85.),mercator(-85.));
            lastX=in.x; lastY=in.y; changed=true;
        }
    }
    if (pressed && in.release) {
        if (over && !dragged && canPlaceOnRelease) {
            px=wrap(cx+(in.x-view.x-view.w/2)/scale());
            py=std::clamp(cy+(in.y-view.y-view.h/2)/scale(),mercator(85.),mercator(-85.));
            if (indexAvailable && zoom<=coveragePointZoom) {
                double lat=latitude(), lon=longitude();
                if (PlateauCoverage::get().snapOverview(zoom,coverageLayer,lat,lon)) {
                    px=wrap((lon+180.)/360.);
                    py=mercator(lat);
                }
            }
            pinned=true; surveyState=SurveyState::Idle; error.clear();
        }
        pressed=false;
    }
    if (changed) layout();
    return Action::None;
}

struct Service::State {
    using Clock=std::chrono::steady_clock;
    struct Image { std::vector<unsigned char> data; Clock::time_point attempted; };
    std::mutex mutex;
    std::condition_variable signal;
    std::map<std::string,Image> cache;
    std::set<std::string> active;
    std::deque<std::string> queue;
    bool stopping=false;
    std::vector<std::thread> threads;
    FProcHandle process;
    HANDLE job = nullptr;
    void* readPipe = nullptr;
    std::string pending, result, error;

    void closeWorker() {
        if (process.IsValid() && FPlatformProcess::IsProcRunning(process)) {
            FPlatformProcess::TerminateProc(process,true);
            FPlatformProcess::WaitForProc(process);
        }
        FPlatformProcess::CloseProc(process);
        if (job) { CloseHandle(job); job=nullptr; }
        FPlatformProcess::ClosePipe(readPipe,nullptr);
        readPipe=nullptr;
        pending.clear(); result.clear(); error.clear();
    }

    void readUpdates(Progress& progress) {
        TArray<uint8> bytes;
        if (!FPlatformProcess::ReadPipeToArray(readPipe, bytes) || bytes.IsEmpty()) return;
        pending.append(reinterpret_cast<const char*>(bytes.GetData()), bytes.Num());
        size_t start = 0, end;
        while ((end = pending.find('\n', start)) != std::string::npos) {
            const std::string line = pending.substr(start, end-start);
            start = end+1;
            if (line.compare(0,3,"OK\t") == 0) result = line.substr(3);
            else if (line.compare(0,4,"ERR\t") == 0) error = line.substr(4);
            else if (line.compare(0,2,"E ") == 0) {
                int seconds = 0;
                const char* last = line.data()+line.size();
                auto parsed = std::from_chars(line.data()+2,last,seconds);
                if (parsed.ec == std::errc{} && parsed.ptr == last && seconds > 0)
                    progress.estimatedFinish = Progress::Clock::now() + std::chrono::seconds(seconds);
            } else if (line.compare(0,2,"P ") == 0) {
                const auto space = line.find(' ',2);
                if (space == std::string::npos) continue;
                int permille;
                const char* last = line.data()+line.size();
                auto parsed = std::from_chars(line.data()+space+1,last,permille);
                if (parsed.ec == std::errc{} && parsed.ptr == last)
                    progress.update(line.substr(2,space-2),permille);
            }
        }
        pending.erase(0,start);
    }

    void download() {
        auto net=InternetOpenW(L"Mapwar/1.0 (in-game world map)",INTERNET_OPEN_TYPE_PRECONFIG,nullptr,nullptr,0);
        DWORD timeout=4000;
        if (net) {
            InternetSetOptionW(net,INTERNET_OPTION_CONNECT_TIMEOUT,&timeout,sizeof(timeout));
            InternetSetOptionW(net,INTERNET_OPTION_RECEIVE_TIMEOUT,&timeout,sizeof(timeout));
        }
        for (;;) {
            std::string key;
            {
                std::unique_lock<std::mutex> lock(mutex);
                signal.wait(lock,[&]{return stopping || !queue.empty();});
                if (stopping) break;
                key=queue.front(); queue.pop_front(); active.insert(key);
            }
            std::wstring url=L"https://tile.openstreetmap.org/"+std::wstring(key.begin(),key.end())+L".png";
            auto file=net ? InternetOpenUrlW(net,url.c_str(),nullptr,0,INTERNET_FLAG_SECURE|INTERNET_FLAG_NO_UI,0) : nullptr;
            std::vector<unsigned char> data;
            if (file) {
                DWORD status=0, size=sizeof(status);
                if (HttpQueryInfoW(file,HTTP_QUERY_STATUS_CODE|HTTP_QUERY_FLAG_NUMBER,&status,&size,nullptr) && status==200) {
                    unsigned char buffer[16384];
                    DWORD read=0;
                    while (InternetReadFile(file,buffer,sizeof(buffer),&read) && read && data.size()<1024*1024)
                        data.insert(data.end(),buffer,buffer+read);
                }
                InternetCloseHandle(file);
            }
            if (data.size()<8 || data[0]!=137 || data[1]!='P') data.clear();
            std::lock_guard<std::mutex> lock(mutex);
            active.erase(key); cache[key]={std::move(data),Clock::now()};
        }
        if (net) InternetCloseHandle(net);
    }
};
Service::Service() : state(new State) {}
Service::~Service() {
    auto& s=*state;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.stopping=true;
    }
    s.signal.notify_all();
    for(auto& t:s.threads) t.join();
    cancel();
    districts.close();
}
void Service::request(const std::vector<Tile>& tiles) {
    auto& s=*state;
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!tiles.empty() && s.threads.empty())
        for (int i=0;i<3;++i) s.threads.emplace_back([&s]{s.download();});
    s.queue.clear();
    auto now=State::Clock::now();
    for (const auto& tile: tiles) {
        auto it=s.cache.find(tile.key);
        if (it!=s.cache.end() && (!it->second.data.empty() || now-it->second.attempted<std::chrono::seconds(15))) continue;
        if (!s.active.count(tile.key)) s.queue.push_back(tile.key);
    }
    if(s.cache.size()>90) {
        for(auto it=s.cache.begin();it!=s.cache.end();) {
            if (std::none_of(tiles.begin(),tiles.end(),[&](const Tile& t){return t.key==it->first;})) it=s.cache.erase(it);
            else ++it;
        }
    }
    if (!s.queue.empty()) s.signal.notify_all();
}
bool Service::image(const std::string& key,std::vector<unsigned char>& bytes,bool& failed) {
    std::lock_guard<std::mutex> lock(state->mutex);
    auto it=state->cache.find(key);
    if (it==state->cache.end()) return false;
    if (it->second.data.empty()) { failed=true; return false; }
    bytes=it->second.data; return true;
}

bool Service::generate(const fs::path& exe,double lat,double lon,const fs::path& surveySources) {
    cancel();
    fs::path cache=districts.beginRequest();
    if (cache.empty()) return false;
    void* writePipe = nullptr;
    if (!FPlatformProcess::CreatePipe(state->readPipe,writePipe)) { cancel(); return false; }
    if (!surveySources.empty()) {
        std::error_code ec;
        fs::rename(surveySources,cache / ".survey-sources",ec);
        if (!ec) UE_LOG(LogTemp,Display,TEXT("Mapwar reused the coverage source cache for %.7f %.7f"),lat,lon);
    }
    const FString args = FString::Printf(TEXT("--session %.7f %.7f \"%s\""),lat,lon,cache.c_str());
    state->process = FPlatformProcess::CreateProc(exe.c_str(),*args,false,true,true,nullptr,0,nullptr,
                                                  writePipe,nullptr,nullptr);
    FPlatformProcess::ClosePipe(nullptr,writePipe);
    if (state->process.IsValid()) {
        state->job=CreateJobObjectW(nullptr,nullptr);
        if (state->job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(state->job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)) ||
                !AssignProcessToJobObject(state->job,state->process.Get())) {
                CloseHandle(state->job); state->job=nullptr;
            }
        }
    }
    if (!state->process.IsValid()) cancel();
    return state->process.IsValid();
}
bool Service::poll(fs::path& result,std::string& error,Progress& progress) {
    if (!state->process.IsValid()) return false;
    int32 code;
    const bool finished = FPlatformProcess::GetProcReturnCode(state->process,&code);
    state->readUpdates(progress);
    if (!finished) return false;
    if (code == 0 && !state->result.empty()) {
        progress.generationSeconds = std::chrono::duration<double>(Progress::Clock::now()-progress.started).count();
        result = fs::u8path(state->result);
        if (progress.percent != 100) progress.update("load",0);
    } else {
        error = state->error == "land" ? "歩ける陸地を選んでください" : "生成に失敗しました。再試行できます";
    }
    state->closeWorker();
    if (result.empty()) districts.discardRequest();
    return true;
}
void Service::cancel() {
    state->closeWorker();
    districts.discardRequest();
}
}
