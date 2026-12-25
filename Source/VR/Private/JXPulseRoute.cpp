#include "JXPulseRoute.h"

#include "GameFramework/Actor.h"
#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#endif

void FJXPulseRoute::Begin(const FTransform& Room, double StartTime, double LastPunch, TConstArrayView<double> LastWindows)
{
    Frame=Room;
    StartAt=StartTime;
    EndAt=LastPunch;
    Random.GenerateNewSeed();
#if WITH_EDITOR && !UE_BUILD_SHIPPING
    // Optional repeatable strike order for comparing the same frame across VFX passes.
    int32 CaptureSeed;
    if (FParse::Param(FCommandLine::Get(),TEXT("JXPulseGroveQA")) &&
        FParse::Value(FCommandLine::Get(),TEXT("JXPulseStrikeSeed="),CaptureSeed))
        Random.Initialize(CaptureSeed);
#endif

    // Integrate backwards from the last beat to reserve enough travel time
    // between punches. A dense ending starts the return earlier instead of
    // dragging the target across the room while a fist is in flight.
    ReturnClock.Reset();
    ReturnClock.Add(0.);
    while (ReturnClock.Last()<4.8 && ReturnClock.Num()<=12.*ClockHz)
    {
        const double Time=EndAt-.45-(ReturnClock.Num()-.5)/ClockHz;
        if (Time<StartAt) break;
        double Rate=1.;
        for (const double Beat:LastWindows)
            Rate=FMath::Min(Rate,FMath::Lerp(.24,1.,FMath::SmoothStep(.24,.87,FMath::Abs(Time-Beat))));
        const double Integrated=ReturnClock.Last()+Rate/ClockHz;
        ReturnClock.Add(Integrated);
    }
}

FVector FJXPulseRoute::Position(double Now) const
{
    // Sweep through the open side of the room. Leave clearance for the
    // lowest toe in the spinning attacks on the 4.5x character.
    const double Arc=FMath::DegreesToRadians(53.)*FMath::Sin(Phase*.42);
    const double Radius=2450.+350.*FMath::Cos(Phase*.59);
    const double Height=470.+150.*FMath::Sin(.79*Phase)+24.*FMath::Sin(1.97*Phase);
    const FVector Sweep(Radius*FMath::Cos(Arc),Radius*FMath::Sin(Arc),Height);
    // Ease back above the dais before the last beat, retaining a small
    // continuous orbit even during the finisher's input window.
    const double Tick=FMath::Clamp((EndAt-.45-Now)*ClockHz,0.,double(ReturnClock.Num()-1));
    const int32 I=FMath::FloorToInt(Tick);
    const double Remaining=FMath::Lerp(ReturnClock[I],ReturnClock[FMath::Min(I+1,ReturnClock.Num()-1)],Tick-I);
    const double Return=1.-FMath::SmoothStep(0.,FMath::Max(.001,ReturnClock.Last()),Remaining);
    const FVector Final(2970.+88.*FMath::Cos(Phase),130.*FMath::Sin(Phase),316.+16.*FMath::Cos(Phase));
    return Frame.TransformPositionNoScale(FMath::Lerp(Sweep,Final,Return));
}

FVector FJXPulseRoute::Start() const
{
    return Position(StartAt);
}

void FJXPulseRoute::Fly(AActor& Boss, FVector Player, double Now, double Delta, double Focus)
{
    const double Target=FMath::Lerp(1.,.24,Focus);
    const double Prior=SpeedScale;
    SpeedScale=FMath::Lerp(Prior,Target,1.-FMath::Exp(-Delta*(Target<Prior?16.:5.)));
    Phase+=Delta*.5*(Prior+SpeedScale)*FMath::SmoothStep(0.,.55,Now-StartAt);
    MotionTime+=Delta*(.67+.33*SpeedScale);
    const FVector P=Position(Now);
    const FVector Velocity=Delta>1.e-6?(P-Boss.GetActorLocation())/Delta:FVector::ZeroVector;
    const FRotator Facing(0.,(Player-P).Rotation().Yaw-90.,0.);
    Boss.SetActorLocationAndRotation(P,Facing);
    if (Delta<=1.e-6 || Now-LastSwitch<.42) return;

    // Keep the direction stable at the apex of a turn. Translation never
    // depends on the animation, and the torso never steers along the tangent.
    const FVector Local=Facing.UnrotateVector(Velocity);
    const bool bLateral=Locomotion==Left || Locomotion==Right;
    const double LateralThreshold=bLateral?.76:1.28;
    int32 Move=Idle;
    if (Local.Size2D()>(Locomotion==Idle?150.:90.))
        Move=FMath::Abs(Local.X)>LateralThreshold*FMath::Abs(Local.Y)?
             (Local.X>0.?Left:Right):(Local.Y>0.?Front:Back);
    if (Move!=Locomotion) { LastSwitch=Now; Locomotion=Move; }
}

int32 FJXPulseRoute::Draw(bool bHeavy)
{
    const int32 Group=bHeavy?1:0;
    TArray<int32>& Pool=Deck[Group];
    if (Pool.IsEmpty())
    {
        for(int32 I=0; I<(bHeavy?HeavyCount:NormalCount); ++I) Pool.Add((bHeavy?NormalCount:0)+I);
        for(int32 I=Pool.Num()-1; I>0; --I) Pool.Swap(I,Random.RandRange(0,I));
        if (!bHeavy && Pool.Last()==Previous[Group]) Pool.Swap(0,Pool.Num()-1);
    }
    return Previous[Group]=Pool.Pop(EAllowShrinking::No);
}

int32 FJXPulseRoute::HitSide(FVector Offset, FVector LeftAxis, FVector FrontAxis, FVector Travel, double SideMinimum)
{
    const double Side=FVector::DotProduct(Offset,LeftAxis);
    const double Depth=FVector::DotProduct(Offset,FrontAxis);
    if (FMath::Abs(Side)>FMath::Max(SideMinimum,.78*FMath::Abs(Depth)))
        return Side>0.?HitLeft:HitRight;
    const double Face=FMath::Abs(Depth)>1.?Depth:-FVector::DotProduct(Travel,FrontAxis);
    return Face>=0.?HitFront:HitBack;
}
