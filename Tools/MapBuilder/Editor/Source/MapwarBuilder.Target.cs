using UnrealBuildTool;

public class MapwarBuilderTarget : TargetRules
{
    public MapwarBuilderTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("BuilderEditor");
    }
}
