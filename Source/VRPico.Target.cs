using UnrealBuildTool;

public class VRPicoTarget : TargetRules
{
    public VRPicoTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V7;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("VR");
        if (Target.Platform == UnrealTargetPlatform.Android)
        {
            ExtraModuleNames.Add("JXPicoScene");
        }
    }
}
