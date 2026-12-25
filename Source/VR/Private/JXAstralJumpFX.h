#pragma once

#include "ProceduralMeshComponent.h"
#include "JXAstralJumpFX.generated.h"

class USkeletalMeshComponent;
class UPointLightComponent;
struct FJXAstralGroundSurface;

/** World-space discharge sampled after the entrance pose, on the concert clock. */
UCLASS()
class UJXAstralJumpFX : public UProceduralMeshComponent
{
    GENERATED_BODY()

public:
    UJXAstralJumpFX(const FObjectInitializer& ObjectInitializer);
    static constexpr double ChargeSeconds = 4.65;
    static constexpr double AfterglowSeconds = 1.82;
    void Sample(const USkeletalMeshComponent& Body, FVector Departure, FVector Landing,
        const FJXAstralGroundSurface* Dais, FVector Eye, double SinceLift, double SinceContact);
    void Stop();

private:
    void AddPair(FVector Left, FVector Right, FColor Tint, double Alpha, double Core, bool bFirst);
    void Bolt(FVector Start, FVector End, double Width, double Alpha, int32 Seed, double Time, int32 Depth,
        FVector Bow = FVector::ZeroVector);
    void TraceLimb(FVector Start, FVector End, double Width, double Alpha, double Phase);
    void Veil(FVector Crest, FVector Axis, double Radius, double Height, double Alpha, double Time, double FloorZ);
    void Wake(FVector Rear, FVector Pad, FVector Hips, FVector Left, FVector Right,
        double Air, double Alpha, double Time);
    void Glow(FVector Center, double Width, double Height, FColor Tint, double Alpha);
    void GroundRipple(FVector Center, double Radius, double Width, double Alpha, double Time,
        const FJXAstralGroundSurface* Surface, bool bDiffuse);
    void Sparks(FVector Center, double Radius, double Time, double Alpha, int32 Seed, int32 Count);
    FVector FloorPoint(FVector Point, const FJXAstralGroundSurface* Surface) const;
    FVector ViewSide(FVector Point, FVector Tangent) const;

    TArray<FVector> Positions;
    TArray<FVector2D> StripUV;
    TArray<FColor> Colors;
    TArray<int32> Indices;
    FVector LocalEye = FVector::ZeroVector;
    double DetailScale = 1.;
    UPROPERTY(Transient)
    TObjectPtr<UPointLightComponent> SpillLight;
    bool bBuildIndices = true;
    bool bShowingImpact = false;
};
