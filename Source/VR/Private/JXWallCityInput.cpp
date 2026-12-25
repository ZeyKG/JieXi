#include "JXWallConcert.h"
#include "WristUI/AttackGuide.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "IXRTrackingSystem.h"
#include "JXFractureRoom.h"

namespace
{
constexpr double DodgeMoveSeconds=.135;
constexpr double LeanCm=44.;
constexpr double CrouchCm=48.;
constexpr double MaximumPoseGap=.15;
constexpr double MinimumDodgeMovementCm=5.;
constexpr double NearPlayerTraceCm=28.;
constexpr double HeadRadiusCm=15.;
constexpr double TorsoRadiusCm=14.;
constexpr double PreciseDodgeLead=.30;
}

bool AJXWallConcert::IsCityPrototype() const
{
    return (Song==0 || Song==1) && IsBreachBattle();
}

bool AJXWallConcert::UsesSpaceGuard() const
{
    return IsCityPrototype() || IsPulseGroveStage();
}

bool AJXWallConcert::UsesBossDodgeInput() const
{
    return IsCityPrototype() || IsPulseGroveStage();
}

FVector2D AJXWallConcert::SampleCityPose(double SongStamp) const
{
    const double Blend=FMath::SmoothStep(0.,DodgeMoveSeconds,SongStamp-CityPoseChangedAt);
    return FMath::Lerp(CityPoseFrom,CityPoseTo,Blend);
}

FVector AJXWallConcert::CityDodgeOffsetAt(double SongStamp) const
{
    if(!UsesBossDodgeInput())return FVector::ZeroVector;
    const FVector2D Pose=SampleCityPose(SongStamp);
    double Lean=Pose.X;
    const APlayerController* Player=GetWorld()?GetWorld()->GetFirstPlayerController():nullptr;
    const APawn* Pawn=Player?Player->GetPawn():nullptr;
    if(Pawn && Room)
    {
        constexpr double HeadMarginCm=6.;
        const double LocalY=RoomFrame.InverseTransformPosition(Pawn->GetActorLocation()).Y;
        const double Limit=FMath::Max(0.,Room->HalfSizeCm.Y-HeadMarginCm);
        Lean=FMath::Clamp(Lean,FMath::Min(0.,-Limit-LocalY),FMath::Max(0.,Limit-LocalY));
    }
    return RoomFrame.GetUnitAxis(EAxis::Y)*Lean-FVector::UpVector*Pose.Y;
}

void AJXWallConcert::UpdateBossDodgeTracking()
{
    UWorld* World=GetWorld();
    IXRTrackingSystem* XR=GEngine?GEngine->XRSystem.Get():nullptr;
    FQuat Orientation;
    FVector Position;
    if (State!=EState::Playing || !UsesBossDodgeInput() || !World || !XR ||
        !XR->IsHeadTrackingAllowedForWorld(*World) || !XR->IsTracking(IXRTrackingSystem::HMDDeviceId) ||
        !XR->GetCurrentPose(IXRTrackingSystem::HMDDeviceId,Orientation,Position) || Position.ContainsNaN())
    {
        BossDodgePreviousTrackingAt=BossDodgeLatestTrackingAt=-1.;
        return;
    }

    const double Gap=FrameSongTime-BossDodgeLatestTrackingAt;
    // A tracking reset or a recenter cannot turn a volley already in flight into a dodge.
    if (BossDodgeLatestTrackingAt<0. || Gap<0. || Gap>MaximumPoseGap ||
        FVector::DistSquared(Position,BossDodgeLatestTracking)>FMath::Square(80.))
    {
        BossDodgePreviousTrackingAt=-1.;
        ++BossDodgeTrackingGeneration;
    }
    else if (Gap>0.)
    {
        BossDodgePreviousTracking=BossDodgeLatestTracking;
        BossDodgePreviousTrackingAt=BossDodgeLatestTrackingAt;
    }
    BossDodgeLatestTracking=Position;
    BossDodgeLatestTrackingAt=FrameSongTime;
}

bool AJXWallConcert::SampleBossDodgeTracking(double SongStamp,FVector& Position) const
{
    if (BossDodgeLatestTrackingAt<0. || FMath::Abs(SongStamp-BossDodgeLatestTrackingAt)>MaximumPoseGap) return false;
    Position=BossDodgeLatestTracking;
    if (BossDodgePreviousTrackingAt>=0.)
    {
        const double Gap=BossDodgeLatestTrackingAt-BossDodgePreviousTrackingAt;
        if (Gap>0.)
        {
            const double Blend=FMath::Clamp((SongStamp-BossDodgePreviousTrackingAt)/Gap,0.,1.);
            Position=FMath::Lerp(BossDodgePreviousTracking,BossDodgeLatestTracking,Blend);
        }
    }
    return true;
}

void AJXWallConcert::CaptureBossVolleyDodgePose(FBreachVolley& Volley) const
{
    if (!UsesBossDodgeInput() || Volley.bOpeningShot) return;
    Volley.bDodgePoseCaptured=true;
    Volley.DodgeLaunchAnchor=BreachBodyAnchor();
    Volley.bDodgeTracksHeadset=SampleBossDodgeTracking(Volley.Fire,Volley.DodgeLaunchTracking);
    Volley.DodgeTrackingGeneration=BossDodgeTrackingGeneration;
}

bool AJXWallConcert::HasBossVolleyDodged(const FBreachVolley& Volley,bool bHeldAtArrival)
{
    if (!UsesBossDodgeInput() || bHeldAtArrival || Volley.bOpeningShot || !Notes.IsValidIndex(Volley.Cue)) return false;

    const double Arrival=Volley.Arrival;
    const FVector Anchor=BreachBodyAnchor();
    const FVector LaunchAnchor=Volley.bDodgePoseCaptured?Volley.DodgeLaunchAnchor:Anchor;
    const FVector KeyboardDodge=CityDodgeOffsetAt(Arrival);
    FVector TrackedDodge=FVector::ZeroVector;
    if (Volley.bDodgeTracksHeadset)
    {
        const IXRTrackingSystem* XR=GEngine?GEngine->XRSystem.Get():nullptr;
        FVector Position;
        if (!XR || Volley.DodgeTrackingGeneration!=BossDodgeTrackingGeneration ||
            !SampleBossDodgeTracking(Arrival,Position)) return false;
        // Only apply headset motion relative to launch. The authored body plane already contains the standing pose.
        TrackedDodge=XR->GetTrackingToWorldTransform().TransformVectorNoScale(Position-Volley.DodgeLaunchTracking);
    }

    const FVector HeadDodge=Anchor-LaunchAnchor+KeyboardDodge+TrackedDodge;
    if (HeadDodge.SizeSquared()<FMath::Square(MinimumDodgeMovementCm)) return false;
    const FVector TorsoDodge=Anchor-LaunchAnchor+
        FVector(KeyboardDodge.X*.30,KeyboardDodge.Y*.30,KeyboardDodge.Z*.60)+
        FVector(TrackedDodge.X*.65,TrackedDodge.Y*.65,TrackedDodge.Z*.60);
    const FVector ApproachDirection=(Volley.Origin-Volley.Target).GetSafeNormal();
    if (ApproachDirection.IsNearlyZero()) return false;
    const bool bDesktopHeadPose=UsesBossDodgeInput() && Volley.bHeadTarget && !Volley.bDodgeTracksHeadset &&
        Anchor.Equals(LaunchAnchor,.001);
    const double ExtraApproach=bDesktopHeadPose?0.:FMath::Max(0.,FMath::Max(
        FVector::DotProduct(HeadDodge,ApproachDirection),FVector::DotProduct(TorsoDodge,ApproachDirection)));
    const FVector Approach=Volley.Target+ApproachDirection*FMath::Min(FVector::Dist(Volley.Origin,Volley.Target),
        NearPlayerTraceCm+ExtraApproach);
    const double Radius=BreachBallRadius(Volley);
    const auto HeadClearanceAt=[&](const FVector& Center)
    {
        return FMath::PointDistToSegment(Center,Approach,Volley.Target)-(HeadRadiusCm+Radius);
    };
    const auto TorsoClearanceAt=[&](const FVector& Center)
    {
        const FVector Top=Center-FVector::UpVector*(Volley.bHeadTarget?33.:26.);
        const FVector Bottom=Center-FVector::UpVector*68.;
        FVector NearestPath,NearestTorso;
        FMath::SegmentDistToSegmentSafe(Approach,Volley.Target,Top,Bottom,NearestPath,NearestTorso);
        return FVector::Dist(NearestPath,NearestTorso)-(TorsoRadiusCm+Radius);
    };
    const double CurrentHeadClearance=HeadClearanceAt(LaunchAnchor+HeadDodge);
    const double CurrentTorsoClearance=TorsoClearanceAt(LaunchAnchor+TorsoDodge);
    if (CurrentHeadClearance<=0. || CurrentTorsoClearance<=0. ||
        (HeadClearanceAt(LaunchAnchor)>0. && TorsoClearanceAt(LaunchAnchor)>0.)) return false;

    const double Age=Arrival-CityDodgeStartedAt;
    const double BeforeClearance=HeadClearanceAt(Anchor+CityDodgeStartOffset);
    const bool bPrecise=UsesBossDodgeInput() && Volley.bHeadTarget && !KeyboardDodge.IsNearlyZero() &&
        CityDodgeStartedAt>=0. && Age>=0. && Age<=PreciseDodgeLead && BeforeClearance<=0. &&
        !FMath::IsNearlyEqual(CityLastDodgeAwardedStart,CityDodgeStartedAt,.000001);
    UE_LOG(LogTemp,Display,TEXT("%s dodgeSweep run=%u cue=%s arrival=%.6f start=%.6f age=%.6f beforeClear=%.3f headClear=%.3f torsoClear=%.3f held=0 qualified=%d offset=%s"),
        IsPulseGroveStage()?TEXT("JX_PULSE"):TEXT("JX_CITY"),PlaybackRun,*Notes[Volley.Cue].Id.ToString(),Arrival,
        CityDodgeStartedAt,Age,BeforeClearance,CurrentHeadClearance,CurrentTorsoClearance,bPrecise,*HeadDodge.ToString());
    NoteGloveDodge(Volley.Cue);
    if (bPrecise)
    {
        CityLastDodgeAwardedStart=CityDodgeStartedAt;
        AwardCityDodge(Volley.Cue,Arrival,HeadDodge.GetSafeNormal());
    }
    return true;
}

void AJXWallConcert::SetCityDodgeInput(ECityDesktopInput Input,bool Down,double Stamp)
{
    if(Input<ECityDesktopInput::ShiftLeft || Input>ECityDesktopInput::LeanRight)return;
    const uint8 Bit=uint8(1u<<(uint8(Input)-uint8(ECityDesktopInput::ShiftLeft)));
    CityPoseKeys=Down?CityPoseKeys|Bit:CityPoseKeys&~Bit;
    const bool bCrouched=(CityPoseKeys&3u)!=0;
    const bool bLeft=(CityPoseKeys&4u)!=0;
    const bool bRight=(CityPoseKeys&8u)!=0;
    const FVector2D Target(LeanCm*(int32(bRight)-int32(bLeft)),bCrouched?CrouchCm:0.);
    if(Target.Equals(CityPoseTo))return;

    if(Down && !Target.IsNearlyZero())
    {
        CityDodgeStartOffset=CityDodgeOffsetAt(Stamp);
        CityDodgeStartedAt=Stamp;
    }
    CityPoseFrom=SampleCityPose(Stamp);
    CityPoseChangedAt=Stamp;
    CityPoseTo=Target;
    UE_LOG(LogTemp,Display,TEXT("JX_CITY pose run=%u source=%d down=%d time=%.6f from=%s target=%s"),
        PlaybackRun,uint8(Input),Down,Stamp,*CityPoseFrom.ToString(),*CityPoseTo.ToString());
}

void AJXWallConcert::ResetCityPose()
{
    CityPoseFrom=CityPoseTo=FVector2D::ZeroVector;
    CityPoseKeys=0;
    CityPoseChangedAt=CityDodgeStartedAt=CityLastDodgeAwardedStart=-100.;
    CityDodgeStartOffset=FVector::ZeroVector;
    BossDodgePreviousTrackingAt=BossDodgeLatestTrackingAt=-1.;
    bCityDodgeFlash=false;
    if(APlayerController* PC=GetWorld()?GetWorld()->GetFirstPlayerController():nullptr)
        if(AJXWallPawn* Pawn=Cast<AJXWallPawn>(PC->GetPawn()))Pawn->SetDodgeOffset(FVector::ZeroVector);
}

void AJXWallConcert::ScoreCityBossHit(int32 CueIndex,const FOutgoingShot& Punch,double StrikeTime,bool bCoreContact)
{
    if((!IsCityPrototype() && !IsPulseGroveStage()) || State!=EState::Playing || !Notes.IsValidIndex(CueIndex))return;
    const bool bOnBeat=Punch.Cue==CueIndex && Punch.bOnBeat;
    const bool bPerfect=bOnBeat && Punch.bPerfect;
    if(!Punch.bPlayedPunchSound) PlayPunchHitSound(bPerfect, StrikeTime);
    ++Attacks;
    const int32 Bonus=bCoreContact?FMath::Max(0,BossCoreBonusScore):0;
    const int32 Points=FMath::Max(0,bPerfect?PerfectBossScore:GoodBossScore)+Bonus;
    AddRhythmScore(Points, bPerfect);
    AstralHitReaction(CueIndex,Punch.Hand,StrikeTime,bCoreContact,false);
    const TCHAR* Grade=bPerfect?TEXT("PERFECT"):bOnBeat?TEXT("GOOD"):TEXT("命中");
    Feedback=FString::Printf(TEXT("%s  +%d"),Grade,Points);
    FeedbackTime=Playhead;
    UE_LOG(LogTemp,Display,TEXT("%s scoredHit run=%u cue=%s hand=%s zone=%s points=%d bonus=%d score=%d raw=%.6f calibrated=%.6f contact=%.6f perfect=%d"),
        IsPulseGroveStage()?TEXT("JX_PULSE"):TEXT("JX_CITY"),PlaybackRun,*Notes[CueIndex].Id.ToString(),Punch.Hand==0?TEXT("left"):TEXT("right"),bCoreContact?TEXT("core"):TEXT("body"),
        Points,Bonus,Score,Punch.Raw,Punch.Calibrated,StrikeTime,bPerfect);
}

void AJXWallConcert::AwardCityCombo(int32 CueIndex,double StrikeTime,const FVector& Point)
{
    if(IsPulseGroveStage() && Notes.IsValidIndex(CueIndex))
    {
        CityDualHandInterruptCues.Add(CueIndex);
        Feedback=FString(AttackGuide().Pair)+TEXT("打断  ·  ")+Feedback;
        FeedbackTime=Playhead;
        UE_LOG(LogTemp,Display,TEXT("JX_PULSE dualInterrupt run=%u cue=%s beat=%.6f time=%.6f total=%d"),
            PlaybackRun,*Notes[CueIndex].Id.ToString(),Notes[CueIndex].Time,StrikeTime,CityDualHandInterruptCues.Num());
        return;
    }
    if(!IsCityPrototype() || !Notes.IsValidIndex(CueIndex))return;
    NoteCityDualHandInterrupt(CueIndex);
    AstralHitReaction(CueIndex,INDEX_NONE,StrikeTime,true,true);
    Feedback=FString(AttackGuide().Pair)+TEXT("打断  ·  ")+Feedback;
    FeedbackTime=Playhead;
    PlayCityMageChargeInterrupt(CueIndex, StrikeTime, Point);
    UE_LOG(LogTemp,Display,TEXT("JX_CITY dualInterrupt run=%u cue=%s time=%.6f total=%d"),
        PlaybackRun,*Notes[CueIndex].Id.ToString(),StrikeTime,CityDualHandInterruptCues.Num());
}

void AJXWallConcert::AwardCityDodge(int32 CueIndex,double Arrival,const FVector& Direction)
{
    if(!UsesBossDodgeInput() || !Notes.IsValidIndex(CueIndex) || CityPreciseDodgeCues.Contains(CueIndex))return;
    const int32 Points=2*FMath::Max(0,PerfectGuardScore);
    AddRhythmScore(Points, false);
    NoteCityPreciseDodge(CueIndex);
    BreachFlashCue=CueIndex;
    BreachFlashTime=Arrival;
    BreachFlashPlatform=FPlatformTime::Seconds();
    bBreachFlashBlocked=false;
    bCityDodgeFlash=true;
    Feedback=FString::Printf(TEXT("精准闪避  +%d"),Points);
    FeedbackTime=Playhead;
    PlayCityDodgeEffect(BreachBodyAnchor()+CityDodgeOffsetAt(Arrival),Direction);
    UE_LOG(LogTemp,Display,TEXT("JX_CITY dodge run=%u cue=%s time=%.6f start=%.6f points=%d hp=%d score=%d total=%d"),
        PlaybackRun,*Notes[CueIndex].Id.ToString(),Arrival,CityDodgeStartedAt,Points,PlayerHP,Score,CityPreciseDodgeCues.Num());
}
