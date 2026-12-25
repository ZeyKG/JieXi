#include "JXWallConcert.h"
#include "WristUI/AttackGuide.h"
#include "JXWaterBolt.h"

#include "B1DualGunActor.h"
#include "JXAstralEyeSky.h"
#include "JXAstralGroundRoute.h"
#include "JXAstralJumpFX.h"
#include "JXAstralOculusSwarm.h"
#include "JXAstralSceneTransition.h"
#include "JXCityHandPhase.h"
#include "JXFractureRoom.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"

namespace
{
constexpr double MinimumRevealSeconds = 3.2;
constexpr double BossJumpSeconds = AB1DualGunActor::EntranceLandingSeconds;
constexpr double BossLandingPauseSeconds = AB1DualGunActor::EntranceRecoverSeconds;
constexpr double BossWindupSeconds = AB1DualGunActor::EntranceTakeoffSeconds;
constexpr int32 EntranceJumpVariant = 2;
constexpr double FirstBossCueLead = 2.85;
// The last eyes can overlap the sky fade. Do not move the scenery, jump or landing.
constexpr double EyeFadeOverlap = 1.;
constexpr double OpeningRunAndWarning = 8.;
}

bool AJXWallConcert::IsAstralPhaseRound() const
{
    return AstralEyeSky.IsValid() && AstralScene.IsValid() && AstralOculus.IsValid();
}

bool AJXWallConcert::IsAstralApproachDefenseOnly() const
{
    return IsAstralPhaseRound() && bAstralBossReady && AstralGroundRoute && !AstralGroundRoute->bArrived;
}

bool AJXWallConcert::AllowsAstralBossPunch(int32 Cue) const
{
    return !IsAstralPhaseRound() || (!IsAstralApproachDefenseOnly() && !AstralApproachSkippedPunches.Contains(Cue));
}

void AJXWallConcert::SetAstralChartTiming(const AJXAstralEyeSky& Sky,const AJXAstralOculusSwarm& Eyes)
{
    AstralTransitionTime = FMath::Max(0., double(Sky.FadeStartSeconds));
    const double FadeDuration = FMath::Max(0., double(Sky.FadeDurationSeconds));
    AstralBossJumpTime = AstralTransitionTime + FMath::Max(MinimumRevealSeconds, FadeDuration);
    AstralBossLandTime = AstralBossJumpTime + BossJumpSeconds;
    AstralBossApproachStartTime = AstralBossLandTime + BossLandingPauseSeconds;
    ChartWindow={Eyes.FirstAllowedEyeBeat(AstralFreeBreakSeconds),AstralTransitionTime+EyeFadeOverlap,
        AstralBossApproachStartTime+OpeningRunAndWarning};
}

bool AJXWallConcert::SetupAstralPhaseChart()
{
    check(AstralEyeSky.IsValid() && AstralOculus.IsValid());
    SetAstralChartTiming(*AstralEyeSky.Get(),*AstralOculus.Get());
    AstralEyeBeats.Reset();
    TGuardValue<bool> Partition(bPartitionAstralChart,true);
    if (!ReadFixedChart()) return false;
    if (ManualBeats.IsEmpty())
    {
        // The DataTable seed remains playable when the optional user recording is absent.
        for (const FNote& Note : Notes)
            if (Note.Attack && !Note.bHeavyOnly && ChartWindow.IsMob(Note.Time))
                AstralEyeBeats.Add({Note.Time, Note.Response > Note.Time});
        Notes.RemoveAll([this](const FNote& Note){ return Note.Time < ChartWindow.BossStart; });
    }
    ResetBreach();
    UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_PHASE setup transition=%.3f jump=%.3f land=%.3f approach=%.3f eyes=%d bossNotes=%d"),
        AstralTransitionTime, AstralBossJumpTime, AstralBossLandTime, AstralBossApproachStartTime, AstralEyeBeats.Num(), Notes.Num());
    return true;
}

void AJXWallConcert::ResetAstralPhase(bool bRestoreScene)
{
    if (AJXAstralOculusSwarm* Eyes = AstralOculus.Get()) Eyes->Reset();
    if (AJXAstralSceneTransition* Scene = AstralScene.Get())
    {
        Scene->JumpFX->Stop();
        if (bRestoreScene) Scene->Reset();
        else Scene->Prepare();
    }
    RestoreAstralEntranceMaterials();
    if (IsAstralPhaseRound())
        if (AB1DualGunActor* Performer = GetAstralBoss())
        {
            Performer->EndTraversalJump();
            Performer->SetActorHiddenInGame(true);
        }
    AstralEyeBeats.Reset();
    AstralApproachSkippedPunches.Reset();
    AstralDeferredPunches.Reset();
    bAstralPlayerOpened = bAstralBossReady = bAstralBossJumping = bAstralBossLanded = bAstralSceneComplete = false;
    bAstralTransitionStarted = false;
    AstralBossRevealAlpha = 0.;
    AstralEntrancePoseTime = -1.;
    bAstralSpaceHeld = false;
    AstralGuardTapEnd = -1.;
}

void AJXWallConcert::UpdateAstralJumpFX(double Seconds)
{
    if (!IsAstralPhaseRound()) return;
    const double LiftTime = AstralBossJumpTime + BossWindupSeconds;
    const double SinceLift = Seconds - LiftTime;
    const double SinceContact = Seconds - AstralBossLandTime;
    UJXAstralJumpFX& FX = *AstralScene->JumpFX;
    const AB1DualGunActor* Performer = GetAstralBoss();
    if (SinceLift <= -FX.ChargeSeconds || SinceContact >= FX.AfterglowSeconds || !Performer || Performer->IsHidden())
    {
        FX.Stop();
        return;
    }

    FTransform Platform;
    const FVector Departure = AstralScene->TryGetBossRevealPlatformTransform(Platform)
        ? Platform.GetLocation() : AstralBossTakeoffTransform.GetLocation();
    const FJXAstralGroundSurface* Dais = AstralGroundRoute ? AstralGroundRoute->Geometry.Surfaces.FindByPredicate(
        [](const FJXAstralGroundSurface& S) { return S.Kind == EJXAstralSurfaceKind::Dais; }) : nullptr;
    const APlayerController* Player = GetWorld()->GetFirstPlayerController();
    if (!Player) { FX.Stop(); return; }
    FVector Eye;
    FRotator View;
    Player->GetPlayerViewPoint(Eye, View);
    FX.Sample(*Performer->Body, Departure, AstralBossLandedTransform.GetLocation(), Dais, Eye, SinceLift, SinceContact);
}

void AJXWallConcert::SetAstralPhaseTime(double Seconds)
{
    if (!IsAstralPhaseRound() || Seconds < AstralTransitionTime) return;
    if (!bAstralTransitionStarted)
    {
        bAstralTransitionStarted = true;
        UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_PHASE sceneStart song=%.3f"),Seconds);
    }
    AJXAstralSceneTransition& Scene = *AstralScene.Get();
    const double FadeDuration = FMath::Max(0., double(AstralEyeSky->FadeDurationSeconds));
    const double PhaseElapsed = Seconds - AstralTransitionTime;
    if (!bAstralBossReady)
    {
        Scene.Update(PhaseElapsed, FadeDuration, AstralBossLandTime - Seconds);
        if (Seconds >= AstralBossLandTime)
            Scene.UpdateBossLandingEffects(Seconds - AstralBossLandTime, BossLandingPauseSeconds);
    }
    Scene.UpdateOngoingEffects(PhaseElapsed, Seconds - AstralBossApproachStartTime);
    if (bAstralBossReady) return;
    bAstralSceneComplete = Seconds >= AstralTransitionTime + FadeDuration;

    AB1DualGunActor* Performer = GetAstralBoss();
    if (!Performer) return;
    const double JumpAge = Seconds - AstralBossJumpTime;
    const bool bEntrance = Performer->SampleAstralEntrance(float(JumpAge + AB1DualGunActor::EntranceLeadSeconds));
    if (!bAstralBossJumping)
    {
        FTransform PlatformTop;
        const bool bPlatformVisible = Scene.TryGetBossRevealPlatformTransform(PlatformTop);
        if (!bPlatformVisible && Seconds < AstralBossJumpTime) return;
        AstralBossTakeoffTransform = AstralBossLandedTransform;
        if (bPlatformVisible)
        {
            const FVector Travel = AstralBossLandedTransform.GetLocation() - PlatformTop.GetLocation();
            AstralBossTakeoffTransform.SetLocation(PlatformTop.GetLocation());
            AstralBossTakeoffTransform.SetRotation(FRotator(0., Travel.Rotation().Yaw - 90., 0.).Quaternion());
            if (bEntrance)
            {
                // The skinned boot rests 0.90 local cm below B1's saved pivot.
                // Do not cancel the authored levitation by tracking the moving foot.
                AstralBossTakeoffTransform.AddToTranslation(FVector(0.,0.,FMath::Abs(AstralBossTakeoffTransform.GetScale3D().Z)));
            }
            else
            {
                Performer->SetActorTransform(AstralBossTakeoffTransform);
                Performer->RefreshPatrolPose();
                const FVector Sole = Performer->GetPatrolSupportWorld(FVector::UpVector);
                AstralBossTakeoffTransform.AddToTranslation(FVector(0., 0., PlatformTop.GetLocation().Z - Sole.Z));
            }
        }
        Performer->SetActorTransform(AstralBossTakeoffTransform);
        const double RevealStart = AstralTransitionTime + FMath::Min(.8, FadeDuration * .10);
        const bool bFirstReveal = AstralBossRevealAlpha <= .003;
        AstralBossRevealAlpha = FMath::SmoothStep(RevealStart, AstralBossJumpTime - .12, Seconds);
        SetAstralEntranceMaterials(float(AstralBossRevealAlpha));
        Performer->SetActorHiddenInGame(AstralBossRevealAlpha <= .003);
        if (bFirstReveal && AstralBossRevealAlpha > .003)
            UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_PHASE bossReveal song=%.3f root=%s platform=%d"),
                Seconds, *Performer->GetActorLocation().ToString(), bPlatformVisible);
        if (Seconds < AstralBossJumpTime) return;
        bAstralBossJumping = true;
        UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_PHASE bossJump song=%.3f from=%s to=%s entrance=%d lift=%.3f"), Seconds,
            *AstralBossTakeoffTransform.GetLocation().ToString(), *AstralBossLandedTransform.GetLocation().ToString(),
            bEntrance, AstralBossJumpTime+BossWindupSeconds);
    }

    if (!bAstralBossLanded && Seconds < AstralBossLandTime)
    {
        const double InAir = FMath::Clamp((JumpAge - BossWindupSeconds) / (BossJumpSeconds - BossWindupSeconds), 0., 1.);
        const FVector From = AstralBossTakeoffTransform.GetLocation();
        const FVector To = AstralBossLandedTransform.GetLocation();
        FVector Position = FMath::Lerp(From, To, InAir);
        const double Arc = FMath::Min(1550., .205 * FVector::Dist2D(From, To));
        Position.Z += 4. * InAir * (1. - InAir) * Arc;
        const FQuat Facing = FQuat::Slerp(AstralBossTakeoffTransform.GetRotation(), AstralBossLandedTransform.GetRotation(), InAir);
        Performer->SetActorLocationAndRotation(Position, Facing);
        if (!bEntrance)
        {
            const double Lift = AB1DualGunActor::TraversalTakeoffPhase(EntranceJumpVariant);
            const double Contact = AB1DualGunActor::TraversalLandingPhase(EntranceJumpVariant);
            const double Phase = InAir > 0. ? FMath::Lerp(Lift,Contact,InAir) : Lift*JumpAge/BossWindupSeconds;
            const float Delta = float(FMath::Max(0., Seconds - FMath::Max(AstralBossJumpTime, AstralEntrancePoseTime)));
            Performer->SampleTraversalJump(float(Phase), Delta, EntranceJumpVariant);
        }
        AstralEntrancePoseTime = Seconds;
        return;
    }

    if (!bAstralBossLanded)
    {
        bAstralBossLanded = true;
        Performer->SetActorTransform(AstralBossLandedTransform);
        if (!bEntrance)
            Performer->SampleTraversalJump(float(AB1DualGunActor::TraversalLandingPhase(EntranceJumpVariant)),
                float(FMath::Max(0., AstralBossLandTime - FMath::Max(AstralBossJumpTime, AstralEntrancePoseTime))), EntranceJumpVariant);
        UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_PHASE bossLanded song=%.3f root=%s"), Seconds, *Performer->GetActorLocation().ToString());
    }
    if (Seconds < AstralBossApproachStartTime) return;
    // The final drive pose is captured by the existing locomotion crossfade.
    Performer->EndTraversalJump();
    bAstralBossReady = true;
    StartAstralApproach(AstralBossApproachStartTime);
}

bool AJXWallConcert::OpenAstralFirstBreach(int32 Side, const FVector& Contact)
{
    if (!HasManualBreachOpening() || bAstralPlayerOpened) return false;
    const FIntPoint Pieces = Room->OpenAstralBreach(Side, Contact, BreachPatrolSeed,true);
    if (Pieces.X + Pieces.Y <= 0) return false;
    bAstralPlayerOpened = true;
    const FJXPunchTiming Timing = GetPunchTiming();
    if (AstralOculus.IsValid() && AstralEyeBeats.ContainsByPredicate([this, &Timing](const FAstralEyeBeat& Beat)
        { return Playhead <= Beat.Time + Timing.Late + FJXPunchTiming::Tolerance; }))
    {
        TArray<FJXAstralOculusCue> Cues;
        Cues.Reserve(AstralEyeBeats.Num());
        for (const FAstralEyeBeat& Beat : AstralEyeBeats)
            Cues.Add({Beat.Time, Beat.bDouble});
        FVector Eye, Look;
        ViewGuard(Eye,Look);
        if (AJXCityHandPhase* Phase = CityHandPhase.Get())
            AstralOculus->StartCityRound(Cues,Phase->HandMesh,Phase->GetFormationCenter(),Eye,
                RoomFrame.GetUnitAxis(EAxis::X),Playhead,AstralTransitionTime,BreachPatrolSeed,Phase->FreeBreakUntil,
                Phase->FirstHandBeat,Phase->GetHandPlacements(),Phase->HandMaterials,Timing);
        else
            AstralOculus->StartRound(Cues,Eye,AstralEyeSky->GetActorForwardVector(),
                Playhead,ChartWindow.MobEnd,BreachPatrolSeed,AstralFreeBreakSeconds,Timing);
    }
    else if (bAstralBossReady)
    {
        // A plain punch can still use the remainder of its window. Incoming
        // projectiles keep their full wind-up so the warning stays readable.
        const double EarliestCue = Playhead + FirstBossCueLead;
        BreachPlanOrder.RemoveAll([this,EarliestCue,&Timing](int32 Cue)
        {
            const FNote& Note=Notes[Cue];
            if (Note.Attack && !Note.bHeavyOnly && Note.Response <= Note.Time)
                return Playhead > Note.Time + Timing.Late + FJXPunchTiming::Tolerance;
            return Note.Time < EarliestCue;
        });
    }
    UE_LOG(LogTemp,Display,TEXT("%s playerBreach song=%.3f side=%d wall=%d roof=%d"),
        CityHandPhase.IsValid()?TEXT("JX_CITY_PHASE"):TEXT("JX_ASTRAL_PHASE"),Playhead,Side,Pieces.X,Pieces.Y);
    return true;
}

void AJXWallConcert::AdvanceAstralEyes()
{
    const bool bCity = CityHandPhase.IsValid();
    if (!HasManualBreachOpening() || !AstralOculus.IsValid() || !bAstralPlayerOpened) return;
    FVector Eye, Look;
    ViewGuard(Eye,Look);
    const FJXAstralOculusUpdate Result = AstralOculus->Advance(Playhead,Eye);
    Misses += Result.Misses;
    if (Result.Misses > 0) BreakPerfectStreak();
    if (Result.Damage <= 0) return;
    BreachDamageTime = FPlatformTime::Seconds();
    ApplyRhythmDamage(Result.Damage, bCity ? FName(TEXT("CityHand")) : FName(TEXT("AstralEye")));
    Feedback = FString::Printf(TEXT("%s命中  /  生命 −%d"),bCity?TEXT("手怪"):TEXT("眼球"),Result.Damage);
    FeedbackTime = Playhead;
    UE_LOG(LogTemp,Display,TEXT("%s %sDamage song=%.3f damage=%d hp=%d"),
        bCity?TEXT("JX_CITY_PHASE"):TEXT("JX_ASTRAL_PHASE"),bCity?TEXT("hand"):TEXT("eye"),Playhead,Result.Damage,PlayerHP);
    if (PlayerHP <= 0)
    {
        AstralOculus->Reset();
        EnterFixedDefeat(Playhead);
    }
}

bool AJXWallConcert::TryAstralEyePunch(double InputTime, int32 Hand, const FVector& Eye, const FVector& Aim)
{
    const bool bCity = CityHandPhase.IsValid();
    if (!HasManualBreachOpening() || !AstralOculus.IsValid() || !bAstralPlayerOpened) return false;
    FVector HitCenter;
    const EJXAstralOculusPunch Result = AstralOculus->Punch(InputTime,Playhead,Hand,Eye,Aim,HitCenter);
    // A punch that does not match an eye still travels and can hit a wall.
    if (Result == EJXAstralOculusPunch::Ignored) return false;
    const bool bPerfect = Result == EJXAstralOculusPunch::Perfect || Result == EJXAstralOculusPunch::ArmedPerfect;
    const bool bFirstOfPair = Result == EJXAstralOculusPunch::Armed || Result == EJXAstralOculusPunch::ArmedPerfect;
    PlayPunchHitSound(bPerfect, InputTime);
    if(!WaterBoltClass) PlayCityFistEffect(Hand==0,GloveOrigin(Hand,Eye+Aim*45.),Aim);
    PlayPlayerSmallEnemyImpact(HitCenter,Aim,Hand,bFirstOfPair);
    if (bFirstOfPair)
    {
        Feedback=AttackGuide().FollowUp;
    }
    else
    {
        const int32 Grade = FMath::Max(0,bPerfect?PerfectBossScore:GoodBossScore);
        AddRhythmScore(Grade, bPerfect);
        ++Attacks;
        Feedback=FString::Printf(TEXT("%s  /  %s +%d"),bPerfect?TEXT("PERFECT"):TEXT("GOOD"),bCity?TEXT("手怪"):TEXT("眼球"),Grade);
    }
    FeedbackTime=Playhead;
    return true;
}
