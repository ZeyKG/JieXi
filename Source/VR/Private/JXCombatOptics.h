#pragma once
#if PLATFORM_WINDOWS || PLATFORM_ANDROID
#include "SceneViewExtension.h"
#include "RHIResources.h"

class AJXWallConcert;

// Per-concert extension. Only the standalone LDR renderer registers it.
// Gather from live desktop MIDs after actor ticks. Never read a UObject on the render thread.
struct FJXMobileFeedback final : public FHMDSceneViewExtension
{
    FJXMobileFeedback(const FAutoRegister& AutoRegister, AJXWallConcert& Owner);
    void BeginRenderViewFamily(FSceneViewFamily& Family) override;
    void PostRenderViewFamily_RenderThread(FRDGBuilder& Graph, FSceneViewFamily& Family) override;

private:
    TWeakObjectPtr<AJXWallConcert> Concert;
    struct FFrame
    {
        float PrimaryScale=1.f;
        FVector4f Data[56];
        FTextureReferenceRHIRef WaterField,WaterSheen;
        FFrame() { FMemory::Memzero(Data); }
        bool Active() const;
    };
    TSharedRef<FFrame,ESPMode::ThreadSafe> RenderFrame;
    bool bLastPacketActive = false; // Game thread only
    uint32 Reported = 0;
#if WITH_JX_PICO_ROOM_SCENE
    uint16 OpticsPrecacheFrame = 0; // Render thread only
#endif
};
#endif
