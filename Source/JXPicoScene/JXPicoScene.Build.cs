using UnrealBuildTool;

public class JXPicoScene : ModuleRules
{
    public JXPicoScene(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine",
            "PICOOpenXRHMD", "PICOOpenXRMR", "PICOOpenXRRuntimeSettings", "PICOOpenXRLoader"
        });
        AdditionalPropertiesForReceipt.Add("AndroidPlugin", System.IO.Path.Combine(ModuleDirectory, "JXLens_UPL.xml"));
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "AndroidPermission", "HeadMountedDisplay", "XRBase", "OpenXRHMD"
        });
    }
}
