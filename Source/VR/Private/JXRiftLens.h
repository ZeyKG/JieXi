#pragma once

#include "CoreMinimal.h"

class FJXRiftLensView;
class UWorld;
class UTexture2D;

// Immutable snapshot sent with the disk. The vertices are relative to the
// core, in world axes. Each pair of float4s carries one point and its UVs.
struct FJXRiftSurface
{
    TArray<FVector4f> Vertices;
    static constexpr int32 GateCount = 5;
    FVector4f Flow = FVector4f::Zero();   // main inlet heights, tip, main sheets present
    FVector4f Gesture = FVector4f::Zero(); // guide opacity, selected ID+1, lens pulse, unselected opacity
    struct FGate
    {
        FVector4f Pose = FVector4f::Zero();   // centre relative to core, radius (local cm)
        FVector4f Axis = FVector4f::Zero();   // plane normal XY, spin, time offset
        FVector4f Dye = FVector4f::Zero();    // display RGB, visibility
        FVector4f Motion = FVector4f::Zero(); // formation, turn fraction, guide, proximity
    };
    FGate Gates[GateCount];
    TWeakObjectPtr<UTexture2D> Glyphs, Labels;
};

// Own one of these per selector. Update and Reset are game-thread only.
class FJXRiftLens
{
public:
    static constexpr float ReferenceTime = 25.222334f;
    FJXRiftLens() = default;
    ~FJXRiftLens() { Reset(); }
    FJXRiftLens(const FJXRiftLens&) = delete;
    FJXRiftLens& operator=(const FJXRiftLens&) = delete;

    // Spin is the absolute jet angle about the fixed local X axis.
    // Only appearance and confirmed departure scale the aperture.
    // RoomBounds holds local X/Y half extents and full height above the floor.
    void Update(UWorld* World, const FVector& Center, float RadiusCm, float Dispersion01,
        float SpinRadians, float Visibility01, const FTransform& RoomToWorld, const FVector& RoomBounds,
        bool bOriginal = false, TSharedPtr<const FJXRiftSurface> Surface = nullptr);
    void Reset();

private:
    TSharedPtr<FJXRiftLensView, ESPMode::ThreadSafe> LensView;
};
