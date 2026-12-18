#include "JXPulseFlightAnim.h"

#include "Animation/AnimationPoseData.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimNotifyQueue.h"
#include "Animation/AnimNotifies/AnimNotifyState_Trail.h"
#include "Animation/AnimSequenceBase.h"
#include "AnimNotify_PlayNiagaraEffect.h"
#include "BoneContainer.h"
#include "Components/SkeletalMeshComponent.h"
#include "NiagaraSystem.h"
#include "Particles/ParticleSystem.h"
#include "UObject/UObjectGlobals.h"

// Retain the last evaluated pose in compact local space. When interrupted, the
// next transition starts from the visible blend, including its velocity. This
// keeps the cost independent of how often the player interrupts a move.
struct FJXPulseFlightAnimProxy final : FAnimInstanceProxy
{
    explicit FJXPulseFlightAnimProxy(UAnimInstance* Owner) : FAnimInstanceProxy(Owner) {}

    void AddReferencedObjects(UAnimInstance* Instance, FReferenceCollector& Collector) override
    {
        FAnimInstanceProxy::AddReferencedObjects(Instance,Collector);
        Collector.AddReferencedObject(SampleClip,Instance);
    }

    void PreUpdate(UAnimInstance* Instance, float DeltaSeconds) override
    {
        FAnimInstanceProxy::PreUpdate(Instance,DeltaSeconds);
        const auto* Request = CastChecked<UJXPulseFlightAnim>(Instance);
        UAnimSequenceBase* Clip = Request->FlightClip.Get();
        USkeletalMeshComponent* Body = Instance->GetSkelMeshComponent();
        // Positive motion IDs are the eight attacks. The detached wave now
        // provides their silhouette, so do not paint a second arc at the wrist.
        if (!Clip || !Body || Request->bFlightLoop || Request->FlightMotionID>0) return;

        // Keep only the authored cosmetic state in UE's queue. The engine
        // dispatches Begin/Tick/End, including End when a hit interrupts it.
        TArray<FAnimNotifyEventReference> States;
        for (const FAnimNotifyEvent& Event : Clip->Notifies)
        {
            const auto* Trail = Cast<UAnimNotifyState_Trail>(Event.NotifyStateClass);
            if (!Trail || !Trail->PSTemplate) continue;
            if (Request->FlightSample<Event.GetTriggerTime() || Request->FlightSample>=Event.GetEndTriggerTime()) continue;
            if (Body->DoesSocketExist(Trail->FirstSocketName) && Body->DoesSocketExist(Trail->SecondSocketName))
                States.Emplace(&Event,Clip);
        }
        if (!States.IsEmpty()) AddAnimNotifies(States,1.f);
    }

    void PreEvaluateAnimation(UAnimInstance* Instance) override
    {
        FAnimInstanceProxy::PreEvaluateAnimation(Instance);
        // This also runs for explicit socket refreshes between mesh ticks.
        const auto* Request = CastChecked<UJXPulseFlightAnim>(Instance);
        SampleClip = Request->FlightClip;
        LocalTime = Request->FlightSample;
        SongTime = Request->FlightClock;
        Revision = Request->FlightRevision;
        BlendTime = Request->FlightBlend;
        bLoopingSample = Request->bFlightLoop;
    }

    bool Evaluate(FPoseContext& Output) override
    {
        if (!SampleClip) return false;
        Output.ResetToRefPose();
        FAnimationPoseData Data(Output);
        SampleClip->GetAnimationPose(Data,FAnimExtractContext(LocalTime,false,{},bLoopingSample));
        FCompactPose& Pose = Output.Pose;
        const FBoneContainer& Bones = Pose.GetBoneContainer();
        // Actor flight owns translation. Keep the authored twists and bank.
        const FCompactPoseBoneIndex Root(0);
        Pose[Root].SetTranslation(Bones.GetRefPoseTransform(Root).GetTranslation());

        const double Step = SongTime - LastSampleTime;
        if (Step<0. || Bones.GetSerialNumber()!=BoneSerial || Pose.GetNumBones()!=Joints.Num())
        {
            // A compact bone index can point at a different joint after an LOD change.
            BoneSerial = Bones.GetSerialNumber();
            Joints.Reset(Pose.GetNumBones());
            Joints.AddDefaulted(Pose.GetNumBones());
            for (FCompactPoseBoneIndex Index : Pose.ForEachBoneIndex())
                Joints[Index.GetInt()].Last = Pose[Index];
            LastCurves.CopyFrom(Output.Curve);
            LastSampleTime = SongTime;
            LastRevision = Revision;
            TransitionLength = 0.;
            return true;
        }

        if (Revision!=LastRevision)
        {
            LastRevision = Revision;
            TransitionBegin = LastSampleTime;
            TransitionLength = BlendTime;
            OutgoingCurves.CopyFrom(LastCurves);
            for (FJoint& J : Joints)
            {
                J.From = J.Last;
                J.Incoming = J.From.GetRotation();
                J.Linear = J.LastLinear;
                J.Angular = J.LastAngular;
            }
        }

        const double Age = SongTime - TransitionBegin;
        if (Age<TransitionLength)
        {
            const double X = Age/TransitionLength;
            const double W = X*X*(3.-2.*X);
            // Extrapolate only the outgoing pose, slowing to rest through the blend.
            // The incoming action stays aligned with its exact sample on the music clock.
            const double Coast = Age*(1.-.5*X);
            for (FCompactPoseBoneIndex Index : Pose.ForEachBoneIndex())
            {
                FJoint& J = Joints[Index.GetInt()];
                FTransform& P = Pose[Index];
                const FQuat Q = FQuat::MakeFromRotationVector(J.Angular*Coast)*J.From.GetRotation();
                // Flying_attack_down rolls the pelvis beyond 180 degrees. Keep
                // the sign continuous across samples instead of reversing the
                // blend arc mid-spin. Avoid the antipodal full-path singularity.
                FQuat Target = P.GetRotation();
                Target.EnforceShortestArcWith(J.Incoming);
                J.Incoming = Target;
                P.SetRotation((Q | Target) < -.9999 ? FQuat::Slerp(Q,Target,W)
                                                    : FQuat::SlerpFullPath(Q,Target,W));
                P.SetTranslation(FMath::Lerp(J.From.GetTranslation()+J.Linear*Coast,P.GetTranslation(),W));
                P.SetScale3D(FMath::Lerp(J.From.GetScale3D(),P.GetScale3D(),W));
            }
            Output.Curve.LerpTo(OutgoingCurves,float(1.-W));
        }

        for (FCompactPoseBoneIndex Index : Pose.ForEachBoneIndex())
        {
            FJoint& J = Joints[Index.GetInt()];
            const FTransform& P = Pose[Index];
            // Explicit refreshes and paused frames must not erase the previous velocity.
            if (Step>UE_DOUBLE_SMALL_NUMBER)
            {
                FQuat Delta = P.GetRotation()*J.Last.GetRotation().Inverse();
                Delta.EnforceShortestArcWith(FQuat::Identity);
                J.LastAngular = (Delta.ToRotationVector()/Step).GetClampedToMaxSize(12.);
                J.LastLinear = ((P.GetTranslation()-J.Last.GetTranslation())/Step).GetClampedToMaxSize(220.);
            }
            J.Last = P;
        }
        LastCurves.CopyFrom(Output.Curve);
        LastSampleTime = SongTime;
        return true;
    }

private:
    struct FJoint
    {
        FTransform Last, From;
        FQuat Incoming = FQuat::Identity;
        FVector LastLinear = FVector::ZeroVector, LastAngular = FVector::ZeroVector;
        FVector Linear = FVector::ZeroVector, Angular = FVector::ZeroVector;
    };
    TObjectPtr<UAnimSequenceBase> SampleClip = nullptr;
    double LocalTime = 0., SongTime = 0., BlendTime = 0.;
    double LastSampleTime = -1., TransitionBegin = 0., TransitionLength = 0.;
    bool bLoopingSample = false;
    uint32 Revision = 0, LastRevision = 0;
    uint16 BoneSerial = 0;
    TArray<FJoint> Joints;
    FBlendedHeapCurve LastCurves, OutgoingCurves;
};

void UJXPulseFlightAnim::SetFlightPose(UAnimSequenceBase* Clip,double ClipSeconds,double ClockSeconds,
    double BlendSeconds,int32 MotionID,bool bLoop)
{
    check(IsInGameThread());
    if (!Clip || !FMath::IsFinite(ClipSeconds) || !FMath::IsFinite(ClockSeconds)) return;
    const double Length = Clip->GetPlayLength();
    if (Length<=0.) return;
    const bool bRewind = ClockSeconds<FlightClock;
    const bool bChange = FlightClip!=Clip || MotionID!=FlightMotionID || bLoop!=bFlightLoop || bRewind;
    if (bRewind) TrailCursors.Reset();
    if (bChange)
    {
        ++FlightRevision;
        FlightClip = Clip;
        FlightMotionID = MotionID;
        bFlightLoop = bLoop;
        FlightBlend = FMath::Max(0.,BlendSeconds);
    }
    FlightClock = ClockSeconds;
    FlightSample = bLoop ? FMath::Fmod(FMath::Max(0.,ClipSeconds),Length) : FMath::Clamp(ClipSeconds,0.,Length);

    // The chart spawns detached waves. Only socket-bound one-shot effects in
    // an active non-looping action are allowed to cross this clock.
    if (bLoop || Clip->Notifies.IsEmpty()) return;
    FTrailCursor& Cursor = TrailCursors.FindOrAdd(TWeakObjectPtr<UAnimSequenceBase>(Clip));
    if (Cursor.Motion!=MotionID || (bChange && MotionID==0)) Cursor = {MotionID,-1.};
    if (FlightSample<=Cursor.Through) return;
    const double Before = Cursor.Through;
    Cursor.Through = FlightSample;
    for (const FAnimNotifyEvent& Event : Clip->Notifies)
    {
        const double When = Event.GetTriggerTime();
        if (When<=Before || When>FlightSample) continue;
        const auto* Effect = Cast<UAnimNotify_PlayNiagaraEffect>(Event.Notify);
        if (!Effect || !Effect->Template || !Effect->Attached) continue;
        FAnimNotifyEventReference Reference(&Event,Clip);
        TriggerSingleAnimNotify(Reference);
    }
}

FAnimInstanceProxy* UJXPulseFlightAnim::CreateAnimInstanceProxy()
{
    return new FJXPulseFlightAnimProxy(this);
}

void UJXPulseFlightAnim::DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy)
{
    delete static_cast<FJXPulseFlightAnimProxy*>(InProxy);
}
