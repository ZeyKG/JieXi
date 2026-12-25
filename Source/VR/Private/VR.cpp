#include "Modules/ModuleManager.h"
#include "JXOpenXR.h"
#if PLATFORM_ANDROID
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#endif
#if WITH_EDITOR
#include "Containers/Ticker.h"
#include "JXCityHandPhase.h"
#include "Engine/Texture2D.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionSceneColor.h"

namespace
{
// Cook-only changes to transient loaded objects. No editor assets are resaved.
void PrepareMobileAsset(UObject* Asset)
{
    // A visible ribbon can consume events from an emitter with its own
    // visuals switched off. Cook its data source without adding another flare.
    if(auto* System=Cast<UNiagaraSystem>(Asset))
    {
        const FString SystemPath=System->GetPathName();
        if(SystemPath==TEXT("/Game/BetweenWorlds/MobileGeometry/RedCars/NS_JX_CarFire_LDR.NS_JX_CarFire_LDR") ||
           SystemPath==TEXT("/Game/BetweenWorlds/MobileGeometry/RedCars/NS_JX_CarStaffFull_LDR.NS_JX_CarStaffFull_LDR") ||
           SystemPath==TEXT("/Game/Animation/VFX/NS_JX_CarSmoke.NS_JX_CarSmoke"))
        {
            // Android forward/MSAA uses no temporal motion blur. Keep every
            // source, sprite, light, material and ribbon in the car systems.
            System->WaitForCompilationComplete(true,false);
            int32 Drawers=0, Ribbons=0;
            for(const auto& Handle:System->GetEmitterHandles())
            {
                auto* Data=Handle.GetEmitterData();
                if(!Data || !Handle.GetIsEnabled()) continue;
                for(auto* Renderer:Data->GetRenderers())
                {
                    if(!Renderer) continue;
                    ++Drawers;
                    Renderer->MotionVectorSetting=ENiagaraRendererMotionVectorSetting::Disable;
                    auto* Ribbon=Cast<UNiagaraRibbonRendererProperties>(Renderer);
                    if(!Ribbon || Ribbon->TessellationMode==ENiagaraRibbonTessellationMode::Disabled) continue;
                    Ribbon->TessellationMode=ENiagaraRibbonTessellationMode::Custom;
                    Ribbon->TessellationFactor=FMath::Clamp(Ribbon->TessellationFactor,1,3);
                    Ribbon->TessellationAngle=FMath::Max(22.f,Ribbon->TessellationAngle);
                    Ribbon->bUseConstantFactor=false;
                    Ribbon->bScreenSpaceTessellation=true;
                    ++Ribbons;
                }
            }
            UE_LOG(LogTemp,Display,TEXT("JX_CAR_COOK system=%s renderers=%d adaptiveTrails=%d maxSubdiv=3"),
                *System->GetName(),Drawers,Ribbons);
            return;
        }
        if(!System->GetPathName().StartsWith(TEXT("/Game/VFX/FireFist/Core/"))) return;
        auto& Handles=System->GetEmitterHandles();
        System->WaitForCompilationComplete(true,false);
        TArray<FVersionedNiagaraEmitter> Sources;
        TSet<FName> Bound;
        for(const auto& H:Handles)
        {
            auto* Data=H.GetEmitterData();
            if(!H.GetIsEnabled() || !Data) continue;
            System->FindEventDependencies(Data,Sources);
            for(const auto& Binding:Data->EmitterDependencies)
                if(Binding.BindingMode==ENiagaraDataInterfaceEmitterBindingMode::Other)
                    Bound.Add(Binding.EmitterName);
            auto Read=[&](const UNiagaraScript* Script)
            {
                if(Script) System->FindDataInterfaceDependencies(H.GetId(),Script,Sources);
            };
            if(Data->SimTarget==ENiagaraSimTarget::GPUComputeSim) Read(Data->GetGPUComputeScript());
            else { Read(Data->SpawnScriptProps.Script); Read(Data->UpdateScriptProps.Script); }
        }
        bool Changed=false;
        for(auto& H:Handles)
        {
            if(!Bound.Contains(H.GetName()) && !Sources.Contains(H.GetInstance())) continue;
            auto* Data=H.GetEmitterData();
            if(!Data) continue;
            UE_LOG(LogTemp,Display,TEXT("JX_FIRE_COOK %s source=%s active=%d"),*System->GetName(),*H.GetName().ToString(),H.GetIsEnabled());
            Data->Platforms=FNiagaraPlatformSet();
            if(H.GetIsEnabled()) continue;
            for(auto* Renderer:Data->GetRenderers()) if(Renderer) Renderer->SetIsEnabled(false);
            Changed|=H.SetIsEnabled(true,*System,false);
        }
        if(Changed) System->RequestCompile(false);
        return;
    }
    if(UTexture2D* T=Cast<UTexture2D>(Asset))
    {
        const FString Path=T->GetPathName();
        // Cap scenery and selected props, leaving player effects and UI alone.
        const bool bBuilding=Path.StartsWith(TEXT("/Game/Model/Blender/Building/"));
        const bool bProp=Path.StartsWith(TEXT("/Game/VehicleVarietyVol2/")) ||
            Path.StartsWith(TEXT("/Game/BetweenWorlds/Art/AstralOculus/T_AstralOculus_")) ||
            Path.StartsWith(TEXT("/Game/BOSS/B3/Wyr_")) || Path.StartsWith(TEXT("/Game/BOSS/B1/B1_T_")) ||
            Path.StartsWith(TEXT("/Game/BOSS/B2/MageMotionStudio/Character/Textures/"));
        const bool bSet=Path.StartsWith(TEXT("/Game/Model/Blender/S1/")) ||
            Path.StartsWith(TEXT("/Game/Model/Blender/S2/")) ||
            Path.StartsWith(TEXT("/Game/Model/Blender/S6/")) ||
            Path.StartsWith(TEXT("/Game/BetweenWorlds/WyrScene/ReferenceModels/")) ||
            Path.StartsWith(TEXT("/Game/BetweenWorlds/WyrScene/BrutalistLevelscapes/"));
        const bool bFarSet=Path.StartsWith(TEXT("/Game/Model/Blender/S1/")) ||
            Path.StartsWith(TEXT("/Game/Model/Blender/S2/")) ||
            Path.StartsWith(TEXT("/Game/BetweenWorlds/WyrScene/ReferenceTrees/")) ||
            Path.StartsWith(TEXT("/Game/BetweenWorlds/WyrScene/ReferenceModels/Stones/"));
        const int32 Cap=(bBuilding || bFarSet)?256:512;
        if ((bBuilding || bSet || bProp || bFarSet) && (!T->MaxTextureSize || T->MaxTextureSize>Cap))
        {
            T->MaxTextureSize=Cap;
            UE_LOG(LogTemp,Display,TEXT("JX_ARENA texture cap=%d %s"),Cap,*Path);
        }
        if((Path.StartsWith(TEXT("/Game/BOSS/")) || Path.Contains(TEXT("/TripoSamurai/Boss/"))) &&
            (T->MaxTextureSize==0 || T->MaxTextureSize>1024))
        {
            T->MaxTextureSize=1024;
            UE_LOG(LogTemp,Display,TEXT("JX_MOBILE boss cap 1024 %s"),*Path);
        }
        return;
    }
    UMaterial* Mat=Cast<UMaterial>(Asset);
    if(!Mat)return;
    const FString Path=Mat->GetPathName();
    // Do not march the illuminated dust if depth clipping left a zero
    // integration length. The original result is sum * (stepSize/38) * Power.
    // Only change this known material while cooking; retain every visible sample.
    if (Path == TEXT("/Game/BetweenWorlds/Art/CityLighting/M_CrimsonSeam_Scattering.M_CrimsonSeam_Scattering"))
    {
        const FString EndClip = TEXT("len = clamp(min(len, (Depth-EntryDepth)*.01/cosView), 0., 400.);");
        int32 EditedVolumes = 0;
        for (UMaterialExpression* Node : Mat->GetExpressions())
        {
            auto* Custom = Cast<UMaterialExpressionCustom>(Node);
            if (!Custom || !Custom->Code.Contains(EndClip) ||
                !Custom->Code.Contains(TEXT("return sum * (stepSize/38.) * Power;")) ||
                Custom->Code.Contains(TEXT("if (len <= 0.)"))) continue;
            Custom->Code.ReplaceInline(*EndClip, *(EndClip + TEXT("\n        [branch] if (len <= 0.) return float3(0.,0.,0.);")));
            ++EditedVolumes;
        }
        if (EditedVolumes)
        {
            Mat->StateId.D ^= 0x43534d25;
            Mat->UpdateCachedExpressionData();
        }
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_COOK emptyIntervalChecks=%d"),EditedVolumes);
    }
    // Keep the original pigments, lightmaps, emissive details and silhouettes.
    // Omit specular and directional lightmap work on opaque architecture only.
    const bool bArchitecture=Path.StartsWith(TEXT("/Game/Model/Blender/Building/")) ||
        Path.StartsWith(TEXT("/Game/Model/Blender/S1/")) ||
        Path.StartsWith(TEXT("/Game/Model/Blender/S2/")) ||
        Path.StartsWith(TEXT("/Game/Model/Blender/S6/")) ||
        Path.StartsWith(TEXT("/Game/BetweenWorlds/WyrScene/BrutalistLevelscapes/"));
    if (bArchitecture && Mat->GetBlendMode()==BLEND_Opaque &&
        Mat->GetShadingModels().HasShadingModel(MSM_DefaultLit) &&
        (!Mat->bFullyRough || Mat->bUseLightmapDirectionality))
    {
        Mat->bFullyRough=true;
        Mat->bUseLightmapDirectionality=false;
        Mat->StateId.D^=0x43544238;
        Mat->UpdateCachedExpressionData();
        UE_LOG(LogTemp,Display,TEXT("JX_ARENA matte architecture %s"),*Path);
    }
    // The mobile sublevel is cooked separately from the source material
    // packages. Request the matching shader permutations before either loads.
    if (Path.StartsWith(TEXT("/Game/Model/Blender/Building/")) ||
        Path.StartsWith(TEXT("/Game/Model/Blender/S4/")) ||
        Path.StartsWith(TEXT("/Game/BetweenWorlds/Art/CityLighting/")) ||
        Path.StartsWith(TEXT("/Game/BetweenWorlds/Materials/M_JX_Hub.")) ||
        Path.StartsWith(TEXT("/Game/BetweenWorlds/Materials/M_JX_OutdoorSky_Reality.")) ||
        Path.StartsWith(TEXT("/Game/SkyboxPack_V/Materials/")))
        Mat->SetUsageByFlag(MATUSAGE_StaticLighting,true);
    if (Path.StartsWith(TEXT("/Game/Model/Blender/Building/B")))
    {
        Mat->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes,true);
        return;
    }
    if(!Path.StartsWith(TEXT("/Game/BOSS/B2/")) && !Path.StartsWith(TEXT("/Game/VFX/FireFist/")))return;
    bool Edited=false;
    UMaterialExpressionConstant3Vector* Glow=nullptr;
    for(UMaterialExpression* Node:Mat->GetExpressions())
    {
        if(!Node)continue;
        if(auto* Custom=Cast<UMaterialExpressionCustom>(Node))
        {
            if(Custom->Code.Contains(TEXT("DecodeSceneColorForMaterialNode(")))
            {
                // The wrap keeps its authored wisps and glow. Background sampling
                // happens in JXCombatOptics after the stereo target resolves.
                const bool bWrap=Path.Contains(TEXT("CinderHeat")) || Path.Contains(TEXT("FistAirWrap"));
                const FString Tint=bWrap?TEXT("float3(.028,.023,.018)"):TEXT("float3(.14,.28,.44)");
                Custom->Code=TEXT("#define DecodeSceneColorForMaterialNode(U) ")+Tint+TEXT("\n")
                    +Custom->Code+TEXT("\n#undef DecodeSceneColorForMaterialNode\n");
                Edited=true;
            }
            if(Custom->Code.Contains(TEXT("SceneTextureLookup(")) && !Custom->Code.Contains(TEXT("MobileSceneTextureLookup(")))
            {
                Custom->Code=TEXT("#define SceneTextureLookup(U,I,F) MobileSceneTextureLookup(Parameters,I,U)\n")
                    +Custom->Code+TEXT("\n#undef SceneTextureLookup\n");
                Edited=true;
            }
        }
        for(int32 Index=0;;++Index)
        {
            FExpressionInput* Pin=Node->GetInput(Index);
            if(!Pin)break;
            if(!Cast<UMaterialExpressionSceneColor>(Pin->Expression))continue;
            if(!Glow)
            {
                Glow=NewObject<UMaterialExpressionConstant3Vector>(Mat);
                Glow->Constant=(Path.Contains(TEXT("CinderHeat")) || Path.Contains(TEXT("FistAirWrap")))?FLinearColor(.028f,.023f,.018f):FLinearColor(.14f,.28f,.44f);
            }
            Pin->Connect(0,Glow);
            Edited=true;
        }
    }
    if(Glow)Mat->GetExpressionCollection().AddExpression(Glow);
    if(Edited)
    {
        Mat->StateId.D^=0x4d523033;
        Mat->UpdateCachedExpressionData();
        UE_LOG(LogTemp,Display,TEXT("JX_MOBILE shader %s"),*Path);
    }
}
}
#endif

class FJXGameModule : public FDefaultGameModuleImpl
{
#if WITH_EDITOR
    FDelegateHandle MobileCook;
    FTSTicker::FDelegateHandle CityChartTicker;
#endif
#if PLATFORM_ANDROID
    TRefCountPtr<UE::PackageName::IMountPoint> ModelingContent;
#endif
    void StartupModule() override
    {
#if PLATFORM_ANDROID
        // LineSetComponentMaterial references this cooked engine function. The
        // modeling editor module itself is absent from the APK, so mount its content only.
        if (!FPackageName::MountPointExists(TEXT("/MeshModelingToolsetExp/")))
            ModelingContent=FPackageName::RegisterMountPoint(TEXT("/MeshModelingToolsetExp/"),
                FPaths::EnginePluginsDir()/TEXT("Experimental/MeshModelingToolsetExp/Content/"));
#endif
        JXOpenXR::Register();
#if WITH_EDITOR
        if(IsRunningCookCommandlet() && FParse::Param(FCommandLine::Get(),TEXT("JXMobileCook")))
            MobileCook=FCoreUObjectDelegates::OnAssetLoaded.AddStatic(&PrepareMobileAsset);
        if (!IsRunningCommandlet() && !IsRunningGame())
            CityChartTicker=FTSTicker::GetCoreTicker().AddTicker(
                FTickerDelegate::CreateStatic(&AJXCityHandPhase::TickEditorChart),.6f);
#endif
    }
    void ShutdownModule() override
    {
#if WITH_EDITOR
        FCoreUObjectDelegates::OnAssetLoaded.Remove(MobileCook);
        FTSTicker::RemoveTicker(CityChartTicker);
#endif
        JXOpenXR::Unregister();
#if PLATFORM_ANDROID
        if (ModelingContent)
        {
            FPackageName::UnRegisterMountPoint(ModelingContent);
            ModelingContent.SafeRelease();
        }
#endif
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FJXGameModule, VR, "VR");
