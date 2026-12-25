#include "JXWallConcert.h"
#include "WristUI/AttackGuide.h"
#include "Algo/BinarySearch.h"
#include "JXPunchTiming.h"
#include "JXXRInteraction.h"
#include "JXCityHandPhase.h"
#include "JXCityCarThrow.h"
#include "Components/SkeletalMeshComponent.h"
#include "JXWallBossShape.h"
#include "JXKatanaOptics.h"
#include "ProceduralMeshComponent.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "JXFractureRoom.h"
#include "JXWallAudio.h"
#include "Math/RotationMatrix.h"

namespace
{
constexpr double BodyPlaneCm = 45.;
constexpr double TargetHalfWidthCm = 18.;
constexpr double LowestTargetCm = -42.;
constexpr double HighestTargetCm = 8.;
constexpr double NoResponseChargeTail = .40;
constexpr double HeavyPunchTail = .50;
constexpr double OpeningPlanLead = .80;
constexpr double AstralWindupPlanLead = 1.35;
constexpr double CityDodgeSeconds = .30;
constexpr double CityHeadRadiusCm = 15.;
constexpr double CityTorsoRadiusCm = 14.;

double ChargeOpenTime(double Preview,double Target,double AttackEnd,double EarlyWindow,bool bManual)
{
    const double Open=FMath::Max(Preview+.18,FMath::Min(Target-EarlyWindow,AttackEnd-.48));
    return bManual?FMath::Min(Target,Open):Open;
}

void RemoveVolleyVisual(AActor& Owner,TWeakObjectPtr<UStaticMeshComponent>& Visual)
{
    if(UStaticMeshComponent* Component=Visual.Get())
    {
        Owner.RemoveInstanceComponent(Component);
        Component->DestroyComponent();
    }
    Visual.Reset();
}

void RemoveVolleyVisual(TWeakObjectPtr<AActor>& Visual)
{
    if(AActor* Actor=Visual.Get())Actor->Destroy();
    Visual.Reset();
}
}

double AJXWallConcert::BreachPlateRadius() const
{
    using namespace JXWallBossShape;
    // The shield and both wings rotate to face the player. Bound the full lift and flare
    // in that orthonormal frame, independently of the current camera and volley.
    const auto MeshHalf=[](const UStaticMeshComponent* Mesh)
    {
        if(!Mesh || !Mesh->GetStaticMesh())return FVector::ZeroVector;
        const FBox Box=Mesh->GetStaticMesh()->GetBoundingBox();
        return Box.Min.GetAbs().ComponentMax(Box.Max.GetAbs());
    };
    const FVector Half=MeshHalf(BreachShield);
    const auto Radius=[&](const FVector& Scale,double Side)
    {
        const FVector Extent=Half*Scale;
        const double CenterYZ=FVector2D(Side,ShieldLiftCm).Size();
        const double ReachYZ=CenterYZ+FVector2D(Extent.Y,Extent.Z).Size();
        return FVector2D(ShieldAheadCm+Extent.X,ReachYZ).Size();
    };
    const double Core=CoreAheadCm+MeshHalf(ChargeCore).Size()*(CoreDiameterCm/100.);
    const double HeavyCore=CoreAheadCm+HeavyCoreInsetCm+(Half*HeavyCoreMeshScale).Size();
    return FMath::Max(FMath::Max(Core,HeavyCore),
        FMath::Max(Radius(ShieldMeshScale,0.),Radius(WingMeshScale,WingRestCm+WingTravelCm)));
}

bool AJXWallConcert::IsBreachBattle() const
{
    return Songs.IsValidIndex(Song) && Songs[Song].bOpeningCounterplay;
}

bool AJXWallConcert::IsHeavyCoreCharge(const FBreachVolley& Volley) const
{
    return !Volley.bGuardCounterCore && !Volley.bApproachGuard && !Volley.bStopped && Notes.IsValidIndex(Volley.Cue) &&
        Notes[Volley.Cue].Attack && !Notes[Volley.Cue].bHeavyOnly;
}

bool AJXWallConcert::IsHeavyTransferCue(const FBreachVolley& Volley) const
{
    return (IsCityPrototype() || IsPulseGroveStage()) && !Volley.bGuardCounterCore && !Volley.bApproachGuard && !Volley.bOpeningShot &&
        Notes.IsValidIndex(Volley.Cue) && Notes[Volley.Cue].HasHeavyProjectile();
}

bool AJXWallConcert::IsEmpoweredGuard(const FBreachVolley& Volley) const
{
    return !Volley.bGuardCounterCore && EmpoweredGuardCues.Contains(Volley.Cue);
}

void AJXWallConcert::TransferHeavyToNextGuard(const FBreachVolley& Source, double Deadline)
{
    int32 Next = INDEX_NONE;
    double NextBeat = TNumericLimits<double>::Max();
    // A densely authored next ball can already be flying. Select by its defence beat,
    // independently of the order in which volley visuals were planned or spawned.
    for (int32 Cue = 0; Cue < Notes.Num(); ++Cue)
    {
        const FNote& Candidate = Notes[Cue];
        if (Candidate.Attack || Candidate.bHeavyOnly) continue;
        // Each failed Pulse double consumes one distinct, still playable normal attack.
        if (IsPulseGroveStage() && EmpoweredGuardCues.Contains(Cue)) continue;
        const double Beat = Cue == BreachOpeningCue ? BreachOpeningBeat :
            Candidate.DefenseBeat >= 0. ? Candidate.DefenseBeat : GuardPerfectCueTime(Candidate.Time);
        if (Beat < Deadline || Beat >= NextBeat || (Track && Beat > Track->Seconds())) continue;
        const FBreachVolley* Active = BreachVolleys.FindByPredicate([Cue](const FBreachVolley& V)
            { return V.Cue == Cue && !V.bGuardCounterCore; });
        if (Active && (Active->bStopped || Active->bResolved ||
            (Active->LockedWallFace != INDEX_NONE && Active->LockedWallTime < Deadline))) continue;
        Next = Cue;
        NextBeat = Beat;
    }
    if (Next == INDEX_NONE)
    {
        TransferCityMageCharge(Source.Cue, INDEX_NONE, Deadline, nullptr);
        UE_LOG(LogTemp,Display,TEXT("JX_TRANSFER end run=%u source=%s deadline=%.6f reason=noNextGuard"),
            PlaybackRun,*Notes[Source.Cue].Id.ToString(),Deadline);
        return;
    }
    const bool bAlreadyCharged = EmpoweredGuardCues.Contains(Next);
    HeavyTransferSources.Add(Source.Cue);
    EmpoweredGuardCues.Add(Next);
    if (IsAstralBossStage() && !bAlreadyCharged) AstralEmpowerTimes.Add(Next, Deadline);
    FBreachVolley* Target = BreachVolleys.FindByPredicate([Next](const FBreachVolley& V)
        { return V.Cue == Next && !V.bGuardCounterCore; });
    TransferCityMageCharge(Source.Cue, Next, Deadline, Target);
    if (!bAlreadyCharged && Target && Target->Ball.IsValid()) StyleBreachBall(*Target);
    // Pulse reads the current empowerment on every sweep, including a mid-flight transfer.
    UE_LOG(LogTemp,Display,TEXT("JX_TRANSFER assign run=%u source=%s deadline=%.6f guard=%s guardBeat=%.6f alreadyCharged=%d inFlight=%d"),
        PlaybackRun,*Notes[Source.Cue].Id.ToString(),Deadline,*Notes[Next].Id.ToString(),NextBeat,
        bAlreadyCharged,Target && Target->bLaunched);
}

double AJXWallConcert::FixedSinglePunchTime(const FBreachVolley& Volley) const
{
    if(!Volley.bGuardCounterCore)return Notes[Volley.Cue].Time;
    if(IsPulseGroveStage())
    {
        const double Earliest = Volley.Warning + ActionSwitchSeconds + ReactionPreviewSeconds;
        const int32 IndexOnGrid = Algo::LowerBound(PulseBeatTimes,Earliest);
        return PulseBeatTimes.IsValidIndex(IndexOnGrid) && PulseBeatTimes[IndexOnGrid] <= Earliest+.7
            ? PulseBeatTimes[IndexOnGrid] : -1.;
    }
    const double HalfBeat=30./FMath::Clamp(double(Songs[Song].BPM),30.,300.);
    const double Beat=GuardPerfectCueTime(Volley.Warning);
    const int32 Steps=FMath::CeilToInt((Volley.Warning+ActionSwitchSeconds+ReactionPreviewSeconds-Beat)/HalfBeat-1.e-8);
    return Beat+Steps*HalfBeat;
}

double AJXWallConcert::FixedSinglePunchPreviewStart(const FBreachVolley& Volley) const
{
    return ReactionPreviewStart(FixedSinglePunchTime(Volley));
}

bool AJXWallConcert::BuildGuardCounter(int32 Cue, double GuardArrival, FBreachVolley& Counter) const
{
    if (IsAstralApproachDefenseOnly()) return false;
    Counter.Cue=Cue;
    Counter.Warning=GuardArrival;
    Counter.bStopped=Counter.bGuardCounterCore=true;
    const double Target=FixedSinglePunchTime(Counter);
    if (Target < 0.) return false;
    const double Preview=FixedSinglePunchPreviewStart(Counter);
    const double Tail=(HasManualBreachOpening() || IsPulseGroveStage()) ? GetPunchTiming().Late+DoubleContactReserve : NoResponseChargeTail;
    Counter.Fire=Counter.Arrival=Target+Tail;
    Counter.AttackEnd=Counter.Fire;
    const bool bOverlapsChart=Notes.ContainsByPredicate([&](const FNote& Note)
    {
        if(Notes.IsValidIndex(BreachOpeningCue) && &Note==&Notes[BreachOpeningCue])return false;
        const bool bAttack=Note.Attack && !Note.bHeavyOnly;
        if(bAttack && BreachAttackDeadline(Note)>Preview && BreachAttackPreview(Note)<Counter.Fire)return true;
        const double Arrival=bAttack?Note.Response:Note.Time;
        return Arrival>0. && Arrival+ActionSwitchSeconds>Preview+1.e-6 &&
            GuardPerfectCueTime(Arrival)-MinimumBluePreviewSeconds<Counter.Fire+ActionSwitchSeconds-1.e-6;
    });
    return !bOverlapsChart && Playhead<Target && (!Track || Counter.Fire<Track->Seconds());
}

double AJXWallConcert::ReactionPreviewStart(double Target)
{
    return FMath::Max(0.,Target-ReactionPreviewSeconds);
}

bool AJXWallConcert::CanPreviewPunch(const FBreachVolley& Volley) const
{
    if(!AllowsAstralBossPunch(Volley.Cue) || Volley.bApproachGuard || !Notes.IsValidIndex(Volley.Cue) ||
        Volley.bLaunched || Volley.bResolved || Volley.bInterrupted || Volley.bOpeningShot)
        return false;
    const FNote& Note=Notes[Volley.Cue];
    if(!Volley.bGuardCounterCore && (!Note.Attack || Note.bHeavyOnly))return false;
    if(Volley.bStopped && IsHeavyTransferCue(Volley))return false;
    const double Target=FixedSinglePunchTime(Volley);
    const double ContactReserve=UsesSpaceGuard() && IsHeavyCoreCharge(Volley)?DoubleContactReserve:0.;
    return Volley.Warning<=Target && BreachAttackEnd(Volley)>Target+ContactReserve-UE_DOUBLE_SMALL_NUMBER;
}

double AJXWallConcert::BreachAttackPreview(const FNote& Note) const
{
    return ReactionPreviewStart(Note.Time);
}

double AJXWallConcert::BreachAttackDeadline(const FNote& Note) const
{
    if(IsPulseGroveStage())
    {
        return Note.Time + GetPunchTiming().Late + DoubleContactReserve;
    }
    if(Note.Response<=Note.Time)
    {
        const bool bRecordedPunch=IsCityPrototype() && Note.ManualBeat!=INDEX_NONE;
        const double Tail=bRecordedPunch ? GetPunchTiming().Late+DoubleContactReserve : NoResponseChargeTail;
        return Note.Time+Tail;
    }
    if(IsCityPrototype() && Note.bManualHeavy)
    {
        const double Tail=Note.ManualBeat!=INDEX_NONE ? GetPunchTiming().Late+DoubleContactReserve : HeavyPunchTail;
        return FMath::Min(Note.Time+Tail,Note.Response);
    }
    if(Note.ManualBeat!=INDEX_NONE)
        return FMath::Min(Note.Time+HeavyPunchTail,Note.ResponseBeat-ActionSwitchSeconds);
    return FMath::Min(Note.Time+HeavyPunchTail,GuardPerfectCueTime(Note.Response)-MinimumBluePreviewSeconds-ActionSwitchSeconds);
}

double AJXWallConcert::BreachAttackEnd(const FBreachVolley& Volley) const
{
    return Volley.AttackEnd>=0.?FMath::Min(Volley.AttackEnd,Volley.Fire):Volley.Fire;
}

int32 AJXWallConcert::FindBreachOpeningCue(const TArray<FNote>& Chart)
{
    int32 Normal=INDEX_NONE, Heavy=INDEX_NONE;
    for(int32 I=0;I<Chart.Num();++I)
    {
        const FNote& Note=Chart[I];
        if(Note.Attack && !Note.bHeavyOnly)continue;
        int32& Candidate=Note.bHeavyOnly?Heavy:Normal;
        const double Time=Note.DefenseBeat>=0.?Note.DefenseBeat:Note.Time;
        if(Candidate==INDEX_NONE || Time<(Chart[Candidate].DefenseBeat>=0.?Chart[Candidate].DefenseBeat:Chart[Candidate].Time))Candidate=I;
    }
    return Normal!=INDEX_NONE?Normal:Heavy;
}

void AJXWallConcert::SpaceBreachChart(TArray<FNote>& Chart) const
{
    if(!IsBreachBattle())return;
    // Manual chart construction already scheduled its optional attacks around the saved marks.
    // The automatic spacing pass can remove rows and invalidate the saved-row-to-cue mapping.
    if(Chart.ContainsByPredicate([](const FNote& Note){return Note.ManualBeat!=INDEX_NONE;}))return;
    int32 OpeningCue=FindBreachOpeningCue(Chart);
    if(OpeningCue==INDEX_NONE)
    {
        int32 Paired=INDEX_NONE;
        for(int32 I=0;I<Chart.Num();++I)
            if(Chart[I].Response>Chart[I].Time && (Paired==INDEX_NONE || Chart[I].Response<Chart[Paired].Response)) Paired=I;
        if(Paired!=INDEX_NONE)
        {
            FNote& Attack=Chart[Paired];
            FNote Opening{};
            Opening.Id=FName(*FString::Printf(TEXT("JX_Opening_%s"),*Attack.Id.ToString()));
            Opening.Time=Attack.Response;
            Opening.Wall=INDEX_NONE;
            Opening.DefenseBeat=Attack.ResponseBeat;
            Opening.ReferenceId=MoveTemp(Attack.ResponseReferenceId);
            Opening.bHeavyOnly=true;
            Attack.Response=0.;
            Chart.Add(MoveTemp(Opening));
            Chart.StableSort([](const FNote& A,const FNote& B){return A.Time<B.Time;});
            OpeningCue=FindBreachOpeningCue(Chart);
        }
    }
    const auto FitsOtherAttacks=[&](double Arrival,const FNote* OwnAttack)
    {
        const double LastBlueStart=GuardPerfectCueTime(Arrival)-MinimumBluePreviewSeconds;
        for(const FNote& Attack:Chart)
        {
            if(!Attack.Attack || Attack.bHeavyOnly || &Attack==OwnAttack)continue;
            const double End=FMath::Max(Attack.Time+NoResponseChargeTail,BreachAttackDeadline(Attack));
            if(Arrival+ActionSwitchSeconds>BreachAttackPreview(Attack)+1.e-6 &&
                LastBlueStart<End+ActionSwitchSeconds-1.e-6) return false;
        }
        return true;
    };
    int32 DroppedResponses=0;
    for(FNote& Note:Chart)
    {
        if(!Note.Attack || Note.bHeavyOnly || Note.Response<=Note.Time)continue;
        if(Note.bManualHeavy)continue;
        if(BreachAttackDeadline(Note)>=Note.Time+.24 && FitsOtherAttacks(Note.Response,&Note))continue;
        Note.Response=0.;
        Note.ResponseReferenceId.Reset();
        ++DroppedResponses;
    }
    TSet<FName> CrowdedDefense;
    for(int32 I=0;I<Chart.Num();++I)
    {
        const FNote& Note=Chart[I];
        if(I!=OpeningCue && !Note.bManualHeavy && (!Note.Attack || Note.bHeavyOnly) &&
            !FitsOtherAttacks(Note.Time,nullptr)) CrowdedDefense.Add(Note.Id);
    }
    Chart.RemoveAll([&](const FNote& Note){return CrowdedDefense.Contains(Note.Id);});
    UE_LOG(LogTemp,Display,TEXT("JX_PACING chart song=%d switch=%.3f bluePreview=%.3f removedDefenses=%d removedResponses=%d active=%d"),
        Song,ActionSwitchSeconds,MinimumBluePreviewSeconds,CrowdedDefense.Num(),DroppedResponses,Chart.Num());
}

double AJXWallConcert::GuardPreviewAfterActions(double Arrival,double DesiredStart) const
{
    const double Blue=GuardPerfectCueTime(Arrival);
    double Start=FMath::Min(DesiredStart,Blue-MinimumBluePreviewSeconds);
    for(const FNote& Note:Notes)
        if(Note.Attack && !Note.bHeavyOnly && Note.Time<Blue)
            Start=FMath::Max(Start,BreachAttackDeadline(Note)+ActionSwitchSeconds);
    for(const FBreachVolley& Volley:BreachVolleys)
        if(Volley.bGuardCounterCore && FixedSinglePunchTime(Volley)<Blue)
            Start=FMath::Max(Start,BreachAttackEnd(Volley)+ActionSwitchSeconds);
    return FMath::Max(0.,Start);
}

int32 AJXWallConcert::GetPlayerMaxHP() const
{
    return FMath::Max(1,UsesSpaceGuard()?CityPlayerHP:MaxPlayerHP);
}

double AJXWallConcert::OutputLead() const
{
    if(!IsBreachBattle()) return 0.;
    const double Lead=Songs[Song].OutputLeadSeconds;
    return FMath::IsFinite(Lead)?FMath::Clamp(Lead,0.,.3):0.;
}

double AJXWallConcert::CueTail(const FNote& Note) const
{
    if(!IsBreachBattle()) return CueLate(Note);
    return Note.Attack && !Note.bHeavyOnly?FMath::Max(0.,Note.Response-Note.Time):0.;
}

void AJXWallConcert::ClearBreachVolleys()
{
    PulseWard.Reset();
    PulseOptics.Reset();
    TickPulseWakes(true);
    StopAstralAttackPose();
    ClearAstralMuzzleFX();
    AstralEmpowerTimes.Reset();
    for(FBreachVolley& Volley:BreachVolleys)
    {
        StopBossVolleyApproach(Volley,TEXT("clear"));
        ClearPulseSword(Volley);
        ClearCityMageProjectile(Volley);
        RemoveVolleyVisual(*this,Volley.Ball);
        RemoveVolleyVisual(*this,Volley.Trail);
        RemoveVolleyVisual(*this,Volley.ChargeBand);
        RemoveVolleyVisual(Volley.AstralBoltVisual);
    }
    ClearBossPassAudio();
    BreachVolleys.Reset();
    AstralDeferredPunches.Reset();
    AstralAimWindows.Reset();
    AstralAimPoint.Reset();
    BreachCoreCue=BreachDefenseCue=INDEX_NONE;
    CityCoreHitCount=0;
    bBreachTargetVisible=false;
}

void AJXWallConcert::ResetBreach()
{
    HeavyTransferSources.Reset();
    EmpoweredGuardCues.Reset();
    ClearBreachVolleys();
    NextManualBeatPreview=NextManualBeatCenter=0;
    LastBreachRingLog=LastBreachDefenseRingLog=BreachFlashCue=INDEX_NONE;
    LastGuardPerfectRingLog=INDEX_NONE;
    LoggedQueuedAttackRings.Reset();
    LoggedQueuedDefenseRings.Reset();
    DrawnAttackWarnings.Reset();
    DrawnGuardWarnings.Reset();
    BreachFlashTime=BreachFlashPlatform=BreachDamageTime=-100.;
    bBreachFlashBlocked=false;
    bBreachFlashPerfect=false;
    CityLastDodgeAwardedStart=-100.;
    BreachOpeningCue=INDEX_NONE;
    BreachOpeningBeat=-100.;
    bOpeningBreachShotScheduled=false;
    BreachNextPlan=0;
    BreachPlanOrder.Reset();
    if(IsBreachBattle())
    {
        BreachHitRandom.GenerateNewSeed();
        BreachPatrolSeed=BreachHitRandom.GetUnsignedInt();
        if (!HasManualBreachOpening() && !IsPulseGroveStage()) BreachOpeningCue=FindBreachOpeningCue(Notes);
        if(Notes.IsValidIndex(BreachOpeningCue))
        {
            const FNote& Opening=Notes[BreachOpeningCue];
            BreachOpeningBeat=Opening.DefenseBeat>=0.?Opening.DefenseBeat:GuardPerfectCueTime(Opening.Time);
        }
        for(int32 CueIndex=0;CueIndex<Notes.Num();++CueIndex)
            if(CueIndex!=BreachOpeningCue) BreachPlanOrder.Add(CueIndex);
        BreachPlanOrder.StableSort([&](int32 A,int32 B)
        {
            return BreachPlanStart(Notes[A])<BreachPlanStart(Notes[B]);
        });
    }
    BreachShield->SetVisibility(false);
    BreachTrail->SetVisibility(false);
    ChargeCore->SetVisibility(false);
}

FVector AJXWallConcert::BreachBodyAnchor() const
{
    const APlayerController* Player=GetWorld()->GetFirstPlayerController();
    const APawn* Pawn=Player?Player->GetPawn():nullptr;
    const FVector Base=Pawn?Pawn->GetActorLocation():StandingOrigin;
    const FVector Eye=Base+FVector::UpVector*DesktopEyeHeight;
    const double FrontEdge=Room?Room->HalfSizeCm.X-double(BallRadiusCm)-1.:TNumericLimits<double>::Max();
    const double Forward=FMath::Clamp(FrontEdge-RoomFrame.InverseTransformPosition(Eye).X,0.,BodyPlaneCm);
    return Eye+RoomFrame.GetUnitAxis(EAxis::X)*Forward;
}

double AJXWallConcert::BreachWarningStart(const FNote& Note) const
{
    const bool bLinkedAttack=Note.Attack && !Note.bHeavyOnly;
    if(IsPulseGroveStage()) return bLinkedAttack ? BreachAttackPreview(Note) : ReactionPreviewStart(GuardPerfectCueTime(Note.Time));
    if(bLinkedAttack && (Note.Response<=Note.Time || IsCityPrototype()))
        return BreachAttackPreview(Note);
    const double Arrival=bLinkedAttack?Note.Response:Note.Time;
    const double Speed=FMath::Clamp(double(CityIncomingSpeedCmPerSecond),450.,800.);
    // Geometric margin lets a long flight begin before a tightly authored warning without altering its arrival.
    const FVector MaxTravel(Room->HalfSizeCm.X+185.,1.3*Room->HalfSizeCm.Y+90.,Room->HeightCm+205.);
    const double CuePreview=bLinkedAttack?BreachAttackPreview(Note):ReactionPreviewStart(GuardPerfectCueTime(Arrival));
    double WarningTravel=IsAstralBossStage()?FMath::Max(MaxTravel.Size()/Speed,120./FMath::Max(30.,double(Songs[Song].BPM))):MaxTravel.Size()/Speed;
    if (const AJXCityHandPhase* Phase = CityHandPhase.Get())
    {
        const FVector Route = Phase->GetMagePatrolTravelBound(RoomFrame);
        if (!Route.IsNearlyZero())
        {
            // Plan from the farther combat route before a shot needs to launch.
            // ReactionPreviewStart still owns the player's visible warning.
            const FVector MageTravel = MaxTravel + Route;
            WarningTravel = FMath::Max(WarningTravel, MageTravel.Size() / Speed);
        }
    }
    return FMath::Max(0.,FMath::Min(CuePreview,Arrival-WarningTravel-.06));
}

double AJXWallConcert::BreachPlanStart(const FNote& Note) const
{
    if (const AJXCityHandPhase* Phase=CityHandPhase.Get(); Phase && Note.Id==CityEntranceCueName())
        return Phase->FirstBossAttack;
    if(IsPulseGroveStage())
    {
        const double Warning = BreachWarningStart(Note);
        const double Windup = (Note.PulseRelease>=0.?Note.PulseRelease:PulseSwordFireTime(GuardPerfectCueTime(Note.Time)))-PulseSwordWindupSeconds;
        return FMath::Max(0., Note.Attack ? Warning : FMath::Min(Warning, Windup));
    }
    // Decide whether an attack overlaps the run when its prompt would appear.
    // Incoming shots still reserve the full advance time for the gun animation.
    const bool bWaitForPunchPrompt = IsAstralPhaseRound() && Note.Attack && !Note.bHeavyOnly;
    const double Lead = IsAstralBossStage() && !bWaitForPunchPrompt ? AstralWindupPlanLead : 0.;
    return BreachWarningStart(Note) - Lead;
}

FVector AJXWallConcert::BreachPatrolPosition(double SongTime) const
{
    if(IsPulseGroveStage() && Muzzle) return Muzzle->GetComponentLocation();
    if(GetAstralBoss())return AstralGroundCenter();
    if (const AJXCityHandPhase* Phase = CityHandPhase.Get())
    {
        FVector EntranceMuzzle;
        if (Phase->TryGetMageEntranceMuzzle(SongTime, EntranceMuzzle))
        {
            const double PatrolTime = Phase->GetMagePatrolTime(SongTime);
            const double Depart = Phase->GetMageEntranceDepartureAlpha(PatrolTime);
            if (Depart <= 0.) return EntranceMuzzle;
            const double SafeFront = RoomFrame.InverseTransformPosition(
                ExteriorBreachPosition(FVector(Room->HalfSizeCm.X, 0., Room->HeightCm * .60))).X;
            return FMath::Lerp(EntranceMuzzle, Phase->GetMagePatrolPoint(PatrolTime, RoomFrame, SafeFront), Depart);
        }
    }
    const double KnotSeconds=FMath::Max(7.5,FMath::Max(Room->HalfSizeCm.Y,Room->HeightCm)*.050);
    const double Time=FMath::Max(0.,SongTime)/KnotSeconds;
    const int32 Segment=FMath::FloorToInt(Time);
    const auto Knot=[&](int32 Id)
    {
        const uint32 Key=HashCombineFast(BreachPatrolSeed,GetTypeHash(Id));
        FRandomStream Random(static_cast<int32>(Key));
        // Each successive quartet includes a high pass. Its lateral position and altitude are per-run.
        const bool bOverhead=((static_cast<uint32>(Id)+(BreachPatrolSeed%4u))%4u)==0;
        const double Bearing=Random.FRandRange(21.,bOverhead?52.:62.)*(Id%2==0?-1.:1.);
        const double Z=bOverhead?Room->HeightCm+Random.FRandRange(128.,172.):
            Random.FRandRange(.42,.86)*Room->HeightCm;
        const double Clearance=Random.FRandRange(90.,118.);
        return FVector(Bearing,Clearance,Z);
    };
    const double Alpha=FMath::SmoothStep(0.,1.,Time-Segment);
    const FVector Sample=FMath::Lerp(Knot(Segment),Knot(Segment+1),Alpha);
    const double Yaw=FMath::DegreesToRadians(Sample.X);
    const FVector2D Direction(FMath::Cos(Yaw),FMath::Sin(Yaw));
    constexpr double HullPower=10.;
    const double ForwardRatio=Direction.X/(Room->HalfSizeCm.X+Sample.Y);
    const double SideRatio=FMath::Abs(Direction.Y)/(Room->HalfSizeCm.Y+Sample.Y);
    // This rounded outer rectangle gives the Boss a continuous route beyond either wall at a front corner.
    const double Radius=1./FMath::Pow(FMath::Pow(ForwardRatio,HullPower)+FMath::Pow(SideRatio,HullPower),1./HullPower);
    const double RoofReach=FMath::SmoothStep(Room->HeightCm+67.,Room->HeightCm+167.,Sample.Z);
    const double Distance=Radius*FMath::Lerp(1.,.75,RoofReach);
    const FVector PatrolPoint(Direction.X*Distance,Direction.Y*Distance,Sample.Z);
    if(BreachOpeningBeat<0.)return ExteriorBreachPosition(PatrolPoint);
    const double FromOpening=SongTime-BreachOpeningBeat;
    const double OpeningWeight=FMath::SmoothStep(-4.5,-2.3,FromOpening)*(1.-FMath::SmoothStep(.85,4.65,FromOpening));
    const FVector OpeningPoint(Room->HalfSizeCm.X+102.,0.,FMath::Min(double(DesktopEyeHeight)+12.,Room->HeightCm*.73));
    return ExteriorBreachPosition(FMath::Lerp(PatrolPoint,OpeningPoint,OpeningWeight));
}

void AJXWallConcert::MoveBreachBoss()
{
    using namespace JXWallBossShape;
    if(!Boss || !Muzzle || !Room)
    {
        ResetFixedBossPresentation();
        return;
    }
    FVector Position;
    const bool bAstral=GetAstralBoss()!=nullptr;
    if(bAstral)
    {
        UpdateAstralPatrol(Playhead);
        Position=AstralChestLocation();
    }
    else if (IsPulseGroveStage())
    {
        Position=Muzzle->GetComponentLocation();
    }
    else
    {
        Position=BreachPatrolPosition(Playhead);
        FVector FacingTarget = RoomFrame.GetLocation();
        const AJXCityHandPhase* Phase = CityHandPhase.Get();
        const bool bMagePatrol = Phase && Phase->HasMagePresentation();
        if (bMagePatrol)
        {
            const double Depart = Phase->GetMageEntranceDepartureAlpha(Phase->GetMagePatrolTime(Playhead));
            FacingTarget = FMath::Lerp(BreachBodyAnchor(), FacingTarget, Depart);
        }
        if (!bMagePatrol || !Phase->IsMagePatrolHeld())
            Boss->SetActorRotation(FRotator(0.,(FacingTarget-Position).Rotation().Yaw,0.));
        Boss->AddActorWorldOffset(Position-Muzzle->GetComponentLocation());
    }

    const FBreachVolley* Charge=BreachVolleys.FindByPredicate([&](const FBreachVolley& Volley)
    {
        return Volley.Cue==BreachCoreCue && !Volley.bLaunched && !Volley.bInterrupted && !Volley.bResolved &&
            Playhead<BreachAttackEnd(Volley);
    });
    const FVector Player=BreachBodyAnchor();
    FVector FaceNormal=(Position-Player).GetSafeNormal();
    FVector CorePoint=Position-FaceNormal*CoreAheadCm;
    if(bAstral)
    {
        // Successive counter prompts can overlap. Keep the same world-space
        // target through the whole hold, including a matched shot's flight.
        if(AstralFreeTravelSeconds(Playhead)>0.)
            AstralAimPoint.Reset();
        else if(!AstralAimPoint.IsSet() && Charge && Playhead>=FixedSinglePunchPreviewStart(*Charge))
            AstralAimPoint=CorePoint;
        if(AstralAimPoint.IsSet())
        {
            CorePoint=AstralAimPoint.GetValue();
            FaceNormal=(CorePoint-Player).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER,FaceNormal);
            Position=CorePoint+FaceNormal*CoreAheadCm;
        }
    }
    const FVector PlateUp=FVector::VectorPlaneProject(RoomFrame.GetUnitAxis(EAxis::Z),FaceNormal).GetSafeNormal();
    double Lift=Charge?FMath::SmoothStep(-.76,-.12,Playhead-Notes[Charge->Cue].Time):0.;
    if(IsCityPrototype() || IsPulseGroveStage())
    {
        CityCoreHitCount=0;
        if(Charge)
        {
            if(Charge->bGuardCounterCore)
            {
                const double Target=FixedSinglePunchTime(*Charge);
                const double OpenAt=Target-GetPunchTiming().Early;
                Lift=FMath::SmoothStep(OpenAt-.15,OpenAt,Playhead);
            }
            else
            {
                const double VisualStart=ReactionPreviewStart(Notes[Charge->Cue].Time);
                const double OpenAt=ChargeOpenTime(VisualStart,Notes[Charge->Cue].Time,
                    BreachAttackEnd(*Charge),GetPunchTiming().Early,Notes[Charge->Cue].ManualBeat!=INDEX_NONE);
                Lift=Playhead>=OpenAt?1.:FMath::SmoothStep(FMath::Max(VisualStart,OpenAt-.27),OpenAt,Playhead);
            }
            if(Charge->CityCoreHands && Playhead-Charge->CityCoreFirstHit<=(PLATFORM_ANDROID?JXXRInteraction::PairSeconds:CityComboWindowSeconds))
                CityCoreHitCount=1;
        }
    }
    BreachShield->SetWorldRotation(FRotationMatrix::MakeFromXZ(FaceNormal,PlateUp).ToQuat());
    BreachShield->SetWorldScale3D(ShieldMeshScale);
    BreachShield->SetWorldLocation(Position-FaceNormal*ShieldAheadCm+PlateUp*(Lift*ShieldLiftCm));
    BreachShield->SetVisibility(!bAstral && !IsPulseGroveStage() && !Boss->IsHidden());
    ChargeCore->SetWorldScale3D(FVector(CoreDiameterCm/100.));
    ChargeCore->SetWorldLocation(CorePoint);
    // Dense generated passages can preview the next punch while the previous
    // guard is still incoming. Never expose the body through a live sword wave.
    const bool bGuardFirst=IsPulseGroveStage() && Charge && BreachVolleys.ContainsByPredicate([](const FBreachVolley& V)
        {return V.bLaunched && !V.bStopped && !V.bResolved && !V.bInterrupted && !V.bAwaitingLateGuard;});
    ChargeCore->SetVisibility(Charge && !bGuardFirst && Playhead<BreachAttackEnd(*Charge) && Lift>=.90 && !Boss->IsHidden());
    UpdateFixedBossPresentation(Charge,FaceNormal,PlateUp,Lift);
#if WITH_EDITOR
    const int32 Second=FMath::FloorToInt(Playhead);
    if(BreachRoomBounds.IsValid && !Boss->IsHidden() && Second!=LastClearanceSecond &&
        (Second<=5 || Second%10==0))
    {
        LastClearanceSecond=Second;
        UE_LOG(LogTemp,Display,TEXT("JX_BREACH visualClearance song=%d run=%u time=%.6f clearanceCm=%.2f pose=%d lift=%.2f"),
            Song,PlaybackRun,Playhead,BreachRenderedClearance(),FixedBossPresentationMode,Lift);
    }
#endif
}

void AJXWallConcert::PlanBreachVolley(int32 CueIndex,double Warning)
{
    const FNote& Note=Notes[CueIndex];
    const AJXCityHandPhase* CityPhase=CityHandPhase.Get();
    const bool bCityEntrance=CityPhase && Note.Id==CityEntranceCueName();
    FBreachVolley& Volley=BreachVolleys.AddDefaulted_GetRef();
    Volley.Cue=CueIndex;
    Volley.Warning=Warning;
    if(CueIndex==BreachOpeningCue)
    {
        Volley.bOpeningShot=true;
        Volley.Face=0;
        Volley.Arrival=BreachOpeningBeat;
        const double OpeningHeight=FMath::Min(double(DesktopEyeHeight),Room->HeightCm*.73);
        const FTransform& SurfaceFrame=Room->GetComponentTransform();
        const FVector Aim=RoomFrame.TransformPosition(FVector(Room->HalfSizeCm.X,0.,OpeningHeight));
        const double Side=FMath::Clamp(SurfaceFrame.InverseTransformPosition(Aim).Y,
            -Room->HalfSizeCm.Y*.95,Room->HalfSizeCm.Y*.95);
        Volley.Crossing=SurfaceFrame.TransformPosition(FVector(Room->HalfSizeCm.X+3.,Side,OpeningHeight));
        Volley.Target=Volley.Crossing+SurfaceFrame.GetUnitAxis(EAxis::X)*(BallRadiusCm+.02);
        const FVector OpeningOrigin=BreachPatrolPosition(FMath::Max(0.,BreachOpeningBeat-OpeningPlanLead));
        const double Speed=FMath::Clamp(double(CityIncomingSpeedCmPerSecond),450.,800.);
        const double Flight=FVector::Dist(OpeningOrigin,Volley.Target)/Speed;
        const double Capped=GetAstralBoss()?FMath::Min(Flight,120./FMath::Max(30.,double(Songs[Song].BPM))):Flight;
        Volley.Fire=FMath::Max(0.,BreachOpeningBeat-Capped);
        Volley.Origin=Volley.Previous=BreachPatrolPosition(Volley.Fire);
        Volley.LastSweep=Volley.Fire;
        UE_LOG(LogTemp,Display,TEXT("JX_BREACH openingPlan run=%u cue=%s ref=%s beat=%.9f fire=%.6f"),
            PlaybackRun,*Note.Id.ToString(),*Note.ReferenceId,Volley.Arrival,Volley.Fire);
        return;
    }
    const bool bApproaching = IsAstralApproachDefenseOnly();
    Volley.bApproachGuard = bApproaching && Note.HasHeavyProjectile();
    const bool bLinkedAttack = !Volley.bApproachGuard && Note.Attack && !Note.bHeavyOnly;
    if(bLinkedAttack)
    {
        Volley.Warning=BreachAttackPreview(Note);
        Volley.AttackEnd=BreachAttackDeadline(Note);
        const FNote* Opening=Notes.IsValidIndex(BreachOpeningCue)?&Notes[BreachOpeningCue]:nullptr;
        if(Note.ManualBeat==INDEX_NONE)
        {
            for(const FNote& Red:Notes)
            {
                if(!Red.bManualHeavy || &Red==&Note || &Red==Opening)continue;
                const double Arrival=Red.Attack?Red.Response:Red.Time;
                if(Arrival<=0.)continue;
                const double Blue=GuardPerfectCueTime(Arrival);
                if(Blue<=Note.Time)Volley.Warning=FMath::Max(Volley.Warning,Arrival+ActionSwitchSeconds);
                else Volley.AttackEnd=FMath::Min(Volley.AttackEnd,Blue-MinimumBluePreviewSeconds-ActionSwitchSeconds);
            }
            if(Volley.AttackEnd<Note.Time || Volley.Warning>=Note.Time)
            {
                Volley.AttackEnd=FMath::Min(Volley.Warning,Volley.AttackEnd);
                UE_LOG(LogTemp,Display,TEXT("JX_PACING reservedRed run=%u cue=%s target=%.6f"),PlaybackRun,*Note.Id.ToString(),Note.Time);
            }
        }
    }
    if(bLinkedAttack && !Note.HasHeavyProjectile())
    {
        Volley.Fire=Volley.Arrival=Volley.AttackEnd;
        Volley.bStopped=true;
        Volley.Origin=BreachPatrolPosition(Note.Time);
        Volley.Target=BreachBodyAnchor();
        if(!Room->TraceWallSegment(Volley.Origin,Volley.Target,Volley.Face,Volley.Crossing))
            Volley.Crossing=Volley.Origin;
        UE_LOG(LogTemp,Display,TEXT("JX_V70 cue run=%u cue=%s ref=%s attack=1 target=%.6f scheduled=%.6f observed=%.6f frame=%.6f face=-1 threat=0 platform=%.6f"),
            PlaybackRun,*Note.Id.ToString(),*Note.ReferenceId,Note.Time,Warning,Playhead,
            FrameSongTime,FPlatformTime::Seconds());
        return;
    }

    if (IsHeavyTransferCue(Volley))
    {
        Volley.Arrival=Note.bPulseDouble?Volley.AttackEnd:(bLinkedAttack?Note.Response:Note.Time);
        Volley.Fire=bLinkedAttack?Volley.AttackEnd:Volley.Arrival;
        Volley.Origin=Volley.Previous=BreachPatrolPosition(Note.Time);
        Volley.Target=BreachBodyAnchor();
        Room->TraceWallSegment(Volley.Origin,Volley.Target,Volley.Face,Volley.Crossing);
        // Red remains an authored musical marker. A missed playable double modifies a
        // different, normal defence volley after the last possible punch contact.
        if (!bLinkedAttack || !CanPreviewPunch(Volley))
        {
            Volley.bStopped=true;
            UE_LOG(LogTemp,Display,TEXT("JX_HEAVY safe run=%u cue=%s arrival=%.9f reason=noInterruptWindow"),
                PlaybackRun,*Note.Id.ToString(),Volley.Arrival);
        }
        else
            UE_LOG(LogTemp,Display,TEXT("JX_TRANSFER charge run=%u cue=%s target=%.6f deadline=%.6f red=%.6f"),
                PlaybackRun,*Note.Id.ToString(),Note.Time,Volley.Fire,Volley.Arrival);
        return;
    }
    const bool bHead=IsPulseGroveStage() ? (Note.PulseVariation%100u)<60u :
        !bCityEntrance && !bApproaching && BreachHitRandom.FRand()<.65f;
    Volley.bHeadTarget=bHead;
    const double HalfWidth=bHead?9.:TargetHalfWidthCm;
    const double Lateral=bCityEntrance ? 0. : BreachHitRandom.FRandRange(-HalfWidth,HalfWidth);
    const double Height=bApproaching || bCityEntrance ? 1. : bHead?BreachHitRandom.FRandRange(-10.,HighestTargetCm):
        BreachHitRandom.FRandRange(LowestTargetCm,-21.);
    const FVector BodyAnchor=BreachBodyAnchor();
    Volley.Target=BodyAnchor+RoomFrame.GetUnitAxis(EAxis::Y)*Lateral+FVector::UpVector*Height;
    FVector LocalAim=RoomFrame.InverseTransformPosition(Volley.Target);
    const double LateralLimit=FMath::Max(0.,Room->HalfSizeCm.Y-BreachBallRadius(Volley)-1.);
    LocalAim.Y=FMath::Clamp(LocalAim.Y,-LateralLimit,LateralLimit);
    Volley.Target=RoomFrame.TransformPosition(LocalAim);
    if(IsPulseGroveStage()) Volley.Target=BodyAnchor-FVector::UpVector*(bHead?0.:26.);
    if (Volley.bApproachGuard)
    {
        const double Authored = Note.Attack ? (Note.ResponseBeat >= 0. ? Note.ResponseBeat : Note.Response) :
            (Note.DefenseBeat >= 0. ? Note.DefenseBeat : Note.Time);
        Volley.Arrival = Authored + GuardPerfectLead();
        UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_PHASE approachGuard cue=%s beat=%.6f"), *Note.Id.ToString(), Authored);
    }
    else Volley.Arrival=bLinkedAttack?Note.Response:Note.Time;
    const double Speed=FMath::Clamp(double(CityIncomingSpeedCmPerSecond),450.,800.);
    // Solve start time against the same continuous path used to render the moving muzzle.
    const auto FlightFrom=[&](double Time)
    {
        const double Flight=FVector::Dist(BreachPatrolPosition(Time),Volley.Target)/Speed;
        // Retain readable casting gaps at the farther City station. The defence beat stays authored.
        if (CityPhase && CityPhase->HasMagePresentation()) return FMath::Min(Flight, 2.9);
        if(!GetAstralBoss())return Flight;
        // The chart owns impact time across the much larger outdoor distance.
        return FMath::Min3(Flight,120./FMath::Max(30.,double(Songs[Song].BPM)),FMath::Max(.001,.85*Volley.Arrival));
    };
    const double EarliestArrival=FlightFrom(0.);
    // Give the opening cast its own release before the farther route's ordinary volleys.
    const double CityLaunchGap = CityPhase && CityPhase->HasMagePresentation() ? .60 : .02;
    const double CityLaunchGate = CityPhase && !bCityEntrance ? FMath::Min(Volley.Arrival, double(CityPhase->FirstBossAttack) + CityLaunchGap) : 0.;
    if(IsPulseGroveStage())
    {
        Volley.Fire=Note.PulseRelease>=0.?Note.PulseRelease:PulseSwordFireTime(GuardPerfectCueTime(Volley.Arrival));
    }
    else if (bCityEntrance && !CityCars)
    {
        Volley.Fire=CityPhase->FirstBossAttack;
    }
    else if(Note.ManualBeat!=INDEX_NONE && (Volley.Arrival<EarliestArrival || (Track && Volley.Arrival>Track->Seconds())))
    {
        // The saved downbeat still belongs to the HUD. Do not move an impossible early or tail
        // impact to another musical time or deal damage without its normal flight.
        Volley.bStopped=true;
        Volley.Fire=Volley.Arrival;
        Volley.Origin=Volley.Previous=BreachPatrolPosition(Volley.Fire);
        UE_LOG(LogTemp,Display,TEXT("JX_BREACH safeBeat run=%u cue=%s arrival=%.9f reason=flightOutsideSong"),
            PlaybackRun,*Note.Id.ToString(),Volley.Arrival);
        return;
    }
    else if (CityCars)
    {
        Volley.Fire = JXCarThrow::FireTime(Volley.Arrival);
    }
    else if(Volley.Arrival<EarliestArrival)
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_BREACH startup travel run=%u cue=%s authoredArrival=%.6f actualArrival=%.6f launch=0.000000"),
            PlaybackRun,*Note.Id.ToString(),Volley.Arrival,EarliestArrival);
        Volley.Arrival=EarliestArrival;
    }
    else
    {
        // The fast presentation entrance can move faster than the projectile. Solve only
        // on the City combat route, where the target flight function is continuous and slow.
        double Lower=CityPhase && CityPhase->HasMagePresentation() ? CityLaunchGate : 0.;
        double Upper=Volley.Arrival;
        for(int32 Step=0;Step<32;++Step)
        {
            const double Mid=.5*(Lower+Upper);
            const double Travel=FlightFrom(Mid);
            if(Mid+Travel<Volley.Arrival) Lower=Mid;
            else Upper=Mid;
        }
        Volley.Fire=.5*(Lower+Upper);
    }
    if (CityPhase && !bCityEntrance && !CityCars)
        Volley.Fire=FMath::Min(Volley.Arrival,FMath::Max(Volley.Fire,CityLaunchGate));
    Volley.Origin=Volley.Previous=BreachPatrolPosition(Volley.Fire);
    Volley.LastSweep=Volley.Fire;
    if(!Room->TraceWallSegment(Volley.Origin,Volley.Target,Volley.Face,Volley.Crossing))
        Volley.Crossing=Volley.Origin;
    UE_LOG(LogTemp,Display,TEXT("JX_V70 cue run=%u cue=%s ref=%s attack=%d target=%.6f scheduled=%.6f observed=%.6f frame=%.6f face=%d threat=1 platform=%.6f"),
        PlaybackRun,*Note.Id.ToString(),*Note.ReferenceId,bLinkedAttack,Note.Time,Warning,Playhead,
        FrameSongTime,Volley.Face,FPlatformTime::Seconds());
    UE_LOG(LogTemp,Display,TEXT("JX_BREACH route run=%u cue=%s face=%d band=%s lateral=%.2f height=%.2f distance=%.3f speed=%.3f fire=%.6f arrival=%.6f target=%s boss=%s"),
        PlaybackRun,*Note.Id.ToString(),Volley.Face,bHead?TEXT("head"):TEXT("upper"),Lateral,Height,
        FVector::Dist(Volley.Origin,Volley.Target),FVector::Dist(Volley.Origin,Volley.Target)/FMath::Max(.001,Volley.Arrival-Volley.Fire),Volley.Fire,Volley.Arrival,*Volley.Target.ToString(),
        *Volley.Origin.ToString());
}

void AJXWallConcert::TickBreachCues()
{
    const auto SpawnVisual=[this](const UStaticMeshComponent* Model,const FVector& Position)
    {
        if(!Model) return static_cast<UStaticMeshComponent*>(nullptr);
        UStaticMeshComponent* Component=NewObject<UStaticMeshComponent>(this,NAME_None,RF_Transient);
        Component->SetStaticMesh(Model->GetStaticMesh());
        Component->SetMaterial(0,Model->GetMaterial(0));
        Component->SetMobility(EComponentMobility::Movable);
        Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Component->SetCastShadow(false);
        Component->SetWorldLocation(Position);
        AddInstanceComponent(Component);
        Component->RegisterComponent();
        return Component;
    };

    // Reserve enough time for the long authored wind-up while leaving warning and judgment times intact.
    const bool bPulseGrove=IsPulseGroveStage();
    const double PoseLead = IsAstralBossStage() ? AstralWindupPlanLead : 0.;
    if(!bOpeningBreachShotScheduled && Notes.IsValidIndex(BreachOpeningCue) && Playhead>=BreachOpeningBeat-OpeningPlanLead-PoseLead)
    {
        bOpeningBreachShotScheduled=true;
        PlanBreachVolley(BreachOpeningCue,FMath::Max(0.,BreachOpeningBeat-OpeningPlanLead));
    }
    const bool bApproaching = IsAstralApproachDefenseOnly();
    if (!bApproaching && !AstralDeferredPunches.IsEmpty())
    {
        const double LateWindow = GetPunchTiming().Late + FJXPunchTiming::Tolerance;
        // A warning that started mid-approach can still have a playable beat once the boss stops.
        for (int32 CueIndex : AstralDeferredPunches)
        {
            if (!Notes.IsValidIndex(CueIndex)) continue;
            const FNote& Note = Notes[CueIndex];
            if (!Note.Attack || Note.bHeavyOnly || Note.HasHeavyProjectile() || Playhead > Note.Time + LateWindow) continue;
            AstralApproachSkippedPunches.Remove(CueIndex);
            PlanBreachVolley(CueIndex, BreachWarningStart(Note));
            ReserveAstralAimWindow(BreachVolleys.Last());
            UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_PHASE resumeApproachPunch cue=%s beat=%.6f now=%.6f"),
                *Note.Id.ToString(), Note.Time, Playhead);
        }
        AstralDeferredPunches.Reset();
    }
    while(BreachPlanOrder.IsValidIndex(BreachNextPlan))
    {
        const int32 CueIndex=BreachPlanOrder[BreachNextPlan];
        const FNote& Note = Notes[CueIndex];
        const double Warning=BreachWarningStart(Note);
        if(Playhead<BreachPlanStart(Note)) break;
        const bool bSuppressPunch = Note.Attack && bApproaching;
        if (bSuppressPunch)
        {
            AstralApproachSkippedPunches.Add(CueIndex);
            if(!Note.bHeavyOnly && !Note.HasHeavyProjectile()) AstralDeferredPunches.Add(CueIndex);
            UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_PHASE skipApproachPunch cue=%s beat=%.6f"), *Note.Id.ToString(), Note.Time);
        }
        if (!bSuppressPunch || Note.HasHeavyProjectile())
        {
            PlanBreachVolley(CueIndex,Warning);
            ReserveAstralAimWindow(BreachVolleys.Last());
        }
        ++BreachNextPlan;
    }

    // Settle punches and transfers before any ordinary defence can launch, sweep or
    // judge on this frame. A frame can cross both the punch deadline and a guard beat.
    for (FBreachVolley& Volley : BreachVolleys)
    {
        const double Deadline = BreachAttackEnd(Volley);
        if (Volley.bInterrupted || Volley.bResolved || Volley.bLaunched || Playhead < Deadline) continue;
        if (BreachCoreCue == Volley.Cue && bShotActive && (!Volley.bStopped || UsesSpaceGuard()))
        {
            const double Before = Deadline - .000002;
            {
                TGuardValue<double> BeforeDeadline(Playhead, Before);
                MoveBreachBoss();
                TickOutgoing(Before);
            }
            if (State != EState::Playing) return;
        }
        // Settle only playable attacks, after giving in-flight punches their
        // final contact. A missed yellow need not cause damage or a guard miss.
        if (!Volley.bAttackSettled && !Volley.bGuardCounterCore && CanPreviewPunch(Volley))
        {
            Volley.bAttackSettled=true;
            BreakPerfectStreak();
        }
        if (!Volley.bStopped && !Volley.bInterrupted && IsHeavyTransferCue(Volley))
        {
            TransferHeavyToNextGuard(Volley, Deadline);
            Volley.bResolved = true;
        }
    }
    if (AJXCityHandPhase* Phase = CityHandPhase.Get(); Phase && Phase->HasMagePresentation())
    {
        const bool bPunchInFlight = OutgoingShots.ContainsByPredicate([](const FOutgoingShot& Shot)
        {
            return Shot.bActive && Shot.bOnBeat;
        });
        double NextHold = bPunchInFlight || IsCityMageChargeHoldingPosition() ? 0. : TNumericLimits<double>::Max();
        const auto HoldDuring = [&](double Begin, double End)
        {
            if (Playhead < End && End > Begin)
                NextHold = FMath::Min(NextHold, FMath::Max(0., Begin - Playhead));
        };
        const FJXPunchTiming Timing = GetPunchTiming();
        for (const FBreachVolley& Volley : BreachVolleys)
        {
            if (CanPreviewPunch(Volley))
            {
                const double Punch = FixedSinglePunchTime(Volley);
                HoldDuring(FMath::Max(Volley.Warning, Punch - Timing.Early),
                    FMath::Min(BreachAttackEnd(Volley), Punch + Timing.Late));
            }
            if (Volley.bResolved || Volley.bInterrupted || Volley.bStopped || Volley.bGuardCounterCore) continue;
            if (IsHeavyTransferCue(Volley))
            {
                if (IsHeavyCoreCharge(Volley)) HoldDuring(CityMageChargeStart(Volley), BreachAttackEnd(Volley));
                continue;
            }
            if (!IsEmpoweredGuard(Volley))
                HoldDuring(Volley.Fire - CityMageNormalCastLead(Volley), Volley.Fire + CityMageNormalCastRecovery(Volley));
        }
        Phase->AdvanceMagePatrol(Playhead, NextHold);

        // Launch from the actual lifted car before locking the guard and the wall sweep.
        const FVector LaunchPosition = BreachPatrolPosition(Playhead);
        for (FBreachVolley& Volley : BreachVolleys)
        {
            if (Volley.bLaunched || Volley.bResolved || Volley.bInterrupted || Volley.bStopped ||
                Volley.bOpeningShot || IsHeavyTransferCue(Volley) || Playhead < Volley.Fire) continue;
            const bool bCar = CityCars && CityMageBody.IsValid() && CityCars->Launch(*this, Volley.Cue,
                Volley.Target, CityMageBody->GetComponentTransform(), Volley.CarRelease, Volley.CarSpin,
                Volley.CityMageNormalCore, Volley.CityMageNormalProjectile, Volley.CityCarFlames);
            Volley.Origin = Volley.Previous = bCar ? Volley.CarRelease.GetLocation() : CityMagePalmLaunch(Volley, LaunchPosition);
            if (!Room->TraceWallSegment(Volley.Origin, Volley.Target, Volley.Face, Volley.Crossing))
                Volley.Crossing = Volley.Origin;
            UE_LOG(LogTemp, Display, TEXT("JX_CITY mageRelease cue=%s car=%d origin=%s center=%s"),
                *Notes[Volley.Cue].Id.ToString(), bCar,
                *Volley.Origin.ToCompactString(), *LaunchPosition.ToCompactString());
        }
    }
    // Capture every due aim before this frame's projectile sweeps can open another volley's route.
    for(FBreachVolley& Volley:BreachVolleys)
    {
        if(Volley.bStopped || Volley.bOpeningShot || Volley.bInterrupted || Volley.bResolved ||
            Volley.bGuardAimLocked || IsHeavyTransferCue(Volley))continue;
        const double TargetBeat=GuardPerfectCueTime(Volley.Arrival);
        if(Playhead<ReactionPreviewStart(TargetBeat))continue;
        Volley.bGuardAimLocked=true;
        const FVector From=Volley.bLaunched?Volley.Previous:Volley.Origin;
        FVector Contact;
        float Fraction;
        if(Room->SweepStructure(From,Volley.Target,BreachBallRadius(Volley),Volley.LockedWallFace,Contact,Fraction))
        {
            const double FromTime=Volley.bLaunched?Volley.LastSweep:Volley.Fire;
            Volley.LockedWallTime=FMath::Lerp(FromTime,Volley.Arrival,double(Fraction));
            UE_LOG(LogTemp,Display,TEXT("JX_BREACH wallAim run=%u cue=%s blue=%.6f locked=%.6f face=%d wallTime=%.6f"),
                PlaybackRun,*Notes[Volley.Cue].Id.ToString(),TargetBeat,Playhead,Volley.LockedWallFace,Volley.LockedWallTime);
        }
        else if(FMath::Max(Playhead,FrameSongTime)>TargetBeat-MinimumBluePreviewSeconds)
        {
            // A timestamped input substep can precede the first frame eligible to draw this warning.
            // Discard an overdue clear-path threat before arrival or scoring can run.
            Volley.bStopped=true;
            UE_LOG(LogTemp,Display,TEXT("JX_REACTION lateGuardCancelled run=%u cue=%s target=%.6f frame=%.6f"),
                PlaybackRun,*Notes[Volley.Cue].Id.ToString(),TargetBeat,FrameSongTime);
        }
    }

    if(IsAstralBossStage())
    {
        TickAstralAttackClock();
        TickAstralMuzzleFX();
    }
    if(bPulseGrove) TickPulseBoss();
    TArray<int32,TInlineAllocator<8>> Arrivals;
    for(int32 I=0;I<BreachVolleys.Num();++I)
    {
        FBreachVolley& Volley=BreachVolleys[I];
        if(Volley.bInterrupted)
        {
            Volley.bResolved=true;
            continue;
        }
        if(Volley.bResolved)continue;
        if(IsHeavyTransferCue(Volley))
        {
            if(Volley.bStopped && Playhead>=Volley.Arrival)Volley.bResolved=true;
            continue;
        }
        const FNote& Note=Notes[Volley.Cue];
        if(!Volley.bStopped && !Volley.bLaunched && Playhead>=Volley.Fire &&
            (!IsAstralBossStage() || Volley.bAstralReleased))
        {
            if (CityMageStoredCharges.Contains(Volley.Cue))
                ReleaseCityMageCharge(Volley, Volley.Fire, false);
            Volley.bLaunched=true;
            if(bPulseGrove)
            {
                LaunchPulseSword(Volley);
            }
            else if(!IsAstralBossStage() || !SpawnAstralBoltVisual(Volley))
            {
                Volley.Ball=SpawnVisual(InBall,Volley.Origin);
                Volley.Trail=SpawnVisual(BreachTrail,Volley.Origin);
                StyleBreachBall(Volley);
                if(UStaticMeshComponent* Trail=Volley.Trail.Get()) Trail->SetVisibility(false);
            }
            CaptureBossVolleyDodgePose(Volley);
            const bool bHeavy=Note.Attack || Note.bHeavyOnly || IsEmpoweredGuard(Volley);
            const FString& Reference=Note.Attack && !Note.bHeavyOnly?Note.ResponseReferenceId:Note.ReferenceId;
            UE_LOG(LogTemp,Display,TEXT("JX_BREACH launch run=%u cue=%s face=%d heavy=%d fire=%.6f observed=%.6f target=%.6f ref=%s platform=%.6f boss=%s opening=%d"),
                PlaybackRun,*Note.Id.ToString(),Volley.Face,bHeavy,Volley.Fire,Playhead,Volley.Arrival,
                *Reference,FPlatformTime::Seconds(),*Volley.Origin.ToString(),Volley.bOpeningShot);
        }
        if(Volley.bLaunched && !Volley.bStopped && !Volley.bAwaitingLateGuard)
        {
            SweepBreachVolley(Volley,Playhead);
            if(Volley.bStopped) StopBossVolleyApproach(Volley,TEXT("wall"));
        }
        // An active water shield spends the incoming shot at the blue beat.
        // Without a guard, keep the original body arrival and late input window.
        const bool bAtFilm=Volley.WaterIntercept && bGuard && GuardOn>=0. && GuardOn<=Playhead &&
            Playhead>=GuardPerfectCueTime(Volley.Arrival);
        if(Playhead>=Volley.Arrival || bAtFilm) Arrivals.Add(I);
    }
    Arrivals.Sort([&](int32 A,int32 B)
    {
        const FBreachVolley& Left=BreachVolleys[A];
        const FBreachVolley& Right=BreachVolleys[B];
        return Left.Arrival!=Right.Arrival?Left.Arrival<Right.Arrival:Left.Cue<Right.Cue;
    });
    const bool bSharedGuard=UsesSharedDefenseTiming();
    const bool bSongFinished=bAudioDone && Track && Playhead>=Track->Seconds();
    int32 GuardCounterCue=INDEX_NONE;
    double GuardCounterStart=0.;
    for(int32 I:Arrivals)
    {
        FBreachVolley& Volley=BreachVolleys[I];
        if(Volley.bStopped || Volley.bInterrupted || !Volley.bLaunched)
        {
            Volley.bResolved=true;
            continue;
        }
        const double Radius=BreachBallRadius(Volley);
        StopBossVolleyApproach(Volley,TEXT("arrival"));
        const int32 CueIndex=Volley.Cue;
        const double Arrival=Volley.Arrival;
        bool bGuardCoveredArrival=bGuard;
        // A short tap can cover the water contact but expire before the body plane.
        if (UsesGuardTap() && !(Volley.WaterIntercept && Playhead<Arrival))
        {
            if (!bAstralSpaceHeld && AstralGuardTapEnd >= 0.)
                bGuardCoveredArrival = Arrival <= AstralGuardTapEnd;
            else if (!bGuard)
                bGuardCoveredArrival = Arrival <= GuardOff;
        }
        else if (bSharedGuard && !bGuard)
            bGuardCoveredArrival = Arrival <= GuardOff;
        const bool bHeldAtArrival=bGuardCoveredArrival && GuardOn>=0. && GuardOn<=Arrival;
        if(!Volley.bAwaitingLateGuard)
        {
            if(HasBossVolleyDodged(Volley,bHeldAtArrival))
            {
                BreakPerfectStreak();
                PlayBossVolleyPass(Volley);
                Volley.bResolved=true;
                continue;
            }
            const FVector Offset=RoomFrame.InverseTransformVectorNoScale(Volley.Target-BreachBodyAnchor());
            if(FMath::Abs(Offset.X)>20.+Radius || FMath::Abs(Offset.Y)>TargetHalfWidthCm+Radius ||
                Offset.Z<LowestTargetCm-Radius || Offset.Z>HighestTargetCm+Radius)
            {
                Volley.bResolved=true;
                UE_LOG(LogTemp,Display,TEXT("JX_BREACH evade run=%u cue=%s target=%.6f"),
                    PlaybackRun,*Notes[CueIndex].Id.ToString(),Arrival);
                continue;
            }
        }
        const double BlueCue=GuardPerfectCueTime(Arrival);
        const double Press=GuardOn>=0.?GuardOn:-1.;
        const double Error=Press>=0.?Press-BlueCue:0.;
        const double Deadline=GuardInputDeadline(Arrival);
        const EJXPunchGrade InputGrade=bSharedGuard && Press>=0. ? GetPunchTiming().Grade(Error) : EJXPunchGrade::Miss;
        // Contacts that reached the player can still be deflected by one new guard press
        // timestamped inside the late window. Wall interceptions and evades have already resolved.
        const bool bLateGuard=bSharedGuard && !bGuardConsumed && Press>Arrival &&
            Press<=FMath::Min(Playhead,Deadline)+FJXPunchTiming::Tolerance && InputGrade!=EJXPunchGrade::Miss;
        const bool bBlocked=bHeldAtArrival || bLateGuard;
        if(bLateGuard && Volley.bAwaitingLateGuard && Volley.WaterIntercept)
            UpdateWaterIntercept(Volley,Arrival);
        if(!bBlocked && bSharedGuard && !bSongFinished && Playhead<=Deadline+FJXPunchTiming::Tolerance)
        {
            if(!Volley.bAwaitingLateGuard)
            {
                Volley.bAwaitingLateGuard=true;
                if(UStaticMeshComponent* Ball=Volley.Ball.Get()) Ball->SetVisibility(false,true);
                if(UStaticMeshComponent* Trail=Volley.Trail.Get()) Trail->SetVisibility(false);
                if(AActor* Bolt=Volley.AstralBoltVisual.Get()) Bolt->SetActorHiddenInGame(true);
                UE_LOG(LogTemp,Display,TEXT("JX_GUARD pending run=%u cue=%s contact=%.6f deadline=%.6f"),
                    PlaybackRun,*Notes[CueIndex].Id.ToString(),Arrival,Deadline);
            }
            continue;
        }
        Volley.bResolved=true;
        const bool bFresh=bBlocked && !bGuardConsumed;
        EJXPunchGrade Grade=EJXPunchGrade::Miss;
        if(bFresh)
        {
            if(bSharedGuard) Grade=InputGrade;
            else if(FMath::Abs(Error)<=GuardPerfectWindow()+FJXPunchTiming::Tolerance) Grade=EJXPunchGrade::Perfect;
        }
        const bool bPerfect=Grade==EJXPunchGrade::Perfect;
        AcceptedStamp=bBlocked?GuardOn:-1.;
        BreachFlashCue=CueIndex;
        BreachFlashTime=bBlocked && Volley.WaterIntercept ? FMath::Max(BlueCue,Press) : Arrival;
        BreachFlashPlatform=FPlatformTime::Seconds();
        BreachFlashTarget=bBlocked && Volley.WaterIntercept ? Volley.WaterIntercept->Surface : Volley.Target;
        bBreachFlashBlocked=bBlocked;
        bCityDodgeFlash=false;
        if(!bBlocked) BreachDamageTime=BreachFlashPlatform;
        UE_LOG(LogTemp,Display,TEXT("JX_V70 arrival run=%u cue=%s target=%.6f swept=%.6f frame=%.6f frameError=%.6f platform=%.6f"),
            PlaybackRun,*Notes[CueIndex].Id.ToString(),Arrival,Playhead,FrameSongTime,FrameSongTime-Arrival,
            BreachFlashPlatform);
        if(IsEmpoweredGuard(Volley))
        {
            UE_LOG(LogTemp,Display,TEXT("JX_TRANSFER impact run=%u guard=%s arrival=%.6f held=%d perfect=%d hpBefore=%d damage=%d radiusCm=%.3f"),
                PlaybackRun,*Notes[CueIndex].Id.ToString(),Arrival,bBlocked,bPerfect,PlayerHP,bBlocked?0:2,Radius);
        }
        UE_LOG(LogTemp,Display,TEXT("JX_GUARD timing run=%u cue=%s blue=%.6f arrival=%.6f press=%.6f error=%.6f window=%.6f fresh=%d held=%d perfect=%d"),
            PlaybackRun,*Notes[CueIndex].Id.ToString(),BlueCue,Arrival,Press,Error,GuardPerfectWindow(),bFresh,bBlocked,bPerfect);
        if (bSharedGuard)
            UE_LOG(LogTemp,Display,TEXT("JX_GUARD window run=%u cue=%s grade=%d late=%d deadline=%.6f decision=%.6f"),
                PlaybackRun,*Notes[CueIndex].Id.ToString(),int32(Grade),bLateGuard,Deadline,Playhead);
        JudgeBreach(Volley,bBlocked,Grade);
        if(State!=EState::Playing) return;
        const FNote& Note=Notes[CueIndex];
        if(UsesSpaceGuard() && bBlocked && !Note.Attack && !Note.bHeavyOnly)
        {
            GuardCounterCue=CueIndex;
            GuardCounterStart=Arrival;
        }
    }

    for(FBreachVolley& Volley:BreachVolleys)
    {
        if(!Volley.bResolved && !Volley.bStopped) continue;
        StopBossVolleyApproach(Volley,TEXT("cancel"));
        ClearPulseSword(Volley);
        ClearCityMageProjectile(Volley);
        RemoveVolleyVisual(*this,Volley.Ball);
        RemoveVolleyVisual(*this,Volley.Trail);
        RemoveVolleyVisual(*this,Volley.ChargeBand);
        RemoveVolleyVisual(Volley.AstralBoltVisual);
    }
    BreachVolleys.RemoveAll([](const FBreachVolley& Volley){return Volley.bResolved;});
    if (!PulseWakes.IsEmpty()) TickPulseWakes(false);
    if (PulseOptics)
    {
        UProceduralMeshComponent* Waves[2]={};
        int32 N=0;
        for (const FBreachVolley& Shot:BreachVolleys)
            if (UProceduralMeshComponent* Live=Shot.PulseWave.Get())
            {
                Waves[N++]=Live;
                if (N==UE_ARRAY_COUNT(Waves)) break;
            }
        PulseOptics->Update(Playhead,Waves[0],Waves[1]);
    }

    if(GuardCounterCue!=INDEX_NONE && !BreachVolleys.ContainsByPredicate([](const FBreachVolley& Volley)
        {return Volley.bGuardCounterCore;}))
    {
        FBreachVolley Counter;
        if(BuildGuardCounter(GuardCounterCue,GuardCounterStart,Counter))
        {
            BreachVolleys.Add(Counter);
            ReserveAstralAimWindow(Counter);
            UE_LOG(LogTemp,Display,TEXT("JX_FIXED counter song=%d run=%u cue=%s guard=%.6f preview=%.6f target=%.6f deadline=%.6f"),
                Song,PlaybackRun,*Notes[GuardCounterCue].Id.ToString(),Counter.Warning,
                FixedSinglePunchPreviewStart(Counter),FixedSinglePunchTime(Counter),Counter.Fire);
        }
    }

    BreachCoreCue=BreachDefenseCue=INDEX_NONE;
    bBreachTargetVisible=false;
    double EarliestPunch=TNumericLimits<double>::Max();
    double EarliestArrival=TNumericLimits<double>::Max();
    bool bSelectedCanScore=false,bSelectedAuthoredAttack=false;
    for(FBreachVolley& Volley:BreachVolleys)
    {
        Volley.BreachDefensePreview=-1.;
        const FNote& Note=Notes[Volley.Cue];
        const bool bLinkedAttack=Note.Attack && !Note.bHeavyOnly;
        const bool bAuthoredAttack=bLinkedAttack && !Volley.bGuardCounterCore;
        const double PunchTime=Volley.bGuardCounterCore?FixedSinglePunchTime(Volley):Note.Time;
        const bool bDue=PunchTime<=Playhead, bSelectedDue=EarliestPunch<=Playhead;
        const bool bNextPunch=bDue!=bSelectedDue?bDue:(bDue?PunchTime>EarliestPunch:PunchTime<EarliestPunch);
        if(CanPreviewPunch(Volley) && Playhead>=Volley.Warning && Playhead<BreachAttackEnd(Volley) &&
            ((bAuthoredAttack && !bSelectedAuthoredAttack) ||
                (bAuthoredAttack==bSelectedAuthoredAttack && bNextPunch)))
        {
            EarliestPunch=PunchTime;
            BreachCoreCue=Volley.Cue;
            bSelectedAuthoredAttack=bAuthoredAttack;
        }
        if(Volley.bStopped || Volley.bOpeningShot || !Volley.bGuardAimLocked || Volley.LockedWallFace!=INDEX_NONE ||
            IsHeavyTransferCue(Volley))continue;
        const double VisualPreview=ReactionPreviewStart(GuardPerfectCueTime(Volley.Arrival));
        if(Playhead<VisualPreview || (Playhead>=Volley.Arrival && !Volley.bAwaitingLateGuard))continue;
        const double Preview=(Note.ManualBeat!=INDEX_NONE || IsPulseGroveStage())?VisualPreview:
            Note.bManualHeavy?FMath::Max(0.,GuardPerfectCueTime(Volley.Arrival)-MinimumBluePreviewSeconds):
            GuardPreviewAfterActions(Volley.Arrival,bLinkedAttack?Volley.Fire:Volley.Warning);
        Volley.BreachDefensePreview=VisualPreview;
        if(Playhead<Preview)continue;
        const bool bCanScore=bSharedGuard ? Playhead<=GuardInputDeadline(Volley.Arrival)+FJXPunchTiming::Tolerance
            : Playhead<=GuardPerfectCueTime(Volley.Arrival)+GuardPerfectWindow();
        if((bSelectedCanScore && !bCanScore) ||
            (bCanScore==bSelectedCanScore && Volley.Arrival>=EarliestArrival)) continue;
        bSelectedCanScore=bCanScore;
        EarliestArrival=Volley.Arrival;
        BreachDefenseCue=Volley.Cue;
        BreachTarget=Volley.Target;
        BreachArrivalTime=Volley.Arrival;
        BreachPreviewStart=VisualPreview;
        CueWall=Volley.Face;
        bBreachTargetVisible=true;
    }
    // An upcoming punch can share the preview with a live shield. Do not
    // suppress the blue input (and its press sound) while the next core queues.
    if(bBreachTargetVisible && !IsPulseGroveStage() && Notes[BreachDefenseCue].ManualBeat==INDEX_NONE &&
        BreachVolleys.ContainsByPredicate([&](const FBreachVolley& Volley)
    {
        return Volley.Cue==BreachCoreCue && Playhead>=
            (Volley.bGuardCounterCore?FixedSinglePunchPreviewStart(Volley):Volley.Warning) && Playhead<BreachAttackEnd(Volley);
    }))
    {
        BreachDefenseCue=INDEX_NONE;
        bBreachTargetVisible=false;
    }
}

void AJXWallConcert::OnBreachShieldHit()
{
    Feedback=AttackGuide().Blocked;
    FeedbackTime=Playhead;
    UE_LOG(LogTemp,Display,TEXT("JX_BREACH shield run=%u songTime=%.6f hp=%d points=0"),
        PlaybackRun,Playhead,BossHP);
}

void AJXWallConcert::OnBreachCoreHit(double HitTime,const FOutgoingShot& Shot,bool bCoreContact)
{
    const bool bCity=IsCityPrototype();
    const bool bPulse=IsPulseGroveStage();
    const bool bRecordedRound=HasManualBreachOpening();
    if((bRecordedRound || bPulse) && !Shot.bOnBeat)
    {
        Feedback=AttackGuide().Missed;
        FeedbackTime=HitTime;
        return;
    }
    const int32 Hand=Shot.Hand;
    const auto Matches=[&](const FBreachVolley& Candidate,int32 CueIndex)
    {
        return Candidate.Cue==CueIndex && Notes.IsValidIndex(CueIndex) && !Candidate.bInterrupted &&
            !Candidate.bLaunched && !Candidate.bResolved && !Candidate.bOpeningShot &&
            HitTime>=Candidate.Warning && HitTime<BreachAttackEnd(Candidate) &&
            (Notes[CueIndex].Attack || Candidate.bGuardCounterCore);
    };
    FBreachVolley* Volley=nullptr;
    if((bCity || bPulse) && Shot.bOnBeat)
        Volley=BreachVolleys.FindByPredicate([&](const FBreachVolley& Candidate){return Matches(Candidate,Shot.Cue);});
    const auto IsManualYellow=[&](int32 Cue)
    {
        return bCity && Notes.IsValidIndex(Cue) && ManualBeats.IsValidIndex(Notes[Cue].ManualBeat) &&
            ManualBeats[Notes[Cue].ManualBeat].Lane==1;
    };
    // A retry of an already completed authored yellow cannot spend a different cue's score.
    const bool bBoundPulseCue=bPulse && Shot.bOnBeat && Notes.IsValidIndex(Shot.Cue);
    if(!Volley && !bBoundPulseCue && !bRecordedRound && !GetAstralBoss() && !(Shot.bOnBeat && IsManualYellow(Shot.Cue)))
        Volley=BreachVolleys.FindByPredicate([&](const FBreachVolley& Candidate){return Matches(Candidate,BreachCoreCue);});
    if(!Volley)
    {
        // A second on-beat City fist may reach the exposed body after its
        // single has scored. Keep the first grade instead of reporting a block.
        if(!(bCity && Song==0 && Shot.bOnBeat && ScoredShotNotes.Contains(Shot.Cue)))
            OnBreachShieldHit();
        return;
    }

    const int32 CueIndex=Volley->Cue;
    const FNote& Note=Notes[CueIndex];
    const bool bDouble=bCity?IsHeavyCoreCharge(*Volley):bPulse && IsHeavyTransferCue(*Volley);
    const bool bCancelsVolley=bDouble || (!bCity && !Volley->bStopped);
    if(bDouble)
    {
        if(Hand<0 || Hand>=2) return;
        if(Volley->CityCoreHands && HitTime<Volley->CityCoreFirstHit) return;
        #if PLATFORM_ANDROID
        // Pair on input, not the changing travel time of two projectiles.
        if(Volley->CityCoreHands && FMath::Abs(Shot.Calibrated-Volley->FirstPairInput)>JXXRInteraction::PairSeconds+FJXPunchTiming::Tolerance) return;
#else
        if(HitTime-Volley->CityCoreFirstHit>CityComboWindowSeconds) Volley->CityCoreHands=0;
#endif
        const uint8 HandBit=static_cast<uint8>(1u<<Hand);
        if(Volley->CityCoreHands&HandBit) return;
        if(!Volley->CityCoreHands)
        {
            Volley->CityCoreFirstHit=HitTime;
#if PLATFORM_ANDROID
            Volley->FirstPairInput=Shot.Calibrated;
            // Only a confirmed first hit may prolong a transfer. Never postpone
            // a real projectile, the next required action or the end of audio.
            if(IsHeavyTransferCue(*Volley) && Volley->AttackEnd>=0.)
            {
                double Until=Shot.Raw+JXXRInteraction::PairSeconds+DoubleContactReserve;
                if(Track) Until=FMath::Min(Until,Track->Seconds());
                // Response is a transfer marker, not an input. Subtracting
                // the old action switch buffer here cut off an in-flight fist.
                for(int32 Next=CueIndex+1;Notes.IsValidIndex(Next);++Next)
                {
                    if(Notes[Next].bHeavyOnly || Notes[Next].Time<=Note.Time) continue;
                    Until=FMath::Min(Until,Notes[Next].Time-.04);
                    break;
                }
                if(Until>Volley->Fire)
                {
                    Volley->Fire=Volley->AttackEnd=Until;
                    if(Note.bPulseDouble) Volley->Arrival=Until;
                }
            }
#endif
        }
        Volley->CityCoreHands|=HandBit;
        const bool bComplete=Volley->CityCoreHands==3u;
        CityCoreHitCount=bComplete?2:1;
        const bool bNewScore=(Volley->CityCoreScoredHands&HandBit)==0;
        if(bNewScore)
        {
            Volley->CityCoreScoredHands|=HandBit;
            ScoreCityBossHit(CueIndex,Shot,HitTime,bCoreContact);
        }
        UE_LOG(LogTemp,Display,TEXT("%s core run=%u cue=%s hand=%d contact=%.6f mask=%u seconds=%.6f launch=%.6f scored=%d combo=%d coreContact=%d"),
            bPulse?TEXT("JX_PULSE"):TEXT("JX_CITY"),PlaybackRun,*Note.Id.ToString(),Hand,HitTime,unsigned(Volley->CityCoreHands),HitTime-Volley->CityCoreFirstHit,
            Volley->Fire,bNewScore,bComplete,bCoreContact);
        if(!bComplete)
        {
            Feedback=bNewScore?FString(TEXT("核心 1/2  ·  "))+Feedback:FString(TEXT("核心 1/2"));
            FeedbackTime=HitTime;
            return;
        }
    }
    Volley->bInterrupted=true;
    if(bPulse || IsManualYellow(CueIndex))ScoredShotNotes.Add(CueIndex);
    if(UStaticMeshComponent* Ball=Volley->Ball.Get())Ball->SetVisibility(false);
    if(UStaticMeshComponent* Trail=Volley->Trail.Get())Trail->SetVisibility(false);
    RemoveVolleyVisual(Volley->AstralBoltVisual);
    if(BreachCoreCue==CueIndex)
    {
        BreachCoreCue=INDEX_NONE;
        if(IsManualYellow(CueIndex) && ChargeCore->IsVisible())
        {
            // Other physical punches may contact this same visible body before the next game tick.
            // Keep it exposed only if another authored yellow is already in its own open window.
            double Closest=TNumericLimits<double>::Max();
            for(const FBreachVolley& Next:BreachVolleys)
            {
                if(!IsManualYellow(Next.Cue) || !Matches(Next,Next.Cue) || !CanPreviewPunch(Next))continue;
                const FNote& NextNote=Notes[Next.Cue];
                if(HitTime<ChargeOpenTime(BreachAttackPreview(NextNote),NextNote.Time,BreachAttackEnd(Next),
                    GetPunchTiming().Early,true))continue;
                const double Distance=FMath::Abs(NextNote.Time-HitTime);
                if(Distance<Closest){Closest=Distance;BreachCoreCue=Next.Cue;}
            }
        }
        if(BreachCoreCue==INDEX_NONE)ChargeCore->SetVisibility(false);
    }
    if(bCancelsVolley)
    {
        UE_LOG(LogTemp,Display,TEXT("JX_BREACH interrupt run=%u cue=%s face=%d target=%.6f contact=%.6f cancelledFire=%.6f platform=%.6f"),
            PlaybackRun,*Note.Id.ToString(),Volley->Face,Note.Time,HitTime,Volley->Fire,FPlatformTime::Seconds());
    }
    else
    {
        const double Reference=bCity?FixedSinglePunchTime(*Volley):Note.Time;
        UE_LOG(LogTemp,Display,TEXT("JX_BREACH core run=%u cue=%s target=%.6f contact=%.6f platform=%.6f coreContact=%d"),
            PlaybackRun,*Note.Id.ToString(),Reference,HitTime,FPlatformTime::Seconds(),bCoreContact);
    }
    if(bDouble) AwardCityCombo(CueIndex,HitTime,ImpactFlash->GetComponentLocation());
    else if(bCity || bPulse)ScoreCityBossHit(CueIndex,Shot,HitTime,bCoreContact);
    else OnPhysicalBossHit(Shot,CueIndex);
    if(!bCity && !bDouble && State==EState::Playing && bCancelsVolley) Feedback=TEXT("打断蓄力  ·  ")+Feedback;
}
