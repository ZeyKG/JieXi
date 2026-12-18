#include "JXWallConcert.h"

#include "Animation/AnimSequenceBase.h"
#include "Algo/BinarySearch.h"
#include "Animation/AnimSequence.h"
#include "JXPulseFlightAnim.h"
#include "Animation/SkeletalMeshActor.h"
#include "AnimNotify_PlayNiagaraEffect.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/PlayerController.h"
#include "JXFractureRoom.h"
#include "JXPulseAttackLibrary.h"
#include "JXPulseRoute.h"
#include "JXPulseWard.h"
#include "JXKatanaSwing.h"
#include "JXKatanaWave.h"
#include "JXKatanaOptics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "ProceduralMeshComponent.h"
#include "NiagaraSystem.h"
#include "TimerManager.h"

namespace
{
constexpr double TorsoOffset = 26.;

double SwordTravelBeats(double Period)
{
    return Period * FMath::CeilToInt(.72 / Period);
}

}

double AJXWallConcert::PulseSwordFireTime(double Beat) const
{
    const double Period = 60. / FMath::Clamp(LocalBPM, 30., 300.);
    const int32 Previous = Algo::UpperBound(PulseBeatTimes, Beat - .72) - 1;
    if (PulseBeatTimes.IsValidIndex(Previous) && PulseBeatTimes[Previous] >= Beat - PulseSwordMaxTravelSeconds)
        return PulseBeatTimes[Previous];
    return FMath::Max(0., Beat - FMath::Min(SwordTravelBeats(Period), PulseSwordMaxTravelSeconds));
}

bool AJXWallConcert::PreparePulseBoss()
{
    PulseStrikes.Reset();
    PulsePlaybackClips.Reset();
    PulseRoute.Reset();
    PulseStrikeCue=PulseStrikeIndex=INDEX_NONE;
    bPulseStrikeReleased=false;
    PulseLastTime=PulseRecoveryEnd=0.;

    PulseAttackLibrary=LoadObject<UJXPulseAttackLibrary>(nullptr,TEXT(
        "/Game/BetweenWorlds/WyrScene/Characters/TripoSamurai/Boss/RhythmSwordFX/DA_PulseAttackLibrary.DA_PulseAttackLibrary"));
    if (!PulseAttackLibrary || !JXKatana::LoadLight(PulseWaveMaterials)) return false;
    auto* Mesh=CastChecked<ASkeletalMeshActor>(Boss)->GetSkeletalMeshComponent();
    const USkeleton* Skeleton=Mesh->GetSkeletalMeshAsset()->GetSkeleton();
    const TCHAR* Poses[]={TEXT("FlyingIdle"),TEXT("FlyingLeft"),TEXT("FlyingRight"),TEXT("FlyingFront"),TEXT("FlyingBack"),
        TEXT("HitFront"),TEXT("HitBack"),TEXT("HitLeft"),TEXT("HitRight"),TEXT("HitDown"),TEXT("DownIdle")};
    static_assert(UE_ARRAY_COUNT(Poses)==FJXPulseRoute::PoseCount);
    for (const TCHAR* Suffix:Poses)
    {
        const FString Path=FString::Printf(TEXT("/Game/BOSS/B3/Flight/A_Wyr_%s.A_Wyr_%s"),Suffix,Suffix);
        UAnimSequence* Clip=LoadObject<UAnimSequence>(nullptr,*Path);
        if (!Clip || Clip->GetSkeleton()!=Skeleton || Clip->GetPlayLength()<=0.) return false;
        PulsePlaybackClips.Add(Clip);
    }
    const TCHAR* Actions[]={TEXT("01"),TEXT("02"),TEXT("03"),TEXT("04"),TEXT("05"),TEXT("06"),TEXT("_Dash"),TEXT("_down")};
    static_assert(UE_ARRAY_COUNT(Actions)==FJXPulseRoute::NormalCount+FJXPulseRoute::HeavyCount);
    for (const TCHAR* Suffix:Actions)
    {
        const FName Name(*FString::Printf(TEXT("A_Boss_Flying_attack%s"),Suffix));
        const auto* Found=PulseAttackLibrary->AttackAnimations.FindByPredicate([Name](const UAnimSequenceBase* Seq)
            { return Seq && Seq->GetFName()==Name; });
        if (!Found || (*Found)->GetSkeleton()!=Skeleton) return false;
        UAnimSequenceBase* Clip=Found->Get();
        const int32 Before=PulseStrikes.Num();
        for (const FAnimNotifyEvent& Event:Clip->Notifies)
        {
            auto* Notify=Cast<UAnimNotify_PlayNiagaraEffect>(Event.Notify);
            if (!Notify || !Notify->Template || Notify->Attached) continue;
            const double Time=Event.GetTriggerTime();
            PulseStrikes.Add({Clip,Notify,Time,JXKatana::SampleSwing(*Mesh,*Clip,Time)});
            break;
        }
        if (PulseStrikes.Num()==Before) return false;
    }

    GetWorldTimerManager().ClearAllTimersForObject(Boss);
    Boss->SetActorTickEnabled(false);
    Mesh->bPauseAnims=false;
    Mesh->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    Mesh->AddTickPrerequisiteActor(this);
    Mesh->SetAnimInstanceClass(UJXPulseFlightAnim::StaticClass());
    if (!Cast<UJXPulseFlightAnim>(Mesh->GetAnimInstance())) return false;
    PulseWard=MakeShared<FJXPulseWard>();
    if (!PulseWard->Start(*this,*Mesh))
    {
        PulseWard.Reset();
        UE_LOG(LogTemp,Error,TEXT("Failed to prepare Pulse Grove ward"));
        return false;
    }
    PulseRoute=MakeShared<FJXPulseRoute>();
    PulseOptics=MakeShared<JXKatana::FOptics>();
    if (!PulseOptics->Start(*this,*Mesh)) PulseOptics.Reset();
    // Exercise the procedural vertex factory during setup. On a cold cache
    // loading the materials alone can leave the first release undrawn.
    if (APlayerController* PC=GetWorld()->GetFirstPlayerController())
    {
        FVector Eye;
        FRotator View;
        PC->GetPlayerViewPoint(Eye,View);
        auto* Warm=JXKatana::CreateWave(*this,PulseWaveMaterials,0,0,Eye+View.Vector()*85.,
            FRotationMatrix::MakeFromY(-View.Vector()).ToQuat());
        JXKatana::SetLight(*Warm,0.,0.,0.);
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle,FTimerDelegate::CreateWeakLambda(Warm,[Warm]()
        {
            if (AActor* Owner=Warm->GetOwner()) JXKatana::RemoveWave(*Owner,Warm);
        }),1.2f,false);
    }
    UE_LOG(LogTemp,Display,TEXT("JX_PULSE library ready bpm=%.3f offset=%.6f strikes=%d poses=%d effects=%d"),
        LocalBPM,LocalOffset,PulseStrikes.Num(),PulsePlaybackClips.Num(),PulseWaveMaterials.Num());
    return true;
}

void AJXWallConcert::StartPulseStrike(const FBreachVolley& Volley)
{
    PulseStrikeIndex=PulseRoute->Draw(IsEmpoweredGuard(Volley) || Notes[Volley.Cue].bHeavyOnly);
    PulseStrikeCue=Volley.Cue;
    bPulseStrikeReleased=false;
    PulseWindupStart=FMath::Min(Playhead,Volley.Fire);
    PulseRoute->ReleasedAt=Volley.Fire;
    const auto& Strike=PulseStrikes[PulseStrikeIndex];
    PulseRecoveryEnd=Volley.Fire+FMath::Clamp(.73*(Strike.Clip->GetPlayLength()-Strike.ReleaseTime),.62,1.34);
}

void AJXWallConcert::PlayPulseHit(const FVector& ContactPoint,const FVector& Travel,bool bProxy)
{
    if (!PulseRoute || !Boss) return;
    auto* Body=CastChecked<ASkeletalMeshActor>(Boss)->GetSkeletalMeshComponent();
    const FVector L=Body->GetSocketLocation(TEXT("upperarm_l"));
    const FVector R=Body->GetSocketLocation(TEXT("upperarm_r"));
    // A scored target-sphere or proxy contact is measured in its own
    // unbanked frame. Physical hits use the animated torso, including turns.
    const FVector Left=bProxy?Boss->GetActorForwardVector():(L-R).GetSafeNormal2D(1.,Boss->GetActorForwardVector());
    const FVector Face=FVector::CrossProduct(FVector::UpVector,Left);
    const FVector Center=bProxy?ChargeCore->GetComponentLocation():Body->GetSocketLocation(TEXT("spine_02"));
    auto& Route=*PulseRoute;
    Route.Reaction=FJXPulseRoute::HitSide(ContactPoint-Center,Left,Face,Travel,bProxy?23.:9.*Body->GetComponentScale().GetAbsMax());
    Route.ReactionAt=FMath::Max(PulseLastTime,Playhead);
    ++Route.ReactionSerial;
    auto* Clip=PulsePlaybackClips[Route.Reaction].Get();
    CastChecked<UJXPulseFlightAnim>(Body->GetAnimInstance())->SetFlightPose(Clip,0.,Route.ReactionAt,.055,-Route.ReactionSerial);
    UE_LOG(LogTemp,Display,TEXT("JX_FLIGHT contact time=%.4f clip=%s proxy=%d offset=%s"),
        Route.ReactionAt,*Clip->GetName(),bProxy,*(ContactPoint-Center).ToString());
}

void AJXWallConcert::TickPulseBoss()
{
    if (!Boss || !PulseRoute || PulseStrikes.IsEmpty()) return;
    auto& Route=*PulseRoute;
    const double Now=FMath::Max(PulseLastTime,Playhead);
    const double Delta=Now-PulseLastTime;
    PulseLastTime=Now;
    const FBreachVolley* Next=nullptr;
    double Focus=0.;
    double PendingHeavyUntil=-1.;
    for (const FBreachVolley& V:BreachVolleys)
    {
        if (CanPreviewPunch(V))
        {
            Focus=FMath::Max(Focus,1.-FMath::SmoothStep(.24,.87,FMath::Abs(Now-FixedSinglePunchTime(V))));
            if (IsHeavyTransferCue(V)) PendingHeavyUntil=FMath::Max(PendingHeavyUntil,BreachAttackEnd(V));
        }
        if (V.bLaunched || V.bResolved || V.bStopped || V.bInterrupted || V.bGuardCounterCore || Notes[V.Cue].Attack) continue;
        if (!Next || V.Fire<Next->Fire) Next=&V;
    }
    if (OutgoingShots.ContainsByPredicate([](const FOutgoingShot& S){return S.bActive && S.bOnBeat;})) Focus=1.;
    Route.Fly(*Boss,BreachBodyAnchor(),Now,Delta,Focus);
    auto* Mesh=CastChecked<ASkeletalMeshActor>(Boss)->GetSkeletalMeshComponent();
    auto* Anim=CastChecked<UJXPulseFlightAnim>(Mesh->GetAnimInstance());
    // Wait for a pending two-hand judgement when it determines this attack.
    // The chart always owns the actual release, even on a frame hitch.
    if (Next && Now>=Next->Fire-PulseSwordWindupSeconds && Now>=FMath::Min(PendingHeavyUntil,Next->Fire) &&
        (Next->Cue!=PulseStrikeCue || (PulseStrikeIndex>=FJXPulseRoute::NormalCount)!=(IsEmpoweredGuard(*Next)||Notes[Next->Cue].bHeavyOnly)))
        StartPulseStrike(*Next);
    const bool Winding=Next && PulseStrikeCue==Next->Cue && !bPulseStrikeReleased;
    if (Route.Reaction!=INDEX_NONE)
    {
        auto* Reaction=PulsePlaybackClips[Route.Reaction].Get();
        const double Age=Now-Route.ReactionAt;
        if (Age<Reaction->GetPlayLength()-.08 && (!Winding || (Age<.18 && Next->Fire-Now>.23)))
        {
            Anim->SetFlightPose(Reaction,Age,Now,.055,-Route.ReactionSerial);
            return;
        }
        Route.Reaction=INDEX_NONE;
    }
    if (Winding || (bPulseStrikeReleased && Now<PulseRecoveryEnd))
    {
        const FPulseStrike& Strike=PulseStrikes[PulseStrikeIndex];
        const double Fire=Route.ReleasedAt;
        const double Sample=Winding?
            Strike.ReleaseTime*FMath::Clamp((Now-PulseWindupStart)/FMath::Max(.001,Fire-PulseWindupStart),0.,1.):
            FMath::Lerp(Strike.ReleaseTime,double(Strike.Clip->GetPlayLength()),FMath::Clamp((Now-Fire)/(PulseRecoveryEnd-Fire),0.,1.));
        Anim->SetFlightPose(Strike.Clip.Get(),Sample,Now,FMath::Clamp(.33*(Fire-PulseWindupStart),.055,.14),1+PulseStrikeCue);
        return;
    }
    PulseStrikeCue=INDEX_NONE;
    bPulseStrikeReleased=false;
    Anim->SetFlightPose(PulsePlaybackClips[Route.Locomotion].Get(),Route.MotionTime,Now,.23,0,true);
}

void AJXWallConcert::LaunchPulseSword(FBreachVolley& Volley)
{
    if (PulseStrikeCue!=Volley.Cue || (PulseStrikeIndex>=FJXPulseRoute::NormalCount)!=(IsEmpoweredGuard(Volley)||Notes[Volley.Cue].bHeavyOnly))
        StartPulseStrike(Volley);
    bPulseStrikeReleased=true;
    PulseRoute->Reaction=INDEX_NONE;
    const FPulseStrike& Strike=PulseStrikes[PulseStrikeIndex];
    auto* Mesh=CastChecked<ASkeletalMeshActor>(Boss)->GetSkeletalMeshComponent();
    const UAnimNotify_PlayNiagaraEffect* Release=Strike.Release.Get();
    CastChecked<UJXPulseFlightAnim>(Mesh->GetAnimInstance())->SetFlightPose(
        Strike.Clip.Get(),Strike.ReleaseTime,PulseLastTime,.08,1+PulseStrikeCue);
    if (!Volley.bOpeningShot && Volley.LockedWallFace==INDEX_NONE)
        Volley.Target=BreachBodyAnchor()-FVector::UpVector*(Volley.bHeadTarget?0.:TorsoOffset);
    if (!Release->SocketName.IsNone()) Mesh->RefreshBoneTransforms();
    const FTransform Socket = Mesh->GetSocketTransform(Release->SocketName);
    Volley.Origin = Volley.Previous = Socket.TransformPosition(Release->LocationOffset);
    if (!Volley.bOpeningShot && !Room->TraceWallSegment(Volley.Origin, Volley.Target, Volley.Face, Volley.Crossing))
        Volley.Crossing = Volley.Origin;
    if (Volley.LockedWallFace != INDEX_NONE)
    {
        int32 Face;
        FVector Contact;
        float Fraction;
        if (Room->SweepStructure(Volley.Origin, Volley.Target, BreachBallRadius(Volley), Face, Contact, Fraction))
        {
            Volley.LockedWallFace = Face;
            Volley.LockedWallTime = FMath::Lerp(Volley.Fire, Volley.Arrival, double(Fraction));
        }
    }

    const FVector Direction = (Volley.Target - Volley.Origin).GetSafeNormal();
    const FQuat AuthoredRotation = Socket.GetRotation() * Release->RotationOffset.Quaternion();
    const FVector Plane = Mesh->GetComponentTransform().TransformVectorNoScale(Strike.SwingNormal);
    const FVector Tangent = Plane ^ Direction;
    const FQuat AuthoredAim = FQuat::FindBetweenNormals(AuthoredRotation.GetAxisY(), Direction) * AuthoredRotation;
    const FQuat Aim = Tangent.SizeSquared()>.008 ? FRotationMatrix::MakeFromYX(Direction,Tangent).ToQuat() : AuthoredAim;
    const bool bHeavy = IsEmpoweredGuard(Volley) || Notes[Volley.Cue].bHeavyOnly;
    // The sampled swing plane fixes the cut, but leaves two possible sides
    // for the convex edge. Make it lead the apparent motion towards contact.
    // Freeze that choice for the entire flight, including both VR eyes.
    FVector Eye=BreachBodyAnchor();
    FRotator Look;
    if (const APlayerController* PC=GetWorld()->GetFirstPlayerController()) PC->GetPlayerViewPoint(Eye,Look);
    const double Facing=((Volley.Target-Eye) | Aim.GetAxisZ())<0. ? -1. : 1.;
    Volley.PulseWave=JXKatana::CreateWave(*this,PulseWaveMaterials,PulseStrikeIndex,Volley.Cue,Volley.Origin,Aim,Facing);
    UpdatePulseSword(Volley,Volley.Origin,0.);
    UE_LOG(LogTemp, Display, TEXT("JX_PULSE sword run=%u cue=%s clip=%s fx=%d heavy=%d opening=%d fire=%.6f arrival=%.6f origin=%s target=%s katana=%d swing=%s fallback=%d"),
        PlaybackRun, *Notes[Volley.Cue].Id.ToString(), *Strike.Clip->GetName(), Volley.PulseWave->GetNumSections(),
        bHeavy, Volley.bOpeningShot, Volley.Fire, Volley.Arrival, *Volley.Origin.ToString(), *Volley.Target.ToString(),
        PulseStrikeIndex,*Aim.GetAxisX().ToString(),Tangent.SizeSquared()<=.008);
}

void AJXWallConcert::UpdatePulseSword(FBreachVolley& Volley, const FVector& Position, double Alpha)
{
    UProceduralMeshComponent* Mesh=Volley.PulseWave.Get();
    if (!Mesh) return;
    const double Age=Alpha*(Volley.Arrival-Volley.Fire);
    const double Remaining=FVector::Dist(Position,Volley.Target);
    const bool bHeavy=IsEmpoweredGuard(Volley) || Notes[Volley.Cue].bHeavyOnly;
    // Both cuts ease back to the same span and emission near the headset.
    const double FlightBoost=FMath::SmoothStep(137.,420.,Remaining);
    const double Span=FMath::Lerp(1.30,bHeavy ? 2.45 : 1.85,FlightBoost);
    const double Emission=FMath::Lerp(1.,bHeavy ? 3.20 : 2.,FlightBoost);
    const double Size=Span*(.70+.30*FMath::SmoothStep(0.,.13,Age));
    const double Radius=Size*FMath::Min(195.,37.+.255*Remaining);
    Mesh->SetWorldLocation(Position);
    Mesh->SetWorldScale3D(FVector(Radius));
    const double Light=FMath::SmoothStep(12.,137.,Remaining);
    const double Speed=FVector::Distance(Volley.Target,Volley.Origin)/FMath::Max(.001,Volley.Arrival-Volley.Fire);
    JXKatana::UpdateFlight(*Mesh,Age,Alpha,FVector::Distance(Position,Volley.Origin),Speed);
    if (auto* MID=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(JXKatana::Edge)))
    {
        static const FName Radiance(TEXT("Radiance"));
        MID->SetScalarParameterValue(Radiance,float(Emission));
    }
    JXKatana::SetLight(*Mesh,Age,Light,1.-Light);
    if (Alpha>=1.)
    {
        PulseWakes.Add({Volley.PulseWave,Volley.Fire,Volley.Arrival});
        Volley.PulseWave.Reset();
    }
}

void AJXWallConcert::TickPulseWakes(bool bClear)
{
    for (int32 I=PulseWakes.Num()-1; I>=0; --I)
    {
        const FPulseWake& Wake=PulseWakes[I];
        UProceduralMeshComponent* Mesh=Wake.Mesh.Get();
        const double Age=Playhead-Wake.Arrival;
        constexpr double WindSeconds=.26;
        if (bClear || !Mesh || Age>=WindSeconds)
        {
            JXKatana::RemoveWave(*this,Mesh);
            PulseWakes.RemoveAtSwap(I);
            continue;
        }
        const double Dissolve=FMath::Clamp(Age/WindSeconds,0.,1.);
        JXKatana::SetLight(*Mesh,Playhead-Wake.Fire,0.,1.-Dissolve);
    }
}

void AJXWallConcert::ClearPulseSword(FBreachVolley& Volley)
{
    JXKatana::RemoveWave(*this,Volley.PulseWave.Get());
    Volley.PulseWave.Reset();
}
