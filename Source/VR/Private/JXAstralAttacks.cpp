#include "JXWallConcert.h"
#include "B1DualGunActor.h"
#include "JXFractureRoom.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

namespace
{
constexpr double SmallBoltVisualScale = 1.06;
constexpr double BigBoltVisualScale = 2.04;
constexpr int32 BoltMotionDataIndex = 6;
constexpr float ChargeEndAge = 3.12f;
constexpr float FlightEndAge = 5.55f;
constexpr double EyeArcScale = 1.42;
constexpr double MuzzleChargeScale = 2.35;

UNiagaraComponent* StartEyeFX(AActor& Owner, UNiagaraSystem* System, USceneComponent* Parent,
    const FTransform& Transform, float StartAge)
{
    if (!System) return nullptr;
    auto* FX = NewObject<UNiagaraComponent>(&Owner,NAME_None,RF_Transient);
    FX->SetAutoActivate(false);
    FX->SetAsset(System);
    FX->SetForceSolo(true);
    FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
    FX->SetSeekDelta(1.f/30.f);
    FX->SetCanRenderWhileSeeking(true);
    if (Parent) FX->SetupAttachment(Parent);
    FX->SetRelativeTransform(Transform);
    Owner.AddInstanceComponent(FX);
    FX->RegisterComponent();
    FX->Activate(true);
    if (StartAge > 0.f)
    {
        // Evaluate the zero-time and later stateless bursts before the first visible flight frame.
        FX->AdvanceSimulation(32,StartAge/32.f);
    }
    FX->SetDesiredAge(StartAge);
    return FX;
}

const FB1PerformanceAction* AstralShotAction(const AB1DualGunActor* Boss, bool bBig, int32 Pattern)
{
    if (!Boss || !Boss->PerformanceSet) return nullptr;
    static const FName Small[] = { TEXT("Small_TwoGun_attack01"), TEXT("Small_TwoGun_attack02"),
        TEXT("Small_TwoGun_attack01"), TEXT("Small_Gun_attack06") };
    static const FName Big[] = { TEXT("Big_Gun_attack03"), TEXT("Big_Gun_attack03_3") };
    const FName Name = bBig ? Big[Pattern % UE_ARRAY_COUNT(Big)] : Small[Pattern % UE_ARRAY_COUNT(Small)];
    const FB1PerformanceAction* Action = Boss->PerformanceSet->Actions.FindByPredicate(
        [Name](const FB1PerformanceAction& Entry) { return Entry.ActionName == Name; });
    if (!Action || !Action->Phrase.BodyClip || Action->Phrase.Cues.Num() != 1) return nullptr;
    const FB1GunCue& Shot = Action->Phrase.Cues[0];
    return Shot.Hand != EB1GunHand::Both && Shot.ShotSeconds > 0.f &&
        Shot.Motion == (bBig ? EB1GunMotion::Big : EB1GunMotion::Small) ? Action : nullptr;
}
}

bool AJXWallConcert::SpawnAstralBoltVisual(FBreachVolley& Volley)
{
    if (!AstralBoltVisualClass) return false;
    const FQuat Facing = (Volley.Target - Volley.Origin).ToOrientationQuat();
    const double Scale = (Volley.bAstralBig || IsEmpoweredGuard(Volley)) ? BigBoltVisualScale : SmallBoltVisualScale;
    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.ObjectFlags |= RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AActor* Visual = GetWorld()->SpawnActor<AActor>(
        AstralBoltVisualClass, FTransform(Facing, Volley.Origin, FVector(Scale)), Params);
    if (!Visual) return false;
    UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Visual->FindComponentByTag(UStaticMeshComponent::StaticClass(),TEXT("T1OpticalWake")));
    if (!Mesh) Mesh = Visual->FindComponentByClass<UStaticMeshComponent>();
    if (!Mesh || !Mesh->GetStaticMesh())
    {
        Visual->Destroy();
        return false;
    }

    Visual->SetActorEnableCollision(false);
    // PCM-driven steps can exceed the authored preview Blueprint's teleport
    // threshold. Set its motion input from the real sweep instead.
    Visual->SetActorTickEnabled(false);
    Mesh->SetCustomPrimitiveDataFloat(BoltMotionDataIndex, 1.f);
    Volley.AstralBoltVisual = Visual;
    Volley.AstralOpticalWake = Mesh;
    return true;
}

void AJXWallConcert::UpdateAstralBoltVisual(FBreachVolley& Volley, const FVector& Position, double VisibilityScale)
{
    AActor* Visual = Volley.AstralBoltVisual.Get();
    if (!Visual) return;
    if (Visual->GetActorLocation().Equals(Volley.Origin, .01) && !Position.Equals(Volley.Origin, .01))
    {
        if (UStaticMeshComponent* Mesh = Volley.AstralOpticalWake.Get())
            Mesh->SetCustomPrimitiveDataFloat(BoltMotionDataIndex, 2.f);
    }
    const double Scale = (Volley.bAstralBig || IsEmpoweredGuard(Volley)) ? BigBoltVisualScale : SmallBoltVisualScale;
    Visual->SetActorTransform(FTransform(Visual->GetActorQuat(), Position, FVector(Scale * VisibilityScale)),
        false, nullptr, ETeleportType::TeleportPhysics);
    Visual->SetActorHiddenInGame(VisibilityScale <= .001);
    if (Volley.bAstralBig || IsEmpoweredGuard(Volley))
    {
        const double Alpha = FMath::Clamp((Volley.LastSweep-Volley.Fire)/FMath::Max(.001,Volley.Arrival-Volley.Fire),0.,1.);
        const float Age = FMath::Lerp(ChargeEndAge,FlightEndAge,float(Alpha));
        if (!Volley.AstralFlightFX.IsValid())
            Volley.AstralFlightFX = StartEyeFX(*Visual,AstralFlightSystem,Visual->GetRootComponent(),
                FTransform(FQuat::Identity,FVector::ZeroVector,FVector(EyeArcScale)),ChargeEndAge);
        if (UNiagaraComponent* FX = Volley.AstralFlightFX.Get()) FX->SetDesiredAge(Age);
    }
}

const FB1PerformanceAction* AJXWallConcert::FindAstralShot(const FBreachVolley& V, bool bCharge) const
{
    const FNote& N = Notes[V.Cue];
    // A transfer after launch changes the ball in flight without changing the already released gun animation.
    const double* EmpoweredAt = AstralEmpowerTimes.Find(V.Cue);
    const bool bBig = bCharge || N.bHeavyOnly || (N.Attack && !V.bOpeningShot) || (EmpoweredAt && *EmpoweredAt <= V.Fire);
    int32 Pattern = 0;
    for (int32 I = 0; I < V.Cue; ++I)
        if (!Notes[I].Attack && !Notes[I].bHeavyOnly) ++Pattern;
    return AstralShotAction(GetAstralBoss(),bBig,Pattern);
}

void AJXWallConcert::ClearAstralMuzzleFX()
{
    for (int32 I=0; I<2; ++I)
    {
        if (UNiagaraComponent* FX=AstralMuzzleFX[I].Get()) FX->DestroyComponent();
        AstralMuzzleFX[I].Reset();
        AstralMuzzleCue[I]=INDEX_NONE;
    }
}

void AJXWallConcert::TickAstralMuzzleFX()
{
    const AB1DualGunActor* Performer=GetAstralBoss();
    if (bAudioDone || !Performer || Performer->IsHidden())
    {
        ClearAstralMuzzleFX();
        return;
    }
    const FBreachVolley* Next[2] = {};
    for (const FBreachVolley& V : BreachVolleys)
    {
        if (V.bStopped || V.bResolved || V.bGuardCounterCore || V.bInterrupted || V.bLaunched || V.bAstralReleased ||
            Playhead >= V.Fire || Playhead < V.Fire-ChargeEndAge || !Notes.IsValidIndex(V.Cue)) continue;
        const FNote& Note=Notes[V.Cue];
        if (!Note.bHeavyOnly && !(Note.Attack && !V.bOpeningShot) && !IsEmpoweredGuard(V)) continue;
        const FB1PerformanceAction* Action=FindAstralShot(V,IsHeavyTransferCue(V));
        if (!Action || Action->Phrase.Cues[0].Motion != EB1GunMotion::Big) continue;
        const int32 I=Action->Phrase.Cues[0].Hand == EB1GunHand::Left ? 0 : 1;
        if (!Next[I] || V.Fire < Next[I]->Fire) Next[I]=&V;
    }
    for (int32 I=0; I<2; ++I)
    {
        const FBreachVolley* V=Next[I];
        if (AstralMuzzleCue[I] != (V ? V->Cue : INDEX_NONE))
        {
            if (UNiagaraComponent* FX=AstralMuzzleFX[I].Get()) FX->DestroyComponent();
            AstralMuzzleFX[I].Reset();
            AstralMuzzleCue[I]=V ? V->Cue : INDEX_NONE;
            AstralMuzzleStart[I]=Playhead;
        }
        if (!V) continue;
        const FVector MuzzlePosition=AstralMuzzleLocation(I == 0 ? EB1GunHand::Left : EB1GunHand::Right);
        const FTransform Pose((V->Target-MuzzlePosition).ToOrientationQuat(),MuzzlePosition,FVector(MuzzleChargeScale));
        if (!AstralMuzzleFX[I].IsValid())
            AstralMuzzleFX[I]=StartEyeFX(*this,AstralChargeSystem,nullptr,Pose,0.f);
        if (UNiagaraComponent* FX=AstralMuzzleFX[I].Get())
        {
            FX->SetWorldTransform(Pose);
            // A counter may only become a heavy shot inside the normal wind-up. Fit the full
            // authored charge into the genuinely available interval without moving the beat.
            const double Fraction=(Playhead-AstralMuzzleStart[I])/FMath::Max(.001,V->Fire-AstralMuzzleStart[I]);
            FX->SetDesiredAge(ChargeEndAge*float(FMath::Clamp(Fraction,0.,1.)));
        }
    }
}

void AJXWallConcert::StopAstralAttackPose()
{
    if (AstralAttackCue != INDEX_NONE)
    {
        AB1DualGunActor* Performer = GetAstralBoss();
        if (Performer && Performer->GetActiveActionName() == AstralAttackName)
            Performer->CancelAttack();
    }
    AstralAttackCue = INDEX_NONE;
    AstralAttackName = NAME_None;
    bAstralChargingOnly = false;
    bAstralDispatching = false;
}

void AJXWallConcert::ReserveAstralAimWindow(const FBreachVolley& Volley)
{
    if (!IsAstralBossStage()) return;
    if (CanPreviewPunch(Volley))
    {
        const double Start = FMath::Max(Volley.Warning, FixedSinglePunchPreviewStart(Volley));
        AstralAimWindows.Add({Start, BreachAttackEnd(Volley)});
    }
    else if (!Volley.bOpeningShot && !Volley.bStopped && !Notes[Volley.Cue].Attack && !Notes[Volley.Cue].bHeavyOnly)
    {
        // A successful block may reveal a new target while a jump would still be in the air.
        // This provisional warning expires at the block beat, before its potential preview.
        // Only an earned counter registers an actual stationary interval.
        FBreachVolley Counter;
        if (BuildGuardCounter(Volley.Cue, Volley.Arrival, Counter))
            AstralAimWindows.Add({FixedSinglePunchPreviewStart(Counter), Volley.Arrival});
    }
}

double AJXWallConcert::AstralFreeTravelSeconds(double Now) const
{
    // The sweep removes a projectile after its actual contact, including a wall hit.
    for (const FOutgoingShot& Shot : OutgoingShots)
        if (Shot.bActive && Shot.bOnBeat && Shot.Cue != INDEX_NONE) return 0.;

    double Free = TNumericLimits<double>::Max();
    for (const FAstralAimWindow& Aim : AstralAimWindows)
    {
        if (Now > Aim.Expiry) continue;
        if (Now >= Aim.Start) return 0.;
        Free = FMath::Min(Free, Aim.Start - Now);
    }
    return Free;
}

double AJXWallConcert::AstralSecondsUntilNextRelease(double Now) const
{
    double Next = TNumericLimits<double>::Max();
    for (const FBreachVolley& V : BreachVolleys)
    {
        if (V.bGuardCounterCore || V.bLaunched || V.bAstralReleased || V.bResolved || V.bStopped || V.bInterrupted)
            continue;
        // Allow a floor cycle only when the boss will also be upright for its next visible wind-up.
        const bool bCharge = IsHeavyTransferCue(V);
        const double Lead = bCharge || IsEmpoweredGuard(V) ? 1.3 : .30;
        Next = FMath::Min(Next, bCharge ? FMath::Max(V.Warning, V.Fire - Lead) : V.Fire - Lead);
    }
    if (!bOpeningBreachShotScheduled && BreachOpeningCue != INDEX_NONE)
        Next = FMath::Min(Next, BreachOpeningBeat - 1.1);
    for (int32 I = BreachNextPlan; I < BreachPlanOrder.Num(); ++I)
    {
        const FNote& N = Notes[BreachPlanOrder[I]];
        if ((N.bHeavyOnly && !IsAstralApproachDefenseOnly()) || (N.Attack && N.Response <= N.Time)) continue;
        Next = FMath::Min(Next, BreachWarningStart(N));
    }
    return FMath::Max(0., Next - Now);
}

void AJXWallConcert::OnAstralGunRelease(EB1GunHand Hand, EB1GunMotion Motion, float ShotSeconds)
{
    if (!bAstralDispatching || bAstralChargingOnly || Hand == EB1GunHand::Both || !Room ||
        !FMath::IsNearlyEqual(ShotSeconds, AstralReleasePhase)) return;
    FBreachVolley* V = BreachVolleys.FindByPredicate([this](const FBreachVolley& Entry)
        { return Entry.Cue == AstralAttackCue && !Entry.bGuardCounterCore; });
    if (!V || V->bAstralReleased || V->bLaunched || V->bStopped || V->bInterrupted || V->bResolved) return;

    const FVector PlannedOrigin = V->Origin;
    PositionAstralBoss(V->Fire);
    V->Origin = V->Previous = AstralMuzzleLocation(Hand);
    V->LastSweep = V->Fire;
    PositionAstralBoss(Playhead);
    if (!V->bOpeningShot)
    {
        if (!Room->TraceWallSegment(V->Origin, V->Target, V->Face, V->Crossing)) V->Crossing = V->Origin;
        int32 Wall;
        float Fraction;
        FVector Contact;
        const float Radius = float(BreachBallRadius(*V));
        if (V->bGuardAimLocked && Room->SweepStructure(V->Origin,V->Target,Radius,Wall,Contact,Fraction))
        {
            V->LockedWallFace = Wall;
            V->LockedWallTime = FMath::Lerp(V->Fire, V->Arrival, double(Fraction));
        }
        else if (V->bGuardAimLocked && V->LockedWallFace != INDEX_NONE)
        {
            // If the original wall still stands, a different muzzle can see around it. Only introduce
            // that threat while there is still a full defence prompt. An already destroyed target
            // or an overdue change spends the shot at its intended wall, as in the existing battle.
            const bool bPlannedWallIntact = Room->SweepStructure(PlannedOrigin,V->Target,Radius,Wall,Contact,Fraction)
                && Wall == V->LockedWallFace;
            const bool bCanWarn = FMath::Max(Playhead, FrameSongTime) <= GuardPerfectCueTime(V->Arrival)-MinimumBluePreviewSeconds;
            if (bPlannedWallIntact && bCanWarn)
            {
                V->LockedWallFace = INDEX_NONE;
                V->LockedWallTime = -1.;
            }
            else if (V->Face != INDEX_NONE)
            {
                const double T = FMath::Clamp(FVector::Dist(V->Origin,V->Crossing) /
                    FMath::Max(1.,FVector::Dist(V->Origin,V->Target)),0.,1.);
                V->LockedWallTime = FMath::Lerp(V->Fire,V->Arrival,T);
            }
        }
    }
    V->bAstralBig = Motion == EB1GunMotion::Big;
    V->bAstralReleased = true;
    UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL release run=%u cue=%s action=%s hand=%s motion=%s clip=%.6f fire=%.6f arrival=%.6f muzzle=%s"),
        PlaybackRun,*Notes[V->Cue].Id.ToString(),*AstralAttackName.ToString(),*UEnum::GetValueAsString(Hand),
        *UEnum::GetValueAsString(Motion),ShotSeconds,V->Fire,V->Arrival,*V->Origin.ToString());
}

void AJXWallConcert::TickAstralAttackClock()
{
    AB1DualGunActor* Performer = GetAstralBoss();
    TArray<int32,TInlineAllocator<8>> Due;
    FBreachVolley* Next = nullptr;
    FBreachVolley* Charge = nullptr;
    for (int32 I = 0; I < BreachVolleys.Num(); ++I)
    {
        FBreachVolley& V = BreachVolleys[I];
        if (V.bGuardCounterCore || V.bLaunched || V.bAstralReleased || V.bResolved || V.bStopped || V.bInterrupted)
            continue;
        if (IsHeavyTransferCue(V))
        {
            if (Playhead < V.Fire && Playhead >= V.Fire - 1.3 && (!Charge || V.Fire < Charge->Fire))
                Charge = &V;
        }
        else if (Playhead >= V.Fire) Due.Add(I);
        else if (Playhead >= V.Fire - 1.31 && (!Next || V.Fire < Next->Fire)) Next = &V;
    }
    Due.Sort([&](int32 A, int32 B)
    {
        const FBreachVolley& L = BreachVolleys[A];
        const FBreachVolley& R = BreachVolleys[B];
        return L.Fire == R.Fire ? L.Cue < R.Cue : L.Fire < R.Fire;
    });
    const auto Drive = [&](FBreachVolley& V, const FB1PerformanceAction* Action, bool bCharge, bool bDue)
    {
        if (!Action) return false;
        const float Phase = Action->Phrase.Cues[0].ShotSeconds;
        const double Start = V.Fire - Phase;
        if (!bDue && Playhead < Start) return false;
        // Give a reaction its available time; a near release can blend directly out of the hit.
        if (!bDue && Performer->GetBossState() == EB1BossState::Hit && V.Fire - Playhead > .17) return false;
        if (AstralAttackCue != V.Cue || bAstralChargingOnly != bCharge ||
            AstralAttackName != Action->ActionName || Performer->GetActiveActionName() != Action->ActionName)
        {
            Performer->OnWeaponReleased.AddUniqueDynamic(this, &AJXWallConcert::OnAstralGunRelease);
            if (!Performer->PlayPerformanceAction(Action->ActionName,true)) return false;
            AstralAttackCue = V.Cue;
            AstralAttackName = Action->ActionName;
            AstralReleaseBeat = V.Fire;
            AstralReleasePhase = Phase;
            bAstralChargingOnly = bCharge;
        }
        // Advance exactly to the authored recoil sample first. A rounded-up pre-fire float may not consume the event.
        const float T = bDue ? Phase : FMath::Clamp(float(Playhead - Start), 0.f, FMath::Max(0.f, Phase - .0001f));
        TGuardValue<bool> ReleaseScope(bAstralDispatching, bDue);
        Performer->SetAttackTime(T);
        return true;
    };
    for (int32 I : Due)
    {
        FBreachVolley& V = BreachVolleys[I];
        Drive(V, FindAstralShot(V,false), false, true);
        if (!V.bAstralReleased)
        {
            V.bStopped = true;
            UE_LOG(LogTemp,Warning,TEXT("JX_ASTRAL releaseSkipped run=%u cue=%s fire=%.6f performer=%s state=%d"),
                PlaybackRun,*Notes[V.Cue].Id.ToString(),V.Fire,*GetNameSafe(Performer),
                Performer ? int32(Performer->GetBossState()) : -1);
        }
    }
    if (Next && Drive(*Next,FindAstralShot(*Next,false),false,false)) return;
    if (Charge && Drive(*Charge,FindAstralShot(*Charge,true),true,false)) return;
    if (!Performer || AstralAttackCue == INDEX_NONE) return;
    if (bAstralChargingOnly || Performer->GetActiveActionName() != AstralAttackName)
    {
        StopAstralAttackPose();
        return;
    }
    // Hold a pre-fire clock below release if a note was canceled. Continue natural recoil after an actual shot.
    if (Playhead < AstralReleaseBeat)
    {
        StopAstralAttackPose();
        return;
    }
    Performer->SetAttackTime(AstralReleasePhase + float(Playhead - AstralReleaseBeat));
    if (!Performer->IsAttackPlaying()) StopAstralAttackPose();
}
