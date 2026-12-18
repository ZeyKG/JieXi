using UnrealBuildTool;
public class VR : ModuleRules
{
    public VR(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.Add("MediaAssets");
        if (Target.Configuration != UnrealTargetConfiguration.Shipping)
        {
            PrivateDependencyModuleNames.Add("ImageCore");
        }
        PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "B1DualGun", "InputCore", "UMG" });
        PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore", "EyeTracker", "EnhancedInput", "HeadMountedDisplay", "XRBase", "ProceduralMeshComponent", "Niagara", "NiagaraAnimNotifies", "AudioMixer", "AudioExtensions", "PhysicsCore", "HissFX", "MageMotionStudio" });
        // Raw mixes and stem maps are read through IFileManager on both desktop and PICO.
        // Three master/score pairs and the two fixed-stage hard charts.
        RuntimeDependencies.Add("$(ProjectDir)/External/PulseLibrary/...", StagedFileType.UFS);
        // Desktop music import uses the engine's CPU ONNX runtime without
        // starting the rendering backend. Other targets keep the native DSP.
        string OrtRoot = System.IO.Path.Combine(EngineDirectory, "Plugins/NNE/NNERuntimeORT");
        string OrtBin = System.IO.Path.Combine(OrtRoot, "Binaries/ThirdParty/Onnxruntime/Win64/onnxruntime.dll");
        string OrtInclude = System.IO.Path.Combine(OrtRoot, "Source/ThirdParty/Onnxruntime/Internal");
        bool bBeatModel = Target.Platform == UnrealTargetPlatform.Win64 &&
            System.IO.File.Exists(OrtBin) && System.IO.File.Exists(System.IO.Path.Combine(OrtInclude, "onnxruntime_c_api.h"));
        PrivateDefinitions.Add(bBeatModel ? "WITH_JX_BEAT_MODEL=1" : "WITH_JX_BEAT_MODEL=0");
        if (bBeatModel)
        {
            PrivateIncludePaths.Add(OrtInclude);
            RuntimeDependencies.Add(OrtBin);
            foreach (string Asset in new[] { "beat_this_small0.onnx", "logmel.onnx", "LICENSE" })
                RuntimeDependencies.Add("$(ProjectDir)/External/JXBeatThis/" + Asset, StagedFileType.NonUFS);
        }
        bool bPicoRoom = Target.Platform == UnrealTargetPlatform.Android && Target.Name == "VRPico";
        PrivateDefinitions.Add(bPicoRoom ? "WITH_JX_PICO_ROOM_SCENE=1" : "WITH_JX_PICO_ROOM_SCENE=0");
        if (Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Android)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "OpenXRHMD", "AugmentedReality", "RenderCore", "RHI", "Renderer" });
        }
        if (Target.Platform == UnrealTargetPlatform.Android)
        {
            RuntimeDependencies.Add("$(ProjectDir)/External/JXMobile/...", StagedFileType.UFS);
            if (bPicoRoom)
            {
                PrivateDependencyModuleNames.AddRange(new[] {"JXPicoScene", "PICOOpenXRHMD", "PICOOpenXRRuntimeSettings"});
            }
            else
            {
                AdditionalPropertiesForReceipt.Add("AndroidPlugin", System.IO.Path.Combine(ModuleDirectory, "Android", "JXFocus3_UPL.xml"));
            }
        }
        if (Target.Platform == UnrealTargetPlatform.Win64)
            PublicSystemLibraries.Add("comdlg32.lib");
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.Add("UnrealEd");
        }
    }
}
