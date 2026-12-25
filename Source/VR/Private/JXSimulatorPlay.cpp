#include "JXWallConcert.h"

#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
#include "JXAstralOculusSwarm.h"
#include "JXGloveTracking.h"
#include "Components/StaticMeshComponent.h"
#include "HAL/IConsoleManager.h"

// Opt-in device regression driver. Use the same inputs, contact simulation,
// playback clock and scoring as a human. The driver never writes user progress.
static TAutoConsoleVariable<int32> CJXSimHands(TEXT("jx.SimHands"),0,
    TEXT("Development XR replay: 0 off, 1 play, 3 simulator aim/pair probe, 10-13 simulator cosmetic preview."));

void AJXWallConcert::TickSimHands()
{
    const int32 Mode=CJXSimHands.GetValueOnGameThread();
    if (State!=EState::Playing || Mode==0 || WristCapturesInput()) return;
    if (SimRun!=PlaybackRun || !bSimulatedRun)
    {
        SimRun=PlaybackRun;
        bSimulatedRun=true;
        SimLastStrike=-1.;
        SimNextReport=0.;
    }
    const bool bVirtualDevice=FJXGloveTracking::IsVirtualDevice();
    const int32 PreviewIndex=(bVirtualDevice && Mode>=10 && Mode<=13)?Mode-10:INDEX_NONE;
    if(PreviewIndex!=SimVisualGlove)
    {
        SimVisualGlove=PreviewIndex;
        RefreshWristGloves();
        UE_LOG(LogTemp,Display,TEXT("JX_XR_COMBAT preview=%d"),SimVisualGlove);
    }
    const bool BossOpen=IsBreachBossCombatOpen();
    if (Playhead>=SimNextReport)
    {
        UE_LOG(LogTemp,Display,TEXT("JX_FULL song=%d t=%.3f bossOpen=%d hp=%d blocks=%d punches=%d score=%d"),
            Song,Playhead,BossOpen,PlayerHP,Blocks,Attacks,Score);
        SimNextReport=Playhead+5.;
    }
    FVector Eye,Look;
    const FVector Reach=ViewGuard(Eye,Look);
    FJXAstralOculusPrompt P;
    TArray<FJXAstralOculusPrompt> Following;
    const auto* Swarm=AstralOculus.Get();
    const bool HasMob=!BossOpen && ((Swarm && Swarm->GetPrompt(Playhead,P,Eye,Look,&Following)) ||
        (IsPulseGroveStage() && GetPulseChairPrompt(P,Following)));
    const bool MobPunch=HasMob && P.bCanStrike && FMath::Abs(P.CueTime-Playhead)<.075 && Playhead>=P.CueTime-.026;
    const int32 Target=BreachCoreCue;
    const FNote* Attack=BossOpen && Notes.IsValidIndex(Target) && ChargeCore && ChargeCore->IsVisible()? &Notes[Target]:nullptr;
    double Beat=Attack ? Attack->Time : -1.;
    if (Attack)
        for (const auto& V:BreachVolleys)
            if (V.Cue==Target && V.bGuardCounterCore && !V.bResolved && !V.bInterrupted) Beat=FixedSinglePunchTime(V);
    const bool BossPunch=Attack && Playhead>=Beat-.034 && Playhead<=Beat+.09;
    const bool Raise=!MobPunch && !BossPunch && BreachVolleys.ContainsByPredicate([this](const FBreachVolley& V)
    {
        if (V.bOpeningShot || V.bStopped || V.bResolved || V.bInterrupted || V.bGuardCounterCore || !V.bLaunched) return false;
        return Playhead>=GuardPerfectCueTime(V.Arrival)-.036 && Playhead<=V.Arrival+.085;
    });
    if (Raise!=bGuardPoseRaised) SetGuardPose(Raise);
    // The simulator-only probe exercises the real input path. No time
    // offsets are passed to scoring, even on a frame that misses the deadline.
    const bool bProbe=bVirtualDevice && Mode==3;
    const bool bDelayedMob=bProbe && HasMob && P.bDouble && P.Hands==1 &&
        FMath::Abs(P.CueTime-SimLastStrike)<.001 && Playhead>=P.CueTime+.82 && Playhead<P.CueTime+.96;
    const bool bDelayedBoss=bProbe && Attack && Attack->HasHeavyProjectile() &&
        FMath::Abs(Beat-SimLastStrike)<.001 && Playhead>=Beat+.69 && Playhead<Beat+.80;
    const bool bSecond=bDelayedMob || bDelayedBoss;
    if (!MobPunch && !BossPunch && !bSecond) return;
    const bool bMob=MobPunch || bDelayedMob;
    const double Mark=bMob?P.CueTime:Beat;
    if (!bSecond && FMath::Abs(Mark-SimLastStrike)<.001) return;
    SimLastStrike=bSecond?-2.:Mark;
    const bool Pair=bMob?P.bDouble:Attack->HasHeavyProjectile();
    const int32 StartHand=Pair && !bSecond?0:1;
    for (int32 Hand=StartHand; Hand<(bProbe?StartHand+1:2); ++Hand)
    {
        const FVector Spawn=Reach+FVector::CrossProduct(FVector::UpVector,Look).GetSafeNormal()*(Hand?8.:-8.)-FVector::UpVector*7.;
        FVector Aim=bMob?P.Location-Eye:ChargeCore->GetComponentLocation()-Spawn;
        if(bProbe)
        {
            Aim=Aim.RotateAngleAxis(20.,FVector::UpVector);
            UE_LOG(LogTemp,Display,TEXT("JX_PROBE mob=%d beat=%.4f dt=%.3f hand=%d pair=%d yaw=20"),bMob,Mark,Playhead-Mark,Hand,Pair);
        }
        FireFromHandInDirection(Aim.GetSafeNormal(),Hand==0);
    }
}
#endif
