#include "JXPortalCompositeExperiment.h"
#include "Camera/CameraComponent.h"
#include "Components/PrimitiveComponent.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Engine/Texture.h"

bool UJXPortalCompositeExperiment::StartComposite(UCameraComponent* Camera, UMaterialInterface* PostProcessMaterial)
{
    if (!IsValid(Camera) || !IsValid(PostProcessMaterial) || Material) return false;
    const IConsoleVariable* CustomDepth = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth"));
    if (!CustomDepth || CustomDepth->GetInt() != 3)
    {
        UE_LOG(LogTemp, Warning, TEXT("JX composite requires r.CustomDepth=3 (depth and stencil)."));
        return false;
    }
    Material = UMaterialInstanceDynamic::Create(PostProcessMaterial, this);
    if (!Material) return false;
    // The independent capture already uses the desktop viewport's display
    // gamma, so do not apply a second gamma curve during composition.
    Material->SetScalarParameterValue(TEXT("JX_DisplayExponent"), 1.0f);
    TargetCamera = Camera;
    SourceMaterial = PostProcessMaterial;
    PreviousBlendWeight = Camera->PostProcessBlendWeight;
    if (PreviousBlendWeight < 1.f) { Camera->SetPostProcessBlendWeight(1.f); bChangedBlendWeight = true; }
    for (int32 Slot = 0; Slot != 3; ++Slot)
        Material->SetScalarParameterValue(*FString::Printf(TEXT("JX_Enabled%d"), Slot), 0.f);
    Camera->AddOrUpdateBlendable(Material.Get(), 1.f);
    return true;
}

bool UJXPortalCompositeExperiment::BindPortal(int32 Slot, UPrimitiveComponent* Surface, UTexture* Texture, int32 StencilId)
{
    if (!IsValid(Material) || Slot < 0 || Slot >= 3 || !IsValid(Surface) || !IsValid(Texture) || StencilId < 1 || StencilId > 255) return false;
    // A different portal must not take over an occupied theme slot. This also
    // prevents an old portal's EndPlay from unbinding its replacement.
    if (Previous[Slot].Component.IsValid() && Previous[Slot].Component.Get() != Surface) return false;
    for (int32 Other = 0; Other != 3; ++Other)
        if (Other != Slot && Previous[Other].Component.IsValid() &&
            (Previous[Other].Component.Get() == Surface || Previous[Other].AllocatedStencil == StencilId)) return false;
    ClearSlot(Slot);
    FPreviousSurface& State = Previous[Slot];
    State.Component = Surface;
    State.bRenderInMainPass = Surface->bRenderInMainPass;
    State.bRenderCustomDepth = Surface->bRenderCustomDepth;
    State.Stencil = Surface->CustomDepthStencilValue;
    State.WriteMask = static_cast<uint8>(Surface->CustomDepthStencilWriteMask);
    State.AllocatedStencil = StencilId;
    Surface->SetCustomDepthStencilWriteMask(ERendererStencilMask::ERSM_Default);
    Surface->SetCustomDepthStencilValue(StencilId);
    Surface->SetRenderCustomDepth(true);
    // The normal scene remains untouched until the post-tonemap mask is composited.
    Surface->SetRenderInMainPass(false);
    Material->SetTextureParameterValue(*FString::Printf(TEXT("JX_View%d"), Slot), Texture);
    Material->SetScalarParameterValue(*FString::Printf(TEXT("JX_Stencil%d"), Slot), static_cast<float>(StencilId));
    Material->SetScalarParameterValue(*FString::Printf(TEXT("JX_Enabled%d"), Slot), 1.f);
    return true;
}

bool UJXPortalCompositeExperiment::UnbindPortal(int32 Slot, UPrimitiveComponent* ExpectedSurface)
{
    if (Slot < 0 || Slot >= 3 || !ExpectedSurface || Previous[Slot].Component.Get() != ExpectedSurface) return false;
    ClearSlot(Slot);
    return true;
}

bool UJXPortalCompositeExperiment::IsActiveFor(const UCameraComponent* Camera, const UMaterialInterface* PostProcessMaterial) const
{
    return IsValid(Material) && TargetCamera.Get() == Camera && SourceMaterial.Get() == PostProcessMaterial;
}

bool UJXPortalCompositeExperiment::HasBoundPortals() const
{
    for (const FPreviousSurface& Surface : Previous)
        if (Surface.Component.IsValid()) return true;
    return false;
}

void UJXPortalCompositeExperiment::ClearSlot(int32 Slot)
{
    if (Slot < 0 || Slot >= 3) return;
    FPreviousSurface& State = Previous[Slot];
    if (UPrimitiveComponent* Surface = State.Component.Get())
    {
        Surface->SetRenderInMainPass(State.bRenderInMainPass);
        Surface->SetRenderCustomDepth(State.bRenderCustomDepth);
        Surface->SetCustomDepthStencilValue(State.Stencil);
        Surface->SetCustomDepthStencilWriteMask(static_cast<ERendererStencilMask>(State.WriteMask));
    }
    State = FPreviousSurface();
    if (Material) Material->SetScalarParameterValue(*FString::Printf(TEXT("JX_Enabled%d"), Slot), 0.f);
}

void UJXPortalCompositeExperiment::StopComposite()
{
    for (int32 Slot = 0; Slot != 3; ++Slot) ClearSlot(Slot);
    if (TargetCamera && Material) TargetCamera->RemoveBlendable(Material.Get());
    if (TargetCamera && bChangedBlendWeight) TargetCamera->SetPostProcessBlendWeight(PreviousBlendWeight);
    TargetCamera = nullptr;
    Material = nullptr;
    SourceMaterial = nullptr;
    bChangedBlendWeight = false;
}

void UJXPortalCompositeExperiment::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    StopComposite();
    Super::EndPlay(EndPlayReason);
}
