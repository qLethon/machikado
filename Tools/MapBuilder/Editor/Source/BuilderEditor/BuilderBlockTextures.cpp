#include "BuilderBlockTextures.h"
#include "MapBuilderModel.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Modules/ModuleManager.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace mapbuilder {
FString blockLibraryPath() { return FPaths::ProjectContentDir()/TEXT("District/Props/TerrainMaterials"); }
FString blockTexturePath(const std::string& id) {
    if (!validBlockTexture(id)) return {};
    const FString directory=customBlockTexture(id) ? FPaths::ProjectSavedDir()/TEXT("MapBuilder/Textures") : blockLibraryPath();
    return directory/(FString(UTF8_TO_TCHAR(id.c_str()))+TEXT(".jpg"));
}
bool importBlockTexture(const FString& source,std::string& id) {
    auto& files=IFileManager::Get();
    const int64 length=files.FileSize(*source);
    if (length<=0 || length>32*1024*1024) return false;
    TArray<uint8> bytes;
    if (!FFileHelper::LoadFileToArray(bytes,*source)) return false;
    auto& images=FModuleManager::LoadModuleChecked<IImageWrapperModule>("ImageWrapper");
    const auto format=images.DetectImageFormat(bytes.GetData(),bytes.Num());
    if (format!=EImageFormat::PNG && format!=EImageFormat::JPEG) return false;
    const auto wrapper=images.CreateImageWrapper(format);
    if (!wrapper || !wrapper->SetCompressed(bytes.GetData(),bytes.Num()) ||
        wrapper->GetWidth()<=0 || wrapper->GetHeight()<=0 ||
        wrapper->GetWidth()>4096 || wrapper->GetHeight()>4096) return false;
    FImage image;
    TArray64<uint8> encoded;
    if (!FImageUtils::DecompressImage(bytes.GetData(),bytes.Num(),image) ||
        !FImageUtils::CompressImage(encoded,TEXT("jpg"),image,95)) return false;
    const FString key=TEXT("user-")+FMD5::HashBytes(encoded.GetData(),encoded.Num()).ToLower();
    const std::string result=TCHAR_TO_UTF8(*key);
    const FString path=blockTexturePath(result);
    if (!files.FileExists(*path) &&
        (!files.MakeDirectory(*FPaths::GetPath(path),true) || !FFileHelper::SaveArrayToFile(encoded,*path))) return false;
    id=result;
    return true;
}
bool pickBlockTexture(FString& filename) {
#if PLATFORM_WINDOWS
    TCHAR selected[32768]={};
    OPENFILENAMEW options{};
    options.lStructSize=sizeof(options);
    options.hwndOwner=(HWND)FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
    options.lpstrFilter=L"PNG / JPEG\0*.png;*.jpg;*.jpeg\0\0";
    options.lpstrFile=selected;
    options.nMaxFile=UE_ARRAY_COUNT(selected);
    options.Flags=OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!GetOpenFileNameW(&options)) return false;
    filename=selected;
    return true;
#else
    return false;
#endif
}
}
