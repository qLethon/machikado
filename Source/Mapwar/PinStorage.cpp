#include "PinMap.h"
#include "HAL/PlatformProcess.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include <cwchar>

namespace pinmap {
namespace fs = std::filesystem;

static fs::path uniqueName() {
    return fs::path(*FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

static FString manifestRevision(const FString& folder) {
    FString json, revision;
    TSharedPtr<FJsonObject> manifest;
    if (FFileHelper::LoadFileToString(json,*(folder/TEXT("district.json"))) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(json),manifest) && manifest.IsValid())
        manifest->TryGetStringField(TEXT("revision"),revision);
    return revision;
}

static const FString& bundledRevision() {
    static const FString revision = manifestRevision(FPaths::ProjectContentDir()/TEXT("District"));
    return revision;
}

bool DistrictStore::currentGeneration(const fs::path& folder) {
    const auto& current = bundledRevision();
    if (folder.empty() || current.IsEmpty() || !FPaths::FileExists((folder/L"water.mesh").c_str())) return false;
    const auto revision = manifestRevision(folder.c_str());
    if (revision == current) return true;
    if (revision != current+TEXT("-partial")) return false;
    // Mirror the generator's retry window for a temporary survey service outage.
    std::error_code ec;
    const auto modified = fs::last_write_time(folder,ec);
    return !ec && fs::file_time_type::clock::now()-modified < std::chrono::minutes(15);
}

fs::path DistrictStore::currentSavedVersion(const SavedMap& map) {
    const auto& revision = bundledRevision();
    if (revision.IsEmpty()) return {};
    const auto full = map.folder.parent_path()/(*revision);
    if (currentGeneration(full)) return full;
    if (map.folder!=full && currentGeneration(map.folder)) return map.folder;
    const auto partial = map.folder.parent_path()/(*(revision+TEXT("-partial")));
    if (map.folder!=partial && currentGeneration(partial)) return partial;
    return {};
}

void DistrictStore::open(const fs::path& storage) {
    if (!root.empty() || !storage.is_absolute()) return;
    root = storage;
    const auto sessions = root / L"Sessions";
    std::error_code ec;
    fs::create_directories(sessions,ec);
    // Each game instance owns a different directory. Reap abandoned sessions after a crash.
    for (fs::directory_iterator it(sessions,ec), end; !ec && it!=end; it.increment(ec)) {
        auto name = it->path().filename().wstring();
        wchar_t* tail = nullptr;
        const auto pid = std::wcstoul(name.c_str(),&tail,10);
        if (pid && *tail == L'-' && std::wcslen(tail+1)==32 &&
            std::wcsspn(tail+1,L"0123456789abcdefABCDEF")==32 && !FPlatformProcess::IsApplicationRunning(uint32(pid))) {
            std::error_code ignored;
            fs::remove_all(it->path(),ignored);
        }
    }
    session = sessions / (std::to_wstring(FPlatformProcess::GetCurrentProcessId())+L"-"+uniqueName().wstring());
}

fs::path DistrictStore::beginRequest() {
    discardRequest();
    if (session.empty()) return {};
    pending = session / uniqueName();
    std::error_code ec;
    if (!fs::create_directories(pending,ec)) pending.clear();
    return pending;
}

void DistrictStore::discardRequest() {
    if (!pending.empty()) {
        std::error_code ec;
        fs::remove_all(pending,ec);
        pending.clear();
    }
}

void DistrictStore::installed(const fs::path& folder) {
    const auto request = folder.parent_path().parent_path();
    if (!current.empty() && request != current) {
        std::error_code ec;
        fs::remove_all(current,ec);
        current.clear();
    }
    if (!pending.empty() && request==pending) {
        current = pending;
        pending.clear();
    } else discardRequest();
}

fs::path DistrictStore::save(const fs::path& folder) {
    if (current.empty() || folder.parent_path().parent_path()!=current) return {};
    auto dest = root / L"Library" / folder.parent_path().filename() / folder.filename();
    std::error_code ec;
    fs::create_directories(dest.parent_path(),ec);
    if (ec) return {};
    // Both locations are on the same volume. Publish the entire verified map in one rename.
    fs::rename(folder,dest,ec);
    if (ec) return {};
    installed(dest);
    return dest;
}

std::vector<SavedMap> DistrictStore::library() const {
    std::vector<SavedMap> maps;
    if (root.empty()) return maps;
    std::error_code ec;
    for (fs::directory_iterator it(root / L"Library",ec), end; !ec && it!=end; it.increment(ec)) {
        auto name = it->path().filename().wstring();
        wchar_t *tail, *lonEnd;
        double lat = std::wcstod(name.c_str(),&tail);
        if (tail==name.c_str() || *tail!=L'_') continue;
        double lon = std::wcstod(tail+1,&lonEnd);
        if (lonEnd==tail+1 || *lonEnd || !(std::abs(lat)<=85 && std::abs(lon)<=180)) continue;
        fs::path latest;
        auto timestamp = fs::file_time_type::min();
        std::error_code entryError;
        for (fs::directory_iterator v(it->path(),entryError); !entryError && v!=end; v.increment(entryError)) {
            if (v->path().filename().wstring().find(L"auto-")!=0) continue;
            auto manifest = v->path() / L"district.json";
            auto modified = fs::last_write_time(manifest,entryError);
            if (!entryError && modified>timestamp) { latest=v->path(); timestamp=modified; }
            entryError.clear();
        }
        if (!latest.empty()) maps.push_back({latest,lat,lon});
    }
    std::sort(maps.begin(),maps.end(),[](const SavedMap& a,const SavedMap& b){ return a.folder < b.folder; });
    return maps;
}

void DistrictStore::close() {
    if (!session.empty()) {
        std::error_code ec;
        fs::remove_all(session,ec);
    }
    pending.clear(); current.clear(); session.clear(); root.clear();
}
}
