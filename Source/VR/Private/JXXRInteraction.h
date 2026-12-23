#pragma once

#include "CoreMinimal.h"

// Distances in the tracked UI use the project's centimetre scale.
namespace JXXRInteraction
{
inline constexpr float TextScale = 1.15f;
inline constexpr float RingScale = 1.38f;
inline constexpr float BossRingScale = 1.64f;
// Render-only. Body radius, input windows and track timestamps remain independent.
inline constexpr double BossLead = 1.75;
inline constexpr float BossOuterRatio = .285f;
inline constexpr float BossAnchorInset = .231f;

inline float BossRimVisibility(float X, float Y)
{
    // The larger rim can pass behind the score and action labels. Only
    // feather those short portions instead of moving the target or its text.
    const float Dx=FMath::Abs(X-.5f);
    const float Top=FMath::Max(FMath::SmoothStep(.215f,.234f,Y),FMath::SmoothStep(.29f,.34f,Dx));
    const float Bottom=FMath::Max(1.f-FMath::SmoothStep(.698f,.718f,Y),FMath::SmoothStep(.047f,.080f,Dx));
    return FMath::Min(Top,Bottom);
}
inline constexpr double PairSeconds = 1.00;
// Only a graded boss strike can use this wider cone. The separate
// 28-degree minion radius below, guard and wall sweeps stay unchanged.
inline constexpr double AimCosine = .78801075360672; // cos(38 degrees)
inline constexpr double AimSlope = .531709431661;

inline double ReachRadius(double Depth, double Legacy)
{
    return PLATFORM_ANDROID ? FMath::Max(Depth*AimSlope,Legacy*1.18) : Legacy;
}

inline bool CanFinishPair(uint8 Mask, int32 Hand, double First, double Second)
{
    return (Mask==1 || Mask==2) && Hand>=0 && Hand<2 && !(Mask&(1u<<Hand)) &&
        Second>=First && Second-First<=PairSeconds+1.e-6;
}
inline constexpr double CardDepth = 16.;
inline constexpr double SocketRadius = 11.5;

// A palm or fingertip ray acquires the aperture. Curl and pinch are irrelevant.
// In eye coordinates +Y is right and -Z is down, so top -> right is positive.
inline double DialDegrees(FVector2D A, FVector2D B, double MinLength)
{
    if (A.SizeSquared()<MinLength*MinLength || B.SizeSquared()<MinLength*MinLength) return 0.;
    const double Degrees=FMath::RadiansToDegrees(FMath::Atan2(A.X*B.Y-A.Y*B.X,A|B));
    return FMath::Abs(Degrees)<55. ? Degrees : 0.;
}

struct FTurn
{
    double Orbit=0., Twist=0., Peak=0.;
    double Advance(double OrbitDelta, double TwistDelta)
    {
        // Track the larger clockwise stroke, never add wrist and orbit together.
        // Returning the hand does not rewind or integrate noise into free progress.
        Orbit=FMath::Max(-3.,Orbit+OrbitDelta);
        Twist=FMath::Max(-3.,Twist+TwistDelta);
        const double Next=FMath::Max(Orbit,Twist);
        if (Next<3. || Next-Peak<.35) return 0.;
        const double Step=Next-Peak;
        Peak=Next;
        return Step*2.5;
    }
};
struct FDialHand
{
    int32 Dial=INDEX_NONE;
    FVector2D Orbit=FVector2D::ZeroVector, Knuckles=FVector2D::ZeroVector;
    FTurn Stroke;
    float Idle=0.f;
    // Gate progress belongs to one continuous gesture on a single aperture.
    // The reach (including forearm pronation) must finish before turning.
    double Depth=0., Anchor=0., Arc=0., Roll=0.;
    float Settled=0.f;
    double GateSample(int32 Target,FVector2D V,FVector2D K,double Distance,float Dt)
    {
        if (Target!=Dial || Dt<=0.f || Dt>.10f || FMath::Abs(Distance-Depth)>5. ||
            (Settled<.12f && FMath::Abs(Distance-Anchor)>2.5))
        {
            *this={};
            Dial=Target;
            Anchor=Distance;
        }
        else if (Settled<.12f) Settled+=Dt;
        else
        {
            const auto Advance=[Dt](double Angle,double Change)
            {
                // Bound single-frame jumps even with dropped tracking samples.
                return FMath::Max(-6., Angle+FMath::Clamp(Change,-240.*Dt,240.*Dt));
            };
            Arc=Advance(Arc,DialDegrees(Orbit,V,4.));
            Roll=Advance(Roll,DialDegrees(Knuckles,K,2.));
            const double Angle=FMath::Max(Arc,Roll);
            Idle=Angle>Stroke.Peak+.35 ? 0.f : Idle+Dt;
            if (Angle>Stroke.Peak+.35) Stroke.Peak=Angle;
            if (Idle>.42f) { Arc=Roll=Stroke.Peak=0.; Idle=0.f; }
        }
        Depth=Distance;
        Orbit=V;
        Knuckles=K;
        // Absolute fraction, never accumulate between hands or separate touches.
        return FMath::Clamp((Stroke.Peak-6.)/36.,0.,1.);
    }
    double Sample(int32 Target, FVector2D V, FVector2D K, float Dt)
    {
        double Degrees=0.;
        if(Target!=INDEX_NONE && Target==Dial && Dt>0.f && Dt<=.10f)
        {
            Degrees=Stroke.Advance(DialDegrees(Orbit,V,3.),DialDegrees(Knuckles,K,1.8));
            Idle=Degrees>0. ? 0.f : Idle+Dt;
            if (Idle>.32f && Stroke.Peak>0.) { Stroke={}; Idle=0.f; }
        }
        else { Stroke={}; Idle=0.f; }
        Orbit=V;
        Knuckles=K;
        Dial=Target;
        return Degrees;
    }
};

// Resolve the angle from the player's view. The actual flight still starts
// at the glove and uses the same wall and boss sweeps as an unaided punch.
inline bool AcceptsBossAim(const FVector& Direction, const FVector& ToBody, const FVector& ToCore)
{
    const FVector Ray=Direction.GetSafeNormal();
    return (Ray|ToBody.GetSafeNormal())>=AimCosine || (Ray|ToCore.GetSafeNormal())>=AimCosine;
}

inline bool InSocket(double Distance, bool AlreadyInside, bool Releasing)
{
    return Distance <= SocketRadius + (AlreadyInside ? 2.5 : Releasing ? 1.5 : 0.);
}
}
