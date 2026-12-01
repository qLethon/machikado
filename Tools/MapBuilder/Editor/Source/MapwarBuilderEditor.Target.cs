using UnrealBuildTool;

public class MapwarBuilderEditorTarget : TargetRules
{
    public MapwarBuilderEditorTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("BuilderEditor");
    }
}
