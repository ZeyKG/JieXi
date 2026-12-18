#include "JXAstralGroundRoute.h"
#include "JXWallConcert.h"
#include "JXFractureRoom.h"
#include "JXWallAudio.h"
#include "B1DualGunActor.h"
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#if WITH_EDITOR
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Misc/CommandLine.h"
#include "Rendering/SkeletalMeshRenderData.h"
#endif

namespace
{
constexpr double RetreatLeadSeconds=26.;
constexpr double RetreatWalkSpeedCapCm=245.;
constexpr double NearGroundBudgetCm=1000.;
constexpr double NearSideBudgetCm=850.;

// The gait can span two stair treads. A prone pose also spans multiple
// platforms, including parts of the visible deck outside the navigation cells.
struct FLocalFloor
{
    TArray<const FJXAstralGroundSurface*,TInlineAllocator<12>> Tiles;
    double Ceiling=-TNumericLimits<double>::Max();

    FLocalFloor(const FJXAstralGroundRoute& R, double Reach)
    {
        const FBox Area(R.Point-FVector(Reach,Reach,106.),R.Point+FVector(Reach,Reach,106.));
        const auto Collect=[this,&Area](const TArray<FJXAstralGroundSurface>& Items)
        {
            for (const auto& Tile : Items)
                if (Tile.Kind!=EJXAstralSurfaceKind::Ground3 && Area.Intersect(Tile.Bounds))
                {
                    Tiles.Add(&Tile);
                    Ceiling=FMath::Max(Ceiling,FMath::Min(Area.Max.Z,Tile.Bounds.Max.Z));
                }
        };
        Collect(R.Geometry.Surfaces);
        Collect(R.Geometry.Decks);
    }

    void Include(const FVector& Vertex, double& MaxDepth) const
    {
        // A tile below an already established contact cannot raise the pose.
        if (Vertex.Z+MaxDepth>=Ceiling) return;
        for (const FJXAstralGroundSurface* Tile : Tiles)
        {
            double Z;
            if (Tile->Bounds.Max.Z>Vertex.Z+MaxDepth && Tile->HeightAt(FVector2D(Vertex),Z) &&
                Z<=Ceiling+UE_DOUBLE_KINDA_SMALL_NUMBER)
                MaxDepth=FMath::Max(MaxDepth,Z-Vertex.Z);
        }
    }
};

#if WITH_EDITOR
// Independently check the rendered LOD against visible treads. This full-mesh
// readback is deliberately absent from packaged builds and normal editor play.
void AuditFloorPose(AB1DualGunActor& B1, FJXAstralGroundRoute& R, const FLocalFloor& Floor,
    double Time, bool bProne, double Lift)
{
    static const bool bAudit=FParse::Param(FCommandLine::Get(),TEXT("JXAstralFloorQA"));
    if (!bAudit || !R.bBreached || R.bInAir || B1.IsHidden()) return;
    const bool bTraversing=B1.GetBossState()==EB1BossState::Running || R.JumpPhase>=0.;
    if (Time-R.LastFloorAudit<((bProne || bTraversing) ? .006 : .08)) return;
    R.LastFloorAudit=Time;
    USkeletalMeshComponent& Body=*B1.Body;
    const FSkeletalMeshRenderData* Data=Body.GetSkeletalMeshRenderData();
    if (!Data) return;
    const int32 Index=FMath::Max<int32>(Body.GetPredictedLODLevel(),
        FMath::Max(Data->CurrentFirstLODIdx,Data->PendingFirstLODIdx));
    if (!Data->LODRenderData.IsValidIndex(Index)) return;
    const FSkeletalMeshLODRenderData& LOD=Data->LODRenderData[Index];
    const FSkinWeightVertexBuffer* Weights=Body.GetSkinWeightBuffer(Index);
    if (!LOD.StaticVertexBuffers.PositionVertexBuffer.GetVertexData() || !Weights ||
        Weights->GetNumVertices()<LOD.GetNumVertices() || !Weights->GetDataVertexBuffer()->GetWeightData() ||
        (Weights->GetVariableBonesPerVertex() && !Weights->GetLookupVertexBuffer()->GetLookupData())) return;
    TArray<FMatrix44f> Pose;
    Body.GetCurrentRefToLocalMatrices(Pose,Index);
    if (Pose.IsEmpty()) return;
    TArray<FVector3f> Positions;
    USkinnedMeshComponent::ComputeSkinnedPositions(&Body,Positions,Pose,LOD,*Weights);
    const FTransform& World=Body.GetComponentTransform();
    double Worst=-TNumericLimits<double>::Max();
    int32 Lowest=INDEX_NONE;
    for (int32 I=0; I<Positions.Num(); ++I)
    {
        const double Previous=Worst;
        Floor.Include(World.TransformPosition(FVector(Positions[I])),Worst);
        if (Worst>Previous) Lowest=I;
    }
    if (Lowest==INDEX_NONE)
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_FLOOR_QA unsupported time=%.4f"),Time);
        return;
    }
    const auto& Tile=R.Geometry.Surfaces[R.Support];
    double RawZ=R.Point.Z;
    Tile.HeightAt(FVector2D(R.Point),RawZ);
    UE_LOG(LogTemp,Display,TEXT("JX_FLOOR_QA sample time=%.4f state=%d action=%s tile=%s deckCm=%.3f gapCm=%.3f liftCm=%.3f vertices=%d low=%d"),
        Time,int32(B1.GetBossState()),*B1.GetActiveActionName().ToString(),*Tile.Name.ToString(),R.Point.Z-RawZ,
        -Worst,Lift,Positions.Num(),Lowest);
}
#endif

void ArriveAtArena(FJXAstralGroundRoute& Route,double Time)
{
    Route.bArrived=true;
    UE_LOG(LogTemp,Display,TEXT("JX_GROUND arrive time=%.3f surface=%s point=%s"),Time,
        *Route.Geometry.Surfaces[Route.Nodes[Route.NearStation].Surface].Name.ToString(),*Route.Point.ToString());
}
}

void FJXAstralGroundRoute::ResetTravelBudget()
{
    CurrentSpeed=0.;
    GroundDistanceSinceHold=0.;
    LateralDistanceSinceHold=0.;
    BoutSideDirection=0.;
}

void FJXAstralGroundRoute::HoldStation(double Time,double Beat,bool bAtStation)
{
    // Reserve the long holds for actual close firing positions. The music also
    // supplies planted counter windows during travel between these positions.
    const bool bFiring=bAtStation && NearVisits>0 && Station==EStation::Near;
    const double Hold=bFiring ? FMath::Clamp(Random.FRandRange(5.f,8.f)*Beat,2.8,4.6) :
        FMath::Clamp(Random.FRandRange(2.f,3.f)*Beat,.95,1.75);
    WaitUntil=Time+Hold;
    ResetTravelBudget();
}

bool AJXWallConcert::BuildAstralGroundRoute()
{
    AB1DualGunActor* B1=GetAstralBoss();
    if(!B1 || !Room)return false;
    // A visible streamed level has already applied room calibration. A replay reuses
    // the same actor after it has moved, so retain its original world-space placement.
    const FVector PlacedWorld=AstralGroundRoute ? AstralGroundRoute->AuthoredWorld : B1->GetActorLocation();
    AstralGroundRoute=MakeShared<FJXAstralGroundRoute>();
    FJXAstralGroundRoute& R=*AstralGroundRoute;
    R.AuthoredWorld=PlacedWorld;
    const FVector Scale=RoomFrame.GetScale3D().GetAbs();
    R.Random.Initialize(int32(BreachPatrolSeed));
    if(!R.Build(B1->GetLevel(),RoomFrame,FVector2D(Room->HalfSizeCm.X*Scale.X,Room->HalfSizeCm.Y*Scale.Y),PlacedWorld,B1->GetActorScale3D().GetAbsMax()))
    {
        UE_LOG(LogTemp,Error,TEXT("JX_GROUND cannot connect placed BOSS to its combat platform in %s"),*B1->GetLevel()->GetPathName());
        AstralGroundRoute.Reset();
        return false;
    }
    B1->EndTraversalJump();
    PositionAstralBoss(0.);
    PatrolPeriod=FVector::Distance(R.Point,R.Nodes[R.NearStation].Point)/900.;
    Patrol.Add({R.Point,R.Nodes[R.NearStation].Point,0.,PatrolPeriod});
    return true;
}

FVector AJXWallConcert::AstralGroundCenter() const
{
    return Muzzle?Muzzle->GetComponentLocation():RoomFrame.GetLocation();
}

bool AJXWallConcert::IsAstralGroundAirborne() const
{
    return AstralGroundRoute.IsValid() && AstralGroundRoute->bInAir;
}

bool AJXWallConcert::GetAstralGroundSample(FName& Surface,int32& Kind,FVector& SupportPoint,bool& Airborne,bool& Breached,bool& ReachedCube23) const
{
    if(!AstralGroundRoute || !AstralGroundRoute->Geometry.Surfaces.IsValidIndex(AstralGroundRoute->Support))return false;
    const FJXAstralGroundRoute& R=*AstralGroundRoute;
    const auto& S=R.Geometry.Surfaces[R.Support];
    Surface=S.Name;Kind=int32(S.Kind);SupportPoint=R.Point;Airborne=R.bInAir;
    Breached=R.bBreached;ReachedCube23=R.bArrived;
    return true;
}

void AJXWallConcert::StartAstralApproach(double ImpactTime)
{
    if(!AstralGroundRoute || AstralGroundRoute->bBreached)return;
    FJXAstralGroundRoute& R=*AstralGroundRoute;
    R.bBreached=true;
    R.WaitUntil=ImpactTime;
    R.LastTime=FMath::Max(R.LastTime,ImpactTime);
    UE_LOG(LogTemp,Display,TEXT("JX_GROUND approach time=%.6f from=%s to=%s"),ImpactTime,*R.Point.ToString(),
        *R.Geometry.Surfaces[R.Nodes[R.NearStation].Surface].Name.ToString());
    if(R.Current==R.NearStation)
    {
        const double Beat=60./FMath::Clamp(double(Songs[Song].BPM),30.,300.);
        ArriveAtArena(R,ImpactTime);
        R.HoldStation(ImpactTime,Beat);
    }
}

void AJXWallConcert::PositionAstralBoss(double SongTime)
{
    AB1DualGunActor* B1=GetAstralBoss();
    if(!B1 || !AstralGroundRoute)return;
    FJXAstralGroundRoute& R=*AstralGroundRoute;
    FVector Root=B1->GetActorLocation();
    Root.X=R.Point.X; Root.Y=R.Point.Y;
    const FVector Facing=BreachBodyAnchor()-R.Point;
    B1->SetActorLocationAndRotation(Root,FRotator(0.,Facing.Rotation().Yaw-90.,0.));
    B1->RefreshPatrolPose();

    const EB1BossState StateNow=B1->GetBossState();
    const bool bProne=StateNow==EB1BossState::Falling || StateNow==EB1BossState::Downed ||
        StateNow==EB1BossState::Rising || StateNow==EB1BossState::Dead || StateNow==EB1BossState::Dying;
    R.PosedContacts.Reset();
    FVector Left,Right;
    B1->GetPatrolFootSupportsWorld(FVector::UpVector,Left,Right,&R.PosedContacts);
    double LowestZ=FMath::Min(Left.Z,Right.Z);
    if (bProne)
        LowestZ=FMath::Min(LowestZ,B1->GetPatrolBodyLowWorld(FVector::UpVector,&R.PosedContacts).Z);

    const double Scale=B1->GetActorScale3D().GetAbsMax();
    const FLocalFloor Floor(R,Scale*(bProne ? 135. : 65.));
    double Depth=-TNumericLimits<double>::Max();
    for (const FVector& Contact : R.PosedContacts) Floor.Include(Contact,Depth);
    // Follow the authored airborne arc and bounce. Resolve the deepest actual
    // overlap across the pose, even when the lowest point lies on a lower tread.
    const double Guide=R.Point.Z-LowestZ;
    if (R.bInAir || Depth==-TNumericLimits<double>::Max()) Depth=FMath::Max(Depth,Guide);
    const double Lift=bProne ? B1->GetPatrolAuthoredLiftCm() : 0.;
    // On sharp entry steps the compressed skin and the support samples
    // can fall on opposite sides of a riser. Keep the extra margin off flat ground.
    const bool bRunningOnSteps=StateNow==EB1BossState::Running && R.Geometry.Surfaces.IsValidIndex(R.Support) &&
        R.Geometry.Surfaces[R.Support].Kind==EJXAstralSurfaceKind::Approach;
    const double Clearance=(bRunningOnSteps?.15:.10)*Scale;
    const double Correction=Depth+Lift+Clearance;
    B1->AddActorWorldOffset(FVector(0,0,Correction));
#if WITH_EDITOR
    AuditFloorPose(*B1,R,Floor,SongTime,bProne,Lift);
#endif
}

void AJXWallConcert::UpdateAstralPatrol(double Time)
{
    AB1DualGunActor* B1=GetAstralBoss();
    if(!B1 || !AstralGroundRoute)return;
    FJXAstralGroundRoute& R=*AstralGroundRoute;
    const double Dt=R.LastTime<0.?0.:FMath::Max(0.,Time-R.LastTime);
    R.LastTime=FMath::Max(Time,R.LastTime);
    if(bAudioDone && R.JumpPhase<0.)
    {
        PositionAstralBoss(Time);
        return;
    }
    const double Beat=60./FMath::Clamp(double(Songs[Song].BPM),30.,300.);
    const double BodyScale=FMath::Max(.1,B1->GetActorScale3D().GetAbsMax());
    const FB1Gait* Forward=B1->PerformanceSet?B1->PerformanceSet->Gaits.FindByPredicate(
        [](const FB1Gait& Gait){return Gait.DirectionIndex==0;}):nullptr;
    const double WalkSpeed=(Forward?Forward->WalkSpeed:52.f)*BodyScale;
    // Cover the extra ground to the front bank before the first shield ring opens.
    const double RunSpeed=(Forward?Forward->RunSpeed:245.f)*BodyScale*1.25;
    const FVector Before=R.Point;
    const FVector Player=BreachBodyAnchor();
    using ERetreat=FJXAstralGroundRoute::EFinalRetreat;
    if(Track && R.bArrived && R.FinalRetreat==ERetreat::Waiting && Time>=Track->Seconds()-RetreatLeadSeconds)
    {
        const double Depth=R.Frame.InverseTransformVectorNoScale(R.Point-Player).X;
        if(Depth<=2160.)
        {
            R.FinalRetreat=ERetreat::FinishingStep;
            UE_LOG(LogTemp,Display,TEXT("JX_GROUND retreat_due time=%.3f scheduled=%.3f duration=%.3f depth=%.1f"),
                Time,Track->Seconds()-RetreatLeadSeconds,Track->Seconds(),Depth);
        }
    }
    // Replan at a real node once the current walk segment or jump is planted.
    // The existing aim window still decides when movement may actually start.
    if(R.FinalRetreat==ERetreat::FinishingStep && R.JumpPhase<0. && R.Along<=UE_DOUBLE_SMALL_NUMBER)
    {
        R.FinalRetreat=ERetreat::Choosing;
        R.Path.Reset();
        R.PathIndex=0;
        R.WaitUntil=FMath::Min(R.WaitUntil,Time);
        R.ResetTravelBudget();
    }
    const EB1BossState StateNow=B1->GetBossState();
    const bool bMobile=StateNow==EB1BossState::Walking || StateNow==EB1BossState::Running ||
        StateNow==EB1BossState::Idle || StateNow==EB1BossState::Acting;
    // Discard missed ground travel after a hitch; the animation clock keeps real PCM time.
    const double Available=FMath::Min(Dt,FMath::Max(0.,Time-R.WaitUntil));
    double Remaining=R.JumpPhase>=0. ? Available : FMath::Min(Available,.08);
    const double FreeTravel=AstralFreeTravelSeconds(Time);
    const bool bRetreatPlanned=R.Station==FJXAstralGroundRoute::EStation::Retreat && R.PathIndex<R.Path.Num();
    // Finish the planted step and begin the short backstep during the countdown.
    // A committed punch still gets its original brief stationary flight window.
    const bool bFinishingStep=R.FinalRetreat==ERetreat::FinishingStep;
    const bool bCanTimeRetreat=(bFinishingStep || R.FinalRetreat==ERetreat::Choosing || bRetreatPlanned) &&
        !OutgoingShots.ContainsByPredicate([](const FOutgoingShot& Shot)
            {return Shot.bActive && Shot.bOnBeat && Shot.Cue!=INDEX_NONE;});
    if(R.JumpPhase<0. && !bCanTimeRetreat)
    {
        if(FreeTravel<=0.)
        {
            if(R.PlayerHoldStart<0.)R.PlayerHoldStart=Time;
            R.CurrentSpeed=0.;
            Remaining=0.;
        }
        else
        {
            // A genuine aim window counts as a pause. Resume at the same
            // position when it closes, without accumulating missed movement.
            if(R.PlayerHoldStart>=0. && Time-R.PlayerHoldStart>=.35)R.ResetTravelBudget();
            R.PlayerHoldStart=-1.;
            if(Remaining>0. && AstralFreeTravelSeconds(Time-Remaining)<Remaining)Remaining=0.;
        }
    }
    bool bJumpPose=false;
    if(R.bBreached && Remaining>0. && (bMobile || R.JumpPhase>=0.))
    {
        if(R.PathIndex>=R.Path.Num() && !R.ChooseDestination(Time,Player))R.WaitUntil=Time+Beat;
        for(int32 Loop=0;Loop<32 && Remaining>1.e-6 && R.Path.IsValidIndex(R.PathIndex);++Loop)
        {
            const int32 To=R.Path[R.PathIndex];
            const FJXAstralGroundRoute::FNode& A=R.Nodes[R.Current];
            const FJXAstralGroundRoute::FNode& B=R.Nodes[To];
            const auto* Edge=A.Edges.FindByPredicate([To](const auto& E){return E.To==To;});
            if(!Edge)break;
            const bool bTimedRetreat=R.Station==FJXAstralGroundRoute::EStation::Retreat;
            if(R.JumpPhase<0. && bCanTimeRetreat && !bFinishingStep && !bTimedRetreat &&
                (FreeTravel<=0. || AstralFreeTravelSeconds(Time-Remaining)<Remaining))break;
            // Forward hops along the same sight line can flow into a walk.
            // An actual sideways crossing or a raised platform gets its own beat.
            const bool bSeparateJump=Edge->ArcHeight>0. && (R.Kind(To)==EJXAstralSurfaceKind::Ground2 ||
                R.Kind(R.Current)==EJXAstralSurfaceKind::Ground2 ||
                FMath::Abs(FVector::DotProduct(B.Point-A.Point,R.Frame.GetUnitAxis(EAxis::Y)))>150.);
            bool bFinished=false;
            if(Edge->ArcHeight>0.)
            {
                if(R.JumpPhase<0.)
                {
                    if(R.bArrived && bSeparateJump && R.GroundDistanceSinceHold>1.)
                    {
                        R.HoldStation(Time,Beat);
                        break;
                    }
                    R.Arc=Edge->ArcHeight;
                    const FVector Step=R.Frame.InverseTransformVectorNoScale(B.Point-A.Point);
                    const bool bShortRetreatHop=bCanTimeRetreat && bTimedRetreat && Step.X>0. &&
                        FMath::Abs(Step.Y)<=90. && Step.SizeSquared2D()<=FMath::Square(650.) && R.Arc<=160. &&
                        R.Kind(R.Current)==EJXAstralSurfaceKind::Ground1 && R.Kind(To)==EJXAstralSurfaceKind::Ground1;
                    const bool bReleaseImminent=bShortRetreatHop && BreachVolleys.ContainsByPredicate([Time](const FBreachVolley& Volley)
                    {
                        return !Volley.bResolved && !Volley.bStopped && !Volley.bInterrupted && !Volley.bLaunched &&
                            !Volley.bAstralReleased && !Volley.bGuardCounterCore && Volley.Fire>=Time-.02 && Volley.Fire<=Time+.14;
                    });
                    const bool bToward=FVector::DotProduct(B.Point-A.Point,R.Frame.GetLocation()-A.Point)>=0.;
                    const FB1TraversalJumpTiming FlipTiming=B1->GetTraversalJumpTiming(bToward?0:1);
                    bool bFlip=!bShortRetreatHop && R.bArrived && R.Arc>=110.*BodyScale &&
                        AstralSecondsUntilNextRelease(Time)>=FlipTiming.Duration;
                    // Only the middle of the roll inverts the trunk below the shoe reference.
                    const double Reach=33.*BodyScale;
                    for(int32 Test=0;bFlip && Test<=8;++Test)
                    {
                        const double U=.30+.05*Test;
                        FVector P=FMath::Lerp(A.Point,B.Point,U); P.Z+=4.*U*(1.-U)*R.Arc;
                        for(const FVector2D Off : {FVector2D::ZeroVector,FVector2D(Reach,0),FVector2D(-Reach,0),
                            FVector2D(0,Reach),FVector2D(0,-Reach)})
                        {
                            double Floor;
                            if(R.Top(FVector2D(P)+Off,Floor)!=INDEX_NONE && P.Z-Floor<38.*BodyScale){bFlip=false;break;}
                        }
                    }
                    const FB1TraversalJumpTiming Timing=bFlip ? FlipTiming : B1->GetTraversalJumpTiming(2);
                    if((FreeTravel<Timing.Duration+.08 && (!bShortRetreatHop || bReleaseImminent)) ||
                        (Track && Time+Timing.Duration+.1>=Track->Seconds()))break;
                    R.JumpPhase=0.; R.JumpDuration=Timing.Duration; R.JumpVariant=Timing.Variant;
                    ++R.JumpCount;
                    UE_LOG(LogTemp,Display,TEXT("JX_GROUND jump time=%.3f from=%s to=%s a=%s b=%s arc=%.1f variant=%d"),
                        Time,*R.Geometry.Surfaces[A.Surface].Name.ToString(),*R.Geometry.Surfaces[B.Surface].Name.ToString(),
                        *A.Point.ToString(),*B.Point.ToString(),R.Arc,R.JumpVariant);
                    if(bShortRetreatHop)
                        UE_LOG(LogTemp,Display,TEXT("JX_GROUND retreat_hop time=%.3f span=%.1f arc=%.1f"),Time,Step.Size2D(),R.Arc);
                }
                const double Used=FMath::Min(Remaining,(1.-R.JumpPhase)*R.JumpDuration);
                Remaining-=Used;
                R.JumpPhase=FMath::Min(1.,R.JumpPhase+Used/R.JumpDuration);
                const double Lift=AB1DualGunActor::TraversalTakeoffPhase(R.JumpVariant);
                const double Land=AB1DualGunActor::TraversalLandingPhase(R.JumpVariant);
                const double U=FMath::Clamp((R.JumpPhase-Lift)/(Land-Lift),0.,1.);
                const bool bWasAir=R.bInAir;
                R.bInAir=U>0. && U<1.;
                R.Support=U<.5?A.Surface:B.Surface;
                R.Point=FMath::Lerp(A.Point,B.Point,U);
                R.Point.Z+=4.*U*(1.-U)*R.Arc;
                B1->SampleTraversalJump(float(R.JumpPhase),float(Used),R.JumpVariant);
                bJumpPose=true;
                if(bWasAir && !R.bInAir)
                    UE_LOG(LogTemp,Display,TEXT("JX_GROUND land time=%.3f surface=%s kind=%d point=%s"),
                        Time,*R.Geometry.Surfaces[B.Surface].Name.ToString(),int32(R.Kind(To)),*R.Point.ToString());
                bFinished=R.JumpPhase>=1.-1.e-8;
                if(bFinished)
                {
                    R.JumpPhase=-1.;R.bInAir=false;B1->EndTraversalJump();bJumpPose=false;R.CurrentSpeed=0.;
                    Remaining=0.;
                }
            }
            else
            {
                if(!bMobile)break;
                const double Length=FVector::Dist2D(A.Point,B.Point);
                const FVector Dir=(B.Point-A.Point).GetSafeNormal2D();
                const FVector ToBoss=R.Point-Player;
                const FVector Radial=ToBoss.GetSafeNormal2D();
                const FVector ScreenRight=FVector::CrossProduct(FVector::UpVector,Radial);
                const double Side=FVector::DotProduct(Dir,R.Frame.GetUnitAxis(EAxis::Y));
                if(R.bArrived && FMath::Abs(Side)>.25)
                {
                    if(R.BoutSideDirection*Side<0.){R.HoldStation(Time,Beat);break;}
                    R.BoutSideDirection=FMath::Sign(Side);
                }
                const double NearWeight=FMath::Max(1.,195./FMath::Max(112.,.12*ToBoss.Size2D()));
                const double LateralRate=FMath::Max(FMath::Abs(Side),
                    NearWeight*FMath::Abs(FVector::DotProduct(Dir,ScreenRight)));
                // Sum transverse travel even through corners. Small moves cannot chain
                // into a strafe across the arena or a quick left/right reversal.
                const double SideRoom=FMath::Max(0.,NearSideBudgetCm-R.LateralDistanceSinceHold);
                const double GroundRoom=FMath::Max(0.,NearGroundBudgetCm-R.GroundDistanceSinceHold);
                const double Budget=!R.bArrived ? TNumericLimits<double>::Max() :
                    FMath::Min(GroundRoom,LateralRate>1.e-5 ? SideRoom/LateralRate : GroundRoom);
                double Cruise=R.bArrived ? WalkSpeed : RunSpeed;
                if(bTimedRetreat || bFinishingStep)
                {
                    const FB1Gait* Backward=B1->PerformanceSet ? B1->PerformanceSet->Gaits.FindByPredicate(
                        [](const FB1Gait& Gait){return Gait.DirectionIndex==4;}) : nullptr;
                    Cruise=FMath::Min(RetreatWalkSpeedCapCm,Backward?Backward->WalkSpeed*BodyScale:WalkSpeed);
                }
                const double Wanted=R.bArrived ? FMath::Min(Cruise,FMath::Sqrt(2.*2100.*Budget)) : Cruise;
                R.CurrentSpeed=FMath::FInterpConstantTo(R.CurrentSpeed,Wanted,Remaining,R.bArrived?2100.:4200.);
                const double Speed=FMath::Max(1.,R.CurrentSpeed);
                const double Step=FMath::Min3(Length-R.Along,Speed*Remaining,Budget);
                R.Along+=Step;
                if(R.bArrived)
                {
                    R.GroundDistanceSinceHold+=Step;
                    R.LateralDistanceSinceHold+=Step*LateralRate;
                }
                Remaining=FMath::Max(0.,Remaining-Step/Speed);
                const double U=Length>1.e-5 ? FMath::Min(1.,R.Along/Length) : 1.;
                R.Point=FMath::Lerp(A.Point,B.Point,U);
                double Floor;
                const int32 S=R.Top(FVector2D(R.Point),Floor);
                if(S!=INDEX_NONE){R.Support=S;R.Point.Z=Floor;}
                bFinished=U>=1.-1.e-8;
                if(R.bArrived && Step>=Budget-.001)Remaining=0.;
            }
            if(!bFinished)
            {
                if(R.bArrived && (R.GroundDistanceSinceHold>=NearGroundBudgetCm-.01 || R.LateralDistanceSinceHold>=NearSideBudgetCm-.01))
                    R.HoldStation(Time,Beat);
                break;
            }
            R.Current=To; ++R.PathIndex; R.Along=0.; R.Point=B.Point;R.Support=B.Surface;
            if(bAudioDone)break;
            if(R.FinalRetreat==ERetreat::FinishingStep)break;
            if(R.PathIndex==R.Path.Num())
            {
                if(!R.bArrived)
                {
                    ArriveAtArena(R,Time);
                    // Never catch up an attack whose shield warning was lost during a slow approach.
                    BreachPlanOrder.RemoveAll([this,Time](int32 Cue)
                    {
                        const FNote& Note=Notes[Cue];
                        if (Note.Attack && !Note.bHeavyOnly) return Note.Time+GetPunchTiming().Late<Time;
                        return ReactionPreviewStart(GuardPerfectCueTime(Note.Time)) < Time;
                    });
                }
                else if(R.Station==FJXAstralGroundRoute::EStation::Retreat)
                    UE_LOG(LogTemp,Display,TEXT("JX_GROUND retreat_settled time=%.3f depthChange=%.1f point=%s"),
                        Time,R.Frame.InverseTransformPositionNoScale(R.Point).X-R.RetreatStartX,*R.Point.ToString());
                R.HoldStation(Time,Beat,true);
                // Keep the first shield ring readable at the arrival position.
                if (R.NearVisits==0 && !BreachPlanOrder.IsEmpty())
                {
                    const FNote& First=Notes[BreachPlanOrder[0]];
                    if (!First.Attack && First.Time-Time<=3.)
                        R.WaitUntil=FMath::Max(R.WaitUntil,First.Time);
                }
                break;
            }
            if(R.bArrived && (bSeparateJump || R.GroundDistanceSinceHold>=NearGroundBudgetCm-.01 ||
                R.LateralDistanceSinceHold>=NearSideBudgetCm-.01))
            {
                R.HoldStation(Time,Beat);
                break;
            }
        }
    }
    // Several rendered frames can share a PCM sample. A repeated timestamp must preserve velocity.
    else if(Dt>0. && R.JumpPhase<0.)R.CurrentSpeed=0.;
    if(R.Station==FJXAstralGroundRoute::EStation::Retreat && !R.bRetreatMotionLogged &&
        FVector::DistSquared2D(R.Point,Before)>.01)
    {
        R.bRetreatMotionLogged=true;
        UE_LOG(LogTemp,Display,TEXT("JX_GROUND retreat_motion time=%.3f point=%s"),Time,*R.Point.ToString());
    }
    if(Dt>0. && !bJumpPose && R.JumpPhase<0.)
        B1->UpdatePatrolGait((R.Point-Before)/FMath::Min(Dt,.08),float(Dt),!R.bArrived);
    PositionAstralBoss(Time);
    if(bQA && R.LastPrinted+1.<=Time)
    {
        R.LastPrinted=Time;
        UE_LOG(LogTemp,Display,TEXT("JX_GROUND sample time=%.3f surface=%s kind=%d airborne=%d breached=%d near=%d point=%s root=%s"),
            Time,*R.Geometry.Surfaces[R.Support].Name.ToString(),int32(R.Geometry.Surfaces[R.Support].Kind),R.bInAir,R.bBreached,R.bArrived,
            *R.Point.ToString(),*B1->GetActorLocation().ToString());
    }
}
