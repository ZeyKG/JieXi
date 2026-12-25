#include "JXWallConcert.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "JXAstralOculusSwarm.h"
#include "FistWave.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "JXPulseAttackLibrary.h"
#include "JXKatanaWave.h"
#include "Math/RotationMatrix.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "ProceduralMeshComponent.h"
#include "JXPulseRoute.h"
#include "JXPulseChairs.h"
#include "JXPulseWard.h"
#include "JXFractureRoom.h"
#include "JXPulsePlayerStart.h"
#include "Engine/Level.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "JXWallAudio.h"
#include "JXWallCueLayout.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "UObject/StrongObjectPtr.h"

struct FJXPulseGroveRegression
{
    FString Fixtures;
    FString CapturePath;
    FString SongPath, ExpectedSignature;
    TSet<FString> Captured;
    double FirstBeat = -1., FirstGuard = -1., TimeoutSeconds = 150.;
    int32 GuardCount = 0, SingleCount = 0, DoubleCount = 0;
    int32 ReadyFrames = 0;
    uint8 CountInMask = 0;
    bool bSawAsync = false, bFirstGuardRing = false;
    double Started = 0.;
    double ImportStarted = -1.;
    double ReleaseGuardAt = -1.;
    double LastFreeBreakTime = -1.;
    bool bFinished = false;
    bool bCombatAudio = false;
    int32 LastGuard = INDEX_NONE;
    TSet<int32> ChairPunches;
    TSet<int32> ArmedChairs;
    int32 MissPair=INDEX_NONE;
    const bool bMissPairTest=FParse::Param(FCommandLine::Get(),TEXT("JXChairPairMissQA"));
    bool bSawRise=false, bSawCrown=false, bSawFall=false;
    bool bSkipFinisher=FParse::Param(FCommandLine::Get(),TEXT("JXChairMissFinalQA"));
    bool bMissTest=FParse::Param(FCommandLine::Get(),TEXT("JXChairMissQA"));
    int32 OpeningPulses = 0;
    TSet<int32> Punched;
    TSet<int32> ObservedInterrupts;
    TSet<int32> FollowupGuards;
    bool bRightHandFired = false;
    bool bSwordLayers = false;
    static constexpr int32 Columns=JXKatana::Columns, Rows=JXKatana::Rows, RootRow=JXKatana::RootRow;
    int32 WakeSamples = 0, MidFlightSamples = 0;
    double MaxWakeCm = 0., MaxTailZRatio = 0., MaxForwardStepCm = 0.;
    const bool bSideQA=FParse::Param(FCommandLine::Get(),TEXT("JXKatanaSideQA"));
    TMap<int32,int32> SideCutByCue;
    TWeakObjectPtr<USceneCaptureComponent2D> SideCamera;
    TMap<int32,TStrongObjectPtr<UTextureRenderTarget2D>> SideFrames;
    bool bSinglePrompt = false;
    bool bBothPromptLanes = false;
    bool bFollowupLaunched = false;
    bool bFollowupHeld = false;
    bool bOpeningPlayerBall = false;
    bool bAttackPlayerBall = false;
    bool bCaptured = false;
    const bool bRouteQA=FParse::Param(FCommandLine::Get(),TEXT("JXPulseRouteQA"));
    const bool bWardQA=FParse::Param(FCommandLine::Get(),TEXT("JXPulseWardQA"));
    const bool bWindQA=FParse::Param(FCommandLine::Get(),TEXT("JXPulseWindQA"));
    const bool bWindView=FParse::Param(FCommandLine::Get(),TEXT("JXPulseWindView"));
    FVector StormOrigin=FVector::ZeroVector, RestHand=FVector::ZeroVector;
    bool bHeld=false, bLifted=false, bEroded=false, bWindTail=false;
    int32 LastWindCorePhase=INDEX_NONE;
    FVector FloatingHand=FVector::ZeroVector;
    double LastLiftHeight=0.;
    int32 WardFired=0, WardHits=0, WardFades=0, WardHP=0, WardScore=0, WardAttacks=0;
    double WardSampleAt=-1., WardShotAt=-1., WardImpactAt=-1.;
    FVector WardPrevious=FVector::ZeroVector;
    bool bWardBeat=false;
    const bool bHeavyQA=FParse::Param(FCommandLine::Get(),TEXT("JXFlightHeavyQA"));
    TSet<int32> SkipDoubles, HeavyStrikes, NormalStrikes;
    uint32 Motions=0, Reactions=0, StrikeMask=0;
    int32 RouteSamples=0, SlowFrames=0;
    double FirstRouteTime=-1., LastRouteTime=-1., LastLogTime=-1., LastMovingTime=-1.;
    double Distance=0., SlowDistance=0., SlowSeconds=0., MinFacing=1., MinScale=1.;
    double MinZ=0., MaxZ=0., MinYaw=0., MaxYaw=0., MinRadius=0., MaxRadius=0.;
    FVector LastRoutePoint=FVector::ZeroVector;

    const bool bCaptureFlight=FParse::Param(FCommandLine::Get(),TEXT("JXFlightCapture"));
    int32 LastCaptureTick=INDEX_NONE;
    const bool bPoseQA=FParse::Param(FCommandLine::Get(),TEXT("JXFlightPoseQA"));
    int32 TestContact=0, SightChecks=0, Obstructions=0;
    double MinPelvis=1000., MaxPelvis=-1000., MinCrown=1.;
    const bool bChairQA=FParse::Param(FCommandLine::Get(),TEXT("JXChairTimingQA"));
    const bool bWindowQA=FParse::Param(FCommandLine::Get(),TEXT("JXChairWindowQA"));
    const bool bChairCapture=FParse::Param(FCommandLine::Get(),TEXT("JXChairCapture"));
    TSet<int32> CheckedChairs;
    int32 AirSamples=0;
    double PeakSpeedError=0., PeakSpinError=0., PeakTimeError=0.;
    bool CheckChair(AJXWallConcert& Concert,const FJXPulseChairs::FFlight& F,double Now)
    {
        const double Duration=F.Beat-F.Launch;
        if (!CheckedChairs.Contains(F.Cue))
        {
            CheckedChairs.Add(F.Cue);
            if (F.Start>=F.Launch || Duration<=0. || F.Preview>=F.Beat || F.Start<Concert.PulseFreeBreakSeconds ||
                F.Beat!=Concert.Notes[F.Cue].Time || !F.Sample(F.Start).Equals(F.Source,.001) ||
                !F.Sample(F.Launch).Equals(F.Cocked,.001) || !F.Sample(F.Beat).Equals(F.Stop,.001) ||
                !F.Source.GetScale3D().Equals(F.Stop.GetScale3D(),.001) || FMath::Abs(F.Spin)*Duration<1.)
            {
                Finish(false,FString::Printf(TEXT("chair boundary mismatch cue=%d"),F.Cue)); return false;
            }
            for (int32 I=1;I<=32;++I)
            {
                const FTransform A=F.Sample(F.Launch+Duration*(I-1)/32.);
                const FTransform B=F.Sample(F.Launch+Duration*I/32.);
                const double V=FVector::Distance(A.GetLocation(),B.GetLocation())*32./Duration;
                const double W=A.GetRotation().AngularDistance(B.GetRotation())*32./Duration;
                PeakSpeedError=FMath::Max(PeakSpeedError,FMath::Abs(V-4200.));
                PeakSpinError=FMath::Max(PeakSpinError,FMath::Abs(W-FMath::Abs(F.Spin)));
            }
        }
        if (Now<F.Launch || Now>=F.Beat) return true;
        if (!F.Mesh.IsValid()) { Finish(false,TEXT("missing chair in flight")); return false; }
        const FVector Actual=F.Mesh->GetComponentTransform().TransformPosition(F.Mesh->GetStaticMesh()->GetBounds().Origin);
        const double Until=FVector::Distance(Actual,F.Stop.GetLocation())/4200.;
        const double RingTime=F.Beat-Now;
        PeakTimeError=FMath::Max(PeakTimeError,FMath::Abs(Until-RingTime));
        ++AirSamples;
        FJXAstralOculusPrompt Prompt;
        TArray<FJXAstralOculusPrompt> Following;
        const bool bPrompt=Concert.GetPulseChairPrompt(Prompt,Following);
        if (bPrompt) Following.Add(Prompt);
        const bool Synced=Following.ContainsByPredicate([&](const FJXAstralOculusPrompt& P)
        {
            return P.bDouble==F.bDouble && P.Hands==F.Hands && P.CueTime==F.Beat && P.Location.Equals(Actual,.01) && P.Target.Equals(F.Stop.GetLocation(),.01) &&
                FMath::Abs(P.CountdownRemaining*(F.Beat-F.Preview)-Until)<.00001;
        });
        if (!Synced || !F.Center.Equals(Actual,.01) || PeakTimeError>.00001 || PeakSpeedError>.01 || PeakSpinError>.001)
        {
            Finish(false,FString::Printf(TEXT("chair motion cue=%d t=%.6f prompt=%d remaining=%.6f vs %.6f dV=%.4f dW=%.5f"),
                F.Cue,Now,Synced,Until,RingTime,PeakSpeedError,PeakSpinError)); return false;
        }
        return true;
    }

    bool CheckRoute(AJXWallConcert& Concert)
    {
        if (RouteSamples==0)
        {
            const AJXPulsePlayerStart* Marker=nullptr;
            for (const AActor* Actor : Concert.Boss->GetLevel()->Actors)
                if (IsValid(Actor) && Actor->IsA<AJXPulsePlayerStart>()) Marker=CastChecked<AJXPulsePlayerStart>(Actor);
            if (!Marker) { Finish(false,TEXT("missing Pulse player start")); return false; }
            const FVector Feet=Marker->GetActorLocation()-FVector::UpVector*Marker->HeightAboveFloor;
            const double DeltaYaw=FMath::Abs(FMath::FindDeltaAngleDegrees(
                Marker->GetActorRotation().Yaw,Concert.RoomFrame.Rotator().Yaw));
            UE_LOG(LogTemp,Display,TEXT("JX_PULSE_QA spawn feet=%s standing=%s yawError=%.4f"),
                *Feet.ToString(),*Concert.StandingOrigin.ToString(),DeltaYaw);
            if (!Feet.Equals(Concert.RoomFrame.GetLocation(),.1) || DeltaYaw>.05 || Marker->GetActorEnableCollision())
            {
                Finish(false,TEXT("Pulse spawn did not align with the room floor and forward axis"));
                return false;
            }
        }
        const FVector Point = Concert.Boss->GetActorLocation();
        const double Now = Concert.Playhead;
        const FJXPulseRoute& Route = *Concert.PulseRoute;
        if (Now<=LastRouteTime) return true;
        auto* Mesh=CastChecked<ASkeletalMeshActor>(Concert.Boss)->GetSkeletalMeshComponent();
        const double Pelvis=Mesh->GetSocketTransform(TEXT("pelvis"),RTS_Component).GetLocation().Z;
        MinPelvis=FMath::Min(MinPelvis,Pelvis);
        MaxPelvis=FMath::Max(MaxPelvis,Pelvis);
        auto* Head=Concert.PulseChairs->Hub.Get();
        MinCrown=FMath::Min(MinCrown,FVector::DotProduct(Head->GetUpVector(),
            (Concert.BreachBodyAnchor()-Head->GetComponentLocation()).GetSafeNormal()));
        if (!RouteSamples)
        {
            const FVector FL=Concert.Boss->GetActorForwardVector(), FF=Concert.Boss->GetActorRightVector();
            using R=FJXPulseRoute;
            for (int32 I=0;I<4;++I)
            {
                const FVector Off[]={FF*80.,FF*(-80.),FL*80.,FL*(-80.)};
                if (R::HitSide(Off[I],FL,FF,-Off[I],23.)!=R::HitFront+I)
                {
                    Finish(false,TEXT("directional hit classification")); return false;
                }
            }
        }
        if ((bRouteQA || bHeavyQA) && Now-LastLogTime>=.25)
        {
            const FVector Eye=Concert.StandingOrigin+FVector::UpVector*Concert.DesktopEyeHeight;
            for (FVector End:{Concert.Muzzle->GetComponentLocation(),Head->GetComponentLocation()})
            {
                int32 Side;
                FVector Touch;
                ++SightChecks;
                if (Concert.Room->TraceVisibleRoom(Eye,End,Side,Touch)) ++Obstructions;
            }
        }
        // Optional integration fixture. Feed each side of the animated
        // torso into the real reaction path during the pre-guard lead-in.
        if (bPoseQA && RouteSamples>0 && TestContact<4 && Now-FirstRouteTime>=.18+.61*TestContact)
        {
            const auto Socket=[Mesh](FName Bone){return Mesh->GetSocketLocation(Bone);};
            const FVector LeftAxis=(Socket(TEXT("upperarm_l"))-Socket(TEXT("upperarm_r"))).GetSafeNormal2D();
            const FVector FaceAxis=FVector::CrossProduct(FVector::UpVector,LeftAxis);
            const FVector Rays[]={FaceAxis,-FaceAxis,LeftAxis,-LeftAxis};
            Concert.PlayPulseHit(Socket(TEXT("spine_02"))+100.*Rays[TestContact],-Rays[TestContact],false);
            if (Route.Reaction!=FJXPulseRoute::HitFront+TestContact++)
            {
                Finish(false,TEXT("animated body reaction")); return false;
            }
        }
        const FVector Offset=Point-Concert.BreachBodyAnchor();
        const double Radius=Offset.Size2D();
        const double Facing=FVector::DotProduct(Concert.Boss->GetActorRightVector().GetSafeNormal2D(),-Offset.GetSafeNormal2D());
        const double Yaw=Concert.RoomFrame.InverseTransformVectorNoScale(Offset).Rotation().Yaw;
        const double Dt=RouteSamples ? Now-LastRouteTime : 0.;
        const double Step=RouteSamples ? FVector::Dist(LastRoutePoint,Point) : 0.;
        if (Point.ContainsNaN() || !FMath::IsFinite(Facing) || Facing<.995 ||
            !FMath::IsFinite(Route.SpeedScale) || Route.SpeedScale<=0. || Route.SpeedScale>1.01 ||
            Radius<1750. || Radius>3150. || FMath::Abs(Yaw)>62. || Step>1550.*Dt+3.)
        {
            Finish(false,FString::Printf(TEXT("flight at %.4f pos=%s radius=%.1f yaw=%.1f facing=%.4f step=%.3f dt=%.5f scale=%.3f"),
                Now,*Point.ToString(),Radius,Yaw,Facing,Step,Dt,Route.SpeedScale));
            return false;
        }
        if (!RouteSamples)
        {
            FirstRouteTime=LastMovingTime=Now;
            MinZ=MaxZ=Point.Z;
            MinYaw=MaxYaw=Yaw;
            MinRadius=MaxRadius=Radius;
            Capture(TEXT("FlightStart"));
        }
        if (Step>.0001) LastMovingTime=Now;
        if ((bRouteQA || bHeavyQA) && Now-LastMovingTime>.12)
        {
            Finish(false,FString::Printf(TEXT("stationary boss t=%.3f since=%.3f scale=%.3f cue=%d"),
                Now,LastMovingTime,Route.SpeedScale,Concert.BreachCoreCue));
            return false;
        }
        MinFacing=FMath::Min(MinFacing,Facing);
        MinZ=FMath::Min(MinZ,Point.Z);
        MaxZ=FMath::Max(MaxZ,Point.Z);
        MinYaw=FMath::Min(MinYaw,Yaw);
        MaxYaw=FMath::Max(MaxYaw,Yaw);
        MinRadius=FMath::Min(MinRadius,Radius);
        MaxRadius=FMath::Max(MaxRadius,Radius);
        Distance+=Step;
        const int32 Core=Concert.BreachCoreCue;
        if (Concert.Notes.IsValidIndex(Core) && Concert.Notes[Core].Attack && Concert.ChargeCore->IsVisible())
        {
            const double Until=Concert.Notes[Core].Time-Now;
            if (Until>0. && Until<.3 && Route.SpeedScale<.75 && Dt>0.)
            {
                SlowDistance+=Step;
                SlowSeconds+=Dt;
                MinScale=FMath::Min(MinScale,double(Route.SpeedScale));
                ++SlowFrames;
                Capture(TEXT("FlightPunch"));
            }
        }
        if (Yaw<-24.) Capture(TEXT("FlightLeft"));
        if (Yaw>24.) Capture(TEXT("FlightRight"));
        if (Point.Z>MinZ+120.) Capture(TEXT("FlightHigh"));
        if (Point.Z<MaxZ-120.) Capture(TEXT("FlightLow"));
        const int32 Motion=Route.Locomotion, Hit=Route.Reaction, Strike=Concert.PulseStrikeIndex;
        if (Motion<0 || Motion>4 || (Hit!=INDEX_NONE && (Hit<5 || Hit>8)) ||
            (Strike!=INDEX_NONE && !Concert.PulseStrikes.IsValidIndex(Strike)))
        {
            Finish(false,FString::Printf(TEXT("invalid motion=%d reaction=%d strike=%d"),Motion,Hit,Strike));
            return false;
        }
        Motions|=1u<<Motion;
        if (Hit!=INDEX_NONE)
        {
            Reactions|=1u<<Hit;
            Capture(FString::Printf(TEXT("FlightHit%d"),Hit));
        }
        if (Strike!=INDEX_NONE && Concert.Notes.IsValidIndex(Concert.PulseStrikeCue))
        {
            if (bSideQA) SideCutByCue.Add(Concert.PulseStrikeCue,Strike);
            StrikeMask|=1u<<Strike;
            auto& Strikes=Strike>=6 ? HeavyStrikes : NormalStrikes;
            if (!Strikes.Contains(Concert.PulseStrikeCue))
            {
                Strikes.Add(Concert.PulseStrikeCue);
                UE_LOG(LogTemp,Display,TEXT("JX_FLIGHT strike=%d cue=%d t=%.3f"),Strike,Concert.PulseStrikeCue,Now);
            }
            Capture(FString::Printf(TEXT("FlightStrike%d"),Strike));
        }
        if ((bRouteQA || bHeavyQA) && Now-LastLogTime>=.25)
        {
            LastLogTime=Now;
            UE_LOG(LogTemp,Display,TEXT("JX_FLIGHT t=%.3f root=%s yaw=%.2f dot=%.5f speed=%.2f scale=%.3f motion=%d reaction=%d strike=%d"),
                Now,*Point.ToString(),Yaw,Facing,Dt>0.?Step/Dt:0.,Route.SpeedScale,Motion,Hit,Strike);
        }
        LastRoutePoint=Point;
        LastRouteTime=Now;
        ++RouteSamples;
        return true;
    }

    bool FlightPassed() const
    {
        if (bWardQA)
        {
            UE_LOG(LogTemp,Display,TEXT("JX_WARD_QA fired=%d hits=%d fades=%d beatScored=%d"),
                WardFired,WardHits,WardFades,bWardBeat);
            if (WardFired!=3 || WardHits!=3 || WardFades!=2 || !bWardBeat) return false;
        }
        const double Duration=LastRouteTime-FirstRouteTime;
        UE_LOG(LogTemp,Display,TEXT("JX_PULSE_QA flight samples=%d seconds=%.2f dotMin=%.5f distance=%.1f z=[%.1f,%.1f] yaw=[%.1f,%.1f] radius=[%.1f,%.1f] slowFrames=%d slowCm=%.1f slowSec=%.2f minScale=%.3f motions=%x reactions=%x strikes=%x normal=%d heavy=%d skip=%d"),
            RouteSamples,Duration,MinFacing,Distance,MinZ,MaxZ,MinYaw,MaxYaw,MinRadius,MaxRadius,SlowFrames,
            SlowDistance,SlowSeconds,MinScale,Motions,Reactions,StrikeMask,NormalStrikes.Num(),HeavyStrikes.Num(),SkipDoubles.Num());
        UE_LOG(LogTemp,Display,TEXT("JX_FLIGHT pose range=[%.3f,%.3f] crownMin=%.5f"),MinPelvis,MaxPelvis,MinCrown);
        UE_LOG(LogTemp,Display,TEXT("JX_FLIGHT visibility checks=%d blocked=%d fixtureContacts=%d"),SightChecks,Obstructions,TestContact);
        UE_LOG(LogTemp,Display,TEXT("JX_KATANA depth checks=%d maxWakeCm=%.1f columns=%d midFlight=%d maxTailZRatio=%.4f maxForwardStepCm=%.6f sideViews=%d"),
            WakeSamples,MaxWakeCm,Columns,MidFlightSamples,MaxTailZRatio,MaxForwardStepCm,SideFrames.Num());
        if (bPoseQA && (TestContact!=4 || (Reactions&0x1e0u)!=0x1e0u)) return false;
        if (!bRouteQA && !bHeavyQA) return true;
        if (!SightChecks || Obstructions) return false;
        if (MaxPelvis-MinPelvis<3. || MinCrown<.92) return false;
        if (bHeavyQA && (SkipDoubles.Num()!=2 || HeavyStrikes.Num()<2 || Reactions==0 ||
            ObservedInterrupts.IsEmpty() || (StrikeMask&0xc0u)!=0xc0u)) return false;
        if (Duration<2. || RouteSamples<10 || Distance<100. || MaxZ-MinZ<15. || MaxYaw-MinYaw<4. ||
            SlowFrames<2 || SlowSeconds<=0. || SlowDistance<SlowSeconds*2. || NormalStrikes.IsEmpty()) return false;
        // Short charts may finish before the first side change or have only a finishing punch.
        return Duration<36. || (MinYaw<-23. && MaxYaw>23. && MaxZ-MinZ>100. &&
            (Motions&6u)==6u && Reactions!=0 && MinScale<.5 &&
            (NormalStrikes.Num()<6 || (StrikeMask&0x3fu)==0x3fu));
    }

    // Each segment of the cut must belong to a triangle on each side. Check
    // actual vertex indices, independent of triangle order or quad diagonal.
    static bool HasSharedRoot(const TArray<uint32>& Indices)
    {
        if (Indices.Num()!=6*(Columns-1)*(Rows-1)) return false;
        uint8 Sides[Columns-1]={};
        for (int32 I=0; I<Indices.Num(); I+=3)
        {
            for (int32 K=0; K<3; ++K)
            {
                const uint32 A=Indices[I+K], B=Indices[I+(K+1)%3];
                if (A>=Columns*Rows) return false;
                const uint32 Left=FMath::Min(A,B), Right=FMath::Max(A,B);
                if (Left%Rows!=RootRow || Right!=Left+Rows) continue;
                if (Right>=Columns*Rows) return false;
                const uint32 Other=Indices[I+(K+2)%3];
                const uint8 Side=(Other==Left-1 || Other==Right-1) ? 1 :
                    (Other==Left+1 || Other==Right+1) ? 2 : 0;
                if (!Side || (Sides[Left/Rows]&Side)) return false;
                Sides[Left/Rows]|=Side;
            }
        }
        for (uint8 Mask : Sides)
            if (Mask!=3) return false;
        return true;
    }

    // Independent oblique view. The gameplay camera still owns the eye position,
    // the weapon's facing choice, and every tracked input throughout this test.
    void CaptureSide(UProceduralMeshComponent& Wave, int32 Cue, double Alpha, double Length)
    {
        const int32* Cut=SideCutByCue.Find(Cue);
        if (!Cut || SideFrames.Contains(*Cut) || Alpha<.46 || Alpha>.80) return;
        auto* Camera=SideCamera.Get();
        if (!Camera)
        {
            Camera=NewObject<USceneCaptureComponent2D>(Wave.GetOwner(),NAME_None,RF_Transient);
            Camera->bCaptureEveryFrame=false;
            Camera->bCaptureOnMovement=false;
            Camera->CaptureSource=SCS_FinalColorLDR;
            Camera->PrimitiveRenderMode=ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
            Camera->ShowFlags.SetAtmosphere(false);
            Camera->ShowFlags.SetFog(false);
            Camera->ShowFlags.SetPostProcessMaterial(false);
            Camera->FOVAngle=48.f;
            Wave.GetOwner()->AddInstanceComponent(Camera);
            Camera->RegisterComponent();
            SideCamera=Camera;
        }
        const FTransform& At=Wave.GetComponentTransform();
        const auto& Grid=Wave.GetProcMeshSection(JXKatana::Edge)->ProcVertexBuffer;
        const int32 LastRoot=(Columns-1)*Rows+RootRow;
        const double Side=Grid[RootRow].Position.Z+Grid[LastRoot].Position.Z>0. ? -1. : 1.;
        const FVector Forward=-.48*At.GetUnitAxis(EAxis::Y)+.877*Side*At.GetUnitAxis(EAxis::Z);
        const FQuat View=FRotationMatrix::MakeFromXZ(Forward,-Side*At.GetUnitAxis(EAxis::X)).ToQuat();
        // Camera right has a positive dot product with travel on both sides.
        // Fit all actual vertices, including the ends of a fully stretched wake.
        FBox Bounds(ForceInit);
        for (const auto& V : Grid)
            Bounds+=View.UnrotateVector(At.TransformVector(V.Position));
        constexpr int32 Width=1280, Height=800;
        const FVector Half=Bounds.GetExtent();
        const double Framing=1.12*FMath::Max(Half.Y,Half.Z*Width/Height);
        FVector Eye=Bounds.GetCenter();
        Eye.X=Bounds.Min.X-Framing/FMath::Tan(FMath::DegreesToRadians(.5*Camera->FOVAngle));
        Camera->SetWorldLocationAndRotation(At.GetLocation()+View.RotateVector(Eye),View);
        Camera->ClearShowOnlyComponents();
        Camera->ShowOnlyComponent(&Wave);
        auto* Target=NewObject<UTextureRenderTarget2D>(GetTransientPackage(),NAME_None,RF_Transient);
        SideFrames.FindOrAdd(*Cut).Reset(Target);
        Target->ClearColor=FLinearColor::Black;
        Target->InitCustomFormat(Width,Height,PF_B8G8R8A8,false);
        // Clear now so UE's deferred first-use clear cannot erase a retained frame.
        Target->UpdateResourceImmediate(true);
        Camera->TextureTarget=Target;
        Camera->CaptureScene();
        UE_LOG(LogTemp,Display,TEXT("JX_KATANA side cut=%d cue=%d alpha=%.3f side=%.0f rightDotTravel=%.4f wakeCm=%.1f eye=%s"),
            *Cut,Cue,Alpha,Side,View.GetAxisY()|At.GetUnitAxis(EAxis::Y),Length,*Camera->GetComponentLocation().ToString());
    }

    // Retain at most eight targets. Readback and PNG encoding wait until the
    // round is over so neither can delay a guard or punch in the music loop.
    bool SaveSideFrames()
    {
        if (auto* Camera=SideCamera.Get()) Camera->DestroyComponent();
        const FString Prefix=CapturePath.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("JXKatanaLight/Run")) :
            FPaths::Combine(FPaths::GetPath(CapturePath),FPaths::GetBaseFilename(CapturePath));
        const FString Folder=FPaths::GetPath(Prefix);
        if (!Folder.IsEmpty()) IFileManager::Get().MakeDirectory(*Folder,true);
        bool bSaved=true;
        for (const auto& Frame : SideFrames)
        {
            const FString Path=Prefix+FString::Printf(TEXT("_Side_%d.png"),Frame.Key);
            FImage Image;
            const bool bRead=FImageUtils::GetRenderTargetImage(Frame.Value.Get(),Image);
            if (bRead) FImageCore::SetAlphaOpaque(Image);
            const bool bWritten=bRead && FImageUtils::SaveImageByExtension(*Path,Image);
            UE_LOG(LogTemp,Display,TEXT("JX_KATANA side cut=%d saved=%d path=%s"),Frame.Key,bWritten,*Path);
            bSaved &= bWritten;
        }
        SideFrames.Reset();
        return bSaved;
    }

    void Finish(bool bPass, const FString& Detail)
    {
        bFinished = true;
        if (bSideQA) bPass &= SaveSideFrames();
        UE_LOG(LogTemp, Display, TEXT("JX_PULSE_QA %s %s"), bPass ? TEXT("PASS") : TEXT("FAIL"), *Detail);
        FPlatformMisc::RequestExitWithStatus(false, bPass ? 0 : 1);
    }

    void Capture(const FString& Suffix)
    {
        if (bCaptureFlight && bWindQA && !Suffix.StartsWith(TEXT("Movie_"))) return;
        // In movie mode a synchronous PNG can stall the next ripple frames.
        if (bCaptureFlight && bWardQA && Suffix.StartsWith(TEXT("Ward"))) return;
        if (CapturePath.IsEmpty() || Captured.Contains(Suffix) || FScreenshotRequest::IsScreenshotRequested()) return;
        const FString Path = FPaths::Combine(FPaths::GetPath(CapturePath),
            FPaths::GetBaseFilename(CapturePath) + TEXT("_") + Suffix + (Suffix.StartsWith(TEXT("Movie_"))?TEXT(".jpg"):TEXT(".png")));
        FScreenshotRequest::RequestScreenshot(Path, false, false);
        Captured.Add(Suffix);
    }

    // The first 3.5 s of the route precede the first guard. Send a lone
    // off-beat punch, wait for its shell to disappear, then alternate hands.
    bool CheckWard(AJXWallConcert& Concert)
    {
        const double Now=Concert.Playhead, Elapsed=Now-Concert.PulseChairs->Combat;
        const FJXPulseWard* Ward=Concert.PulseWard.Get();
        const auto Fail=[&](const TCHAR* Why)
        {
            Finish(false,FString::Printf(TEXT("Ward %s t=%.3f fired=%d contacts=%d fades=%d"),
                Why,Now,WardFired,Ward?Ward->ImpactCount:-1,WardFades));
            return false;
        };
        if (Concert.BreachShield->IsVisible()) return Fail(TEXT("old shield visible"));
        if (!Ward || !Ward->Shell.IsValid() || !(Ward->Radius>0.) || Ward->Center.ContainsNaN())
            return Elapsed<.15 || Fail(TEXT("missing combat sphere"));
        const UStaticMeshComponent* Shell=Ward->Shell.Get();
        const bool bVisible=Shell->IsVisible();
        if (bVisible && (!Shell->GetStaticMesh() || !Cast<UMaterialInstanceDynamic>(Shell->GetMaterial(0)) ||
            Shell->GetCollisionEnabled()!=ECollisionEnabled::NoCollision ||
            !Shell->GetComponentLocation().Equals(Ward->Center,.1) ||
            FMath::Abs(Shell->GetStaticMesh()->GetBounds().BoxExtent.Z*Shell->GetComponentScale().Z-Ward->Radius)>.1))
            return Fail(TEXT("rendered shell diverged from combat sphere"));
        if (WardFades==2)
        {
            if (bVisible || Ward->ImpactCount!=3) return Fail(TEXT("unexpected block after pair"));
            if (!bWardBeat && Concert.Attacks>WardAttacks)
            {
                for (int32 Cue:Punched)
                    if (Concert.ScoredShotNotes.Contains(Cue))
                    {
                        bWardBeat=true;
                        Capture(TEXT("WardBeat"));
                        UE_LOG(LogTemp,Display,TEXT("JX_WARD_QA beat passed cue=%d t=%.3f"),Cue,Now);
                        break;
                    }
            }
            return true;
        }
        if (WardSampleAt<0.)
        {
            WardHP=Concert.BossHP;
            WardScore=Concert.Score;
            WardAttacks=Concert.Attacks;
        }
        if (Concert.BossHP!=WardHP || Concert.Score!=WardScore || Concert.Attacks!=WardAttacks)
            return Fail(TEXT("off-beat punch affected score or damage"));
        FVector Eye,Look;
        const FVector Reach=Concert.ViewGuard(Eye,Look);
        const FVector Right=FVector::CrossProduct(FVector::UpVector,Ward->Center-Eye).GetSafeNormal();
        const double Dt=Now-WardSampleAt;
        const FVector Velocity=WardSampleAt>=0. && Dt>.0001 ? (Ward->Center-WardPrevious)/Dt : FVector::ZeroVector;
        WardPrevious=Ward->Center;
        WardSampleAt=Now;
        if (Ward->ImpactCount!=WardHits)
        {
            if (Ward->ImpactCount!=WardHits+1 || Ward->ImpactCount!=WardFired || !bVisible)
                return Fail(TEXT("missing visible physical contact"));
            WardImpactAt=Now;
            ++WardHits;
            const double Side=FVector::DotProduct(Right,Ward->LastImpactNormal);
            int32 Live=0;
            for (const auto& Hit:Ward->Hits) if (Hit.Age<FJXPulseWard::Duration) ++Live;
            UE_LOG(LogTemp,Display,TEXT("JX_WARD_QA impact=%d t=%.3f flight=%.3f side=%.3f normal=%s radius=%.1f live=%d"),
                WardHits,Now,Now-WardShotAt,Side,*Ward->LastImpactNormal.ToString(),Ward->Radius,Live);
            if (Live!=(WardHits==3 ? 2 : 1)) return Fail(TEXT("wrong number of overlapping ripples"));
            if (!Ward->LastImpactNormal.IsNormalized() || (WardHits==2?Side:-Side)<.12)
                return Fail(TEXT("expected off-centre impact"));
        }
        if (WardFired>WardHits && Now-WardShotAt>.35) return Fail(TEXT("missed target"));
        if (!WardHits || (WardHits==1 && WardFades==1))
        {
            if (bVisible) return Fail(TEXT("shell visible while idle"));
            if (!WardFired && Elapsed>=.12) Capture(TEXT("WardBefore"));
            if (WardFades==1) Capture(TEXT("WardClear"));
        }
        else
        {
            const double Age=Now-WardImpactAt;
            if (bVisible)
            {
                if (Age>FJXPulseWard::Duration+.15) return Fail(TEXT("shell failed to fade"));
                if (Age>=.065) Capture(WardHits==1?TEXT("WardSingle"):WardHits==2?TEXT("WardPairA"):TEXT("WardPairB"));
                if (WardHits==1 && Age>=.35) Capture(TEXT("WardSpread"));
                if (WardHits==1 && Age>=.62) Capture(TEXT("WardFade"));
            }
            else
            {
                if (Age<FJXPulseWard::Duration-.05 || WardHits==2) return Fail(TEXT("premature fade"));
                ++WardFades;
                Capture(WardFades==1?TEXT("WardClear"):TEXT("WardAfter"));
                UE_LOG(LogTemp,Display,TEXT("JX_WARD_QA cleared=%d t=%.3f age=%.3f"),WardFades,Now,Age);
            }
        }
        if (WardFired==3 || WardFired!=WardHits || Dt<=.0001) return true;
        if (!WardFired ? Elapsed<.30 : WardFired==1 ? (!WardFades || Elapsed<1.34) : Now-WardShotAt<.22)
            return true;
        // Lead the moving surface by the expected flight time. Only the
        // input direction is supplied. Grading, flight and collision are live.
        const bool bLeft=WardFired!=1;
        const FVector Aim=Ward->Center+Velocity*.13+Right*((bLeft?-.44:.44)*Ward->Radius);
        const uint64 Order=Concert.NextShotOrder;
        if (!Concert.FireFromHandInDirection((Aim-Reach).GetSafeNormal(),bLeft))
            return Fail(TEXT("input rejected"));
        const auto* Shot=Concert.OutgoingShots.FindByPredicate([Order](const AJXWallConcert::FOutgoingShot& S)
            { return S.Order==Order && S.bActive; });
        if (!Shot || Shot->bOnBeat || Shot->Cue!=INDEX_NONE) return Fail(TEXT("expected off-beat flight"));
        WardShotAt=Now;
        ++WardFired;
        UE_LOG(LogTemp,Display,TEXT("JX_WARD_QA fired=%d t=%.3f hand=%d"),WardFired,Now,Shot->Hand);
        return true;
    }

    static FString ChartSignature(const AJXWallConcert& Concert)
    {
        FString Signature;
        for (const AJXWallConcert::FNote& Cue : Concert.Notes)
            Signature += FString::Printf(TEXT("%.8f:%d:%d:%.8f:%u:%.8f/"), Cue.Time, Cue.Attack, Cue.bChairDouble, Cue.Response, Cue.PulseVariation, Cue.PulseRelease);
        return Signature;
    }

    bool Import(AJXWallConcert& Concert, const TCHAR* Name)
    {
        Concert.LocalPath = FPaths::Combine(Fixtures, Name);
        return Concert.SelectTrack(2) && Concert.IsPulseGroveStage() && !Concert.Notes.IsEmpty();
    }

    bool CheckChart(const AJXWallConcert& Concert)
    {
        double Previous = -1.;
        double First = -1.;
        double MinimumGap = TNumericLimits<double>::Max();
        int32 Guards = 0, Singles = 0, Doubles = 0;
        FirstGuard = -1.;
        if (!Concert.Track || Concert.Notes.IsEmpty())
        {
            Finish(false, FString::Printf(TEXT("empty chart after analysis: %s"), *Concert.Message));
            return false;
        }
        for (const AJXWallConcert::FNote& Cue : Concert.Notes)
        {
            const double Target = Cue.Attack ? Cue.Time : Concert.GuardPerfectCueTime(Cue.Time);
            if (AJXWallConcert::ReactionPreviewStart(Target) < AJXWallConcert::PulseFreeBreakSeconds - .000001)
            {
                Finish(false, FString::Printf(TEXT("cue %.3f would be shown before the free-break interval ends"), Target));
                return false;
            }
            if (Previous >= 0.)
                MinimumGap = FMath::Min(MinimumGap, Target - Previous);
            else
                First = Target;
            Previous = Target;
            if (!FMath::IsFinite(Target) || Target >= Concert.Track->Seconds() ||
                (!Cue.Attack && !FMath::IsNearlyEqual(Target, Cue.DefenseBeat, .000002)) ||
                (Cue.Attack && Cue.HasHeavyProjectile() && !Cue.bPulseDouble &&
                    (Cue.ResponseBeat - Target < 1.64 - .000002 || Cue.Response >= Concert.Track->Seconds())))
            {
                Finish(false, FString::Printf(TEXT("invalid mapping cue=%s beat=%.6f guard=%.6f response=%.6f"),
                    *Cue.Id.ToString(), Target, Cue.DefenseBeat, Cue.ResponseBeat));
                return false;
            }
            if (!Cue.Attack)
            {
                if (FirstGuard < 0.) FirstGuard = Target;
                ++Guards;
            }
            else if (Cue.HasHeavyProjectile()) ++Doubles;
            else ++Singles;
        }
        const int32 N=Concert.Notes.IndexOfByPredicate([](const AJXWallConcert::FNote& Note){return Note.ReferenceId!=TEXT("PulseChair");});
        const double FirstBoss=N<0?-1.:(Concert.Notes[N].Attack?Concert.Notes[N].Time:Concert.Notes[N].DefenseBeat);
        if (N<=0 || FirstBoss-Concert.Notes[N-1].Time<Concert.PulseTransitionSeconds-.000002 || !Concert.Notes.Last().Attack)
        {
            Finish(false,TEXT("missing opening, assembly gap or finishing punch")); return false;
        }
        int32 Pairs=0, Quick=0;
        for (int32 I=0; I<Concert.Notes.Num(); ++I)
        {
            const auto& Note=Concert.Notes[I];
            if ((I<N)!=(Note.ReferenceId==TEXT("PulseChair")) || (I<N && Note.HasHeavyProjectile()) ||
                (Note.bChairDouble && (I>=N || I<2 || Note.Time-Concert.Notes[I-1].Time<1.18-.000002 ||
                    (I+1<N && Concert.Notes[I+1].Time-Note.Time<1.55-.000002))))
            {
                Finish(false,TEXT("invalid chair pair or boss response")); return false;
            }
            if (Note.bChairDouble) ++Pairs;
            if (I && I<N && Note.Time-Concert.Notes[I-1].Time<1.) ++Quick;
        }
        UE_LOG(LogTemp,Display,TEXT("JX_CHAIR_QA cues=%d pairs=%d fastIntervals=%d"),N,Pairs,Quick);
        if (bMissPairTest && !Pairs) { Finish(false,TEXT("missing test pair")); return false; }
        SkipDoubles.Reset();
        if (bHeavyQA)
        {
            if (Doubles<3)
            {
                Finish(false,TEXT("JXFlightHeavyQA requires three double punches to test two misses and one interrupt"));
                return false;
            }
            for (int32 I=N; I<Concert.Notes.Num() && SkipDoubles.Num()<2; ++I)
                if (Concert.Notes[I].Attack && Concert.Notes[I].HasHeavyProjectile()) SkipDoubles.Add(I);
        }
        FirstBeat = First;
        SingleCount = Singles;
        DoubleCount = Doubles;
        GuardCount = Guards;
        if ((SongPath.IsEmpty() && (Guards == 0 || Singles == 0 || Doubles == 0 || MinimumGap >= 3.2)) ||
            MinimumGap < .49 - .000002)
        {
            Finish(false, FString::Printf(TEXT("fixture chart invalid first=%.3f gap=%.3f guard=%d single=%d double=%d"),
                First, MinimumGap, Guards, Singles, Doubles));
            return false;
        }
        UE_LOG(LogTemp, Display, TEXT("JX_PULSE_QA chart first=%.3f minGap=%.3f guard=%d single=%d double=%d"),
            First, MinimumGap, Guards, Singles, Doubles);
        return true;
    }

    void BeginRound(AJXWallConcert& Concert)
    {
        ImportStarted = FPlatformTime::Seconds();
        if (!SongPath.IsEmpty())
        {
            Concert.BeginPulseImport(SongPath);
            bSawAsync = Concert.bAnalyzingPulse;
            return;
        }
        if (!Import(Concert, TEXT("AdaptiveBass.wav")))
        {
            Finish(false, FString::Printf(TEXT("AdaptiveBass import: %s"), *Concert.Message));
            return;
        }
        const FString Bass = ChartSignature(Concert);
        if (!CheckChart(Concert)) return;
        if (!Import(Concert, TEXT("AdaptiveDrum.wav")))
        {
            Finish(false, FString::Printf(TEXT("AdaptiveDrum import: %s"), *Concert.Message));
            return;
        }
        ExpectedSignature = ChartSignature(Concert);
        if (Bass == ExpectedSignature)
        {
            Finish(false, TEXT("fixture charts did not differ across tracks"));
            return;
        }
        Concert.BeginPulseImport(FPaths::Combine(Fixtures, TEXT("AdaptiveDrum.wav")));
        bSawAsync = Concert.bAnalyzingPulse;
    }

    void CheckImport(AJXWallConcert& Concert)
    {
        if (Concert.bAnalyzingPulse)
        {
            if (Concert.PulseProgress < 0.f || Concert.PulseProgress > 1.f || !Concert.Notes.IsEmpty())
                Finish(false, TEXT("partial chart or invalid progress during background import"));
            else Capture(TEXT("Analysis"));
            return;
        }
        if (ReadyFrames++ == 0)
        {
            if (!bSawAsync || !Concert.IsPulseGroveStage() ||
                (!ExpectedSignature.IsEmpty() && ExpectedSignature != ChartSignature(Concert)))
            {
                Finish(false, TEXT("asynchronous import path missing or inconsistent with synchronous import"));
                return;
            }
            if (!CheckChart(Concert)) return;
            TimeoutSeconds = FMath::Max(TimeoutSeconds, Concert.Track->Seconds() + 120.);
            UE_LOG(LogTemp, Display, TEXT("JX_PULSE_QA async duration=%.3f bpm=%.3f first=%.6f firstGuard=%.6f"),
                Concert.Track->Seconds(), Concert.LocalBPM, FirstBeat, FirstGuard);
        }
        Capture(TEXT("Ready"));
        if (ReadyFrames >= 4) Concert.InputKey(EKeys::Enter);
    }

    bool CheckWind(AJXWallConcert& Concert, double Age)
    {
        const auto& C=*Concert.PulseChairs;
        const auto* Wind=C.Storm.Get();
        // The visible replica is attached to the room. Hiding the samurai
        // or its scoring target alone can leave that replica in mid-air.
        const auto* Core=Concert.FixedBossCoreVisual.Get();
        const int32 Phase=Age<0. ? 0 : Age<8.3 ? 1 : 2;
        const bool bCoreVisible=Core && Core->IsVisible();
        if (bCoreVisible)
        {
            UE_LOG(LogTemp,Error,TEXT("JX_WIND core remains visible age=%.4f mesh=%s point=%s"),
                Age,*GetNameSafe(Core->GetStaticMesh()),*Core->GetComponentLocation().ToString());
            return false;
        }
        if (Phase!=LastWindCorePhase)
        {
            LastWindCorePhase=Phase;
            UE_LOG(LogTemp,Display,TEXT("JX_WIND core check phase=%s age=%.4f present=%d visible=%d"),
                Phase==0?TEXT("fall"):Phase==1?TEXT("landed"):TEXT("tail"),Age,int32(Core!=nullptr),int32(bCoreVisible));
        }
        if (bSkipFinisher || Age<0.)
            return C.WindAge<0. && (!Wind || !Wind->IsActive());
        if (C.bFallen) return Concert.Boss->IsHidden();
        auto* Body=CastChecked<ASkeletalMeshActor>(Concert.Boss)->GetSkeletalMeshComponent();
        if (!C.bWindFinale || Concert.Boss->IsHidden() || !Wind || !Wind->IsActive() ||
            !FMath::IsNearlyEqual(double(Wind->GetDesiredAge()),Age,.001) || !C.WindCoat.IsValid() ||
            Body->GetMaterial(0)!=C.WindCoat.Get()) return false;
        const double Height=Concert.Boss->GetActorLocation().Z-C.FallTo.Z;
        const float Fade=C.WindCoat->K2_GetScalarParameterValue(TEXT("PulseDissolve"));
        const FVector Hand=Body->GetSocketTransform(TEXT("hand_r"),RTS_Component).GetLocation();
        if ((Age<2.35 && Fade>.15f) || (Age<8. && Fade>.65f)) return false;
        if (!bHeld) StormOrigin=Wind->GetComponentLocation();
        if (!StormOrigin.Equals(Wind->GetComponentLocation(),.01) || Height<LastLiftHeight-.01) return false;
        LastLiftHeight=Height;
        if (Age<.55)
        {
            bHeld=true;
            RestHand=Hand;
            return FMath::Abs(Height)<.01 && Fade==0.f;
        }
        if (!bLifted && Height>.01)
        {
            UE_LOG(LogTemp,Display,TEXT("JX_WIND first rise age=%.4f height=%.3f animation=%s"),
                Age,Height,*GetNameSafe(C.WindLift.Get()));
            bLifted=true;
        }
        if (!bEroded && Fade>.45f && Fade<.95f && Height>100. && !Hand.Equals(RestHand,2.))
        {
            FloatingHand=Hand;
            UE_LOG(LogTemp,Display,TEXT("JX_WIND dissolving age=%.4f height=%.1f fade=%.3f handTravelLocal=%.2f"),
                Age,Height,Fade,FVector::Dist(Hand,RestHand));
            bEroded=true;
        }
        if (!bWindTail && Age>=8.3 && Fade>.60f && Fade<.90f && Height>880. && bEroded && !Hand.Equals(FloatingHand,.5))
        {
            UE_LOG(LogTemp,Display,TEXT("JX_WIND tail age=%.4f height=%.1f fade=%.3f handTravelLocal=%.2f"),
                Age,Height,Fade,FVector::Dist(Hand,FloatingHand));
            bWindTail=true;
        }
        return (Age>=9.28 || Fade<1.f) && (Age<=.56 || Height>0.);
    }

    void Play(AJXWallConcert& Concert, APlayerController& Controller)
    {
        if (!Concert.Boss || !Concert.Boss->ActorHasTag(TEXT("JX_PulseSamuraiBoss")) ||
            !Concert.PulseAttackLibrary || Concert.PulseStrikes.Num() != 8 || !Concert.PulseChairs ||
            Concert.PulseWaveMaterials.Num() != JXKatana::LayerCount || (!Concert.PulseRoute && Concert.PulseChairs->DeathAt<0.) ||
            Concert.AstralOculus.IsValid() || Concert.CityHandPhase.IsValid())
        {
            Finish(false, TEXT("streaming did not prepare the single authored Samurai and complete attack library"));
            return;
        }
        const double Now = Concert.Playhead;
        auto& Chairs=*Concert.PulseChairs;
        if (bWardQA && Concert.PulseCombatReady() && !CheckWard(Concert)) return;
        const bool bShowChairs=bChairCapture && Now>=Chairs.FirstChair-3.2 && Now<Chairs.Begin+.1;
        const double CaptureStart=bWindQA ? Concert.Notes.Last().Time-1.5 : Chairs.Begin-.5;
        if ((bShowChairs || (bCaptureFlight && Now>=CaptureStart)) && !FScreenshotRequest::IsScreenshotRequested())
        {
            const double Clock=Now+Concert.PostAudioVisualSeconds;
            const int32 Frame=FMath::FloorToInt(Clock*(bWindQA?60.:24.));
            if (Frame>LastCaptureTick)
            {
                Capture(FString::Printf(TEXT("Movie_%07d"),FMath::RoundToInt(Clock*1000.)));
                LastCaptureTick=Frame;
            }
        }
        if (Chairs.DeathAt>=0.)
        {
            // Optional inspection angle for checking ground contact and limb lag.
            if (!bSawFall && bWindQA && bWindView)
            {
                const FVector Center=Chairs.FallTo+FVector::UpVector*440.;
                const FVector Eye=Center+Concert.RoomFrame.TransformVectorNoScale(FVector(-1260.,-1340.,860.));
                auto* Camera=Concert.GetWorld()->SpawnActor<ACameraActor>(Eye,(Center-Eye).Rotation());
                Camera->GetCameraComponent()->SetFieldOfView(69.f);
                Controller.SetViewTarget(Camera);
            }
            bSawFall=true;
            const double Age=Chairs.WindAge;
            if (bWindQA && !CheckWind(Concert,Age))
            {
                Finish(false,FString::Printf(TEXT("invalid wind finale at storm age %.4f"),Age));
                return;
            }
            if (Now+Concert.PostAudioVisualSeconds>Chairs.DeathAt+1.39) Capture(TEXT("DownIdle"));
            if (Now+Concert.PostAudioVisualSeconds>Chairs.DeathAt+.44) Capture(TEXT("Fall"));
            return;
        }
        if (Concert.PulseCombatReady())
        {
            if (!CheckRoute(Concert)) return;
            if (bRouteQA || bWardQA)
            {
                FVector Eye;
                FRotator Look;
                Controller.GetPlayerViewPoint(Eye,Look);
                const FVector Target=bWardQA && Concert.PulseWard && WardFades<2 ?
                    Concert.PulseWard->Center : Concert.Muzzle->GetComponentLocation();
                Controller.SetControlRotation((Target-Eye).Rotation());
                const auto& Route=*Concert.PulseRoute;
                if (Concert.bPulseStrikeReleased && Now>Route.ReleasedAt+.03 && Now<Route.ReleasedAt+.18)
                    Capture(FString::Printf(TEXT("Release%d"),Concert.PulseStrikeIndex));
                if (Route.Reaction>=0 && Now>Route.ReactionAt+.07)
                    Capture(FString::Printf(TEXT("Reaction%d"),Route.Reaction));
            }
        }
        if (Now<Chairs.Combat && (!Concert.BreachVolleys.IsEmpty() || Concert.PulseStrikeCue!=INDEX_NONE ||
            (Now<Chairs.Begin && !Concert.Boss->IsHidden())))
        {
            Finish(false,TEXT("premature boss visibility or combat")); return;
        }
        if (Chairs.bStarted && !Chairs.bAttached)
        {
            bSawRise=true;
            Controller.SetControlRotation(Concert.RoomFrame.Rotator());
            if (Now>Chairs.Begin+(Chairs.Combat-Chairs.Begin)*.49) Capture(TEXT("Twist"));
        }
        if (Chairs.bAttached && !bSawCrown)
        {
            for (int32 I=0; I<Chairs.Count; ++I)
                if (Chairs.Seats[I].Mesh->GetAttachParent()!=(I<Chairs.OuterCount?Chairs.Outer.Get():Chairs.Inner.Get()))
                {
                    Finish(false,TEXT("a chair was not attached to its crown")); return;
                }
            if (Chairs.Queue.Num()!=Chairs.Count || Chairs.Sent!=Chairs.NumChairs || Chairs.Hits!=Chairs.Sent-int32(bMissTest)-int32(bMissPairTest) ||
                (bMissPairTest && MissPair==INDEX_NONE))
            {
                Finish(false,FString::Printf(TEXT("chair queue=%d sent=%d expected=%d hits=%d"),Chairs.Queue.Num(),Chairs.Sent,Chairs.NumChairs,Chairs.Hits)); return;
            }
            if (bChairQA)
            {
                UE_LOG(LogTemp,Display,TEXT("JX_CHAIR_QA chairs=%d airFrames=%d maxTimeError=%.9f maxSpeedError=%.6f maxSpinError=%.6f"),
                    CheckedChairs.Num(),AirSamples,PeakTimeError,PeakSpeedError,PeakSpinError);
                if (CheckedChairs.Num()!=Chairs.NumChairs || AirSamples<Chairs.Sent || !Chairs.Flights.IsEmpty())
                {
                    Finish(false,TEXT("incomplete chair flight")); return;
                }
            }
            bSawCrown=true;
            Capture(TEXT("Summit"));
        }
        const bool bFreeBreak = Now < AJXWallConcert::PulseFreeBreakSeconds;
        const int32 Step = JXWallCueLayout::CountInStep(Now, FirstBeat);
        if (Step && !(CountInMask & (1u << Step)))
        {
            if (Now < FirstBeat - Step || Now > FirstBeat - Step + .15)
            {
                Finish(false, TEXT("late first action countdown"));
                return;
            }
            CountInMask |= 1u << Step;
            Capture(FString::Printf(TEXT("Count%d"), Step));
            UE_LOG(LogTemp, Display, TEXT("JX_PULSE_QA count_in step=%d target=%.6f frame=%.6f"), Step, FirstBeat, Now);
        }
        if (FirstGuard > 0. && Now >= FirstGuard - JXWallCueLayout::RingSeconds &&
            Now <= FirstGuard && !bFirstGuardRing)
        {
            const int32 FirstGuardCue = Concert.Notes.IndexOfByPredicate([](const AJXWallConcert::FNote& Note){return !Note.Attack;});
            bFirstGuardRing = Concert.DrawnGuardWarnings.Contains(FirstGuardCue);
            if (bFirstGuardRing)
            {
                UE_LOG(LogTemp, Display, TEXT("JX_PULSE_QA guard_preview target=%.6f firstDraw=%.6f"), FirstGuard, Now);
                if (Now > FirstGuard - JXWallCueLayout::RingSeconds + .15)
                {
                    Finish(false, TEXT("first defense ring was not given its full warning"));
                    return;
                }
            }
        }
        if (FirstGuard > 0. && Now >= FirstGuard - .5 && Now < FirstGuard) Capture(TEXT("Guard"));
        bool& bObservedPlayerBall = bFreeBreak ? bOpeningPlayerBall : bAttackPlayerBall;
        if (!bObservedPlayerBall)
        {
            bObservedPlayerBall = Concert.OutgoingShots.ContainsByPredicate([&](const AJXWallConcert::FOutgoingShot& Shot)
            {
                const AFistWave* Flight = Shot.FlightVisual.Get();
                return Shot.bActive && (bFreeBreak || Shot.bOnBeat) && Flight &&
                    !Flight->GetActorEnableCollision() && Flight->GetActorLocation().Equals(Shot.Position);
            });
            if (bObservedPlayerBall)
                UE_LOG(LogTemp, Display, TEXT("JX_PULSE_QA playerBall opening=%d pcm=%.3f deliveryFlightMatchesSweep=1"),
                    bFreeBreak, Now);
        }
        if (bFreeBreak)
        {
            if (!Concert.BreachVolleys.IsEmpty() || !Concert.DrawnAttackWarnings.IsEmpty() ||
                !Concert.DrawnGuardWarnings.IsEmpty() || Concert.PulseStrikeCue != INDEX_NONE ||
                Concert.Attacks != 0 || Concert.Blocks != 0 || Concert.PlayerHP != Concert.GetPlayerMaxHP())
            {
                Finish(false, FString::Printf(TEXT("Boss combat appeared during free break at %.3f"), Now));
                return;
            }
            if (Concert.bPulsePlayerOpened) LastFreeBreakTime = Now;
        }
        if (!Concert.bPulsePlayerOpened)
        {
            if (OpeningPulses == 0 || (!Concert.bShotActive && OpeningPulses < 32))
            {
                ++OpeningPulses;
                const FVector Forward = Concert.RoomFrame.GetUnitAxis(EAxis::X);
                Controller.SetControlRotation(Forward.Rotation());
                Concert.QueueMouseEdge(EKeys::LeftMouseButton, true, FPlatformTime::Seconds());
            }
            return;
        }
        if (bFreeBreak)
        {
            if (Now>3.) Capture(TEXT("Ring"));
            return;
        }
        for (const auto& F:Chairs.Flights)
        {
            if (bChairQA && !CheckChair(Concert,F,Now)) return;
            if (Now>=F.Beat-.11 && Now<F.Beat-.05) Capture(TEXT("Chair"));
            if (F.bDouble && Now>=F.Beat-.19 && Now<F.Beat-.08) Capture(TEXT("ChairDouble"));
            if (F.Cue>0 && F.Beat-Concert.Notes[F.Cue-1].Time<1. && Now>=F.Beat-.22 && Now<F.Beat-.14)
                Capture(TEXT("ChairRun"));
            if (bChairQA && F.Cue==0)
            {
                if (Now>F.Start+.45) Capture(TEXT("Lift"));
                if (Now>F.Launch-.09) Capture(TEXT("Pull"));
                if (Now>(F.Launch+F.Beat)*.5) Capture(TEXT("Spin"));
                if (Now>=F.Beat) Capture(TEXT("Contact"));
            }
            if ((bMissTest && !F.Cue) || ChairPunches.Contains(F.Cue)) continue;
            const bool bSecond=F.bDouble && ArmedChairs.Contains(F.Cue);
            const bool bClose=F.Cue>0 && F.Beat-Concert.Notes[F.Cue-1].Time<1.15;
            // Deliberately cross the midpoint of a 108 BPM pair while the
            // earlier chair is still active and the next ring is a preview.
            const bool bOverlap=F.Cue+1<Chairs.NumChairs && Concert.Notes[F.Cue+1].Time-F.Beat<.57;
            const double LateProbe=bOverlap ? .30 : .26;
            const double Offset=bWindowQA?(F.Cue%4==0 && !bClose?-.62:F.Cue%4==1?-.12:F.Cue%4==2?LateProbe:.04):-.04;
            if (Now<F.Beat+Offset || F.bMiss || F.bScored) continue;
            FVector Eye; FRotator Look;
            Controller.GetPlayerViewPoint(Eye,Look);
            if (bSecond)
            {
                if (!F.Hands || Now<F.Input+.11) continue;
                if (F.Hands==3 || F.Hit>=0. || Concert.TryPulseChairPunch(Now,F.Hands==1?0:1,Eye,(F.Center-Eye).GetSafeNormal()))
                {
                    Finish(false,TEXT("one hand completed a two-hand chair")); return;
                }
                Capture(TEXT("ChairOtherHand"));
                ChairPunches.Add(F.Cue);
                if (bMissPairTest && MissPair==INDEX_NONE) { MissPair=F.Cue; continue; }
            }
            else if (F.bDouble) ArmedChairs.Add(F.Cue);
            else ChairPunches.Add(F.Cue);
            const bool bLeft=bSecond ? F.Hands==2 : !F.bDouble || (ArmedChairs.Num()%2)!=0;
            if (bChairCapture)
                Concert.FireFromHandInDirection((F.Center-Eye).GetSafeNormal(),bLeft);
            else
            {
                Controller.SetControlRotation((F.Center-Eye).Rotation());
                Concert.QueueMouseEdge(bLeft?EKeys::LeftMouseButton:EKeys::RightMouseButton,true,FPlatformTime::Seconds());
            }
        }
        if (ReleaseGuardAt >= 0. && Now >= ReleaseGuardAt)
        {
            Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Released, 0.f));
            ReleaseGuardAt = -1.;
        }
        for (int32 Cue : Concert.CityDualHandInterruptCues)
        {
            if (ObservedInterrupts.Contains(Cue)) continue;
            ObservedInterrupts.Add(Cue);
            for (int32 Next = Cue + 1; Next < Concert.Notes.Num(); ++Next)
                if (!Concert.Notes[Next].Attack) { FollowupGuards.Add(Next); break; }
        }
        const auto& Volleys = Concert.BreachVolleys;
        bool bActiveBossSword = false;
        for (const AJXWallConcert::FBreachVolley& Volley : Volleys)
        {
            if (!Concert.Notes.IsValidIndex(Volley.Cue)) continue;
            const AJXWallConcert::FNote& Cue = Concert.Notes[Volley.Cue];
            if (Cue.Attack || Volley.bGuardCounterCore)
            {
                if (Volley.bLaunched || Volley.PulseWave.IsValid() || Concert.PulseStrikeCue == Volley.Cue)
                {
                    Finish(false, FString::Printf(TEXT("Boss used a sword on a player punch cue %s at %.3f"), *Cue.Id.ToString(), Now));
                    return;
                }
                continue;
            }
            if (Volley.bInterrupted || Volley.bResolved || !Volley.bLaunched || Volley.bStopped || Volley.bOpeningShot) continue;
            if (Volley.bAwaitingLateGuard) continue;
            UProceduralMeshComponent* Wave=Volley.PulseWave.Get();
            if (!Wave || Wave->GetNumSections()!=JXKatana::LayerCount || Wave->GetCollisionEnabled()!=ECollisionEnabled::NoCollision ||
                !Wave->GetComponentLocation().Equals(Volley.WaterIntercept ? Volley.WaterIntercept->Display : Volley.Previous,.01))
            {
                Finish(false,TEXT("Missing or displaced katana wave on a live guard cue"));
                return;
            }
            const FProcMeshSection* Section=Wave->GetProcMeshSection(JXKatana::Edge);
            if (!Section || !Cast<UMaterialInstanceDynamic>(Wave->GetMaterial(JXKatana::Edge)) ||
                Section->ProcVertexBuffer.Num()!=Columns*Rows || !HasSharedRoot(Section->ProcIndexBuffer))
            {
                Finish(false,TEXT("Invalid katana surface or disconnected wake triangles"));
                return;
            }
            const auto& Grid=Section->ProcVertexBuffer;
            const FTransform& At=Wave->GetComponentTransform();
            const FVector Travel=(Volley.Target-Volley.Origin).GetSafeNormal();
            constexpr int32 Mid=(Columns/2)*Rows, LastRoot=(Columns-1)*Rows+RootRow;
            const FVector Tip=At.TransformVector(Grid[Mid+RootRow].Position);
            const FVector Tail=At.TransformVector(Grid[Mid+Rows-1].Position);
            const double Length=(Tip-Tail)|Travel;
            if (At.ContainsNaN() || At.GetScale3D().GetMin()<=0. || (At.GetUnitAxis(EAxis::Y)|Travel)<.9999 || !Tip.IsNearlyZero(.01) ||
                (At.TransformVector(Grid[RootRow].Position)|Travel)>=0. ||
                (At.TransformVector(Grid[LastRoot].Position)|Travel)>=0. ||
                !FMath::IsFinite(Length) || Length<-.01 || Length>FVector::Distance(Volley.Origin,Volley.Previous)+.1)
            {
                Finish(false,TEXT("Katana edge or wake is reversed relative to its flight"));
                return;
            }
            if (Now-Volley.Fire>.28 && FVector::Dist(Volley.Target,Volley.Previous)>300.)
            {
                const double TailZRatio=FMath::Abs((Tail-Tip)|At.GetUnitAxis(EAxis::Z))/At.GetScale3D().X;
                if (!FMath::IsFinite(TailZRatio) || TailZRatio>=.45)
                {
                    Finish(false,FString::Printf(TEXT("Katana centre wake cue=%d age=%.3f tailZRatio=%.4f"),
                        Volley.Cue,Now-Volley.Fire,TailZRatio));
                    return;
                }
                ++MidFlightSamples;
                MaxTailZRatio=FMath::Max(MaxTailZRatio,TailZRatio);
            }
            constexpr double ToleranceCm=.01;
            const double YScale=At.GetScale3D().Y;
            for (int32 Col=0; Col<Columns; ++Col)
            {
                const int32 First=Col*Rows;
                const FVector& Root=Grid[First+RootRow].Position;
                const double WingY=Grid[First<Mid ? RootRow : LastRoot].Position.Y;
                if (Grid[First].Position.ContainsNaN() || Root.ContainsNaN() ||
                    FMath::Abs(Grid[First].Position.Y-Root.Y)*YScale>ToleranceCm ||
                    !FMath::IsNearlyEqual(double(Grid[First].UV0.Y),-.42,1.e-5) ||
                    !FMath::IsNearlyZero(double(Grid[First+RootRow].UV0.Y),1.e-5) ||
                    !FMath::IsNearlyEqual(double(Grid[First+Rows-1].UV0.Y),1.,1.e-5) ||
                    Root.Y*YScale>ToleranceCm || (WingY-Root.Y)*YScale>ToleranceCm)
                {
                    Finish(false,FString::Printf(TEXT("Katana UV or wing cue=%d column=%d yCm=%.3f wingCm=%.3f"),
                        Volley.Cue,Col,Root.Y*YScale,WingY*YScale));
                    return;
                }
                for (int32 Row=RootRow+1; Row<Rows; ++Row)
                {
                    const auto& Point=Grid[First+Row];
                    const auto& Prev=Grid[First+Row-1];
                    const double StepCm=(Point.Position.Y-Prev.Position.Y)*YScale;
                    MaxForwardStepCm=FMath::Max(MaxForwardStepCm,StepCm);
                    if (Point.Position.ContainsNaN() || !(Point.UV0.Y>Prev.UV0.Y) ||
                        StepCm>ToleranceCm || (Point.Position.Y-Root.Y)*YScale>ToleranceCm)
                    {
                        Finish(false,FString::Printf(TEXT("Katana wake cue=%d column=%d row=%d stepCm=%.6f v=%.5f prevV=%.5f"),
                            Volley.Cue,Col,Row,StepCm,Point.UV0.Y,Prev.UV0.Y));
                        return;
                    }
                }
            }
            ++WakeSamples;
            MaxWakeCm=FMath::Max(MaxWakeCm,Length);
            if (bSideQA)
                CaptureSide(*Wave,Volley.Cue,(Now-Volley.Fire)/FMath::Max(.001,Volley.Arrival-Volley.Fire),Length);
            bActiveBossSword = bSwordLayers = true;
            bFollowupLaunched |= FollowupGuards.Contains(Volley.Cue) &&
                Concert.DrawnGuardWarnings.Contains(Volley.Cue);
            if (bCombatAudio && Concert.PlayerHP == Concert.GetPlayerMaxHP()) continue;
            const double GuardLead = bCombatAudio && Concert.Blocks == 0 ? .22 : .027;
            if (Now < Concert.GuardPerfectCueTime(Volley.Arrival) - GuardLead || Now > Volley.Arrival) continue;
            if (LastGuard != Volley.Cue && ReleaseGuardAt < 0.)
            {
                Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Pressed, 1.f));
                LastGuard = Volley.Cue;
                ReleaseGuardAt = Volley.Arrival + .08;
            }
        }

        const int32 AttackCue = Concert.BreachCoreCue;
        if (Concert.Notes.IsValidIndex(AttackCue))
        {
            const AJXWallConcert::FNote& Cue = Concert.Notes[AttackCue];
            if (Cue.Attack && Concert.ChargeCore->IsVisible())
            {
                if (bActiveBossSword)
                {
                    Finish(false, FString::Printf(TEXT("Boss sword overlapped an exposed player punch window at %.3f"), Now));
                    return;
                }
                if (!bCaptured && !CapturePath.IsEmpty() && Concert.DrawnAttackWarnings.Contains(AttackCue) &&
                    !FScreenshotRequest::IsScreenshotRequested())
                {
                    FScreenshotRequest::RequestScreenshot(CapturePath, true, false);
                    bCaptured = true;
                }
            }
            if (Cue.Attack && Cue.HasHeavyProjectile() && Now >= Cue.Time - .45 && Now < Cue.Time)
                Capture(TEXT("Double"));
            if (Cue.Attack && Concert.ChargeCore->IsVisible() && !SkipDoubles.Contains(AttackCue) && !(bSkipFinisher && AttackCue==Concert.Notes.Num()-1)
                && Now >= Cue.Time - .046 && Now <= Cue.Time + .12)
            {
                const bool bDouble = Cue.HasHeavyProjectile();
                const FVector Aim = Concert.ChargeCore->GetComponentLocation();
                FVector Eye;
                FRotator Look;
                Controller.GetPlayerViewPoint(Eye, Look);
                Controller.SetControlRotation((Aim - Eye).Rotation());
                if (!Punched.Contains(AttackCue))
                {
                    Punched.Add(AttackCue);
                    bRightHandFired = !bDouble;
                    Concert.QueueMouseEdge(bDouble ? EKeys::LeftMouseButton : EKeys::RightMouseButton, true, FPlatformTime::Seconds());
                }
                else if (bDouble && !bRightHandFired && Now >= Cue.Time)
                {
                    bRightHandFired = true;
                    Concert.QueueMouseEdge(EKeys::RightMouseButton, true, FPlatformTime::Seconds());
                }
            }
        }

        for (int32 Index : Punched)
            if (!Concert.Notes[Index].HasHeavyProjectile() && Concert.ScoredShotNotes.Contains(Index) &&
                Concert.DrawnAttackWarnings.Contains(Index) && (!Concert.FixedBossCoreVisual.IsValid() ||
                    !Concert.FixedBossCoreVisual->IsVisible() || Concert.FixedBossCoreVisual->GetStaticMesh()!=Concert.ChargeCore->GetStaticMesh()))
                bSinglePrompt = true;
        bBothPromptLanes |= !Concert.DrawnAttackWarnings.IsEmpty() && !Concert.DrawnGuardWarnings.IsEmpty();
        // A wall fragment may absorb one follow-up. Check follow-up launches and real held shields independently.
        bFollowupHeld |= FollowupGuards.Contains(LastGuard) && Concert.BreachFlashCue == LastGuard && Concert.bBreachFlashBlocked;
    }

    void Tick()
    {
        if (bFinished || !GEngine) return;
        if (FPlatformTime::Seconds() - Started > TimeoutSeconds)
        {
            Finish(false, FString::Printf(TEXT("timed out freeBreak=%.3f layers=%d white=%d yellow=%d lastGuard=%d followupLaunch=%d"),
                LastFreeBreakTime, bSwordLayers, bSinglePrompt, ObservedInterrupts.Num(), LastGuard, bFollowupLaunched));
            return;
        }
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            if (!World || !World->HasBegunPlay()) continue;
            AJXWallMode* Mode = World->GetAuthGameMode<AJXWallMode>();
            APlayerController* Controller = World->GetFirstPlayerController();
            if (!Mode || !Mode->Concert || !Controller) continue;
            AJXWallConcert& Concert = *Mode->Concert;
            if (ImportStarted < 0. && Concert.State == AJXWallConcert::EState::Songs) BeginRound(Concert);
            else if (Concert.State == AJXWallConcert::EState::Custom) CheckImport(Concert);
            else if (Concert.State == AJXWallConcert::EState::Rules) Concert.InputKey(EKeys::Enter);
            else if (Concert.State == AJXWallConcert::EState::Playing && !Concert.bAwaitingPCM) Play(Concert, *Controller);
            else if (Concert.State == AJXWallConcert::EState::Songs && ImportStarted >= 0.)
                Finish(false, FString::Printf(TEXT("returned to the song menu: %s"), *Concert.Message));
            else if (Concert.State == AJXWallConcert::EState::Results)
            {
                Finish(FlightPassed() &&
                    (!bWindQA || bSkipFinisher || (bHeld && bLifted && bEroded && bWindTail &&
                        LastLiftHeight>940. && Concert.PulseChairs->WindAge>=9.28 && Concert.Boss->IsHidden())) &&
                    bSawRise && bSawCrown && bSawFall && Concert.PulseChairs->bFallen && Concert.BossHP==0 &&
                    (Concert.ScoredShotNotes.Contains(Concert.Notes.Num()-1)!=bSkipFinisher) && Concert.bWon && LastFreeBreakTime >= AJXWallConcert::PulseFreeBreakSeconds - .5 &&
                    CountInMask == 0x0e && (!GuardCount || (bFirstGuardRing && bSwordLayers)) && (!SingleCount || bSinglePrompt) &&
                    (!DoubleCount || (!ObservedInterrupts.IsEmpty() && bFollowupLaunched)) &&
                    Concert.Blocks >= FMath::Min(2, GuardCount) && (bBothPromptLanes || !GuardCount || !(DoubleCount + SingleCount)) &&
                    bOpeningPlayerBall && (bAttackPlayerBall || !(DoubleCount + SingleCount)),
                    FString::Printf(TEXT("round finished at %.3f win=%d hp=%d score=%d guard=%d freeBreak=%.3f layers=%d whiteCore=%d yellow=%d followupLaunch=%d followupHeld=%d rings=%d openingBall=%d attackBall=%d"),
                        Concert.Playhead, Concert.bWon, Concert.PlayerHP, Concert.Score, Concert.Blocks,
                        LastFreeBreakTime, bSwordLayers, bSinglePrompt, ObservedInterrupts.Num(), bFollowupLaunched,
                        bFollowupHeld, bBothPromptLanes, bOpeningPlayerBall, bAttackPlayerBall));
            }
            return;
        }
    }
};

namespace
{
const FDelegateHandle RegisterPulseGroveQA = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([]
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("JXPulseGroveQA"))) return;
    static FJXPulseGroveRegression Test;
    FParse::Value(FCommandLine::Get(), TEXT("JXPulseSong="), Test.SongPath);
    if (Test.SongPath.IsEmpty() && !FParse::Value(FCommandLine::Get(), TEXT("JXPulseFixtures="), Test.Fixtures))
    {
        Test.Finish(false, TEXT("missing -JXPulseFixtures directory"));
        return;
    }
    Test.Started = FPlatformTime::Seconds();
    Test.bCombatAudio = FParse::Param(FCommandLine::Get(), TEXT("JXPulseCombatAudioQA"));
    FParse::Value(FCommandLine::Get(), TEXT("JXPulseCapture="), Test.CapturePath);
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    FCoreDelegates::OnEndFrame.AddLambda([] { Test.Tick(); });
});
}
#endif
