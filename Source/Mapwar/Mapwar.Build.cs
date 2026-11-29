using UnrealBuildTool;
public class Mapwar : ModuleRules {
    public Mapwar(ReadOnlyTargetRules Target) : base(Target) {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "InputCore", "ProceduralMeshComponent", "SlateCore", "ApplicationCore"
        });
        PrivateDependencyModuleNames.AddRange(new[] { "RenderCore", "RHI", "ImageCore", "Json", "HTTP", "Slate" });
        if (Target.Platform == UnrealTargetPlatform.Win64) {
            // Re-expand the runtime file list when the packaged generator changes.
            ExternalDependencies.Add(System.IO.Path.GetFullPath(System.IO.Path.Combine(
                ModuleDirectory, "..", "..", "Binaries", "DistrictBuilder", "source.version")));
            RuntimeDependencies.Add("$(ProjectDir)/Binaries/DistrictBuilder/...", StagedFileType.NonUFS);
            RuntimeDependencies.Add("$(TargetOutputDir)/mapwar-peer.exe",
                "$(ProjectDir)/Source/ThirdParty/MapwarPeer/Win64/mapwar-peer.exe");
        }
    }
}
