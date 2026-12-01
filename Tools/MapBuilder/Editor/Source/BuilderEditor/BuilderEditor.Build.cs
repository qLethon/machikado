using System.IO;
using UnrealBuildTool;

public class BuilderEditor : ModuleRules
{
    public BuilderEditor(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "InputCore", "Json", "Slate", "SlateCore",
            "ApplicationCore", "ProceduralMeshComponent", "ImageCore", "ImageWrapper", "RenderCore", "RHI"
        });
        if (target.Platform == UnrealTargetPlatform.Win64)
            PublicSystemLibraries.Add("comdlg32.lib");
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Shared"));
        // Domain headers are consumed read-only. The game module is never linked.
        PrivateIncludePaths.Add(Path.GetFullPath(Path.Combine(ModuleDirectory, "../../../../../Source/Mapwar")));
    }
}
