#include "JXWallConcert.h"
#include "JXAstralGroundRoute.h"
#include "JXAstralDeathStorm.h"
#include "JXWallAudio.h"
#include "B1DualGunActor.h"
#include "B1TransitionInstance.h"
#include "Animation/AnimSequence.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

namespace
{
constexpr double FinaleCueTimes[] = {1.4, 2.8, 4.83};
constexpr double AstralFinaleFadeSeconds = 1.35;
constexpr double FinaleEffectSeconds = 7.50;
constexpr double FinaleAudioSeekThreshold = .05;
constexpr float FinaleSoundVolume = 1.5f;
constexpr double ImpactCoreHeightCm = 124.8;
constexpr double ImpactForwardOffsetCm = 22.5;
TAutoConsoleVariable<float> AstralImpactStrength(TEXT("jx.Astral.ImpactStrength"), 1.f,
    TEXT("Astral Boss punch reaction multiplier, 0 to 1.35. Does not alter scoring or the finale."));
}

void AJXWallConcert::SetAstralPaused(bool bPaused)
{
    if (AB1DualGunActor* Actor = GetAstralBoss())
    {
        Actor->SetActorTickEnabled(!bPaused);
        if (USkeletalMeshComponent* Eyes = Actor->GetAstralEyes()) Eyes->bPauseAnims = bPaused;
    }
    for (const TWeakObjectPtr<UAudioComponent>& Voice : AstralFinaleVoices)
        if (UAudioComponent* Component = Voice.Get()) Component->SetPaused(bPaused);
}

void AJXWallConcert::UpdateAstralFlinch(double Time)
{
    if (AstralFlinchStart < 0.) return;
    AB1DualGunActor* Actor = GetAstralBoss();
    UB1TransitionInstance* Anim = Actor && Actor->Body ? Cast<UB1TransitionInstance>(Actor->Body->GetAnimInstance()) : nullptr;
    if (!Anim || !Anim->SampleBodyImpact(Time)) AstralFlinchStart = -100.;
}

void AJXWallConcert::ResetAstralReaction()
{
    AstralRiseAt = -1.;
    UpdateAstralFlinch(TNumericLimits<double>::Max());
    ClearAstralDeathFX();
    AstralFinaleStart = AstralFinaleFadeAt = -1.;
    AstralFinaleEntryAge = 0.;
    AstralFinaleCue = 0;
    AstralFinalPhase = EAstralFinalPhase::None;
    bAstralBossHit = false;
    AstralFinishingHand = INDEX_NONE;
    SetAstralPaused(false);
    StopAstralAttackPose();
    if (AB1DualGunActor* Actor = GetAstralBoss())
    {
        Actor->EndTraversalJump();
        Actor->ResetBoss();
        // Complete any already-queued death/fall and get-up while the retry is loading.
        for (int32 Step=0; Step<2 && Actor->IsAttackPlaying(); ++Step)
            Actor->SetAttackTime(TNumericLimits<float>::Max());
    }
}

void AJXWallConcert::AstralHitReaction(int32 CueIndex, int32 Hand, double Time, bool bCoreContact, bool bBreak)
{
    AB1DualGunActor* Actor = GetAstralBoss();
    if (!Actor || State != EState::Playing || AstralFinalPhase != EAstralFinalPhase::None) return;
    bAstralBossHit = true;
    // The score and physical contact are already committed. Defer array cleanup
    // until TickOutgoing and any in-progress volley iteration have returned.
    if (!bBreak && IsLastScoredPunch(CueIndex) && !Notes[CueIndex].HasHeavyProjectile() &&
        bAstralPlayerOpened && PlayerHP > 0)
    {
        AstralFinishingHand = Hand;
        AstralFinalPhase = EAstralFinalPhase::Settling;
        UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL lastPunch cue=%s target=%.6f contact=%.6f score=%d"),
            *Notes[CueIndex].Id.ToString(),Notes[CueIndex].Time,Time,Score);
        return;
    }
    if (!Actor->PerformanceSet || !Actor->Body || bAudioDone) return;
    const EB1BossState Pose = Actor->GetBossState();
    if (Pose == EB1BossState::Falling || Pose == EB1BossState::Downed || Pose == EB1BossState::Rising ||
        Pose == EB1BossState::Dying || Pose == EB1BossState::Dead) return;
    const FBreachVolley* Volley = BreachVolleys.FindByPredicate([CueIndex](const FBreachVolley& V){ return V.Cue == CueIndex; });
    // Preserve the charged firing pose while only one half of the two-hand counter has landed.
    const bool bLiveCharge = !bBreak && Volley && !Volley->bInterrupted && IsHeavyCoreCharge(*Volley);
    if (bLiveCharge && Volley->CityCoreHands==3u) return; // AwardCityCombo handles this same physical hit.
    double Clearance = AstralSecondsUntilNextRelease(Time);
    // A knockdown on the penultimate punch must not hide the final target.
    if (!Notes.IsEmpty() && Notes.Last().Attack && Notes.Last().Time > Time)
        Clearance = FMath::Min(Clearance, Notes.Last().Time - Time - GetPunchTiming().Early);
    const bool bJumpPose=AstralGroundRoute && AstralGroundRoute->JumpPhase>=0.;
    const bool bOpeningRun=AstralGroundRoute && AstralGroundRoute->bBreached && !AstralGroundRoute->bArrived;
    const bool bProtectAction = bLiveCharge || bJumpPose || bOpeningRun || Clearance < .28;

    const UB1PerformanceSet* Set = Actor->PerformanceSet;
    const auto Length = [Set](FName Id)
    {
        const FB1PerformanceAction* Action = Set->Actions.FindByPredicate([Id](const FB1PerformanceAction& A){ return A.ActionName == Id; });
        return Action && Action->Phrase.BodyClip ? double(Action->Phrase.BodyClip->GetPlayLength()) : TNumericLimits<double>::Max();
    };
    const FName Fall(TEXT("Down_hit_bound_up"));
    const double FallTime = Length(Fall), RiseTime = Length(Set->RecoveryAction);
    // The scheduler already reserves the next attack's preparation. Shorten only the floor hold
    // when there is room for both complete clips but not the full authored pause between them.
    const double Hold = FMath::Min(double(Set->DownHoldSeconds),Clearance-FallTime-RiseTime-.12);
    const bool bFallWindow = !bProtectAction && Hold>=.18 && (bBreak || bCoreContact || Attacks % 3 == 0 || Hold>=Set->DownHoldSeconds);
    double FloorZ;
    const bool bFall = bFallWindow && AstralGroundRoute &&
        AstralGroundRoute->Geometry.SupportAt(AstralGroundRoute->Support,FVector2D(AstralGroundRoute->Point),
            FloorZ,75.*Actor->GetActorScale3D().GetAbsMax());
    if (!bFall && (!bBreak || bProtectAction))
    {
        // Use lateral displacement in the mesh frame. A posed shoulder may already have
        // turned toward the player, making it closest even for repeated central hits.
        // On a central contact the player's left hand faces the boss's right shoulder.
        const FVector Chest = Actor->Body->GetSocketLocation(TEXT("Spine2"));
        const FVector Point = ImpactFlash ? ImpactFlash->GetComponentLocation() : Chest;
        const double Lateral = -Actor->Body->GetComponentTransform().InverseTransformVector(Point - Chest).X;
        const double HandSide = Hand == 0 ? 1. : Hand == 1 ? -1. : -double(AstralFlinchSide);
        constexpr double CenterBandCm = .65;
        const double Side = FMath::Abs(Lateral) < CenterBandCm ? HandSide * .78 :
            FMath::Sign(Lateral) * FMath::Lerp(.78, 1., FMath::SmoothStep(CenterBandCm, 15., FMath::Abs(Lateral)));
        const bool bLeftSide = Side < 0.;
        if (UB1TransitionInstance* Anim = Cast<UB1TransitionInstance>(Actor->Body->GetAnimInstance()))
        {
            // Always leave the current gait, wind-up and release clock running. The first
            // half of a two-hand cue has a shorter reach to keep the second contact in view.
            const float Amplitude = bLiveCharge ? .52f : bJumpPose ? .62f : bOpeningRun ? .74f :
                Clearance < .20 ? .78f : bCoreContact ? 1.10f : 1.f;
            const float Strength = Amplitude * FMath::Clamp(AstralImpactStrength.GetValueOnGameThread(), 0.f, 1.35f);
            AstralFlinchStart = Time;
            AstralFlinchSide = bLeftSide ? -1 : 1;
            Anim->AddBodyImpact(Time, float(Side), Strength);
            UpdateAstralFlinch(FMath::Max(Time, Playhead));
            UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL reaction run=%u cue=%d upperBody=1 charge=%d hand=%d time=%.6f side=%.3f strength=%.3f"),
                PlaybackRun,CueIndex,bLiveCharge,Hand,Time,Side,Strength);
            return;
        }
        if (bProtectAction) return;
    }
    const FName Action = bFall ? Fall : FName(TEXT("Hit_hit_body_front_strong"));
    UpdateAstralFlinch(TNumericLimits<double>::Max());
    StopAstralAttackPose();
    if (Actor->PlayPerformanceAction(Action))
    {
        AstralRiseAt = bFall ? Time+FallTime+Hold : -1.;
        UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL reaction run=%u cue=%d action=%s gap=%.3f hold=%.3f time=%.6f"),
            PlaybackRun,CueIndex,*Action.ToString(),Clearance,bFall?Hold:0.,Time);
    }
}

void AJXWallConcert::UpdateAstralRecovery(double Time)
{
    if (AstralRiseAt<0. || Time<AstralRiseAt) return;
    AB1DualGunActor* Actor = GetAstralBoss();
    if (Actor && Actor->GetBossState()==EB1BossState::Falling) return;
    AstralRiseAt=-1.;
    if (Actor && Actor->GetBossState()==EB1BossState::Downed && Actor->PerformanceSet)
        Actor->PlayPerformanceAction(Actor->PerformanceSet->RecoveryAction);
}

void AJXWallConcert::StartAstralFinale(double Time)
{
    AB1DualGunActor* Actor = GetAstralBoss();
    if (!Actor) { FinishBattle(PlayerHP > 0); return; }
    if (AstralGroundRoute && AstralGroundRoute->JumpPhase>=0.)
    {
        UpdateAstralPatrol(Time);
        if (AstralGroundRoute->JumpPhase>=0.) return;
    }
    const EB1BossState Pose = Actor->GetBossState();
    if (Pose == EB1BossState::Falling || Pose == EB1BossState::Rising)
    {
        PositionAstralBoss(Time);
        return;
    }
    if (Pose == EB1BossState::Downed && Actor->PerformanceSet &&
        Actor->PlayPerformanceAction(Actor->PerformanceSet->RecoveryAction))
        return;
    AstralRiseAt = -1.;
    UpdateAstralFlinch(TNumericLimits<double>::Max());
    StopAstralAttackPose();
    Actor->SetBossMove(FVector2D::ZeroVector);
    Actor->SetMusicEnded(true);
    ClearBreachVolleys();
    BreachCoreCue = INDEX_NONE;
    ResetCityEffects();
    BreachShield->SetVisibility(false);
    BreachTrail->SetVisibility(false);
    ChargeCore->SetVisibility(false);
    InBall->SetVisibility(false);
    bGuard = bIncomingThreat = false;
    MouseEdges.Reset();
    ResetCityPose();
    AstralFinalPhase = EAstralFinalPhase::Dying;
    AstralFinaleStart = Time;
    // The last punch IS the first discharge. Only a song-end fallback uses
    // the original charge-up. All presentation layers share this effect age.
    AstralFinaleEntryAge = AstralFinishingHand == INDEX_NONE ? 0. : FinaleCueTimes[0];
    AstralFinaleFadeAt = -1.;
    AstralFinaleCue = 0;
    BossHP = 0;
    ClearOutgoingShots();
    ImpactFlash->SetVisibility(false);
    ContactFlash->SetVisibility(false);

    // B2_2's core is 124.8 cm above its ground arcs. B1 faces its local +Y,
    // so advance the burst horizontally while keeping the arcs at foot level.
    FVector LeftFoot, RightFoot;
    Actor->GetPatrolFootSupportsWorld(FVector::UpVector, LeftFoot, RightFoot);
    const FVector Chest = AstralChestLocation();
    const double ForwardOffset = ImpactForwardOffsetCm * Actor->GetActorScale3D().GetAbsMax();
    const FVector Front = Chest + Actor->GetActorRightVector().GetSafeNormal2D() * ForwardOffset;
    const FVector EffectOrigin(Front.X, Front.Y, FMath::Min(LeftFoot.Z, RightFoot.Z));
    const double Scale = FMath::Max(.1, (Chest.Z - EffectOrigin.Z) / ImpactCoreHeightCm);
    if (AstralDeathSystem)
    {
        UNiagaraComponent* FX = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, AstralDeathSystem,
            EffectOrigin, Actor->GetActorRotation(), FVector(Scale*1.24,Scale*1.24,Scale), false, false, ENCPoolMethod::None, false);
        if (FX)
        {
            FX->SetForceSolo(true);
            FX->SetAllowScalability(false);
            FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
            FX->SetSeekDelta(1.f / 60.f);
            FX->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
            FX->SetCanRenderWhileSeeking(true);
            FX->SetDesiredAge(float(AstralFinaleEntryAge));
            FX->Activate(true);
            AstralDeathFX = FX;
        }
    }
    AstralDeathStorm=GetWorld()->SpawnActor<AJXAstralDeathStorm>(FVector(Front.X,Front.Y,Chest.Z),FRotator::ZeroRotator);
    UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL finaleFX run=%u asset=%s origin=%s scale=%.3f active=%d"),
        PlaybackRun,*GetNameSafe(AstralDeathSystem),*EffectOrigin.ToString(),Scale,AstralDeathFX.IsValid());
    UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL finaleStart run=%u hand=%d time=%.6f score=%d fallback=%d"),
        PlaybackRun,AstralFinishingHand,Time,Score,AstralFinishingHand==INDEX_NONE);

    const double Age = AstralFinaleEntryAge + FMath::Max(0., Playhead + PostAudioVisualSeconds - AstralFinaleStart);
    if (UAudioComponent* Voice = PlayAstralFinaleSound(AstralFinaleChargeSound, float(Age)))
        UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL finaleChargeSound run=%u target=0.000 age=%.6f offset=%.6f volume=%.2f asset=%s active=%d"),
            PlaybackRun,Age,Age,FinaleSoundVolume,*AstralFinaleChargeSound->GetName(),Voice->IsPlaying());
}

UAudioComponent* AJXWallConcert::PlayAstralFinaleSound(USoundBase* Sound, float StartOffset)
{
    if (!Sound || StartOffset >= Sound->GetDuration()) return nullptr;
    UAudioComponent* Voice = UGameplayStatics::SpawnSound2D(this,Sound,FinaleSoundVolume,1.f,StartOffset);
    if (Voice) AstralFinaleVoices.Add(Voice);
    return Voice;
}

void AJXWallConcert::ClearAstralDeathFX()
{
    if (UNiagaraComponent* FX = AstralDeathFX.Get()) FX->DestroyComponent();
    AstralDeathFX.Reset();
    if (AJXAstralDeathStorm* Storm=AstralDeathStorm.Get()) Storm->Destroy();
    AstralDeathStorm.Reset();
    for (const TWeakObjectPtr<UAudioComponent>& Voice : AstralFinaleVoices)
        if (UAudioComponent* Component = Voice.Get()) Component->Stop();
    AstralFinaleVoices.Reset();
}

void AJXWallConcert::UpdateAstralFinale(double VisualTime)
{
    if (AstralFinalPhase == EAstralFinalPhase::Settling) StartAstralFinale(VisualTime);
    if (AstralFinalPhase != EAstralFinalPhase::Dying) return;
    AB1DualGunActor* Actor = GetAstralBoss();
    const double Age = AstralFinaleEntryAge + FMath::Max(0., VisualTime - AstralFinaleStart);
    if (Age >= FinaleEffectSeconds)
    {
        ClearAstralDeathFX();
    }
    else
    {
        if (AJXAstralDeathStorm* Storm = AstralDeathStorm.Get())
        {
            FVector Eye,Look;
            ViewGuard(Eye,Look);
            Storm->Advance(Age,Eye,RoomFrame.GetLocation().Z);
        }
        if (UNiagaraComponent* FX = AstralDeathFX.Get()) FX->SetDesiredAge(float(Age));
    }

    bool bBodyGone = !Actor;
    if (Actor)
    {
        while (AstralFinaleCue < UE_ARRAY_COUNT(FinaleCueTimes) && Age >= FinaleCueTimes[AstralFinaleCue])
        {
            const bool bLast = AstralFinaleCue == UE_ARRAY_COUNT(FinaleCueTimes) - 1;
            const FName Action = bLast ? TEXT("Dead_Dead4") : TEXT("Hit_hit_body_front_strong");
            // The music-end guard ordinarily rejects hit poses. These two cue-less clips
            // are the only exceptions; weapon releases remain suppressed during the finale.
            if (!bLast) Actor->SetMusicEnded(false);
            const bool bStarted = Actor->PlayPerformanceAction(Action,true);
            if (!bLast) Actor->SetMusicEnded(true);
            const double CueTime = FinaleCueTimes[AstralFinaleCue];
            const double Elapsed = Age - CueTime;
            if (Age < FinaleEffectSeconds && AstralFinaleImpactSounds.IsValidIndex(AstralFinaleCue))
            {
                USoundBase* Sound = AstralFinaleImpactSounds[AstralFinaleCue];
                if (Sound && Elapsed < Sound->GetDuration())
                {
                    // Keep the attack intact on the frame that renders the burst. After a hitch,
                    // seek to the same age as the visual effect to avoid a delayed attack.
                    const float Seek = Elapsed > FinaleAudioSeekThreshold ? float(Elapsed) : 0.f;
                    if (UAudioComponent* Voice=PlayAstralFinaleSound(Sound,Seek))
                    {
                        UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL finaleImpactSound run=%u cue=%d target=%.3f age=%.6f offset=%.6f volume=%.2f asset=%s active=%d"),
                            PlaybackRun,AstralFinaleCue+1,CueTime,Age,Seek,FinaleSoundVolume,*Sound->GetName(),Voice->IsPlaying());
                    }
                }
            }
            UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL finaleCue run=%u cue=%d target=%.3f age=%.6f action=%s started=%d"),
                PlaybackRun,AstralFinaleCue+1,CueTime,Age,*Action.ToString(),bStarted);
            ++AstralFinaleCue;
            if (bLast && !bStarted) AstralFinaleFadeAt = VisualTime;
        }
        if (AstralFinaleCue > 0 && Actor->IsAttackPlaying())
            Actor->SetAttackTime(float(Age - FinaleCueTimes[AstralFinaleCue - 1]));
        PositionAstralBoss(VisualTime);

        if (AstralFinaleFadeAt < 0. && Actor->GetBossState() == EB1BossState::Dead)
        {
            AstralFinaleFadeAt = VisualTime;
            UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL finaleFade run=%u age=%.6f"),PlaybackRun,Age);
        }
        if (AstralFinaleFadeAt >= 0.)
        {
            const double Fade = FMath::Clamp((VisualTime - AstralFinaleFadeAt) / AstralFinaleFadeSeconds, 0., 1.);
            if (!Actor->IsHidden())
            {
                if (Fade < 1.) SetAstralEntranceMaterials(float(1. - FMath::SmoothStep(0.,1.,Fade)));
                else
                {
                    Actor->SetActorHiddenInGame(true);
                    RestoreAstralEntranceMaterials();
                    UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL finaleHidden run=%u age=%.6f"),PlaybackRun,Age);
                }
            }
            bBodyGone = Fade >= 1.;
        }
    }
    if (!bBodyGone || Age < FinaleEffectSeconds || !bAudioDone || (Track && Playhead < Track->Seconds())) return;
    UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL deathComplete run=%u score=%d"),PlaybackRun,Score);
    FinishBattle(true);
}
