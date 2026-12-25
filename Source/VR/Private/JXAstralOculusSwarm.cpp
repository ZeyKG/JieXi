#include "JXAstralOculusSwarm.h"
#include "JXWallCueLayout.h"
#include "JXXRInteraction.h"

#include "Components/PoseableMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Math/RandomStream.h"

namespace
{
constexpr double WindupSeconds = .42;
constexpr double LungeSeconds = .27;
constexpr double PhaseSwitchReserve = .035;
constexpr double DissolveSeconds = .47;
constexpr double MaxPunchDepth = 430.;
constexpr double OpeningCueHoldSeconds = .38;
constexpr float CombatScale = .75f;
constexpr float CityStopPalmRadiusCm = 37.f;

struct FCityFingerBend
{
    const TCHAR* Bone;
    double Degrees;
};

constexpr FCityFingerBend CityFingerBends[] = {
    {TEXT("index_proximal"),35.}, {TEXT("index_middle"),49.}, {TEXT("index_distal"),30.},
    {TEXT("middle_proximal"),40.}, {TEXT("middle_middle"),52.}, {TEXT("middle_distal"),32.},
    {TEXT("ring_proximal"),43.}, {TEXT("ring_middle"),53.}, {TEXT("ring_distal"),32.},
    {TEXT("pinky_proximal"),47.}, {TEXT("pinky_middle"),54.}, {TEXT("pinky_distal"),34.},
    {TEXT("thumb_metacarpal"),12.}, {TEXT("thumb_proximal"),28.}, {TEXT("thumb_distal"),29.}
};
}

AJXAstralOculusSwarm::AJXAstralOculusSwarm()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("FormationOrigin")));
    PrimaryActorTick.bCanEverTick = false;
}

void AJXAstralOculusSwarm::StartRound(const TArray<FJXAstralOculusCue>& Cues, const FVector& Eye,
    const FVector& Forward, double BreachTime, double PhaseTime, uint32 RoundSeed, double CombatStartTime,
    const FJXPunchTiming& Timing)
{
    StartRoundInternal(Cues,Eye,Forward,BreachTime,PhaseTime,RoundSeed,CombatStartTime,nullptr,FVector::ZeroVector,0.,{},{},Timing);
}

bool AJXAstralOculusSwarm::StartCityRound(const TArray<FJXAstralOculusCue>& Cues, USkeletalMesh* HandMesh,
    const FVector& BossCenter, const FVector& Eye, const FVector& Forward, double BreachTime, double PhaseTime,
    uint32 RoundSeed, double CombatStartTime, double FirstAttackBeat, TConstArrayView<FJXCityHandPlacement> AuthoredHands,
    TConstArrayView<TObjectPtr<UMaterialInterface>> HandMaterials, const FJXPunchTiming& Timing)
{
    if (!HandMesh)
    {
        Reset();
        return false;
    }
    StartRoundInternal(Cues,Eye,Forward,BreachTime,PhaseTime,RoundSeed,CombatStartTime,HandMesh,BossCenter,
        FirstAttackBeat,AuthoredHands,HandMaterials,Timing);
    return !Eyes.IsEmpty();
}

void AJXAstralOculusSwarm::StartRoundInternal(const TArray<FJXAstralOculusCue>& Cues, const FVector& Eye,
    const FVector& Forward, double BreachTime, double PhaseTime, uint32 RoundSeed, double CombatStartTime,
    USkeletalMesh* HandMesh, const FVector& BossCenter, double FirstAttackBeat,
    TConstArrayView<FJXCityHandPlacement> AuthoredHands,
    TConstArrayView<TObjectPtr<UMaterialInterface>> HandMaterials, const FJXPunchTiming& Timing)
{
    Reset();
    PunchTiming = Timing;
    bCityRound = HandMesh != nullptr;
    InitialEye = Eye;
    InitialForward = Forward.GetSafeNormal2D();
    if (InitialForward.IsNearlyZero()) InitialForward = GetActorForwardVector().GetSafeNormal2D();
    if (InitialForward.IsNearlyZero()) InitialForward = FVector::ForwardVector;
    InitialRight = FVector::CrossProduct(FVector::UpVector, InitialForward);
    OpenedAt = BreachTime;
    CombatStartsAt = FMath::Max(OpenedAt,CombatStartTime);
    EndsAt = PhaseTime;
    const double Approach = FMath::Clamp(double(ApproachSeconds),1.,8.);
    const double PreviewLead = FMath::Max(Approach + .28, FMath::Clamp(double(PreviewLeadSeconds),1.,9.));
    const double OpeningBeat = bCityRound ? FirstAttackBeat : FirstAllowedEyeBeat(CombatStartTime);
    ActiveDoubleWindow = FMath::Clamp(double(DoublePunchWindowSeconds),.12,1.5);
    if (PLATFORM_ANDROID) ActiveDoubleWindow=FMath::Max(ActiveDoubleWindow,JXXRInteraction::PairSeconds);

    TArray<FJXAstralOculusCue> Ordered;
    int32 SkippedOpening = 0;
    for (const FJXAstralOculusCue& Cue : Cues)
    {
        if (!FMath::IsFinite(Cue.Time) || Cue.Time > EndsAt ||
            (!bCityRound && Cue.Time == EndsAt)) continue;
        // Keep the chart's normal opening space, but an actual late breach only loses expired cues.
        if (Cue.Time < OpeningBeat || CombatStartsAt > Cue.Time + PunchTiming.Late + FJXPunchTiming::Tolerance)
        {
            ++SkippedOpening;
            continue;
        }
        Ordered.Add(Cue);
    }
    Ordered.StableSort([](const FJXAstralOculusCue& A, const FJXAstralOculusCue& B) { return A.Time < B.Time; });

    TArray<const FJXAstralOculusFormationEntry*> Assets;
    for (const FJXAstralOculusFormationEntry& Entry : Formation)
        if (Entry.Mesh) Assets.Add(&Entry);
    if (Ordered.IsEmpty() || (!HandMesh && Assets.IsEmpty())) return;

    TArray<FJXCityHandPlacement> CityPoses;
    if (HandMesh)
    {
        CityFormationCenter = BossCenter;
        const FReferenceSkeleton& Skeleton = HandMesh->GetRefSkeleton();
        for (const FCityFingerBend& Bend : CityFingerBends)
        {
            const int32 Bone = Skeleton.FindBoneIndex(Bend.Bone);
            if (Bone != INDEX_NONE)
                CityFingerJoints.Add({Bone,Skeleton.GetRefBonePose()[Bone].GetRotation(),-FMath::DegreesToRadians(Bend.Degrees)});
        }
        const double Extent = HandMesh->GetBounds().BoxExtent.GetMax();
        CityCombatScale = float(CityStopPalmRadiusCm / (FMath::Max(1.,Extent) * CombatScale));
        CityPoses = BuildCityHandShell(Ordered.Num(),AuthoredHands,RoundSeed);
    }

    FRandomStream Stops(static_cast<int32>(RoundSeed));
    int32 BorrowedHands = 0;
    for (const FJXAstralOculusCue& Cue : Ordered)
    {
        const int32 Index = Eyes.Num();
        FOculus& Oculus = Eyes.AddDefaulted_GetRef();
        UMeshComponent* Mesh;
        if (HandMesh)
        {
            const FJXCityHandPlacement& Placement = CityPoses[Index];
            UPoseableMeshComponent* Hand = Placement.Component.Get();
            Oculus.bBorrowedCityHand = Hand && Hand->GetSkinnedAsset() == HandMesh;
            if (Oculus.bBorrowedCityHand)
            {
                Hand->SetVisibility(false);
                Hand->GetOwner()->SetActorHiddenInGame(false);
                ++BorrowedHands;
            }
            else
            {
                Hand = NewObject<UPoseableMeshComponent>(this, NAME_None, RF_Transient);
                Hand->SetSkinnedAssetAndUpdate(HandMesh);
                for (int32 Slot = 0; Slot < FMath::Min(HandMaterials.Num(),Hand->GetNumMaterials()); ++Slot)
                    if (HandMaterials[Slot]) Hand->SetMaterial(Slot,HandMaterials[Slot]);
            }
#if PLATFORM_ANDROID
            // Poseable hands explicitly refresh their bones whenever the curl
            // changes. Idle/retired hands need no independent component tick.
            Hand->SetComponentTickEnabled(false);
            if(HandMesh->GetLODNum()>=3) Hand->OverrideMinLOD(1);
#endif
            Mesh = Hand;
            Oculus.AuthoredPose = Placement.Pose;
            const FVector SourceScale = Placement.Pose.GetScale3D();
            const FVector RelativeScale = SourceScale.GetAbs() / Placement.SizeReference.GetAbs().ComponentMax(FVector(.01));
            const FVector Fit(FMath::Clamp(RelativeScale.X,.35,2.5),FMath::Clamp(RelativeScale.Y,.35,2.5),
                FMath::Clamp(RelativeScale.Z,.35,2.5));
            Oculus.CityCombatVisualScale = Fit * SourceScale.GetSignVector() * CityCombatScale;
            Oculus.Radius = CityStopPalmRadiusCm * float(Fit.GetAbsMax());
            Oculus.FormationLayer = FMath::Min(2,Index * 3 / CityPoses.Num());
        }
        else
        {
            // Sparse charts sample models throughout the authored eye formation.
            const FJXAstralOculusFormationEntry& Entry = *Assets[(Index * 7) % Assets.Num()];
            auto* EyeMesh = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
            UStaticMesh* Shape=Entry.Mesh;
#if PLATFORM_ANDROID
            if(Shape->GetName().StartsWith(TEXT("SM_AstralOculus_")))
            {
                const FString Path=FString::Printf(TEXT("/Game/BetweenWorlds/MobileGeometry/Tempo/%s.%s"),*Shape->GetName(),*Shape->GetName());
                if(auto* Reduced=LoadObject<UStaticMesh>(nullptr,*Path)) Shape=Reduced;
            }
#endif
            EyeMesh->SetStaticMesh(Shape);
            Mesh = EyeMesh;
            Oculus.AuthoredPose = Entry.Pose;
            Oculus.Radius = Entry.Mesh->GetBounds().BoxExtent.GetMax() * Entry.Pose.GetScale3D().GetAbsMax() * CombatScale;
        }
        if (!Oculus.bBorrowedCityHand)
        {
            Mesh->SetMobility(EComponentMobility::Movable);
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetGenerateOverlapEvents(false);
            Mesh->SetCanEverAffectNavigation(false);
            Mesh->SetCastShadow(false);
            Mesh->SetVisibility(false);
            Mesh->SetupAttachment(GetRootComponent());
            AddInstanceComponent(Mesh);
            Mesh->RegisterComponent();
        }

        Oculus.Cue = Cue;
        Oculus.Mesh = Mesh;
        // Keep the exact stop on the chart and stagger the first departures.
        const double Stagger = FMath::Min(1.35,(Cue.Time - Ordered[0].Time) * .36);
        Oculus.LaunchTime = FMath::Max(CombatStartsAt + OpeningCueHoldSeconds + Stagger, Cue.Time - Approach);
        Oculus.PreviewTime = FMath::Max(CombatStartsAt + Stagger * .56, Cue.Time - PreviewLead);
        // Retain the original flight and targeting preview. The moving outer ring
        // closes on the same music-relative clock as the Boss action rings.
        // A late opening joins the current ring in progress. Never squeeze the
        // whole animation into a shortened flight or a tightly spaced opening.
        Oculus.CountdownTime = Cue.Time - (Index == 0 ? JXWallCueLayout::CountInSeconds : JXWallCueLayout::RingSeconds);
        if (bCityRound)
        {
            // Travel and the first visual count-in can begin during free break.
            Oculus.LaunchTime = FMath::Max(OpenedAt, Cue.Time - Approach);
            if (Index == 0)
                Oculus.PreviewTime = FMath::Max(OpenedAt, Oculus.CountdownTime);
        }
        else if (Index == 0)
            Oculus.PreviewTime = FMath::Min(Oculus.PreviewTime, FMath::Max(OpenedAt, Oculus.CountdownTime));
        Oculus.LaunchTime = FMath::Min(Oculus.LaunchTime, FMath::Max(OpenedAt, Cue.Time));
        Oculus.PreviewTime = FMath::Min(Oculus.PreviewTime, FMath::Max(CombatStartsAt, Oculus.CountdownTime));

        // Keep the final stops in a small frontal volume past the aperture.
        const double Depth = Stops.FRandRange(142.f,186.f);
        const double Height = Stops.FRandRange(-13.f,23.f);
        double Lateral = Stops.FRandRange(-32.f,32.f);
        if (Index > 0)
        {
            const FOculus& Previous = Eyes[Index-1];
            const FVector Difference = Previous.Target - InitialEye;
            const double PreviousLateral = FVector::DotProduct(Difference,InitialRight);
            const bool bDense = Cue.Time - Previous.Cue.Time < 1.05;
            const double Separation = bDense ? 27. : 12.;
            if (FMath::Abs(Lateral-PreviousLateral) < Separation)
            {
                const double Opposite = FMath::Max(Separation-FMath::Abs(PreviousLateral),
                    double(Stops.FRandRange(bDense ? 20.f : 13.f,34.f)));
                Lateral = PreviousLateral >= 0. ? -Opposite : Opposite;
            }
        }
        Oculus.Target = InitialEye + InitialForward * Depth + InitialRight * Lateral + FVector::UpVector * Height;
    }
    if (bCityRound)
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND formation center=%s hands=%d authored=%d joints=%d closingCue=%d borrowed=%d"),
            *CityFormationCenter.ToString(),Eyes.Num(),AuthoredHands.Num(),CityFingerJoints.Num(),Eyes.Last().Cue.Time==EndsAt,BorrowedHands);
    UE_LOG(LogTemp, Display, TEXT("JX_OCULUS start song=%.4f phase=%.4f eyes=%d source=%s seed=%u combat=%.4f first=%.6f skipped=%d"),
        OpenedAt, EndsAt, Eyes.Num(), *GetActorLocation().ToString(), RoundSeed, CombatStartsAt,
        Eyes.IsEmpty() ? -1. : Eyes[0].Cue.Time, SkippedOpening);
}

void AJXAstralOculusSwarm::Reset()
{
    for (FOculus& Eye : Eyes)
    {
        UMeshComponent* Mesh = Eye.Mesh.Get();
        if (!Mesh) continue;
        if (!Eye.bBorrowedCityHand)
        {
            Mesh->DestroyComponent();
            continue;
        }
        Mesh->SetVisibility(false);
        auto& Hand = *CastChecked<UPoseableMeshComponent>(Mesh);
        if (const USkinnedAsset* Asset = Hand.GetSkinnedAsset())
        {
            Hand.BoneSpaceTransforms = Asset->GetRefSkeleton().GetRefBonePose();
            Hand.RefreshBoneTransforms();
        }
    }
    Eyes.Reset();
    CityFingerJoints.Reset();
    bCityRound = false;
}

TArray<FJXCityHandPlacement> AJXAstralOculusSwarm::BuildCityHandShell(int32 Count,
    TConstArrayView<FJXCityHandPlacement> AuthoredHands, uint32 RoundSeed) const
{
    TArray<FJXCityHandPlacement> Poses;
    TSet<UPoseableMeshComponent*> Components;
    for (const FJXCityHandPlacement& Placement : AuthoredHands)
    {
        UPoseableMeshComponent* Component = Placement.Component.Get();
        if (!Component || Components.Contains(Component) || Placement.Pose.ContainsNaN() ||
            Placement.Pose.GetScale3D().GetAbsMin() <= .01) continue;
        Components.Add(Component);
        Poses.Add(Placement);
    }
    const auto RadiusSquared = [this](const FJXCityHandPlacement& Placement)
    {
        return FVector::DistSquared2D(Placement.Pose.GetLocation(),CityFormationCenter);
    };
    const auto OutsideFirst = [&](const FJXCityHandPlacement& A,const FJXCityHandPlacement& B)
    {
        return RadiusSquared(A) > RadiusSquared(B);
    };
    Poses.StableSort(OutsideFirst);
    if (Poses.Num() >= Count)
    {
        if (Poses.Num() == Count) return Poses;
        // A short chart still samples the outside and the inner planted poses.
        TArray<FJXCityHandPlacement> Sampled;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const int32 Slot = FMath::RoundToInt(double(Index) * (Poses.Num()-1) / FMath::Max(1,Count-1));
            Sampled.Add(Poses[Slot]);
        }
        return Sampled;
    }

    const int32 Missing = Count - Poses.Num();
    const int32 Rings = FMath::Clamp(FMath::DivideAndRoundUp(Missing,8),1,3);
    const double OuterRadius = Poses.IsEmpty() ? 430. : FMath::Clamp(FMath::Sqrt(RadiusSquared(Poses.Last())) * .82,95.,270.);
    const double Height = Poses.IsEmpty() ? CityFormationCenter.Z - 65. : Poses[Poses.Num()/2].Pose.GetLocation().Z - 28.;
    FRandomStream Shell(int32(RoundSeed ^ 0x1c616e83u));
    int32 Remaining = Missing;
    for (int32 Ring = 0; Ring < Rings; ++Ring)
    {
        const int32 RingCount = FMath::DivideAndRoundUp(Remaining,Rings-Ring);
        const double Radius = OuterRadius * FMath::Pow(.66,Ring);
        const double Offset = Shell.FRandRange(0.f,float(UE_TWO_PI));
        const double Spacing = UE_TWO_PI * Radius / FMath::Max(RingCount,4);
        for (int32 Index = 0; Index < RingCount; ++Index)
        {
            const double Angle = Offset + UE_TWO_PI * (Index + Shell.FRandRange(-.16f,.16f)) / RingCount;
            const FVector Outward = InitialForward * FMath::Cos(Angle) + InitialRight * FMath::Sin(Angle);
            const FVector Fingers = (FVector::UpVector - Outward * Shell.FRandRange(.12f,.52f)).GetSafeNormal();
            const FQuat Facing = FRotationMatrix::MakeFromYZ(Outward,-Fingers).ToQuat();
            FVector Position = CityFormationCenter + Outward * Radius;
            Position.Z = Height + Ring * 28. + Shell.FRandRange(-22.f,22.f);
            const FVector Scale(FMath::Clamp(Spacing / 22.,2.1,11.) * Shell.FRandRange(.76f,1.15f));
            Poses.Add({FTransform(Facing,Position,Scale),{},Scale});
        }
        Remaining -= RingCount;
    }
    Poses.StableSort(OutsideFirst);
    return Poses;
}

FVector AJXAstralOculusSwarm::FormationPoint(const FOculus& Eye, double At, int32 Index) const
{
    if (bCityRound)
        return Eye.AuthoredPose.TransformPosition(CityPalmLocal);

    const double Age = FMath::Max(0., At - OpenedAt);
    const double Advance = FMath::SmoothStep(1.15, 6.3, Age);
    const double Spread = FMath::SmoothStep(1.55, 6.7, Age);
    const FVector DriftCenter = InitialEye + InitialForward * 1570. + FVector::UpVector * 155.;
    const FVector Center = FMath::Lerp(GetActorLocation(), DriftCenter, Advance);
    FVector Local = Eye.AuthoredPose.GetLocation() *
        FMath::Lerp(FVector(.85,.88,.84), FVector(1.9,2.05,1.63), Spread);
    const double Coil = Index * 2.399963 + Age * .43;
    Local += FVector(12. * FMath::Cos(Coil * .83), 11. * FMath::Sin(Coil), 12. * FMath::Cos(Coil)) * Spread;
    FVector Location = Center + GetActorQuat().RotateVector(Local);
    Location.Z = FMath::Max(Location.Z, InitialEye.Z - 56.);
    return Location;
}

void AJXAstralOculusSwarm::PlaceCityHand(FOculus& Eye, UPoseableMeshComponent& Mesh, const FVector& Location,
    const FVector& LookAt, float Scale, double SongTime) const
{
    FVector Gaze = (LookAt - Location).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER,-InitialForward);
    const FVector FlightDirection = Gaze.GetSafeNormal2D(UE_DOUBLE_SMALL_NUMBER,-InitialForward);
    const FVector ScaleSign = Eye.CityCombatVisualScale.GetSignVector();
    const FQuat PalmDown = FRotationMatrix::MakeFromYZ(FVector::UpVector * ScaleSign.Y,-FlightDirection * ScaleSign.Z).ToQuat();
    const FQuat PalmForward = FRotationMatrix::MakeFromYZ(-Gaze * ScaleSign.Y,-FVector::UpVector * ScaleSign.Z).ToQuat();
    const float Flight = float(FMath::Clamp((SongTime - Eye.LaunchTime) / (Eye.Cue.Time - Eye.LaunchTime),0.,1.));
    const float Airborne = FMath::SmoothStep(0.f,.18f,Flight);
    const float Resize = FMath::InterpEaseOut(0.f,1.f,FMath::SmoothStep(0.f,.94f,Flight),2.1f);
    float Reveal = FMath::SmoothStep(.38f,.92f,Flight);
    float Curl = FMath::Lerp(.30f,0.f,Reveal) * Airborne;
    if (Eye.State == EJXAstralOculusState::Windup || Eye.State == EJXAstralOculusState::Lunge)
    {
        Curl = float(FMath::SmoothStep(Eye.StateTime,Eye.StateTime + WindupSeconds * Eye.CounterScale,SongTime));
        Reveal = FMath::Lerp(1.f,.22f,Curl);
    }
    if (Eye.State == EJXAstralOculusState::Dissolve && SongTime >= Eye.StateTime)
    {
        const float Withdraw = float(FMath::SmoothStep(Eye.StateTime,Eye.StateTime + DissolveSeconds,SongTime));
        Curl = .48f * Withdraw;
        Reveal = 1.f - .65f * Withdraw;
    }
    const FQuat InFlight = FQuat::Slerp(PalmDown,PalmForward,Reveal);
    const FQuat Orientation = FQuat::Slerp(Eye.AuthoredPose.GetRotation(),InFlight,Airborne);
    const FVector Size = FMath::Lerp(Eye.AuthoredPose.GetScale3D(),Eye.CityCombatVisualScale,Resize) * FMath::Max(.001f,Scale);
    // The source mesh is rooted in its forearm. Keep the red palm eye on the
    // logical world position while the wrist turns and the silhouette changes size.
    const FVector Root = Location - Orientation.RotateVector(CityPalmLocal * Size);
    Mesh.SetWorldTransform(FTransform(Orientation,Root,Size),false,nullptr,ETeleportType::TeleportPhysics);
    Eye.LastScale = float(Size.GetAbsMax() / Eye.CityCombatVisualScale.GetAbsMax());
    if (!FMath::IsNearlyEqual(Eye.LastCurl,Curl,.002f))
    {
        for (const FCityFingerJoint& Joint : CityFingerJoints)
        {
            if (!Mesh.BoneSpaceTransforms.IsValidIndex(Joint.Index)) continue;
            const FQuat Bend(FVector::ForwardVector,Joint.MaxBendRadians * Curl);
            Mesh.BoneSpaceTransforms[Joint.Index].SetRotation(Joint.ReferenceRotation * Bend);
        }
        Mesh.RefreshBoneTransforms();
        Eye.LastCurl = Curl;
    }
    Eye.PalmReveal = Reveal;
}

void AJXAstralOculusSwarm::Place(FOculus& Eye, const FVector& Location, const FVector& LookAt, float Scale, float Facing,
    double SongTime)
{
    Eye.LastPosition = Location;
    Eye.LastScale = Scale;
    UMeshComponent* Mesh = Eye.Mesh.Get();
    if (!Mesh) return;
    if (auto* Hand = Cast<UPoseableMeshComponent>(Mesh))
    {
        PlaceCityHand(Eye,*Hand,Location,LookAt,Scale,SongTime);
        Mesh->SetVisibility(Scale > .012f);
        return;
    }
    const FQuat SourceRotation = GetActorQuat() * Eye.AuthoredPose.GetRotation();
    const FVector Gaze = (LookAt - Location).GetSafeNormal();
    const FQuat Aim = Gaze.IsNearlyZero() ? SourceRotation :
        FRotationMatrix::MakeFromYZ(Gaze, FVector::UpVector).ToQuat();
    Mesh->SetWorldTransform(FTransform(FQuat::Slerp(SourceRotation, Aim, Facing), Location,
        Eye.AuthoredPose.GetScale3D() * FMath::Max(.001f, Scale)), false, nullptr, ETeleportType::TeleportPhysics);
    Mesh->SetVisibility(Scale > .012f);
}

FJXAstralOculusUpdate AJXAstralOculusSwarm::Advance(double SongTime, const FVector& EyePosition)
{
    FJXAstralOculusUpdate Result;
    if (Eyes.IsEmpty()) return Result;
    for (int32 Index = 0; Index < Eyes.Num(); ++Index)
    {
        FOculus& Eye = Eyes[Index];
        if (!Eye.Mesh.IsValid() || Eye.State == EJXAstralOculusState::Done) continue;

        if (SongTime >= EndsAt && (Eye.State == EJXAstralOculusState::Windup || Eye.State == EJXAstralOculusState::Lunge))
        {
            Eye.LaunchOrigin = Eye.LastPosition;
            Eye.StateTime = EndsAt;
            Eye.State = EJXAstralOculusState::Dissolve;
        }
        const double AnchorTime = FMath::Min(Eye.PreviewTime,Eye.LaunchTime);
        if (!Eye.bTargetLatched && SongTime >= AnchorTime)
        {
            Eye.Target += EyePosition - InitialEye;
            Eye.LaunchOrigin = FormationPoint(Eye, AnchorTime, Index);
            Eye.bTargetLatched = true;
        }
        if (Eye.State == EJXAstralOculusState::Formation)
        {
            if (bCityRound && Eye.bTargetLatched)
                Eye.LaunchOrigin = FormationPoint(Eye,SongTime,Index);
            if (SongTime < Eye.LaunchTime)
            {
                if (Eye.bTargetLatched)
                    Place(Eye, Eye.LaunchOrigin, EyePosition, 1.f, 1.f, SongTime);
                else if (SongTime > OpenedAt + .82)
                {
                    double Reveal=OpenedAt+.82;
#if PLATFORM_ANDROID
                    // Keep the distant city silhouette, reveal the other hands ahead of their first warning.
                    if (bCityRound && Index%7!=0)
                        Reveal=FMath::Max(Reveal,AnchorTime-6.);
                    if (SongTime<Reveal) continue;
                    // Only throttle the distant, idle group. The reveal, aim lock,
                    // incoming hand and every strike keep full-rate transforms.
                    if (SongTime>Reveal+1.48 && AnchorTime-SongTime>1.5)
                    {
                        // One pose per distant formation member. Resume full
                        // animation before launch, with no throttling on cues.
                        if(Eye.NextDistantPose>SongTime) continue;
                        Eye.NextDistantPose=AnchorTime-1.5;
                    }
#endif
                    const float FadeIn = float(FMath::SmoothStep(Reveal, Reveal+1.48, SongTime));
                    Place(Eye, FormationPoint(Eye, SongTime, Index), EyePosition, FadeIn, .42f, SongTime);
                }
                continue;
            }
            Eye.State = EJXAstralOculusState::Preview;
            UE_LOG(LogTemp, Display, TEXT("JX_OCULUS preview id=%d now=%.4f target=%.4f double=%d from=%s stop=%s guide=%.4f flight=%.4f"),
                Index, SongTime, Eye.Cue.Time, Eye.Cue.bDouble, *Eye.LaunchOrigin.ToString(), *Eye.Target.ToString(), Eye.PreviewTime, Eye.LaunchTime);
        }

        if ((Eye.State == EJXAstralOculusState::Preview || Eye.State == EJXAstralOculusState::Dissolve) &&
            SongTime < Eye.Cue.Time)
        {
            const double TimeAlpha = FMath::SmoothStep(Eye.LaunchTime, Eye.Cue.Time, SongTime);
            // Cover more of the distance while the eye is far away so it remains
            // easy to follow in the last metre, where perspective changes faster.
            const double Alpha = FMath::InterpEaseOut(0.,1.,TimeAlpha,bCityRound ? 2.20 : 1.65);
            const double Lift = FMath::Sin(TimeAlpha * UE_PI) * (bCityRound ? 105. : 46.);
            const float Size = FMath::Lerp(1.f, CombatScale, float(Alpha));
            Place(Eye, FMath::Lerp(Eye.LaunchOrigin, Eye.Target, Alpha) + FVector::UpVector * Lift, EyePosition, Size, 1.f, SongTime);
            continue;
        }
        if (Eye.State == EJXAstralOculusState::Preview)
        {
            Eye.State = EJXAstralOculusState::Ready;
            UE_LOG(LogTemp, Display, TEXT("JX_OCULUS stop id=%d now=%.4f target=%.4f"), Index, SongTime, Eye.Cue.Time);
        }
        if (Eye.State == EJXAstralOculusState::Ready)
        {
            const double Deadline = PunchDeadline(Eye);
            if (SongTime <= Deadline + FJXPunchTiming::Tolerance)
            {
                Place(Eye, Eye.Target, EyePosition, CombatScale, 1.f, SongTime);
                continue;
            }
            Eye.StateTime = Deadline;
            ++Result.Misses;
            UE_LOG(LogTemp, Display, TEXT("JX_OCULUS miss id=%d now=%.4f target=%.4f hands=%d"),
                Index, SongTime, Eye.Cue.Time, Eye.Hands);
            const double CounterRoom = FMath::Max(0., EndsAt - Deadline - PhaseSwitchReserve);
            if (SongTime >= EndsAt || CounterRoom < .25)
            {
                // A target can keep its scoring window through the transition.
                // Any retaliation still needs enough time before the scene changes.
                Eye.State = EJXAstralOculusState::Dissolve;
                Eye.LaunchOrigin = Eye.Target;
                UE_LOG(LogTemp, Display, TEXT("JX_OCULUS retire id=%d target=%.4f phase=%.4f"),
                    Index,Eye.Cue.Time,EndsAt);
            }
            else
            {
                Eye.State = EJXAstralOculusState::Windup;
                Eye.CounterScale = FMath::Min(1.,CounterRoom / (WindupSeconds + LungeSeconds));
            }
        }
        if (Eye.State == EJXAstralOculusState::Dissolve)
        {
            const double Alpha = FMath::SmoothStep(Eye.StateTime, Eye.StateTime + DissolveSeconds, SongTime);
            const FVector Origin = Eye.StateTime == Eye.Cue.Time ? Eye.Target : Eye.LaunchOrigin;
            FVector Offset = FVector::UpVector * 26.;
            if (bCityRound)
                Offset += (FormationPoint(Eye,SongTime,Index) - Origin).GetSafeNormal() * 145.;
            Place(Eye, Origin + Alpha * Offset, EyePosition, CombatScale * float(1. - Alpha), 1.f, SongTime);
            if (Alpha >= 1.) Eye.State = EJXAstralOculusState::Done;
            continue;
        }

        const double Launch = Eye.StateTime + WindupSeconds * Eye.CounterScale;
        const FVector Back = Eye.Target + InitialForward * ((bCityRound ? 138. : 93.) * Eye.CounterScale) +
            FVector::UpVector * (bCityRound ? 31. : 15.);
        if (SongTime < Launch)
        {
            const double Alpha = FMath::SmoothStep(Eye.StateTime, Launch, SongTime);
            Place(Eye, FMath::Lerp(Eye.Target, Back, Alpha), EyePosition, CombatScale * float(1. + .17 * Alpha), 1.f, SongTime);
            continue;
        }
        Eye.State = EJXAstralOculusState::Lunge;
        const double Travel = FMath::Clamp((SongTime - Launch) / (LungeSeconds * Eye.CounterScale), 0., 1.);
        if (Travel < 1.)
        {
            Place(Eye, FMath::Lerp(Back, EyePosition, Travel * Travel), EyePosition, CombatScale, 1.f, SongTime);
            continue;
        }
        Eye.Mesh->SetVisibility(false);
        Eye.State = EJXAstralOculusState::Done;
        ++Result.Damage;
        UE_LOG(LogTemp, Display, TEXT("JX_OCULUS impact id=%d now=%.4f target=%.4f damage=1"),
            Index, SongTime, Eye.Cue.Time);
    }
    if (SongTime >= EndsAt && !Eyes.ContainsByPredicate([](const FOculus& Eye)
        { return Eye.Mesh.IsValid() && Eye.State != EJXAstralOculusState::Done; })) Reset();
    return Result;
}

double AJXAstralOculusSwarm::PunchDeadline(const FOculus& Eye) const
{
    return Eye.Hands ? FMath::Max(Eye.Cue.Time, Eye.FirstPunchTime + ActiveDoubleWindow) : Eye.Cue.Time + PunchTiming.Late;
}

double AJXAstralOculusSwarm::AimError(const FOculus& Eye, const FVector& EyePosition, const FVector& Ray)
{
    const FVector ToEye = Eye.LastPosition - EyePosition;
    const double Depth = FVector::DotProduct(Ray,ToEye);
    if (Depth <= 0. || Depth > MaxPunchDepth) return TNumericLimits<double>::Max();
    const double Radius = Eye.Radius + FMath::Max(18.,Depth * .11);
    return (ToEye - Depth * Ray).Size() / JXXRInteraction::ReachRadius(Depth,Radius);
}

EJXAstralOculusPunch AJXAstralOculusSwarm::Punch(double InputTime, double VisualTime, int32 Hand,
    const FVector& EyePosition, const FVector& Aim, FVector& OutHitCenter)
{
    if (Hand < 0 || Hand > 1 || VisualTime < CombatStartsAt)
        return EJXAstralOculusPunch::Ignored;
    const uint8 HandBit = uint8(1 << Hand);
    const FVector Ray = Aim.GetSafeNormal();
    int32 Best = INDEX_NONE;
    double BestScore = TNumericLimits<double>::Max();
    for (int32 Index = 0; Index < Eyes.Num(); ++Index)
    {
        const FOculus& Eye = Eyes[Index];
        if (Eye.State != EJXAstralOculusState::Preview && Eye.State != EJXAstralOculusState::Ready) continue;
        const double Error = InputTime - Eye.Cue.Time;
        if (Eye.Hands)
        {
            if ((Eye.Hands & HandBit) || InputTime < Eye.FirstPunchTime ||
                InputTime > PunchDeadline(Eye) + FJXPunchTiming::Tolerance) continue;
        }
        else if (PunchTiming.Grade(Error) == EJXPunchGrade::Miss) continue;
        const double AimDistance = AimError(Eye,EyePosition,Ray);
        if (AimDistance > 1.) continue;
        const double Score = PLATFORM_ANDROID ?
            (Eye.Hands ? -2. : FMath::Abs(Error)) + AimDistance*.12 :
            AimDistance + (Eye.Hands ? -.30 : FMath::Abs(Error) * .75);
        if (Score < BestScore)
        {
            BestScore = Score;
            Best = Index;
        }
    }
    if (!Eyes.IsValidIndex(Best)) return EJXAstralOculusPunch::Ignored;
    FOculus& Eye = Eyes[Best];
    OutHitCenter = Eye.LastPosition;
    const bool bPerfect = PunchTiming.Grade(InputTime - Eye.Cue.Time) == EJXPunchGrade::Perfect;
    if (Eye.Cue.bDouble && !Eye.Hands)
    {
        Eye.Hands = HandBit;
        Eye.FirstPunchTime = InputTime;
        Eye.bPerfectFirst = bPerfect;
        UE_LOG(LogTemp, Display, TEXT("JX_OCULUS first_hand id=%d song=%.4f hand=%d"), Best, InputTime, Hand);
        return bPerfect ? EJXAstralOculusPunch::ArmedPerfect : EJXAstralOculusPunch::Armed;
    }
    Eye.Hands |= HandBit;
    Eye.State = EJXAstralOculusState::Dissolve;
    Eye.StateTime = FMath::Max(VisualTime,Eye.Cue.Time);
    if (VisualTime >= Eye.Cue.Time) Eye.LaunchOrigin = Eye.LastPosition;
    UE_LOG(LogTemp, Display, TEXT("JX_OCULUS hit id=%d song=%.4f target=%.4f double=%d hands=%d"),
        Best, InputTime, Eye.Cue.Time, Eye.Cue.bDouble, Eye.Hands);
    return (Eye.Cue.bDouble ? Eye.bPerfectFirst : bPerfect) ? EJXAstralOculusPunch::Perfect : EJXAstralOculusPunch::Hit;
}

bool AJXAstralOculusSwarm::GetPrompt(double Time, FJXAstralOculusPrompt& Out, const FVector& ViewEye,
    const FVector& ViewDirection, TArray<FJXAstralOculusPrompt>* Following) const
{
    if (Following) Following->Reset();
    if (Time < CombatStartsAt && (Eyes.IsEmpty() || Time < Eyes[0].PreviewTime)) return false;
    const FOculus* Best = nullptr;
    double Priority = TNumericLimits<double>::Max();
    const FVector Ray = ViewDirection.GetSafeNormal();
    const auto IsVisible = [&](const FOculus& Eye)
    {
        return Eye.bTargetLatched && Time >= Eye.PreviewTime && Eye.LastScale > .012f &&
            Eye.State != EJXAstralOculusState::Done &&
            (Eye.State != EJXAstralOculusState::Dissolve || Time < Eye.Cue.Time);
    };
    const auto CanStrike = [&](const FOculus& Eye)
    {
        if (Time < CombatStartsAt) return false;
        const bool bAction = Eye.State == EJXAstralOculusState::Ready || Eye.State == EJXAstralOculusState::Preview;
        const bool bWithinReach = Ray.IsNearlyZero() ||
            FVector::DistSquared(ViewEye,Eye.LastPosition) <= FMath::Square(MaxPunchDepth);
        const bool bWithinTiming = Eye.Hands ? Time <= PunchDeadline(Eye) + FJXPunchTiming::Tolerance :
            PunchTiming.Grade(Time - Eye.Cue.Time) != EJXPunchGrade::Miss;
        return bAction && bWithinReach && bWithinTiming;
    };
    for (const FOculus& Eye : Eyes)
    {
        if (!IsVisible(Eye)) continue;
        double Rank;
        const double Error = Time - Eye.Cue.Time;
        switch (Eye.State)
        {
        case EJXAstralOculusState::Formation: Rank = 2.35 - Error; break;
        case EJXAstralOculusState::Ready:
        case EJXAstralOculusState::Preview:
            Rank = 2. + FMath::Max(0., -Error);
            if (CanStrike(Eye))
            {
                const double Aim = Ray.IsNearlyZero() ? 0. : AimError(Eye,ViewEye,Ray);
                Rank = FMath::Abs(Error) + (Eye.Hands ? -.60 : .0) + FMath::Min(Aim,2.) * .58;
                if (Ray.IsNearlyZero() && Eye.State == EJXAstralOculusState::Preview) Rank += .72;
            }
            break;
        case EJXAstralOculusState::Windup:
        case EJXAstralOculusState::Lunge: Rank = 5.; break;
        case EJXAstralOculusState::Dissolve: Rank = 9.; break;
        default: continue;
        }
        if (Rank >= Priority) continue;
        Priority = Rank;
        Best = &Eye;
    }
    if (!Best) return false;
    const auto MakePrompt = [&](const FOculus& Eye)
    {
        const bool bCanStrike = CanStrike(Eye);
        const double CountdownLength = FMath::Max(Eye.Cue.Time - Eye.CountdownTime, .001);
        const float CountdownRemaining = float(FMath::Clamp((Eye.Cue.Time - Time) / CountdownLength,0.,1.));
        return FJXAstralOculusPrompt {
            Eye.LastPosition, Eye.Target, Eye.Radius * Eye.LastScale / CombatScale, Eye.Radius,
            Eye.Cue.Time, Eye.PreviewTime, Eye.LaunchTime, Eye.CountdownTime, PunchDeadline(Eye), CountdownRemaining,
            Time < Eye.Cue.Time && !bCanStrike, bCanStrike, Eye.Cue.bDouble, Eye.Hands, Eye.State
        };
    };
    Out = MakePrompt(*Best);
    if (Following)
    {
        bool bHasWaitingEye = Best->State == EJXAstralOculusState::Formation;
        for (const FOculus& Eye : Eyes)
        {
            if (&Eye == Best || !IsVisible(Eye)) continue;
            if (Eye.State == EJXAstralOculusState::Formation)
            {
                if (bHasWaitingEye) continue;
                bHasWaitingEye = true;
            }
            Following->Add(MakePrompt(Eye));
        }
    }
    return true;
}
