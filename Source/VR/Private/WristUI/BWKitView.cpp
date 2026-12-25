#include "BWKitAtlas.h"
#include "Components/WidgetComponent.h"

#if PLATFORM_WINDOWS
#include "JXWristUI.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PixelShaderUtils.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneTexturesConfig.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "ShaderParameterStruct.h"

// A single post-tonemap pass in the Windows game view. The same world
// transforms drive the render quads, desktop finger reach and XR contact.
// Mobile HDR is off for PICO. It keeps the standard, unlit world widget path.
class FBWKitPlanePS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FBWKitPlanePS);
    SHADER_USE_PARAMETER_STRUCT(FBWKitPlanePS,FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, RoomColor)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, RoomDepth)
        SHADER_PARAMETER_SAMPLER(SamplerState, PlateSampler)
        SHADER_PARAMETER(FVector4f, FocusRoom)
        SHADER_PARAMETER(FVector4f, InputArea)
        SHADER_PARAMETER(FVector4f, OutputArea)
        SHADER_PARAMETER(FVector4f, TexelDepthCount)
        SHADER_PARAMETER_ARRAY(FVector4f, PanelU, [8])
        SHADER_PARAMETER_ARRAY(FVector4f, PanelV, [8])
        SHADER_PARAMETER_ARRAY(FVector4f, PanelQ, [8])
        SHADER_PARAMETER_TEXTURE(Texture2D, Plane0)
        SHADER_PARAMETER_TEXTURE(Texture2D, Plane1)
        SHADER_PARAMETER_TEXTURE(Texture2D, Plane2)
        SHADER_PARAMETER_TEXTURE(Texture2D, Plane3)
        SHADER_PARAMETER_TEXTURE(Texture2D, Plane4)
        SHADER_PARAMETER_TEXTURE(Texture2D, Plane5)
        SHADER_PARAMETER_TEXTURE(Texture2D, Plane6)
        SHADER_PARAMETER_TEXTURE(Texture2D, Plane7)
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return IsPCPlatform(P.Platform)&&IsFeatureLevelSupported(P.Platform,ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FBWKitPlanePS,"/Project/BWKitPlane.usf","MainPS",SF_Pixel);

namespace
{
struct FBWSurface
{
    FVector Corner,Right,Down;
    FTextureReferenceRHIRef Texture;
    int32 Priority=0;
    float Alpha=1.f;
    bool bUseFrost=false;
    float Margin=0.f;
    FVector4f Focus=FVector4f(0,0,0,0);
};
using FSurfaceList=TArray<FBWSurface,TInlineAllocator<8>>;
FVector4f Area(const FIntRect& R)
{
    return FVector4f(R.Min.X,R.Min.Y,R.Width(),R.Height());
}

FScreenPassTexture CompositeKit(FRDGBuilder& Builder,const FSceneView& V,
    const FPostProcessMaterialInputs& Inputs,FSurfaceList Planes)
{
    const auto Input=FScreenPassTexture::CopyFromSlice(Builder,Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
    auto Output=Inputs.OverrideOutput;
    if(!Output.IsValid())Output=FScreenPassRenderTarget::CreateFromInput(Builder,Input,V.GetOverwriteLoadAction(),TEXT("BWKitColor"));
    auto* P=Builder.AllocParameters<FBWKitPlanePS::FParameters>();
    P->View=V.ViewUniformBuffer;
    P->InputArea=Area(Input.ViewRect);P->OutputArea=Area(Output.ViewRect);
    P->RoomColor=Input.Texture;
    const auto* Targets=Inputs.SceneTextures.SceneTextures?Inputs.SceneTextures.SceneTextures->GetContents():nullptr;
    FRDGTextureRef Depth=Targets?Targets->SceneDepthTexture:nullptr;
    const bool bDepth=HasBeenProduced(Depth)&&Depth->Desc.Dimension==ETextureDimension::Texture2D&&
        Depth->Desc.NumSamples==1&&Depth->Desc.Extent.X>1&&Depth->Desc.Extent.Y>1&&
        !EnumHasAnyFlags(Depth->Desc.Flags,TexCreate_Memoryless);
    P->RoomDepth=bDepth?Depth:Input.Texture;
    P->PlateSampler=TStaticSamplerState<SF_Bilinear,AM_Clamp,AM_Clamp,AM_Clamp>::GetRHI();
    const FMatrix VP=V.ViewMatrices.GetWorldToView()*V.ViewMatrices.GetViewToClipNoAA();
    auto Screen=[&](FVector Point)
    {
        const FVector4 H=VP.TransformPosition(Point);
        return FVector(.5*(H.W+H.X),.5*(H.W-GProjectionSignY*H.Y),H.W);
    };
    // Invert the perspective transform for each physical screen once per
    // eye. The reciprocal denominator also gives view-space depth in cm.
    FRHITexture* Texture[8];
    for(int I=0;I<8;++I)
    {
        P->PanelU[I]=P->PanelV[I]=P->PanelQ[I]=FVector4f(0,0,0,0);
        Texture[I]=GBlackTexture->TextureRHI.GetReference();
    }
    P->FocusRoom=FVector4f(0,0,0,0);
    int N=0;
    for(const auto& Plane:Planes)
    {
        if(N>=8||!Plane.Texture.IsValid())break;
        const FVector C=Screen(Plane.Corner);
        const FVector A=Screen(Plane.Right)-C,B=Screen(Plane.Down)-C;
        const double Den=(A^B)|C;
        if(FMath::Abs(Den)<1.e-8)continue;
        P->PanelU[N]=FVector4f(FVector3f((B^C)/Den),Plane.Alpha);
        P->PanelV[N]=FVector4f(FVector3f((C^A)/Den),Plane.bUseFrost?1.f:0.f);
        P->PanelQ[N]=FVector4f(FVector3f((A^B)/Den),Plane.Margin);
        if(Plane.Focus.X>P->FocusRoom.X)P->FocusRoom=Plane.Focus;
        Texture[N++]=Plane.Texture.GetReference();
    }
    P->TexelDepthCount=FVector4f(1.f/Input.Texture->Desc.Extent.X,1.f/Input.Texture->Desc.Extent.Y,bDepth?1.f:0.f,float(N));
    P->Plane0=Texture[0];
    P->Plane1=Texture[1];
    P->Plane2=Texture[2];
    P->Plane3=Texture[3];
    P->Plane4=Texture[4];
    P->Plane5=Texture[5];
    P->Plane6=Texture[6];
    P->Plane7=Texture[7];
    P->RenderTargets[0]=Output.GetRenderTargetBinding();
    auto* Map=GetGlobalShaderMap(V.GetShaderPlatform());
    TShaderMapRef<FBWKitPlanePS> Shader(Map);
    FPixelShaderUtils::AddFullscreenPass(Builder,Map,RDG_EVENT_NAME("BetweenWorldsUI"),Shader,P,Output.ViewRect);
    return Output;
}
}

class FBWKitView final:public FWorldSceneViewExtension
{
public:
    FBWKitView(const FAutoRegister& A,UWorld* World):FWorldSceneViewExtension(A,World){}
    bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context)const override
    {
        return bActive&&FWorldSceneViewExtension::IsActiveThisFrame_Internal(Context);
    }
    int32 GetPriority()const override{return -100;}
    void BeginRenderViewFamily(FSceneViewFamily& Family) override
    {
        if(!Family.Views.Num()||!Family.Views[0]->bIsGameView||Family.Views[0]->bIsSceneCapture)return;
        FSurfaceList List;
        const bool Render=Family.EngineShowFlags.PostProcessing&&Family.EngineShowFlags.Tonemapper&&
            Family.Views[0]->GetFeatureLevel()>=ERHIFeatureLevel::SM5;
        for(const auto& Weak:Surfaces)
        {
            UWidgetComponent* W=Weak.Get();
            if(!W||!W->IsRegistered()||!W->IsVisible()||W->bHiddenInGame)continue;
            if(bool(W->bRenderInMainPass)==Render)W->SetRenderInMainPass(!Render);
            if(!Render||!W->GetRenderTarget()||!W->GetMaterialInstance())continue;
            const FLinearColor Tint=W->GetMaterialInstance()->K2_GetVectorParameterValue(TEXT("TintColorAndOpacity"));
            if(Tint.A<=.0001f)continue;
            auto Ref=W->GetRenderTarget()->TextureReference.TextureReferenceRHI;
            if(!Ref.IsValid())continue;
            const FTransform& Pose=W->GetComponentTransform();
            const FVector2D Size=W->GetCurrentDrawSize(),Pivot=W->GetPivot();
            auto At=[&](double X,double Y){return Pose.TransformPosition(FVector(0,(Pivot.X-X)*Size.X,(Pivot.Y-Y)*Size.Y));};
            const FString Key=W->GetName();
            const bool Frost=Key==TEXT("Settings")||Key.EndsWith(TEXT("_Card"));
            const float HandBias=Key==TEXT("DeckPalmHalo")?2.7f:0.f;
            FVector4f Focus(0,0,0,0);
            if(const auto* Wrist=Cast<AJXWristUI>(W->GetOwner());Wrist&&!Wrist->bXR)
            {
                // The key image in the kit is defocused real surroundings.
                // Leave the tracked player and any unrelated viewport alone.
                if(Key==TEXT("Settings")&&!Wrist->bGuide)
                    Focus=Wrist->bSuspended?FVector4f(7,.38f,.67f,1):FVector4f(3,.18f,.34f,1);
                else if(Key==TEXT("DeckHeader"))Focus=FVector4f(3,.15f,.28f,1);
                if(Focus.X>0)Focus.W*=FMath::SmoothStep(.28f,.90f,float(W->GetComponentScale().Z)/.032f);
            }
            List.Add({At(0,0),At(1,0),At(0,1),MoveTemp(Ref),W->TranslucencySortPriority,Tint.A,Frost,HandBias,Focus});
        }
        List.StableSort([](const auto& A,const auto& B){return A.Priority<B.Priority;});
        if(!bHadPanels && List.IsEmpty())return;
        bHadPanels=!List.IsEmpty();
        ENQUEUE_RENDER_COMMAND(BWKitSurfaces)(
            [Self=StaticCastSharedRef<FBWKitView>(AsShared()),Data=MoveTemp(List)](FRHICommandListImmediate&)mutable
            {Self->Frame=MoveTemp(Data);});
    }
    void SubscribeToPostProcessingPass(EPostProcessingPass Pass,const FSceneView& V,
        FPostProcessingPassDelegateArray& Callbacks,bool Enabled)override
    {
        if(Pass!=EPostProcessingPass::Tonemap||!Enabled||Frame.IsEmpty()||!V.bIsGameView||
           V.bIsSceneCapture||V.bIsReflectionCapture||V.bIsPlanarReflection||!V.IsPerspectiveProjection()||
           V.GetFeatureLevel()<ERHIFeatureLevel::SM5)return;
        Callbacks.Add(FPostProcessingPassDelegate::CreateStatic(&CompositeKit,Frame));
    }
    TArray<TWeakObjectPtr<UWidgetComponent>> Surfaces;
    bool bActive=true,bHadPanels=false;
    FSurfaceList Frame;
};
#endif

void UBWKitAtlas::RegisterPlane(UWidgetComponent* Panel)
{
#if PLATFORM_WINDOWS
    if(!KitView)KitView=FSceneViewExtensions::NewExtension<FBWKitView>(GetWorld());
    KitView->Surfaces.RemoveAll([](const auto& W){return !W.IsValid();});
    KitView->Surfaces.AddUnique(Panel);
    Panel->SetTickWhenOffscreen(true);
    Panel->SetRenderInMainPass(false);
#endif
}

void UBWKitAtlas::ReleasePlanes()
{
#if PLATFORM_WINDOWS
    if(KitView){KitView->bActive=false;KitView.Reset();}
#endif
}
