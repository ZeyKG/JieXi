using UnrealBuildTool;
using System.Collections.Generic;
public class VRTarget : TargetRules
{
    public VRTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V7;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("VR");
    }
}

