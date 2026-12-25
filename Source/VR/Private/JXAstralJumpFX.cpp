#include "JXAstralJumpFX.h"

#include "JXAstralGroundSurface.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
const FColor Violet(49, 16, 245);
const FColor Periwinkle(43, 63, 250);
const FColor Ice(127, 162, 255);

FVector Radial(double Angle)
{
    return FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.);
}
}

UJXAstralJumpFX::UJXAstralJumpFX(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    PrimaryComponentTick.bCanEverTick = false;
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
    SetCanEverAffectNavigation(false);
    SetCastShadow(false);
    bReceivesDecals = false;
    SetAbsolute(true, true, true);
    SetVisibility(false);
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(
        TEXT("/Game/BOSS/B1/DualGun/Entrance/M_B1_EntranceDischarge.M_B1_EntranceDischarge"));
    SetMaterial(0, Material.Object);
}

void UJXAstralJumpFX::Stop()
{
    if (!GetNumSections()) return;
    SetVisibility(false);
    ClearAllMeshSections();
    if (SpillLight)
    {
        SpillLight->DestroyComponent();
        SpillLight = nullptr;
    }
    bBuildIndices = true;
}

void UJXAstralJumpFX::AddPair(FVector Left, FVector Right, FColor Tint, double Alpha, double Core, bool bFirst)
{
    const int32 Base = Positions.Num();
    Positions.Add(Left);
    Positions.Add(Right);
    StripUV.Emplace(0., Core);
    StripUV.Emplace(1., Core);
    Tint.A = uint8(FMath::RoundToInt(255. * FMath::Clamp(Alpha, 0., 1.)));
    Colors.Add(Tint);
    Colors.Add(Tint);
    if (!bFirst && bBuildIndices)
        Indices.Append({Base - 2, Base, Base - 1, Base - 1, Base, Base + 1});
}

FVector UJXAstralJumpFX::ViewSide(FVector Point, FVector Tangent) const
{
    // One world-space ribbon for both eyes, facing the centre of the headset.
    return FVector::CrossProduct(Tangent, LocalEye - Point).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
}

void UJXAstralJumpFX::Bolt(FVector Start, FVector End, double Width, double Alpha, int32 Seed, double Time, int32 Depth,
    FVector Bow)
{
    // Midpoint displacement at five scales. Resample the coarse bends more slowly
    // than the hairlines. The exact same song time always returns the same bolt.
    constexpr int32 MaxSteps = 32;
    const int32 Steps = 8 << Depth;
    FVector Path[MaxSteps + 1];
    Path[0] = Start;
    Path[Steps] = End;
    const FVector Delta = End - Start;
    const double Length = Delta.Size();
    FVector Across, Normal;
    Delta.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector).FindBestAxisVectors(Across, Normal);
    double Amplitude = FMath::Min(.165 * Length, .32);
    for (int32 Half = Steps / 2, Octave = 0; Half; Half >>= 1, ++Octave)
    {
        const double Clock = Time * (4.8 + 2.2 * Octave) + Seed * .137;
        const int32 Key = FMath::FloorToInt(Clock);
        const double Blend = FMath::SmoothStep(.41, 1., Clock - Key);
        const int32 Base = Seed * 1973 + Octave * 371 + Key;
        FRandomStream A(Base), B(Base + 1);
        for (int32 I = Half; I < Steps; I += 2 * Half)
        {
            const double X = FMath::Lerp(A.FRand(), B.FRand(), Blend) * 2. - 1.;
            const double Y = FMath::Lerp(A.FRand(), B.FRand(), Blend) * 2. - 1.;
            const FVector Middle = .5 * (Path[I - Half] + Path[I + Half]);
            Path[I] = Middle + Amplitude * (Across * X + Normal * Y);
            if (Depth == 2 && Half == Steps / 2)
                Path[I] += Bow + FVector::UpVector * (.10 * Delta.Size2D());
        }
        Amplitude *= .54;
    }

    const double Phase = Time * 22. + Seed * 2.19;
    const double Pulse = .81 + .19 * FMath::Sin(Phase);
    const FColor Tint = Seed % 3 ? Periwinkle : Violet;
    FVector LastSide = ViewSide(Start, Delta);
    for (int32 I = 0; I <= Steps; ++I)
    {
        const double T = double(I) / Steps;
        const FVector Tangent = Path[FMath::Min(I + 1, Steps)] - Path[FMath::Max(0, I - 1)];
        FVector Side = ViewSide(Path[I], Tangent);
        if (FVector::DotProduct(LastSide, Side) < 0.) Side = -Side;
        LastSide = Side;
        const double Flare = FMath::Square(FMath::Max(0., FMath::Cos(7. * T - Phase)));
        const double Taper = 1. - (Depth == 2 ? .61 : .76) * T;
        const FVector Edge = Side * Width * DetailScale * Taper * (.89 + .20 * Flare);
        AddPair(Path[I] - Edge, Path[I] + Edge, Tint,
            Alpha * Pulse * (1. - .43 * T), .83 + .35 * Flare, I == 0);
    }
    if (!Depth) return;

    // Tines start on actual knots of the parent. One secondary discharge
    // also splits into a finer, much shorter streamer.
    const int32 BranchCount = Depth == 2 ? 2 : 1;
    for (int32 J = 0; J < BranchCount; ++J)
    {
        const int32 Joint = (J ? Steps / 2 : Steps / 4) + Seed % (Steps / 4);
        const double Angle = Seed * 3.83 + J * 2.65 + .54 * FMath::Sin(Phase * .29);
        const FVector Out = Across * FMath::Cos(Angle) + Normal * FMath::Sin(Angle);
        FVector Tip = FMath::Lerp(Path[Joint], End, J ? .62 : .45) + Out * Length * (J ? .14 : .19);
        Tip.Z = FMath::Max(Tip.Z, FMath::Min(Start.Z, End.Z));
        const double Spark = .68 + .32 * FMath::Sin(Phase * 1.4 + 2.1 * J);
        Bolt(Path[Joint], Tip, Width * (J ? .37 : .55), Alpha * .78 * Spark,
            Seed + 71 + J * 31, Time, J ? 0 : Depth - 1);
    }
}

void UJXAstralJumpFX::TraceLimb(FVector Start, FVector End, double Width, double Alpha, double Phase)
{
    // A single white crest passes through each joint in turn. Unlike the
    // free discharges, these filaments must stay very close to the armour.
    const FVector Side = ViewSide((Start + End) * .5, End - Start);
    constexpr int32 Steps = 10;
    for (int32 I = 0; I <= Steps; ++I)
    {
        const double T = double(I) / Steps;
        const double Wave = Phase - 1.65 * T;
        const double Hot = FMath::Square(FMath::Max(0., FMath::Cos(Wave)));
        const double Zig = .005 * FMath::Sin(14. * T + Phase) + .003 * FMath::Sin(27. * T - 2. * Phase);
        const FVector P = FMath::Lerp(Start, End, T) + Side * (Zig * FMath::Sin(UE_PI * T));
        const FVector Edge = Side * Width * DetailScale * (.74 + .44 * Hot);
        AddPair(P - Edge, P + Edge, Periwinkle, Alpha * (.61 + .46 * Hot), .68 + .74 * Hot, I == 0);
    }
}

void UJXAstralJumpFX::Veil(FVector Crest, FVector Axis, double Radius, double Height, double Alpha, double Time, double FloorZ)
{
    // The bright fold and a thin spectral fringe sit on a much softer sheet.
    // Place its open side toward the audience to preserve the animated silhouette.
    const FVector Side = ViewSide(Crest, Axis);
    const FVector Back = FVector::CrossProduct(Axis, Side).GetSafeNormal();
    constexpr int32 Steps = 56;
    for (int32 Layer = 0; Layer < 2; ++Layer)
    {
        const double Phase = Time * (Layer ? -5.7 : 6.8);
        FVector Rim[Steps + 1], Directions[Steps + 1];
        double Opacity[Steps + 1], Spectrum[Steps + 1];
        for (int32 I = 0; I <= Steps; ++I)
        {
            const double T = double(I) / Steps;
            const double A = (T - .5) * 3.05 + .12 * FMath::Sin(Phase);
            const double Fold = FMath::Sin(4.2 * A - Phase) + .32 * FMath::Sin(7.6 * A + Phase * 1.3)
                + .11 * FMath::Cos(A * 11. - Phase * 1.62);
            const FVector Dir = Side * FMath::Sin(A) + Back * FMath::Cos(A);
            Directions[I] = Dir;
            Rim[I] = Crest + Dir * Radius * (1. + .064 * Fold + .25 * Layer)
                + Axis * Height * (.154 * Fold - .23 * Layer);
            Rim[I].Z = FMath::Max(Rim[I].Z, FloorZ + .012);
            const double EdgeFade = FMath::Sin(T * UE_PI);
            Opacity[I] = Alpha * EdgeFade * (.44 + .56 * EdgeFade) * (.72 + .21 * Fold) * (Layer ? .64 : 1.);
            Spectrum[I] = FMath::Sin(3. * A + Phase);
        }
        for (int32 Band = 0; Band < 3; ++Band)
        {
            for (int32 I = 0; I <= Steps; ++I)
            {
                const FVector P = Rim[I];
                const FVector Drift = Directions[I] * Radius * (.08 + .15 * Spectrum[I]);
                // At launch the trail starts almost on the platform. Shorten
                // the lower edge so it never leaks out between its pillars.
                const double Length = Axis.Z > 0. ? FMath::Min(Height, P.Z - FloorZ) : Height;
                if (Band == 0)
                {
                    AddPair(P - Axis * Length + Drift, P + Axis * Height * .11,
                        Layer ? Violet : Periwinkle, Opacity[I] * .32, 0., I == 0);
                }
                else if (Band == 1)
                {
                    const FVector Edge = Axis * FMath::Min(.054 * DetailScale, P.Z - FloorZ);
                    AddPair(P - Edge, P + Edge, Ice, Opacity[I] * .72, .45, I == 0);
                }
                else
                {
                    const FColor Prism(uint8(82. + 48. * Spectrum[I]), uint8(114. - 65. * Spectrum[I]), 251);
                    AddPair(P - Axis * (Length * .33) + Drift * .38, P, Prism, Opacity[I] * .41, .07, I == 0);
                }
            }
        }
    }
}

void UJXAstralJumpFX::Wake(FVector Rear, FVector Pad, FVector Hips, FVector Left, FVector Right,
    double Air, double Alpha, double Time)
{
    // Sample backwards on the entrance parabola, starting from the live hand
    // and hip sockets. No frame-history buffer to invalidate on pause or seek.
    const double Apex = FMath::Min(1550. / GetComponentScale().Z, .205 * FVector::Dist2D(Rear, Pad));
    const auto At = [&](double U)
    {
        return FMath::Lerp(Rear, Pad, U) + FVector::UpVector * (4. * U * (1. - U) * Apex);
    };
    const FVector Now = At(Air);
    const FVector Anchors[] = {Left, Right, Hips};
    const FVector Across = ViewSide(Hips, FVector::UpVector);
    // The wake follows the path at its leading end, then peels upward as
    // the hot ribbons detach. The lateral fan also reads head-on in VR.
    const double Rise = FMath::SmoothStep(.08, .31, Air) * (1. - FMath::SmoothStep(.50, .83, Air));
    constexpr int32 Steps = 20;
    for (int32 I = 0; I < 6; ++I)
    {
        const double Phase = Time * 10. + I * 2.37;
        const bool bFilament = I >= 3;
        const double Reach = FMath::Min(Air, (bFilament ? .33 : .24) + .026 * FMath::Sin(Phase * .4));
        const FVector Anchor = Anchors[I % 3];
        const double Fan = I % 3 == 2 ? 0. : (FVector::DotProduct(Across, Anchor - Hips) < 0. ? -.37 : .37);
        FVector Path[Steps + 1];
        for (int32 J = 0; J <= Steps; ++J)
        {
            const double T = double(J) / Steps;
            const double Twist = Phase - 7.8 * T;
            const FVector Drift = Across * FMath::Cos(Twist) + FVector::UpVector * FMath::Sin(Twist);
            const double U = Air - T * Reach;
            Path[J] = Anchor + (At(U) - Now) + Drift * (.011 + .118 * T) + Across * (T * Fan)
                + FVector::UpVector * (Rise * T * (.86 + .49 * T));
        }
        for (int32 J = 0; J <= Steps; ++J)
        {
            const FVector P = Path[J];
            const double T = double(J) / Steps;
            const FVector Tangent = Path[FMath::Min(J + 1, Steps)] - Path[FMath::Max(0, J - 1)];
            const FVector Edge = ViewSide(P, Tangent) * (bFilament ? .026 * DetailScale : .103) * (1. - .77 * T);
            AddPair(P - Edge, P + Edge, I % 2 ? Violet : Periwinkle,
                Alpha * (bFilament ? .82 : .26) * (1. - T * T), bFilament ? .91 : 0., J == 0);
        }
    }
    FRandomStream Random(7386);
    for (int32 I = 0; I < 30; ++I)
    {
        const double Rate = Random.FRandRange(.85f, 1.7f);
        const double T = FMath::Frac(Time * Rate + Random.FRand());
        const double Angle = UE_TWO_PI * Random.FRand();
        const FVector Drift = Across * FMath::Cos(Angle) + FVector::UpVector * FMath::Sin(Angle);
        const FVector P = Hips + At(FMath::Max(0., Air - .35 * T)) - Now + Drift * (.13 + .34 * T)
            + FVector::UpVector * (Rise * T * 1.29);
        const FVector Edge = Across * (.011 * DetailScale);
        const double Shine = Alpha * FMath::Sin(UE_PI * T);
        AddPair(P - Edge, P + Edge, Ice, Shine, .82, true);
        AddPair(P - Edge * .35 + Drift * .025, P + Edge * .35 + Drift * .025, Periwinkle, Shine * .33, .21, false);
    }
}

void UJXAstralJumpFX::Glow(FVector Center, double Width, double Height, FColor Tint, double Alpha)
{
    const FVector Side = ViewSide(Center, FVector::UpVector);
    const FVector Up = FVector::CrossProduct((LocalEye - Center).GetSafeNormal(), Side).GetSafeNormal();
    constexpr int32 Rows = 10;
    for (int32 I = 0; I <= Rows; ++I)
    {
        const double Y = 2. * I / Rows - 1.;
        const double Falloff = 1. - Y * Y;
        const FVector P = Center + Up * (Height * Y);
        const FVector Edge = Side * Width * (.03 + .97 * FMath::Sqrt(Falloff));
        AddPair(P - Edge, P + Edge, Tint, Alpha * Falloff * Falloff, 0., I == 0);
    }
}

FVector UJXAstralJumpFX::FloorPoint(FVector Point, const FJXAstralGroundSurface* Surface) const
{
    if (Surface)
    {
        const FTransform& Frame = GetComponentTransform();
        const FVector World = Frame.TransformPosition(Point);
        double Z;
        if (Surface->HeightAt(FVector2D(World), Z))
            Point.Z = (Z - Frame.GetLocation().Z) / Frame.GetScale3D().Z;
    }
    Point.Z += .009;
    return Point;
}

void UJXAstralJumpFX::GroundRipple(FVector Center, double Radius, double Width, double Alpha, double Time,
    const FJXAstralGroundSurface* Surface, bool bDiffuse)
{
    constexpr int32 Steps = 72;
    for (int32 I = 0; I <= Steps; ++I)
    {
        const double A = UE_TWO_PI * I / Steps;
        const double Fold = FMath::Sin(7. * A - 3. * Time) + .5 * FMath::Sin(13. * A + 6. * Time);
        const FVector Dir = Radial(A);
        const double R = Radius * (1. + .041 * Fold);
        if (bDiffuse)
        {
            // A planar fan over the landing slab. Sampling a lower stair for
            // an outer vertex would cut a dark wedge all the way to the hub.
            const FVector Hub = Center + FVector::UpVector * .009;
            AddPair(Hub, Hub + Dir * (R + Width), Periwinkle, Alpha * .68, 0., I == 0);
            StripUV[StripUV.Num() - 2].X = .5;
            continue;
        }
        const FVector Inner = FloorPoint(Center + Dir * FMath::Max(0., R - Width), Surface);
        const FVector Outer = FloorPoint(Center + Dir * (R + Width), Surface);
        const double Gaps = FMath::SmoothStep(-.9, .5, Fold);
        const double Drop = FMath::Max(FMath::Abs(Inner.Z - Center.Z), FMath::Abs(Outer.Z - Center.Z));
        AddPair(Inner, Outer, Violet, Alpha * Gaps * (1. - FMath::SmoothStep(.02, .06, Drop)), .45, I == 0);
    }
}

void UJXAstralJumpFX::Sparks(FVector Center, double Radius, double Time, double Alpha, int32 Seed, int32 Count)
{
    // Each glint has a ballistic flight and a shorter, fainter tail. The launch
    // sites recycle during the charge. Contact releases a single outward spray.
    const bool bImpact = Seed == 0;
    FRandomStream Random(8431 + Seed);
    for (int32 I = 0; I < Count; ++I)
    {
        const FVector Dir = Radial(UE_TWO_PI * Random.FRand());
        const double Reach = Radius * Random.FRandRange(.45f, 1.25f);
        const double Delay = Random.FRand();
        const double Speed = Random.FRandRange(.72f, 1.62f);
        const double Peak = (bImpact ? .49 : .18) * Random.FRandRange(.27f, 1.25f);
        const double T = bImpact ? FMath::Clamp((Time - .14 * Delay) * Speed, 0., 1.)
            : FMath::Frac(Time * Speed * 2.4 + Delay);
        const FVector P = Center + Dir * Reach * (.03 + T) + FVector::UpVector * (.012 + 4. * Peak * T * (1. - T));
        const FVector Tangent = Dir * Reach + FVector::UpVector * (4. * Peak * (1. - 2. * T));
        const FVector Side = ViewSide(P, Tangent) * (.006 + Delay * .005) * DetailScale;
        const FVector Tail = P - Tangent * (bImpact ? .093 : .082);
        const double Strength = Alpha * FMath::SmoothStep(0., .12, T) * (1. - FMath::SmoothStep(.26, 1., T));
        AddPair(Tail - Side * .15, Tail + Side * .15, Periwinkle, 0., .17, true);
        AddPair(P - Side, P + Side, Ice, Strength, 1., false);
        const FVector Tip = P + Tangent.GetSafeNormal() * (.011 * DetailScale);
        AddPair(Tip - Side * .2, Tip + Side * .2, Ice, Strength * .26, .54, false);
    }
}

void UJXAstralJumpFX::Sample(const USkeletalMeshComponent& Body, FVector Departure, FVector Landing,
    const FJXAstralGroundSurface* Dais, FVector Eye, double SinceLift, double SinceContact)
{
    if (!GetNumSections())
    {
        const USkeletalMesh* Mesh = Body.GetSkeletalMeshAsset();
        if (!Mesh) return;
        const FVector Head = Mesh->GetComposedRefPoseMatrix(TEXT("HeadTop_End")).GetOrigin();
        const FVector Toe = Mesh->GetComposedRefPoseMatrix(TEXT("LeftToeBase")).GetOrigin();
        const double Height = FMath::Max(1., Body.GetComponentTransform().TransformVector(Head - Toe).Size());
        SetWorldTransform(FTransform(FQuat::Identity, Landing, FVector(Height)));
        SetVisibility(true);
        SpillLight = NewObject<UPointLightComponent>(GetOwner(), NAME_None, RF_Transient);
        SpillLight->SetMobility(EComponentMobility::Movable);
        SpillLight->SetCastShadows(false);
        SpillLight->SetUseInverseSquaredFalloff(false);
        SpillLight->SetLightFalloffExponent(2.7f);
        SpillLight->SetIntensity(0.f);
        SpillLight->SetSourceRadius(Height * .067);
        SpillLight->SetAttenuationRadius(Height * 1.24);
        SpillLight->SetLightingChannels(true, true, true);
        SpillLight->RegisterComponent();
    }
    const FTransform& Frame = GetComponentTransform();
    const auto Socket = [&](FName Name) { return Frame.InverseTransformPosition(Body.GetSocketLocation(Name)); };
    const FVector Chest = Socket(TEXT("Spine2"));
    const FVector Hips = Socket(TEXT("Hips"));
    const FVector Hands[] = {Socket(TEXT("LeftHand")), Socket(TEXT("RightHand"))};
    const FVector Elbows[] = {Socket(TEXT("LeftForeArm")), Socket(TEXT("RightForeArm"))};
    const FVector Shoulders[] = {Socket(TEXT("LeftArm")), Socket(TEXT("RightArm"))};
    const FVector Knees[] = {Socket(TEXT("LeftLeg")), Socket(TEXT("RightLeg"))};
    const FVector Feet[] = {Socket(TEXT("LeftFoot")), Socket(TEXT("RightFoot"))};
    const FVector Neck = Socket(TEXT("Neck"));
    const FVector Up = FVector::UpVector;
    const FVector Rear = Frame.InverseTransformPosition(Departure);
    const FVector Pad = FloorPoint(Frame.InverseTransformPosition(Landing), Dais) - Up * .009;
    LocalEye = Frame.InverseTransformPosition(Eye);
    const FVector ToEye = (LocalEye - Chest).GetSafeNormal();
    // At the player camera the performer can occupy just 30 pixels. Keep fine
    // strands legible there, while retaining slender cores in the close preview.
    DetailScale = 1. + .66 * FMath::SmoothStep(5., 20., (LocalEye - Chest).Size());
    const double Time = SinceLift + ChargeSeconds;
    const bool bImpact = SinceContact >= 0.;
    bBuildIndices |= bImpact != bShowingImpact;
    if (bBuildIndices) Indices.Reset();
    Positions.Reset();
    StripUV.Reset();
    Colors.Reset();

    // Time zero is the bowed pose at 64.00. The wide forks crest with the arms
    // at 66.8–67.5, draw back to the palms at 68.35 and snap free at 68.65.
    const double Awaken = FMath::SmoothStep(.39, 1.34, Time);
    const double Kindle = FMath::SmoothStep(.21, .76, Time) * (1. - FMath::SmoothStep(1.18, 1.91, Time));
    const double Storm = FMath::SmoothStep(1.38, 2.87, Time) * (1. - FMath::SmoothStep(3.48, 4.29, Time));
    const double Launch = FMath::SmoothStep(-.39, .03, SinceLift) * (1. - FMath::SmoothStep(.09, .61, SinceLift));
    const double Air = FMath::Clamp(SinceLift / FMath::Max(.001, SinceLift - SinceContact), 0., 1.);
    const double Plunge = FMath::SmoothStep(.62, .98, Air);
    const double Soar = FMath::SmoothStep(.04, .30, Air) * (1. - FMath::SmoothStep(.68, .98, Air));
    const double Age = FMath::Max(0., SinceContact);
    const double Flash = bImpact ? FMath::Exp(-Age * 9.4) : 0.;
    const double Fade = 1. - FMath::SmoothStep(.27, AfterglowSeconds, Age);
    const double Pulse = .5 + .5 * FMath::Sin(Time * 13.6);
    const double Power = Fade * Awaken * (.31 + .45 * Storm + .54 * Launch + .55 * Soar + .30 * Plunge + .14 * Pulse);
    const double Star = Storm * (.30 + .34 * Pulse) + .78 * Launch;
    Glow(Chest - ToEye * .22, .49, .58, Periwinkle, .21 * Power);
    Glow(Chest + ToEye * .086, .061, .067, Ice, .72 * Star);
    Glow(Chest + ToEye * .086, .21, .013 * DetailScale, Ice, .46 * Star);
    for (int32 I = 0; I < 2; ++I)
    {
        // Follow the posed joints rather than connecting the hand directly
        // to the clavicle through the torso when the elbow bends.
        const FVector Out = (Shoulders[I] - Shoulders[1 - I]).GetSafeNormal();
        const FVector Collar = Neck + Out * .058 + ToEye * .068;
        const FVector Shoulder = Shoulders[I] + Out * .041 + ToEye * .066 + Up * .032;
        const FVector Elbow = Elbows[I] + Out * .022 + ToEye * .051;
        const FVector Knee = Knees[I] + Out * .038 + ToEye * .039;
        const double Phase = Time * 10. + I * 2.6;
        const double Flow = .58 + .42 * FMath::Cos(Phase - 4.95);
        const double Outline = Power * (1.06 + .16 * Soar);
        const double Lower = Outline * (.26 + .24 * Storm + .49 * Soar + .14 * Plunge);
        Glow(Hands[I], .12, .10, Periwinkle, Power * (.19 + .30 * Flow));
        Glow(Hands[I] + ToEye * .035, .047, .043, Ice, Power * (.34 + .48 * Flow));
        TraceLimb(Collar, Shoulder, .021, Outline, Phase);
        TraceLimb(Shoulder, Elbow, .019, Outline, Phase - 1.65);
        TraceLimb(Elbow, Hands[I] + ToEye * .028, .018, Outline, Phase - 3.30);
        TraceLimb(Hips + Out * .082 + ToEye * .046, Knee, .016, Lower, Phase + 1.22);
        TraceLimb(Knee, Feet[I] + ToEye * .027, .014, Lower, Phase - .43);
    }

    // A wave rolls up the back during levitation. A second front unfurls
    // below the hips at release, then streams overhead on the way down.
    const double Travel = FMath::Frac(Time * .80 + .20);
    const double LiftSheet = FMath::Sin(Travel * UE_PI) * FMath::SmoothStep(.96, 1.45, Time)
        * (1. - FMath::SmoothStep(3.70, 4.24, Time));
    const FVector RisingCrest = FMath::Lerp(Hips - Up * .28, Chest + Up * .79, Travel);
    const FVector ReleaseCrest = Hips - Up * .12;
    const FVector DiveCrest = Chest + Up * .075;
    const FVector Crest = Air > .5 ? DiveCrest : FMath::Lerp(RisingCrest, ReleaseCrest, FMath::SmoothStep(4., 4.25, Time));
    const double Curtain = .78 * LiftSheet + .83 * Launch + .87 * Plunge * (1. - FMath::SmoothStep(0., .32, Age));
    Veil(Crest, Air > .5 ? -Up : Up, .21 + .075 * Storm + .063 * Plunge,
        .52 + .21 * Storm + .44 * Launch + 1.17 * Plunge, Curtain, Time, (Air > .5 ? Pad.Z : Rear.Z) + .012);

    double LightStrength;
    FVector LightPosition;
    if (!bImpact)
    {
        const double Away = FMath::SmoothStep(.01, .29, Air);
        const double Arrival = FMath::SmoothStep(.68, .94, Air);
        const bool bArriving = Air > .5;
        const FVector Site = bArriving ? Pad : Rear;
        const FJXAstralGroundSurface* Surface = bArriving ? Dais : nullptr;
        const double ContactGlow = bArriving ? .44 * Arrival : (.18 * Awaken + .19 * Storm + .27 * Launch) * (1. - Away);
        LightPosition = Chest + ToEye * .37 + Up * .15 + ViewSide(Chest, Up) * .15;
        LightStrength = 2.56 * Power + .73 * ContactGlow + .32 * Star;
        GroundRipple(Site, .31 + .08 * Storm, .31 + .08 * Storm, ContactGlow, Time, Surface, true);

        const double WakeStrength = FMath::SmoothStep(0., .10, Air) * (.30 + .65 * Launch + .65 * Soar + .60 * Plunge);
        Wake(Rear, Pad, Hips, Hands[0], Hands[1], Air, WakeStrength, Time);
        const FVector Along = (Pad - Rear).GetSafeNormal2D(UE_SMALL_NUMBER, FVector::ForwardVector);
        const FVector Side = FVector::CrossProduct(Up, Along);
        for (int32 I = 0; I < 6; ++I)
        {
            const int32 Pair = I / 2;
            const int32 Hand = I % 2;
            const double Sign = FVector::DotProduct(Shoulders[Hand] - Shoulders[1-Hand], Side) < 0. ? -1. : 1.;
            const double Wobble = FMath::Sin(Time * 3.4 + I * 2.41);
            const double Span = bArriving ? .79 - .19 * Plunge : .15 + .47 * Storm + .39 * Launch;
            const double Reach = Span * (1. - Pair * .33) + .065 * Wobble;
            const FVector Footprint = Side * (Sign * Reach) + Along * (Span * (.36 * Pair - .30) + .07 * Wobble);
            const FVector Tip = FloorPoint(Site + Footprint, Surface);
            const FVector Root = Pair == 2 ? Feet[Hand] : Hands[Hand];
            const double Onset = 1.08 + .19 * Hand + .36 * Pair;
            const double Live = FMath::SmoothStep(Onset, Onset + .39, Time);
            const double Spread = Pair == 0 ? .99 : .10 + .76 * Storm + .54 * Launch;
            const double Strike = FMath::Frac(Time * (3.1 + .19 * I) + I * .71);
            const double Flicker = .41 + .59 * (1. - FMath::SmoothStep(.24, .99, Strike));
            const double Intensity = Flicker * (bArriving ? Arrival * (.88 - .27 * Pair) :
                Live * Spread * (1. - Away));
            FVector SparkOrigin = Tip;
            double SparkAlpha = Intensity;
            if (Pair == 0 && Time < 1.91)
            {
                // Sparks under each boot drift out to meet the first forks.
                const FVector Toe(Feet[Hand].X, Feet[Hand].Y, Rear.Z + .009);
                SparkOrigin = FMath::Lerp(Toe, Tip, FMath::SmoothStep(.61, 1.20, Time));
                SparkAlpha = FMath::Max(Intensity, .86 * Kindle);
            }
            Glow(SparkOrigin + Up * .039, .108, .076, Periwinkle, .46 * SparkAlpha);
            // Fan outward at the knee of the arc while keeping both endpoints
            // on the small rear platform.
            const FVector Bow = Side * Sign * (.52 * Storm + .28 * Launch + .14 * Arrival) * (1. - .47 * Pair);
            Bolt(Root, Tip, Pair == 0 ? .037 : .024, Intensity, I + 3, Time, 2, Bow);
            Sparks(SparkOrigin, .21, Time, SparkAlpha, I + 1, Pair ? 7 : 12);
        }
    }
    else
    {
        // One expanding, broken rim and a low pool of light. Only light and
        // sparks interact with the dais. No debris, scorch mark or collision.
        const double Expansion = 1. - FMath::Exp(-Age * 5.4);
        const double Rim = 1. - FMath::SmoothStep(.13, .81, Age);
        LightPosition = Pad + Up * (.18 + .24 * Flash) + ToEye * .16;
        LightStrength = 2.8 * Flash + .51 * Fade;
        Glow(Pad + Up * .15, .68 + .64 * Expansion, .16 + .23 * Flash, Periwinkle, .87 * Flash + .22 * Fade);
        Glow(Pad + Up * .09, 1.04, .042, Ice, .92 * Flash);
        Glow(Pad + Up * .54 - ToEye * .19, .095, 1.16, Ice, .76 * Flash);
        GroundRipple(Pad, .24 + .16 * Expansion, .24 + .16 * Expansion, .46 * Fade + .31 * Flash, Age, Dais, true);
        GroundRipple(Pad, .12 + .82 * Expansion, .082 - .041 * Expansion, .69 * Rim, Age, Dais, false);
        for (int32 I = 0; I < 4; ++I)
        {
            const int32 Hand = I % 2;
            const FVector Anchor = I < 2 ? Hands[Hand] : Feet[Hand];
            const FVector Out = (Anchor - Hips).GetSafeNormal2D(UE_SMALL_NUMBER, Radial(I * 2.4));
            const FVector Dir = I < 2 ? Out : FVector::CrossProduct(Up, Out);
            const FVector Tip = FloorPoint(Pad + Dir * (.26 + .43 * Expansion + .09 * FMath::Sin(Time * 6. + I)), Dais);
            const double Flicker = .64 + .36 * FMath::Sin(Time * 24. + 4.15 * I);
            Bolt(Anchor, Tip, .026, Fade * Flicker * (.63 + .37 * Flash), I + 21, Time, 1);
        }
        Sparks(Pad, 1.22, Age, Fade, 0, 58);
    }
    SpillLight->SetLightColor(FLinearColor(.32f + .18f * Flash, .44f + .27f * Flash, 1.f));
    SpillLight->SetWorldLocation(Frame.TransformPosition(LightPosition));
    SpillLight->SetIntensity(float(2.33 * LightStrength));
    if (bBuildIndices)
        CreateMeshSection(0, Positions, Indices, {}, StripUV, Colors, {}, false);
    else
        UpdateMeshSection(0, Positions, {}, StripUV, Colors, {});
    bShowingImpact = bImpact;
    bBuildIndices = false;
}
