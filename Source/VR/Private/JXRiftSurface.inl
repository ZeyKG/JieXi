#pragma once

#include "CommonRenderResources.h"
#include "PipelineStateCache.h"
#include "RHIStaticStates.h"

// Rasterize the same curved triangles as the selector, without drawing any
// scene color. Each eye receives its own tightly packed, view-local texture.
class FJXRiftSurfaceVS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FJXRiftSurfaceVS);
    SHADER_USE_PARAMETER_STRUCT(FJXRiftSurfaceVS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(FMatrix44f, RiftRelativeToClip)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, RiftSurfaceVertices)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsPCPlatform(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

class FJXRiftSurfacePS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FJXRiftSurfacePS);
    SHADER_USE_PARAMETER_STRUCT(FJXRiftSurfacePS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_STRUCT_INCLUDE(FJXRiftSurfaceVS::FParameters, VS)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return FJXRiftSurfaceVS::ShouldCompilePermutation(Parameters);
    }
};

IMPLEMENT_GLOBAL_SHADER(FJXRiftSurfaceVS, "/Project/JXRiftSurface.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FJXRiftSurfacePS, "/Project/JXRiftSurface.usf", "MainPS", SF_Pixel);

static FRDGTextureRef AddJXRiftSurfacePass(FRDGBuilder& GraphBuilder, const FSceneView& View, FIntPoint Size,
    const FMatrix44f& RelativeToClip, const FJXRiftSurface& Surface)
{
    constexpr int32 Rows = 169, Columns = 13, SheetSize = 2 * Rows * Columns;
    const int32 DataCount = Surface.Vertices.Num();
    const int32 Strips = DataCount / SheetSize;
    const uint32 TriangleCount = 2 * Strips * (Rows - 1) * (Columns - 1);
    // Only the two main streams write to this full-resolution view.
    const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(Size, PF_FloatRGBA, FClearValueBinding::Transparent,
        TexCreate_RenderTargetable | TexCreate_ShaderResource);
    FRDGTextureRef Output = GraphBuilder.CreateTexture(Desc, TEXT("JXRiftSurface"));
    if (Strips == 0 || DataCount % SheetSize != 0)
    {
        // A fully retracted pair has no samples. In particular, clear W to
        // zero so that an empty pixel can never pass as a surface fragment.
        AddClearRenderTargetPass(GraphBuilder, Output);
        return Output;
    }

    // Let RDG copy the input. The source snapshot can expire before execution.
    FRDGBufferRef Data = CreateStructuredBuffer(GraphBuilder, TEXT("JXRiftSurfaceVertices"),
        sizeof(FVector4f), DataCount, Surface.Vertices.GetData(), sizeof(FVector4f) * DataCount);
    auto* Params = GraphBuilder.AllocParameters<FJXRiftSurfacePS::FParameters>();
    Params->VS.RiftRelativeToClip = RelativeToClip;
    Params->VS.RiftSurfaceVertices = GraphBuilder.CreateSRV(FRDGBufferSRVDesc(Data));
    Params->RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::EClear);

    // Resolve intersecting folds in a private buffer. The scene depth
    // remains available for the actual room occlusion test in the lens.
    const FRDGTextureDesc CoverageDesc = FRDGTextureDesc::Create2D(Size, PF_DepthStencil,
        FClearValueBinding::DepthZero, TexCreate_DepthStencilTargetable);
    FRDGTextureRef Coverage = GraphBuilder.CreateTexture(CoverageDesc, TEXT("JXRiftCoverage"));
    Params->RenderTargets.DepthStencil = FDepthStencilBinding(Coverage, ERenderTargetLoadAction::EClear,
        ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop);

    const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());
    const TShaderMapRef<FJXRiftSurfaceVS> VertexShader(ShaderMap);
    const TShaderMapRef<FJXRiftSurfacePS> PixelShader(ShaderMap);
    GraphBuilder.AddPass(RDG_EVENT_NAME("JieXiRiftSurface"), Params, ERDGPassFlags::Raster,
        [Params, VertexShader, PixelShader, Size, TriangleCount](FRDGAsyncTask, FRHICommandList& RHICmdList)
        {
            FGraphicsPipelineStateInitializer PSO;
            RHICmdList.ApplyCachedRenderTargets(PSO);
            PSO.BlendState = TStaticBlendState<>::GetRHI();
            PSO.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
            PSO.DepthStencilState = TStaticDepthStencilState<true, CF_GreaterEqual>::GetRHI();
            PSO.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            PSO.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
            PSO.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
            PSO.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(RHICmdList, PSO, 0);
            RHICmdList.SetViewport(0.f, 0.f, 0.f, float(Size.X), float(Size.Y), 1.f);
            SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), Params->VS);
            SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *Params);
            RHICmdList.SetStreamSource(0, nullptr, 0);
            RHICmdList.DrawPrimitive(0, TriangleCount, 1);
        });
    return Output;
}
