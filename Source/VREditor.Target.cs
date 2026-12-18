using UnrealBuildTool;
using System.Collections.Generic;
public class VREditorTarget : TargetRules
{
    public VREditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V7;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("VR");
    }
}

