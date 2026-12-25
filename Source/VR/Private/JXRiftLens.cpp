#include "JXRiftLens.h"

#if PLATFORM_WINDOWS
#include "ConvexVolume.h"
#include "EngineModule.h"
#include "RendererInterface.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "PixelShaderUtils.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneTexturesConfig.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "ShaderParameterStruct.h"
#include "Engine/Texture2D.h"
#include "Math/TranslationMatrix.h"
#include "GlobalRenderResources.h"

// Forward VR renders into a multisampled target. Read only this eye's opaque
// samples, leaving the renderer's own MSAA target live for translucency.
class FJXRiftResolvePS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FJXRiftResolvePS);
    SHADER_USE_PARAMETER_STRUCT(FJXRiftResolvePS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, RiftOpaqueMS)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsPCPlatform(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FJXRiftResolvePS, "/Project/JXRiftLens.usf", "ResolveOpaquePS", SF_Pixel);

class FJXRiftLensPS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FJXRiftLensPS);
    SHADER_USE_PARAMETER_STRUCT(FJXRiftLensPS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, RiftScene)
        SHADER_PARAMETER_SAMPLER(SamplerState, RiftSampler)
        SHADER_PARAMETER(uint32, RiftOpaquePass)
        SHADER_PARAMETER(FVector4f, RiftInputRect)
        SHADER_PARAMETER(FVector2f, RiftTexelSize)
        SHADER_PARAMETER(FVector4f, RiftOutputRect)
        SHADER_PARAMETER(FVector4f, RiftCenterRadius)
        SHADER_PARAMETER(FVector4f, RiftMotion)
        SHADER_PARAMETER(FVector4f, RiftEyeLocal)
        SHADER_PARAMETER(FVector4f, RiftSource)
        SHADER_PARAMETER(FVector4f, RiftForward)
        SHADER_PARAMETER(FVector4f, RiftRight)
        SHADER_PARAMETER(FVector4f, RiftUp)
        SHADER_PARAMETER(FMatrix44f, RiftWorldToRoom)
        SHADER_PARAMETER(FVector4f, RiftRoomBounds)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, RiftDepth)
        SHADER_PARAMETER_TEXTURE(Texture2D, RiftGlyphs)
        SHADER_PARAMETER_TEXTURE(Texture2D, RiftLabels)
        SHADER_PARAMETER_SAMPLER(SamplerState, RiftGlyphSampler)
        SHADER_PARAMETER(FVector4f, RiftGesture)
        SHADER_PARAMETER_ARRAY(FVector4f, RiftPose, [5])
        SHADER_PARAMETER_ARRAY(FVector4f, RiftAxis, [5])
        SHADER_PARAMETER_ARRAY(FVector4f, RiftDye, [5])
        SHADER_PARAMETER_ARRAY(FVector4f, RiftGateMotion, [5])
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsPCPlatform(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

IMPLEMENT_GLOBAL_SHADER(FJXRiftLensPS, "/Project/JXRiftLens.usf", "MainPS", SF_Pixel);

namespace
{
    // Isolate the original image pass for visual checks at arbitrary resolutions.
    TAutoConsoleVariable<int32> CVarRiftReference(TEXT("jx.Rift.Reference"), 0,
        TEXT("0 = fixed in room, 1 = original animated, 2 = original at capture time"), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarRiftCaptureTime(TEXT("jx.Rift.CaptureTime"), FJXRiftLens::ReferenceTime,
        TEXT("Shadertoy iTime in reference mode 2"), ECVF_RenderThreadSafe);

    struct FJXRiftFrame
    {
        FVector Center;
        float Radius;
        FVector4f Motion{0.f,0.f,0.f,0.f}; // dispersion, clockwise travel, opacity, game time
        FMatrix44f WorldToRoom = FMatrix44f::Identity;
        FVector3f RoomBounds = FVector3f::ZeroVector;
        bool bOriginal = false;
        TSharedPtr<const FJXRiftSurface> Surface;
        FTextureReferenceRHIRef Glyphs, Labels;
    };

    // This snapshot is per eye, not shared with the game thread or other views.
    struct FJXRiftProjection
    {
        FVector4f CenterRadius;
        FVector4f Motion;
        FVector4f EyeLocal;
        FVector4f Source;
        FVector4f Forward;
        FVector4f Right;
        FVector4f Up;
        FMatrix44f WorldToRoom;
        FVector3f RoomBounds;
        FMatrix44f RelativeToClip;
        TSharedPtr<const FJXRiftSurface> Surface;
        FTextureReferenceRHIRef Glyphs, Labels;
    };

    FVector4f RiftRect(const FIntRect& Rect)
    {
        return FVector4f(float(Rect.Min.X), float(Rect.Min.Y), float(Rect.Width()), float(Rect.Height()));
    }

    void DrawRift(FRDGBuilder& GraphBuilder, const FSceneView& View, const FJXRiftProjection& Eye,
        FScreenPassTexture Scene, FScreenPassRenderTarget Output, FRDGTextureRef Depth, bool bOpaque)
    {
        auto* Params = GraphBuilder.AllocParameters<FJXRiftLensPS::FParameters>();
        Params->RiftScene = Scene.Texture;
        Params->RiftOpaquePass = bOpaque ? 1u : 0u;
        Params->RiftSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
        Params->RiftTexelSize = FVector2f(1.f / Scene.Texture->Desc.Extent.X, 1.f / Scene.Texture->Desc.Extent.Y);
        Params->RiftInputRect = RiftRect(Scene.ViewRect);
        Params->RiftOutputRect = RiftRect(Output.ViewRect);
        Params->RiftCenterRadius = Eye.CenterRadius;
        Params->RiftMotion = Eye.Motion;
        Params->RiftEyeLocal = Eye.EyeLocal;
        Params->RiftSource = Eye.Source;
        Params->RiftForward = Eye.Forward;
        Params->RiftRight = Eye.Right;
        Params->RiftUp = Eye.Up;
        Params->RiftWorldToRoom = Eye.WorldToRoom;

        // Post-tonemap color may have been upscaled by TSR. The resolved
        // scene depth still uses the primary view rectangle and temporal
        // jitter in the view uniform buffer, not the output color rectangle.
        Params->View = View.ViewUniformBuffer;
        const bool bHasDepth = HasBeenProduced(Depth) && Depth->Desc.Dimension == ETextureDimension::Texture2D &&
            Depth->Desc.NumSamples == 1 && Depth->Desc.Extent.X > 1 && Depth->Desc.Extent.Y > 1 &&
            !EnumHasAnyFlags(Depth->Desc.Flags, TexCreate_Memoryless);
        // Bind a legal 2D fallback even when the depth test is disabled.
        Params->RiftDepth = bHasDepth ? Depth : Scene.Texture;
        Params->RiftRoomBounds = FVector4f(Eye.RoomBounds, bHasDepth ? 1.f : 0.f);
        Params->RiftGlyphSampler = TStaticSamplerState<SF_Trilinear,AM_Clamp,AM_Clamp,AM_Clamp>::GetRHI();
        Params->RiftGesture = FVector4f(0,0,0,1);
        static_assert(FJXRiftSurface::GateCount == 5);
        for (int32 I=0; I<FJXRiftSurface::GateCount; ++I)
        {
            const auto Gate = Eye.Surface ? Eye.Surface->Gates[I] : FJXRiftSurface::FGate{};
            Params->RiftPose[I] = Gate.Pose;
            Params->RiftAxis[I] = Gate.Axis;
            Params->RiftDye[I] = Gate.Dye;
            Params->RiftGateMotion[I] = Gate.Motion;
        }
        Params->RiftLabels = GBlackTexture->TextureRHI.GetReference();
        Params->RiftGlyphs = GBlackTexture->TextureRHI.GetReference();
        if (Eye.Surface && Eye.Source.W < .5f)
        {
            Params->RiftGesture = Eye.Surface->Gesture;
            if (Eye.Labels.IsValid()) Params->RiftLabels = Eye.Labels.GetReference();
            if (Eye.Glyphs.IsValid()) Params->RiftGlyphs = Eye.Glyphs.GetReference();
        }
        Params->RenderTargets[0] = Output.GetRenderTargetBinding();
        const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());
        const TShaderMapRef<FJXRiftLensPS> Shader(ShaderMap);
        FPixelShaderUtils::AddFullscreenPass(GraphBuilder, ShaderMap, RDG_EVENT_NAME("JieXiRiftLens"),
            Shader, Params, Output.ViewRect);
    }

    // Preserve the original post-tonemap pass for the editor reference images.
    FScreenPassTexture AddRiftLensPass(FRDGBuilder& GraphBuilder, const FSceneView& View,
        const FPostProcessMaterialInputs& Inputs, FJXRiftProjection Eye)
    {
        const FScreenPassTexture Scene = FScreenPassTexture::CopyFromSlice(GraphBuilder,
            Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
        FScreenPassRenderTarget Output = Inputs.OverrideOutput;
        if (!Output.IsValid())
        {
            Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Scene, View.GetOverwriteLoadAction(),
                TEXT("JXRiftLensColor"));
        }
        const auto* Textures = Inputs.SceneTextures.SceneTextures
            ? Inputs.SceneTextures.SceneTextures->GetContents() : nullptr;
        DrawRift(GraphBuilder, View, Eye, Scene, Output, Textures ? Textures->SceneDepthTexture : nullptr, false);
        return Output;
    }

    void DrawOpaqueRift(FPostOpaqueRenderParameters& P, const FSceneView& View, const FJXRiftProjection& Eye)
    {
        auto& Graph = *P.GraphBuilder;
        FRDGTextureRef Color = P.ColorTexture;
        const FIntRect Rect = P.ViewportRect;
        // Never sample and write the same resource. A packed stereo eye must
        // not resolve, filter across or overwrite its neighbouring viewport.
        auto Desc = FRDGTextureDesc::Create2D(Color->Desc.Extent, Color->Desc.Format,
            FClearValueBinding::None, TexCreate_RenderTargetable | TexCreate_ShaderResource);
        FRDGTextureRef Opaque = Graph.CreateTexture(Desc, TEXT("JXRiftOpaqueRoom"));
        if (Color->Desc.NumSamples > 1)
        {
            auto* Params = Graph.AllocParameters<FJXRiftResolvePS::FParameters>();
            Params->RiftOpaqueMS = Color;
            Params->RenderTargets[0] = FRenderTargetBinding(Opaque, ERenderTargetLoadAction::ENoAction);
            const auto* Map = GetGlobalShaderMap(View.GetShaderPlatform());
            TShaderMapRef<FJXRiftResolvePS> Shader(Map);
            FPixelShaderUtils::AddFullscreenPass(Graph, Map, RDG_EVENT_NAME("JXRiftResolveOpaque"),
                Shader, Params, Rect);
        }
        else
        {
            AddCopyTexturePass(Graph, Color, Opaque, Rect.Min, Rect.Min, Rect.Size());
        }
        const auto* Textures = P.SceneTexturesUniformParams ? P.SceneTexturesUniformParams->GetContents() : nullptr;
        FRDGTextureRef Depth = Textures ? Textures->SceneDepthTexture : P.DepthTexture;
        DrawRift(Graph, View, Eye, FScreenPassTexture(Opaque, Rect),
            FScreenPassRenderTarget(Color, Rect, ERenderTargetLoadAction::ELoad), Depth, true);
    }
}

class FJXRiftLensView final : public FWorldSceneViewExtension
{
public:
    FJXRiftLensView(const FAutoRegister& AutoRegister, UWorld* InWorld)
        : FWorldSceneViewExtension(AutoRegister, InWorld),
          bEditorPreview(InWorld->WorldType == EWorldType::Editor) {}

    bool BelongsTo(UWorld* InWorld) const { return GetWorld() == InWorld; }

    bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override
    {
        return bActive && FWorldSceneViewExtension::IsActiveThisFrame_Internal(Context);
    }

    void SubscribeToPostProcessingPass(EPostProcessingPass Pass, const FSceneView& View,
        FPostProcessingPassDelegateArray& Callbacks, bool bEnabled) override
    {
        if (Pass != EPostProcessingPass::Tonemap || !bEnabled || UseOpaquePass()) return;
        WithProjection(View, [&Callbacks](const FJXRiftProjection& Eye)
        {
            Callbacks.Add(FPostProcessingPassDelegate::CreateStatic(&AddRiftLensPass, Eye));
        });
    }

    // The renderer's post-opaque delegate is global. Match only views gathered
    // by this world extension, and only within the current render graph.
    void PreRenderView_RenderThread(FRDGBuilder& Graph, FSceneView& View) override
    {
        if (!bEditorPreview && View.bIsGameView && !View.bIsSceneCapture && !View.bIsReflectionCapture &&
            !View.bIsPlanarReflection)
            PendingViews.Add({&Graph, &View});
    }
    void PostRenderViewFamily_RenderThread(FRDGBuilder& Graph, FSceneViewFamily& Family) override
    {
        PendingViews.RemoveAll([&](const FPending& Item)
        {
            return Item.Graph == &Graph && Item.View->Family == &Family;
        });
    }
    void PostOpaque(FPostOpaqueRenderParameters& P)
    {
        const int32 Index = PendingViews.IndexOfByPredicate([&](const FPending& Item)
        {
            return Item.Graph == P.GraphBuilder && Item.View == P.Uid;
        });
        if (Index == INDEX_NONE) return;
        const FSceneView& View = *PendingViews[Index].View;
        PendingViews.RemoveAtSwap(Index);
        if (!UseOpaquePass() || !HasBeenProduced(P.ColorTexture) || P.ViewportRect.IsEmpty() ||
            P.ColorTexture->Desc.Dimension != ETextureDimension::Texture2D) return;
        WithProjection(View, [&](const FJXRiftProjection& Eye) { DrawOpaqueRift(P, View, Eye); });
    }

    bool UseOpaquePass() const
    {
        return !bEditorPreview && !Frame.bOriginal && CVarRiftReference.GetValueOnRenderThread() <= 0;
    }

    template<typename Callback>
    void WithProjection(const FSceneView& View, Callback&& Draw)
    {
        if ((!View.bIsGameView && !bEditorPreview) ||
            View.bIsSceneCapture || View.bIsReflectionCapture || View.bIsPlanarReflection ||
            !View.IsPerspectiveProjection() || View.GetFeatureLevel() < ERHIFeatureLevel::SM5 ||
            Frame.Radius <= 0.f) return;

        const int32 Mode = CVarRiftReference.GetValueOnRenderThread();
        const bool bReference = Frame.bOriginal || Mode > 0;
        // Project separately for each eye, without temporal jitter. Coordinates are
        // normalized to this view, not to the shared scene-color backing texture.
        const FMatrix& Projection = View.ViewMatrices.GetViewToClipNoAA();
        const FVector4 Clip = (View.ViewMatrices.GetWorldToView() * Projection).TransformPosition(Frame.Center);
        // Test the entire refracting volume. A projected center outside this
        // eye's rectangle can still have a visible, highly oblique silhouette.
        if (!bReference && !Frame.Surface &&
            (Clip.W <= .1 || !View.ViewFrustum.IntersectSphere(Frame.Center, 4.2f * Frame.Radius))) return;

        const double Scale = 0.5 / FMath::Max(.1,Clip.W);
        const double FocalX = FMath::Abs(Projection.M[0][0]);
        const double FocalY = FMath::Abs(Projection.M[1][1]);
        if (FocalX < UE_SMALL_NUMBER || FocalY < UE_SMALL_NUMBER) return;
        FVector4f CenterRadius(float(0.5 + Clip.X * Scale), float(0.5 - Clip.Y * Scale * GProjectionSignY),
            float(FocalX * Scale * Frame.Radius), float(FocalY * Scale * Frame.Radius));

        // Subtract in double precision before narrowing, so large world
        // coordinates do not degrade the ray/sphere intersection.
        const FVector EyeLocal = View.ViewMatrices.GetViewOrigin() - Frame.Center;
        FVector4f Motion = Frame.Motion;
        if (bEditorPreview)
        {
            // Editor preview has no game tick. Real-time perspective views
            // still advance iTime, and pausing PIE freezes the game clock.
            Motion.W = FJXRiftLens::ReferenceTime + float(FPlatformTime::Seconds()-PreviewStart);
        }
        if (Mode == 2) Motion.W = CVarRiftCaptureTime.GetValueOnRenderThread();
        if (!bReference && !Frame.Surface)
        {
            Motion.Z *= FMath::SmoothStep(.01f,.34f,float(Clip.W)/Frame.Radius);
        }
        // A label may still be in sight when the eye faces away from the disk.
        if (Clip.W <= .1 && Frame.Surface)
            CenterRadius = FVector4f(float(.5+.5*Projection.M[2][0]),float(.5-.5*Projection.M[2][1]*GProjectionSignY),0.f,0.f);
        if (Motion.Z > .001f)
        {
            // Starting at the direction to the projected center, add the
            // per-pixel offset scaled by twice the inverse focal lengths.
            // This also accounts for asymmetric projection in either eye.
            const FJXRiftProjection Eye{
                CenterRadius, Motion,
                FVector4f(FVector3f(EyeLocal), Frame.Radius),
                FVector4f(FVector3f(Frame.Center), bReference ? 1.f : 0.f),
                FVector4f(FVector3f(View.GetViewDirection().GetSafeNormal()), 0.f),
                FVector4f(FVector3f(View.GetViewRight().GetSafeNormal()), float(1. / FocalX)),
                FVector4f(FVector3f(View.GetViewUp().GetSafeNormal()), float(1. / FocalY)),
                Frame.WorldToRoom, Frame.RoomBounds,
                FMatrix44f(FTranslationMatrix::Make(Frame.Center)*View.ViewMatrices.GetWorldToView()*Projection),
                Frame.Surface, Frame.Glyphs, Frame.Labels
            };
            Draw(Eye);
        }
    }

    struct FPending { FRDGBuilder* Graph; const FSceneView* View; };
    TArray<FPending, TInlineAllocator<2>> PendingViews;
    FDelegateHandle OpaqueHandle;

    const bool bEditorPreview;
    bool bActive = true; // game thread only
    const double PreviewStart = FPlatformTime::Seconds();
    FJXRiftFrame Frame{}; // render thread only
};
#endif

void FJXRiftLens::Update(UWorld* World, const FVector& Center, float RadiusCm, float Dispersion01,
    float SpinRadians, float Visibility01, const FTransform& RoomToWorld, const FVector& RoomBounds,
    bool bOriginal, TSharedPtr<const FJXRiftSurface> Surface)
{
#if PLATFORM_WINDOWS
    if (!World || (!World->IsGameWorld() && World->WorldType != EWorldType::Editor) ||
        !GEngine || !GEngine->ViewExtensions.IsValid() ||
        Visibility01 <= .001f || RadiusCm <= 0.f)
    {
        Reset();
        return;
    }
    if (!LensView || !LensView->BelongsTo(World))
    {
        Reset();
        LensView = FSceneViewExtensions::NewExtension<FJXRiftLensView>(World);
        if (!LensView->bEditorPreview)
        {
            ENQUEUE_RENDER_COMMAND(JXRegisterRift)(
                [View = LensView.ToSharedRef()](FRHICommandListImmediate&)
                {
                    View->OpaqueHandle = GetRendererModule().RegisterPostOpaqueRenderDelegate(
                        FPostOpaqueRenderDelegate::CreateSP(View, &FJXRiftLensView::PostOpaque));
                });
        }
    }

    const float Visibility = FMath::Clamp(Visibility01, 0.f, 1.f);
    FTextureReferenceRHIRef Glyphs, Labels;
    if (Surface && Surface->Labels.IsValid())
        Labels = Surface->Labels->TextureReference.TextureReferenceRHI;
    if (Surface && Surface->Glyphs.IsValid())
        Glyphs = Surface->Glyphs->TextureReference.TextureReferenceRHI;
    const FJXRiftFrame Frame{Center, RadiusCm * Visibility,
        FVector4f(FMath::Clamp(Dispersion01, 0.f, 1.f), SpinRadians, FMath::SmoothStep(0.f, .28f, Visibility),
            float(World->GetTimeSeconds())+FJXRiftLens::ReferenceTime),
        FMatrix44f(RoomToWorld.ToInverseMatrixWithScale()), FVector3f(RoomBounds), bOriginal, MoveTemp(Surface), Glyphs, Labels};
    ENQUEUE_RENDER_COMMAND(JXRiftLensUpdate)(
        [View = LensView, Frame](FRHICommandListImmediate&) { View->Frame = Frame; });
#endif
}

void FJXRiftLens::Reset()
{
#if PLATFORM_WINDOWS
    if (LensView)
    {
        // Pending view families can keep the extension alive past the menu.
        // Let them finish, but never gather this instance for a new frame.
        LensView->bActive = false;
        if (!LensView->bEditorPreview)
        {
            ENQUEUE_RENDER_COMMAND(JXUnregisterRift)(
                [View = LensView](FRHICommandListImmediate&)
                {
                    GetRendererModule().RemovePostOpaqueRenderDelegate(View->OpaqueHandle);
                    View->PendingViews.Reset();
                });
        }
        LensView.Reset();
    }
#endif
}
