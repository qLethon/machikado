using UnrealBuildTool;
public class MapwarTarget : TargetRules {
    public MapwarTarget(TargetInfo Target) : base(Target) {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        if (Target.Platform == UnrealTargetPlatform.Win64)
        {
            WindowsPlatform.PdbAlternatePath = "%_PDB%";
        }
        ExtraModuleNames.Add("Mapwar");
    }
}
