using UnrealBuildTool;
public class MapwarEditorTarget : TargetRules {
    public MapwarEditorTarget(TargetInfo Target) : base(Target) {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("Mapwar");
    }
}
