#include "JXFocus3Alpha.h"

#if PLATFORM_WINDOWS || PLATFORM_ANDROID
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphResources.h"
#include "ShaderParameterStruct.h"

class FJXReturnPortalPS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FJXReturnPortalPS);
    SHADER_USE_PARAMETER_STRUCT(FJXReturnPortalPS, FGlobalShader);

    class FDepthSource : SHADER_PERMUTATION_INT("JX_DEPTH_SOURCE", 3);
    using FPermutationDomain = TShaderPermutationDomain<FDepthSource>;

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(FMatrix44f, ClipToAperture)
        SHADER_PARAMETER(FVector2f, ViewMin)
        SHADER_PARAMETER(FVector2f, InvViewSize)
        SHADER_PARAMETER(float, ProjectionSignY)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepth2D)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, SceneDepthArray)
        SHADER_PARAMETER(uint32, DepthSlice)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsAndroidPlatform(Parameters.Platform);
    }
};

IMPLEMENT_GLOBAL_SHADER(FJXReturnPortalPS, "/Project/JXFocus3ReturnPortal.usf", "MainPS", SF_Pixel);
#endif

#if PLATFORM_ANDROID
#include "Engine/Engine.h"
#include "IOpenXRHMD.h"
#include "IXRTrackingSystem.h"
#include "OneColorShader.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "SceneRenderTargetParameters.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "StereoRendering.h"
#include "Templates/Atomic.h"
#include "UnrealClient.h"

namespace
{
    TAtomic<bool> bInvertEyeAlpha{false};
    TOptional<FJXReturnPortalAperture> ReturnAperture;
    bool bShowHubCamera = false;
    TAtomic<int64> CameraFrameDisplayTime{0};

    void MarkCameraFrameReady(FRDGBuilder& GraphBuilder, int64 DisplayTime)
    {
        GraphBuilder.AddPostExecuteCallback([&RHICmdList = GraphBuilder.RHICmdList, DisplayTime]
        {
            RHICmdList.EnqueueLambda(TEXT("JieXiFocus3CameraFrameReady"), [DisplayTime](FRHICommandListBase&)
            {
                CameraFrameDisplayTime.Store(DisplayTime);
            });
        });
    }

    void AddReturnMaskPass(FRDGBuilder& GraphBuilder, const FSceneView& View, FRDGTextureRef EyeTexture,
        const FJXReturnPortalAperture& Aperture, int32 Slice)
    {
        const FIntRect& Rectangle = View.UnscaledViewRect;
        const FVector Center = Aperture.Center + View.ViewMatrices.GetPreViewTranslation();
        const FVector& X = Aperture.Along;
        const FVector& Y = Aperture.Across;
        const FVector& Z = Aperture.Normal;
        const FMatrix TranslatedWorldToAperture(
            FPlane(X.X, Y.X, Z.X, 0.), FPlane(X.Y, Y.Y, Z.Y, 0.), FPlane(X.Z, Y.Z, Z.Z, 0.),
            FPlane(-FVector::DotProduct(Center, X), -FVector::DotProduct(Center, Y), -FVector::DotProduct(Center, Z), 1.));

        FJXReturnPortalPS::FParameters* Parameters = GraphBuilder.AllocParameters<FJXReturnPortalPS::FParameters>();
        Parameters->ClipToAperture = FMatrix44f(View.ViewMatrices.GetClipToTranslatedWorld() * TranslatedWorldToAperture);
        Parameters->ViewMin = FVector2f(Rectangle.Min.X, Rectangle.Min.Y);
        Parameters->InvViewSize = FVector2f(1.f / Rectangle.Width(), 1.f / Rectangle.Height());
        Parameters->ProjectionSignY = GProjectionSignY;
        Parameters->SceneDepth2D = nullptr;
        Parameters->SceneDepthArray = nullptr;
        Parameters->DepthSlice = Slice >= 0 ? static_cast<uint32>(Slice) : 0;
        Parameters->RenderTargets[0] = FRenderTargetBinding(EyeTexture, ERenderTargetLoadAction::ELoad, 0, static_cast<int16>(Slice));

        FJXReturnPortalPS::FPermutationDomain Permutation;
        if (View.bIsViewInfo && View.GetFeatureLevel() == ERHIFeatureLevel::ES3_1)
        {
            const auto MobileTextures = CreateMobileSceneTextureUniformBuffer(GraphBuilder, View,
                EMobileSceneTextureSetupMode::SceneDepth);
            const auto* Textures = MobileTextures ? MobileTextures->GetContents() : nullptr;
            FRDGTextureRef Depth = Textures ? (Slice >= 0 ? Textures->SceneDepthTextureArray : Textures->SceneDepthTexture) : nullptr;
            if (Depth && Depth->Desc.Dimension == EyeTexture->Desc.Dimension && Depth->Desc.Extent == EyeTexture->Desc.Extent &&
                Depth->Desc.NumSamples == 1 && !EnumHasAnyFlags(Depth->Desc.Flags, TexCreate_Memoryless) &&
                (Slice < 0 || Slice < Depth->Desc.ArraySize))
            {
                if (Slice >= 0) Parameters->SceneDepthArray = Depth;
                else Parameters->SceneDepth2D = Depth;
                Permutation.Set<FJXReturnPortalPS::FDepthSource>(Slice >= 0 ? 2 : 1);
            }
        }

        const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());
        const TShaderMapRef<FJXReturnPortalPS> PixelShader(ShaderMap, Permutation);
        FRHIBlendState* MaskCoverage = TStaticBlendState<CW_RGBA, BO_Add, BF_Zero, BF_SourceAlpha,
            BO_Add, BF_One, BF_Zero>::GetRHI();
        FPixelShaderUtils::AddFullscreenPass(GraphBuilder, ShaderMap, RDG_EVENT_NAME("JieXiFocus3ReturnAperture"),
            PixelShader, Parameters, Rectangle, MaskCoverage);
    }

    class FJXFocus3AlphaViewExtension final : public FHMDSceneViewExtension
    {
    public:
        explicit FJXFocus3AlphaViewExtension(const FAutoRegister& AutoRegister)
            : FHMDSceneViewExtension(AutoRegister)
        {
        }

        void PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& ViewFamily) override
        {
            if (!bInvertEyeAlpha.Load() || ViewFamily.Views.IsEmpty() || !ViewFamily.RenderTarget ||
                !IStereoRendering::IsStereoEyeView(*ViewFamily.Views[0]) || ViewFamily.Views[0]->bIsSceneCapture)
            {
                return;
            }

            FRDGTextureRef EyeTexture = ViewFamily.RenderTarget->GetRenderTargetTexture(GraphBuilder);
            if (!EyeTexture || !EnumHasAnyFlags(GetPixelFormatValidChannels(EyeTexture->Desc.Format), EPixelFormatChannelFlags::A))
            {
                return;
            }

            if (!bShowHubCamera && !ReturnAperture) return;
            const IOpenXRHMD* OpenXR = GEngine && GEngine->XRSystem.IsValid() ? GEngine->XRSystem->GetIOpenXRHMD() : nullptr;
            const int64 DisplayTime = OpenXR ? OpenXR->GetDisplayTime() : 0;
            if (!DisplayTime) return;

            const bool bIsArray = EyeTexture->Desc.Dimension == ETextureDimension::Texture2DArray;
            const int32 SliceCount = bIsArray ? EyeTexture->Desc.ArraySize : 1;
            if (ReturnAperture)
            {
                TArray<const FSceneView*, TInlineAllocator<2>> Eyes;
                for (const FSceneView* View : ViewFamily.Views)
                {
                    if (!IStereoRendering::IsStereoEyeView(*View)) continue;
                    const FIntRect& Rect = View->UnscaledViewRect;
                    if (Rect.Min.X < 0 || Rect.Min.Y < 0 || Rect.Max.X > EyeTexture->Desc.Extent.X ||
                        Rect.Max.Y > EyeTexture->Desc.Extent.Y || Rect.Width() <= 0 || Rect.Height() <= 0) return;
                    Eyes.Add(View);
                }
                if (Eyes.Num() != 2 || (bIsArray && SliceCount != Eyes.Num())) return;

                for (int32 Eye = 0; Eye < Eyes.Num(); ++Eye)
                    AddReturnMaskPass(GraphBuilder, *Eyes[Eye], EyeTexture, ReturnAperture.GetValue(), bIsArray ? Eye : -1);

                if (!bReportedReturnMask)
                {
                    bReportedReturnMask = true;
                    UE_LOG(LogTemp, Display, TEXT("JX MR: wrote stereo return aperture mask (%d x %d, %d layers)"),
                        EyeTexture->Desc.Extent.X, EyeTexture->Desc.Extent.Y, SliceCount);
                }
                MarkCameraFrameReady(GraphBuilder, DisplayTime);
                return;
            }

            // Mobile forward can render directly into the XR swapchain. Blend into its alpha
            // attachment to convert Unreal's inverse coverage without sampling the same image.
            FRHIBlendState* InvertAlpha = TStaticBlendState<CW_ALPHA, BO_Add, BF_One, BF_Zero,
                BO_Add, BF_InverseDestAlpha, BF_Zero>::GetRHI();
            const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(ViewFamily.GetShaderPlatform());
            const TShaderMapRef<FOneColorPS> PixelShader(ShaderMap);
            const FIntRect EyeRect(FIntPoint::ZeroValue, EyeTexture->Desc.Extent);
            const FLinearColor Source = FLinearColor::White;

            for (int32 Slice = 0; Slice < SliceCount; ++Slice)
            {
                FOneColorPS::FParameters* Parameters = GraphBuilder.AllocParameters<FOneColorPS::FParameters>();
                PixelShader->FillParameters(*Parameters, &Source, 1);
                Parameters->RenderTargets[0] = FRenderTargetBinding(EyeTexture, ERenderTargetLoadAction::ELoad, 0,
                    bIsArray ? static_cast<int16>(Slice) : -1);
                FPixelShaderUtils::AddFullscreenPass(GraphBuilder, ShaderMap, RDG_EVENT_NAME("JieXiFocus3InvertAlpha"),
                    PixelShader, Parameters, EyeRect, InvertAlpha);
            }
            MarkCameraFrameReady(GraphBuilder, DisplayTime);
        }

    protected:
        bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override
        {
            return bInvertEyeAlpha.Load() && FHMDSceneViewExtension::IsActiveThisFrame_Internal(Context);
        }

    private:
        bool bReportedReturnMask = false;
    };

    TSharedPtr<FJXFocus3AlphaViewExtension, ESPMode::ThreadSafe> ViewExtension;
}

void JXFocus3Alpha::Register()
{
    if (IsInGameThread() && GEngine && GEngine->ViewExtensions.IsValid() && !ViewExtension.IsValid())
    {
        ViewExtension = FSceneViewExtensions::NewExtension<FJXFocus3AlphaViewExtension>();
    }
}

void JXFocus3Alpha::Unregister()
{
    bInvertEyeAlpha.Store(false);
    ViewExtension.Reset();
}

void JXFocus3Alpha::SetEnabled(bool bEnabled)
{
    if (bEnabled)
    {
        Register();
    }
    bInvertEyeAlpha.Store(bEnabled);
}

void JXFocus3Alpha::SetCameraRequest(bool bShowHub, TOptional<FJXReturnPortalAperture> Aperture)
{
    // Queue the request with the game frame so it cannot overtake queued XR views.
    ENQUEUE_RENDER_COMMAND(JieXiFocus3CameraRequest)(
        [bShowHub, Aperture = MoveTemp(Aperture)](FRHICommandListImmediate&)
        {
            if (ReturnAperture.IsSet() != Aperture.IsSet())
                UE_LOG(LogTemp, Display, TEXT("JX MR: live return aperture requested=%d"), Aperture.IsSet());
            bShowHubCamera = bShowHub;
            ReturnAperture = Aperture;
        });
}

bool JXFocus3Alpha::ConsumeCameraFrame_RHIThread(int64 DisplayTime)
{
    int64 Expected = DisplayTime;
    return DisplayTime != 0 && CameraFrameDisplayTime.CompareExchange(Expected, 0);
}
#else
void JXFocus3Alpha::Register() {}
void JXFocus3Alpha::Unregister() {}
void JXFocus3Alpha::SetEnabled(bool) {}
void JXFocus3Alpha::SetCameraRequest(bool, TOptional<FJXReturnPortalAperture>) {}
bool JXFocus3Alpha::ConsumeCameraFrame_RHIThread(int64) { return false; }
#endif
