#include "JXWallConcert.h"
#include "JXGloveTracking.h"
#include "JXWaterShield.h"
#include "Engine/StaticMesh.h"
#include "JXWallAudio.h"
#include "JXFractureRoom.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
constexpr double TimestampTolerance = .000002;
constexpr double AstralGuardTapSeconds = .18;
constexpr double EmpoweredBallScale = 1.65;
// The bright equatorial rim reaches the sweep radius; the spherical core sits inside it.
constexpr double EmpoweredCoreFraction = .74;

// SetVisibility(..., true) dirties every descendant's render state even
// when nothing changed. Cars carry live Niagara systems that also have
// independent distance gates. Repair a changed subtree, including cases
// where just a child was hidden and the proxy itself stayed visible.
bool SetVolleyVisibility(USceneComponent& Part, bool bShow)
{
    if (Part.GetVisibleFlag() != bShow)
    {
        Part.SetVisibility(bShow, true);
        return true;
    }
    bool bChanged = false;
    for (USceneComponent* Child : Part.GetAttachChildren())
        if (Child) bChanged |= SetVolleyVisibility(*Child, bShow);
    return bChanged;
}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXVolleyVisibilityTest, "JieXi.XR.VolleyVisibility",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXVolleyVisibilityTest::RunTest(const FString&)
{
    auto* Ball = NewObject<USceneComponent>();
    auto* Car = NewObject<USceneComponent>();
    auto* Flame = NewObject<USceneComponent>();
    if (!TestTrue(TEXT("Attach car"), Car->AttachToComponent(Ball, FAttachmentTransformRules::KeepRelativeTransform)) ||
        !TestTrue(TEXT("Attach flame"), Flame->AttachToComponent(Car, FAttachmentTransformRules::KeepRelativeTransform)))
        return false;
    Ball->SetVisibility(true, true);
    TestFalse(TEXT("Unchanged flight skips propagation"), SetVolleyVisibility(*Ball, true));
    Flame->SetVisibility(false);
    TestTrue(TEXT("Restore independently hidden flame"), SetVolleyVisibility(*Ball, true) && Flame->GetVisibleFlag());
    TestTrue(TEXT("Hide entire projectile"), SetVolleyVisibility(*Ball, false) &&
        !Car->GetVisibleFlag() && !Flame->GetVisibleFlag());
    TestFalse(TEXT("Unchanged hidden projectile skips propagation"), SetVolleyVisibility(*Ball, false));
    TestTrue(TEXT("Restore projectile"), SetVolleyVisibility(*Ball, true) && Car->GetVisibleFlag() && Flame->GetVisibleFlag());
    return true;
}
#endif

FVector AJXWallConcert::ViewGuard(FVector& Eye, FVector& Forward) const
{
    FRotator Look;
    GetWorld()->GetFirstPlayerController()->GetPlayerViewPoint(Eye, Look);
    Forward = Look.Vector();
    return Eye + Forward * FMath::Clamp(GuardReach, 25.f, 75.f);
}

void AJXWallConcert::QueueMouseEdge(FKey Key, bool Pressed, double PlatformSeconds)
{
    if ((State != EState::Playing && State != EState::ChartAuthor && State != EState::Results && State != EState::Practice) ||
        !FMath::IsFinite(PlatformSeconds))return;
    const bool bMouse=Key==EKeys::LeftMouseButton || Key==EKeys::RightMouseButton;
    if(bMouse && (WristCapturesInput() || PracticePointer()))return;
    if(State==EState::Results && bMouse && bResultsPointer)return;
    ECityDesktopInput Input=ECityDesktopInput::None;
    if(!bMouse)
    {
        if(Key==EKeys::SpaceBar && State!=EState::ChartAuthor) Input=ECityDesktopInput::Shield;
        else
        {
            if(State!=EState::Playing || !UsesBossDodgeInput())return;
            if(Key==EKeys::LeftShift)Input=ECityDesktopInput::ShiftLeft;
            else if(Key==EKeys::RightShift)Input=ECityDesktopInput::ShiftRight;
            else if(Key==EKeys::Q)Input=ECityDesktopInput::LeanLeft;
            else if(Key==EKeys::E)Input=ECityDesktopInput::LeanRight;
            else return;
        }
    }
    FMouseEdge& Edge=MouseEdges.Add_GetRef({PlatformSeconds,Key==EKeys::LeftMouseButton,Pressed});
    Edge.CityControl=Input;
    if(State==EState::ChartAuthor)
    {
        const APlayerController* Player=GetWorld()?GetWorld()->GetFirstPlayerController():nullptr;
        float X=0.f,Y=0.f;
        if(Player && Player->GetMousePosition(X,Y)) Edge.Pointer=FVector2D(X,Y);
    }
}

double AJXWallConcert::GuardPerfectLead() const
{
    return FMath::IsFinite(GuardPerfectLeadSeconds)?FMath::Clamp(double(GuardPerfectLeadSeconds),.01,.5):.07;
}

double AJXWallConcert::GuardPerfectCueTime(double Arrival) const
{
    return FMath::Max(0.,Arrival-GuardPerfectLead());
}

bool AJXWallConcert::UsesSharedDefenseTiming() const
{
    return (IsCityPrototype() && HasManualBreachOpening()) || IsPulseGroveStage();
}

double AJXWallConcert::GuardInputDeadline(double Arrival) const
{
    if (!UsesSharedDefenseTiming()) return Arrival;
    const double Deadline = GuardPerfectCueTime(Arrival) + GetPunchTiming().Late;
    return Track ? FMath::Min(Track->Seconds(), Deadline) : Deadline;
}

double AJXWallConcert::GuardPerfectWindow() const
{
    return UsesSharedDefenseTiming() ? GetPunchTiming().Perfect : LegacyGuardPerfectWindow();
}

double AJXWallConcert::LegacyGuardPerfectWindow() const
{
    return FMath::IsFinite(GuardPerfectHalfWindowSeconds)?
        FMath::Clamp(double(GuardPerfectHalfWindowSeconds),.01,.2):.065;
}

double AJXWallConcert::PlatformTimeForSongStamp(double SongStamp) const
{
    const double SongDelta = Playhead - SongBefore;
    const double Ratio = SongDelta > .00001 ? (PlatformNow - PlatformBefore) / SongDelta : 1.;
    return PlatformNow + (SongStamp - Playhead) * Ratio;
}

void AJXWallConcert::DrainMouseEdges()
{
    if(State!=EState::Playing && State!=EState::Results && State!=EState::Practice)
    {
        MouseEdges.Reset();
        return;
    }
    MouseEdges.StableSort([](const FMouseEdge& A,const FMouseEdge& B){return A.Seconds<B.Seconds;});
    if(State==EState::Results||State==EState::Practice)
    {
        for(const FMouseEdge& Edge:MouseEdges)
        {
            if(Edge.CityControl==ECityDesktopInput::Shield) bDesktopSpaceGuardHeld=Edge.Down;
            else if(!bResultsPointer && Edge.Down && Edge.CityControl==ECityDesktopInput::None)
                PunchAt(Playhead,-1.,Edge.Left?0:1);
        }
        MouseEdges.Reset();
        return;
    }
    const double Interval = PlatformNow - PlatformBefore;
    const double Rate = Interval > .00001 && Playhead > SongBefore ? (Playhead - SongBefore) / Interval : 1.;
    const bool bSpaceGuard=UsesSpaceGuard();
    for (const FMouseEdge& Edge : MouseEdges)
    {
        const bool bSpace=Edge.CityControl==ECityDesktopInput::Shield;
        // Space can raise the presentation before this phase accepts scored blocks.
        if(bSpace) bDesktopSpaceGuardHeld=Edge.Down;
        // A punch on the first playable frame can precede the first mixer callback.
        if(bAwaitingPCM && !bAudioDone && !(bRiftRound && Playhead==0. && Edge.Down &&
            Edge.CityControl==ECityDesktopInput::None && UsesSpaceGuard())) continue;
        if(AstralFinalPhase!=EAstralFinalPhase::None) continue;
        if(bSpace && !bSpaceGuard) continue;
        const double EndAt=AudioFinishedAt+OutputLead();
        if(bAudioDone && Edge.Seconds>=EndAt) continue;
        // During a Pulse lead-in, clamping to zero would score the breach as the opening beat.
        const double Earliest=Playhead<0. && IsPulseGroveStage()?FMath::Min(Playhead,SongBefore):0.;
        const double Stamp = FMath::Max(Earliest,bAudioDone && Track?Track->Seconds()+(Edge.Seconds-EndAt):
            Playhead+(FMath::Min(Edge.Seconds,PlatformNow)-PlatformNow)*Rate);
        const bool bManeuver=Edge.CityControl>=ECityDesktopInput::ShiftLeft;
        const bool bGuardInput=bSpace || (!bSpaceGuard && Edge.Left);
        if ((bGuardInput || bManeuver) && CityHandPhase.IsValid() && !IsBreachBossCombatOpen()) continue;
        const double Calibrated=bGuardInput || bManeuver?Stamp:Stamp+AVOffsetSeconds;
        if (bTimingQA) UE_LOG(LogTemp,Display,TEXT("JX_V62 input key=%s down=%d stamp=%.8f frame=%.8f"),
            Edge.Left?TEXT("LMB"):TEXT("RMB"),Edge.Down,Stamp,Playhead);
        if((!bSpaceGuard && Edge.Left && !bMouseGuard) || (!bGuardInput && !bManeuver && !Edge.Down))continue;

        // Expire earlier notes first. A press on the beat or exactly at the deadline still belongs to that note.
        UpdateNotesAt(FMath::Max(Earliest, Stamp - TimestampTolerance));
        if (State != EState::Playing) break;
        if(bManeuver)SetCityDodgeInput(Edge.CityControl,Edge.Down,Stamp);
        else
        {
            const TCHAR* KeyName=bSpace?TEXT("Space"):Edge.Left?TEXT("LMB"):TEXT("RMB");
            UE_LOG(LogTemp,Display,TEXT("JX_V70 input run=%u key=%s down=%d platform=%.6f raw=%.6f calibrated=%.6f frame=%.6f"),
                PlaybackRun,KeyName,Edge.Down,Edge.Seconds,Stamp,Calibrated,FrameSongTime);
            if(bGuardInput && UsesGuardTap())SetAstralSpaceGuard(Edge.Down,Stamp);
            else if(bGuardInput)GuardAt(Edge.Down,Stamp);
            else PunchAt(Calibrated,Stamp,Edge.Left?0:1);
        }
    }
    MouseEdges.Reset();
}

void AJXWallConcert::AcceptInput(bool Attack,double Stamp)
{
    if (State != EState::Playing || IsBreachBattle() || Attack || !bIncomingThreat || LastCue != Index ||
        !Notes.IsValidIndex(Index) || Notes[Index].Attack || AcceptedStamp >= 0.) return;
    const FNote& Note=Notes[Index];
    const double Error=Stamp-Note.Time;
    const double Window=Error<0.?CueEarly(Note):CueLate(Note);
    const double Distance=FMath::Abs(Error);
    if (Distance > Window+TimestampTolerance) return;
    AcceptedStamp=Stamp;
    bInputPerfect=Distance<=FMath::Min(double(PerfectSeconds),Window)+TimestampTolerance;
}

void AJXWallConcert::GuardAt(bool Raised,double Stamp)
{
    if (Raised && CityHandPhase.IsValid() && !IsBreachBossCombatOpen()) return;
    if (Raised==bGuard) return;
    if (Raised)
    {
        GuardOn=Stamp;
        bGuardConsumed=false;
        AcceptInput(false,Stamp);

        // A fresh shield edge sounds on input, even when another ring owns
        // the HUD. Coverage and points still resolve at physical contact.
        if (State==EState::Playing && UsesSharedDefenseTiming() && IsBreachBossCombatOpen() &&
            AstralFinalPhase==EAstralFinalPhase::None)
        {
            FBreachVolley* Incoming=nullptr;
            EJXPunchGrade Grade=EJXPunchGrade::Miss;
            for (FBreachVolley& V:BreachVolleys)
            {
                if (V.bGuardCounterCore || V.bStopped || V.bResolved || V.bInterrupted || V.bOpeningShot ||
                    !V.bGuardAimLocked || V.LockedWallFace!=INDEX_NONE || IsHeavyTransferCue(V) ||
                    !Notes.IsValidIndex(V.Cue) || Stamp>GuardInputDeadline(V.Arrival)+FJXPunchTiming::Tolerance) continue;
                const auto Candidate=GetPunchTiming().Grade(Stamp-GuardPerfectCueTime(V.Arrival));
                if(Candidate==EJXPunchGrade::Miss || (Incoming && Incoming->Arrival<=V.Arrival)) continue;
                Incoming=&V;
                Grade=Candidate;
            }
            if(Incoming)PlayGuardSound(*Incoming,Grade==EJXPunchGrade::Perfect,true);
        }
    }
    else GuardOff=Stamp;
    bGuard=Raised;
}

void AJXWallConcert::SetAstralSpaceGuard(bool bPressed, double Stamp)
{
    if (bPressed == bAstralSpaceHeld) return;
    bAstralSpaceHeld = bPressed;
    if (bPressed)
    {
        // Re-pressing during a previous tap's tail starts a fresh guard.
        if (AstralGuardTapEnd >= 0. && bGuard) GuardAt(false,Stamp);
        AstralGuardTapEnd = Stamp + AstralGuardTapSeconds;
        GuardAt(true,Stamp);
    }
    else if (Stamp >= AstralGuardTapEnd)
    {
        GuardAt(false,Stamp);
        AstralGuardTapEnd = -1.;
    }
}

void AJXWallConcert::ExpireAstralGuardTap(double Stamp)
{
    if (bAstralSpaceHeld || AstralGuardTapEnd < 0. || Stamp < AstralGuardTapEnd) return;
    GuardAt(false,AstralGuardTapEnd);
    AstralGuardTapEnd = -1.;
}

void AJXWallConcert::SetGuardPose(bool Raised)
{
    bGuardPoseRaised=Raised;
    bAstralSpaceHeld = false;
    AstralGuardTapEnd = -1.;
    GuardAt(Raised,Playhead);
}
void AJXWallConcert::PunchAt(double Stamp,double RawStamp,int32 Hand)
{
    const APlayerController* Player = GetWorld()->GetFirstPlayerController();
    if (!Player) return;
    FVector Eye;
    FRotator Look;
    Player->GetPlayerViewPoint(Eye, Look);
    FVector Aim = Look.Vector();
    // Mouse edges in the emulator have no corresponding physical joint.
    // Tracked live punches and controller events keep their own input route.
    if (UsesGloveAim() && !FJXGloveTracking::IsVirtualDevice())
    {
        if (!GloveTracking) return;
        const auto Style=CityCosmeticForStage();
        if(GloveTracking->HasHand(Hand) && (Style==ECityCosmetic::Fire || Style==ECityCosmetic::Wind))
            return; // Real palms dispatch once from the gesture detector, never from a synthetic click.
        const TOptional<FVector> Point = GloveTracking->AimPoint(Hand);
        if (!Point || FVector::DotProduct(*Point - Eye, Aim) <= 0.) return;
        Aim = (*Point - Eye).GetSafeNormal();
    }
    FireShotAt(Stamp,Aim,RawStamp,Hand);
}

void AJXWallConcert::Punch() { PunchAt(Playhead); }

void AJXWallConcert::StrikeStructure(const FVector& From, const FVector& To, bool Outgoing,int32 OutgoingCue)
{
    bool& AlreadyHit = Outgoing ? bOutboundStruck : bInboundStruck;
    if ((!Outgoing && AlreadyHit) || From.Equals(To, .0001)) return;
    int32 Side = INDEX_NONE;
    FVector Contact = FVector::ZeroVector;
    const bool bBroken = Outgoing && Room->StrikeSegment(From, To, BallRadiusCm, Side, Contact);
    if (!Outgoing)
    {
        float Fraction;
        if (!Room->SweepStructure(From, To, BallRadiusCm, Side, Contact, Fraction)) return;
    }
    if (Side == INDEX_NONE) return;
    AlreadyHit = true;
    if (!Outgoing) ShowProjectileContact(Contact, To - From);
    if (!Outgoing && Playhead <= TutorialHoldUntil)
    {
        bTutorialWallMarked = true;
        TutorialWallPoint = Contact;
    }
    if (bBroken)
    {
        PlayWallBreakSound(ShotImpactTime);
        if (bTutorialWallMarked)
        {
            const FVector Inside = TutorialWallPoint + (TutorialWallPoint-Origin).GetSafeNormal()*75.;
            FVector Opening;
            if (Room->FindClearOpening(Origin,Inside,BallRadiusCm,Opening) &&
                FVector::Dist(Opening,TutorialWallPoint)<=FMath::Max(32.,3.*BallRadiusCm))
                bTutorialWallMarked=false;
        }
        if (Boss && Boss->IsHidden() && !HasManualBreachOpening()) Boss->SetActorHiddenInGame(false);
        if (bQA) ++QAHitsOut;
    }
    if (bQA)
    {
        if (!Outgoing) ++QAHitsIn;
        UE_LOG(LogTemp, Display, TEXT("JX_V64 wall contact outgoing=%d note=%d songTime=%.6f face=%d point=%s opened=%d shards=%d"),
            Outgoing, Outgoing ? OutgoingCue : Index, Playhead, Side, *Contact.ToString(), bBroken, Room->GetStruckShardCount());
    }
}

double AJXWallConcert::BreachBallRadius(const FBreachVolley& Volley) const
{
    return double(BallRadiusCm) * (IsEmpoweredGuard(Volley) ? EmpoweredBallScale : 1.);
}

void AJXWallConcert::UpdateWaterIntercept(FBreachVolley& Volley,double Time) const
{
    Volley.WaterIntercept.Reset();
    const auto* Shield=WaterShield.Get();
    if(!Shield || !Volley.bGuardAimLocked || Volley.bOpeningShot || Volley.LockedWallFace!=INDEX_NONE) return;
    const double Beat=GuardPerfectCueTime(Volley.Arrival);
    const double BlendStart=FMath::Max(Volley.Fire,Beat-.48);
    if(Time<BlendStart || Beat<=Volley.Fire) return;
    const auto* Player=GetWorld()->GetFirstPlayerController();
    if(!Player) return;
    FVector Eye;
    FRotator Look;
    Player->GetPlayerViewPoint(Eye,Look);
    // The katana mesh pivots on its cutting edge. Cars rotate around their bounds centre
    // and must stop outside the shell even when a corner swings towards the camera.
    const auto* Car=Volley.CityMageNormalCore.Get();
    const FVector Start=Car ? Volley.CarRelease.GetLocation() : Volley.Origin;
    double Envelope=Volley.PulseWave.IsValid()?0.:BreachBallRadius(Volley);
    if(Car && Car->GetStaticMesh())
        Envelope=Car->GetStaticMesh()->GetBounds().SphereRadius*Volley.CarRelease.GetScale3D().GetAbsMax();
    else if(const auto* Bolt=Volley.AstralBoltVisual.Get())
    {
        if(const auto* EyeMesh=Cast<UStaticMeshComponent>(Bolt->FindComponentByTag(
            UStaticMeshComponent::StaticClass(),TEXT("T1Eye"))))
            Envelope=FMath::Max(Envelope,EyeMesh->Bounds.BoxExtent.GetMax());
    }
    FVector Stop,Surface;
    if(!Shield->Intercept(Eye,Start,Volley.Target,Envelope,Stop,Surface)) return;
    const double Progress=(BlendStart-Volley.Fire)/(Volley.Arrival-Volley.Fire);
    const FVector BlendFrom=FMath::Lerp(Start,Car?Volley.CarDisplayTarget:Volley.Target,Progress);
    const double ToBeat=FMath::Clamp((Time-BlendStart)/(Beat-BlendStart),0.,1.);
    // Clamp through the 70 ms damage lead, including a guard raised just after
    // the beat. Never show a projectile inside the shell and then pull it back.
    const FVector Display=FMath::Lerp(BlendFrom,Stop,ToBeat);
    Volley.WaterIntercept.Emplace(FWaterIntercept{Surface,Display});
}

void AJXWallConcert::StyleBreachBall(FBreachVolley& Volley)
{
    UStaticMeshComponent* Ball = Volley.Ball.Get();
    if (!Ball) return;
    const bool Empowered = IsEmpoweredGuard(Volley);
    const double CoreFraction = Empowered ? EmpoweredCoreFraction : 1.;
    Ball->SetWorldScale3D(FVector(BreachBallRadius(Volley) * CoreFraction / 50.));
    if (StyleCityMageProjectile(Volley)) return;
    if (!Empowered && !Volley.bBrokePassage) return;

    if (Empowered && !Volley.ChargeBand.IsValid())
    {
        UStaticMeshComponent* Band = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
        Band->SetStaticMesh(Ball->GetStaticMesh());
        Band->SetMaterial(0, Ball->GetMaterial(0));
        Band->SetMobility(EComponentMobility::Movable);
        Band->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Band->SetCastShadow(false);
        Band->SetupAttachment(Ball);
        Band->SetRelativeScale3D(FVector(1. / CoreFraction, 1. / CoreFraction, .20));
        Band->SetRelativeRotation(FRotator(24., 0., 18.));
        Band->SetVisibility(Ball->IsVisible());
        AddInstanceComponent(Band);
        Band->RegisterComponent();
        Volley.ChargeBand = Band;
    }

    UMaterialInterface* Glow = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/HissOpticalFlow/Mesh/M_Emissive.M_Emissive"));
    if (!Glow) return;
    const auto TintMesh = [Glow](UStaticMeshComponent* Mesh, const FLinearColor& Color, float Power)
    {
        if (!Mesh) return;
        if (UMaterialInstanceDynamic* Tint = Mesh->CreateDynamicMaterialInstance(0, Glow))
        {
            Tint->SetVectorParameterValue(TEXT("Colour"), Color);
            Tint->SetScalarParameterValue(TEXT("Power"), Power);
        }
    };
    TintMesh(Ball, Empowered ? FLinearColor(.72f, .013f, .34f) : FLinearColor(1.f, .18f, .045f), Empowered ? 1.7f : 2.5f);
    TintMesh(Volley.Trail.Get(), Empowered ? FLinearColor(.28f, .025f, .64f) : FLinearColor(1.f, .50f, .18f), Empowered ? 1.4f : 1.8f);
    if (Empowered) TintMesh(Volley.ChargeBand.Get(), FLinearColor(.84f, .36f, 1.f), 2.f);
}

void AJXWallConcert::SweepBreachVolley(FBreachVolley& Volley,double ThroughTime)
{
    const bool bAtWallAim=Volley.LockedWallFace!=INDEX_NONE && ThroughTime>=Volley.LockedWallTime;
    // Include a sub-millimetre past the stored float contact fraction for a stable endpoint sweep.
    const double End=FMath::Min(bAtWallAim?Volley.LockedWallTime+.00001:ThroughTime,Volley.Arrival);
    if(Volley.bOpeningShot && ThroughTime>=Volley.Arrival)
    {
        int32 FrontOpened=0,RoofOpened=0;
        Room->OpenFrontView(FrontOpened,RoofOpened);
        if(GetAstralBoss() && (FrontOpened>0 || Room->GetOpenFraction(0)>0.))StartAstralApproach(Volley.Arrival);
        Volley.bStopped=true;
        Volley.Previous=Volley.Target;
        Volley.LastSweep=End;
        if(UStaticMeshComponent* Ball=Volley.Ball.Get())Ball->SetVisibility(false,true);
        if(UStaticMeshComponent* Trail=Volley.Trail.Get())Trail->SetVisibility(false);
        ShowProjectileContact(Volley.Crossing,(Volley.Target-Volley.Origin).GetSafeNormal());
        UE_LOG(LogTemp,Display,TEXT("JX_BREACH opening run=%u cue=%s impactFace=0 time=%.9f observed=%.9f frontPieces=%d frontFraction=%.3f roofPieces=%d roofFraction=%.3f absorbed=1"),
            PlaybackRun,*Notes[Volley.Cue].Id.ToString(),Volley.Arrival,FrameSongTime,FrontOpened,
            Room->GetOpenFraction(0),RoofOpened,Room->GetOpenFraction(4));
        return;
    }
    if(End<=Volley.LastSweep && !bAtWallAim) return;
    const double Duration=Volley.Arrival-Volley.Fire;
    const double Alpha=FMath::Clamp((End-Volley.Fire)/Duration,0.,1.);
    const float Radius=static_cast<float>(BreachBallRadius(Volley));
    const FVector SweepPosition=FMath::Lerp(Volley.Origin,Volley.Target,Alpha);
    const FVector Direction=(Volley.Target-Volley.Origin).GetSafeNormal();
    const FTransform& Frame=Room->GetComponentTransform();
    const auto InsideRoom=[this,&Frame](const FVector& Point)
    {
        const FVector Local=Frame.InverseTransformPosition(Point);
        return FMath::Abs(Local.X)<=Room->HalfSizeCm.X && FMath::Abs(Local.Y)<=Room->HalfSizeCm.Y &&
            Local.Z>=0. && Local.Z<=Room->HeightCm;
    };
    const auto CanBreach=[](int32 Wall){return Wall==0 || Wall==1 || Wall==3 || Wall==4;};
    const bool bEnteredRoom=!InsideRoom(Volley.Previous) && InsideRoom(SweepPosition);
    int32 CrossingSide=INDEX_NONE;
    FVector Crossing;
    if(bEnteredRoom)Room->TraceWallSegment(Volley.Previous,SweepPosition,CrossingSide,Crossing);
    int32 Side;
    FVector Contact;
    float Fraction;
    if(!Volley.bOpeningShot && Room->SweepStructure(Volley.Previous,SweepPosition,Radius,Side,Contact,Fraction))
    {
        const double WallImpactTime=FMath::Lerp(Volley.LastSweep,End,double(Fraction));
        const FVector ImpactCenter=FMath::Lerp(Volley.Previous,SweepPosition,double(Fraction));
        const int32 ShardsBefore=Room->GetStruckShardCount();
        if(CanBreach(Side))
        {
            int32 FractureSide;
            FVector FracturePoint;
            Room->StrikeSegment(Volley.Previous,SweepPosition,Radius,FractureSide,FracturePoint,true);
        }
        // The intact geometry intercepted this projectile before the impact opened it.
        Volley.bStopped=true;
        Volley.Previous=ImpactCenter;
        Volley.LastSweep=WallImpactTime;
        if(UStaticMeshComponent* Ball=Volley.Ball.Get())
        {
            Ball->SetWorldLocation(ImpactCenter);
            Ball->SetVisibility(false,true);
        }
        if(UStaticMeshComponent* Trail=Volley.Trail.Get())Trail->SetVisibility(false);
        ShowProjectileContact(Contact,Direction);
        UE_LOG(LogTemp,Display,TEXT("JX_BREACH wall run=%u cue=%s face=%d contact=%.6f observed=%.6f opened=%d continued=0 at=%s blockedFace=%d absorbed=1"),
            PlaybackRun,*Notes[Volley.Cue].Id.ToString(),Side,WallImpactTime,Playhead,
            Room->GetStruckShardCount()-ShardsBefore,*Contact.ToString(),Side);
        return;
    }

    if(bAtWallAim)
    {
        // Another impact already removed the intended wall. Spend this shot at its original aim point.
        // There is no fresh contact, damage, fracture or passage through the hole.
        Volley.bStopped=true;
        Volley.LastSweep=Volley.LockedWallTime;
        Volley.Previous=FMath::Lerp(Volley.Origin,Volley.Target,
            FMath::Clamp((Volley.LockedWallTime-Volley.Fire)/Duration,0.,1.));
        if(UStaticMeshComponent* Ball=Volley.Ball.Get())Ball->SetVisibility(false,true);
        if(UStaticMeshComponent* Trail=Volley.Trail.Get())Trail->SetVisibility(false);
        UE_LOG(LogTemp,Display,TEXT("JX_BREACH wallAimSpent run=%u cue=%s face=%d time=%.6f frame=%.6f opened=0"),
            PlaybackRun,*Notes[Volley.Cue].Id.ToString(),Volley.LockedWallFace,Volley.LockedWallTime,ThroughTime);
        return;
    }

    if(CanBreach(CrossingSide))
    {
        // Pieces detached on earlier frames may still cover the real opening while peeling.
        Room->ClearDetachedFlightPath(Volley.Previous-Direction*18.,SweepPosition+Direction*38.,Radius);
        if(!Volley.bBrokePassage)
        {
            Volley.bBrokePassage=true;
            if(!IsEmpoweredGuard(Volley))StyleBreachBall(Volley);
        }
    }

    if(Volley.bBrokePassage && bEnteredRoom)
        UE_LOG(LogTemp,Display,TEXT("JX_BREACH through run=%u cue=%s songTime=%.6f arrival=%.6f position=%s"),
            PlaybackRun,*Notes[Volley.Cue].Id.ToString(),End,Volley.Arrival,*SweepPosition.ToString());
    Volley.Previous=SweepPosition;
    Volley.LastSweep=End;
    UpdateWaterIntercept(Volley,End);
    const FVector Position=Volley.WaterIntercept && !Volley.CityMageNormalCore.IsValid()
        ? Volley.WaterIntercept->Display : SweepPosition;
    if(Volley.PulseWave.IsValid() && !(Volley.WaterIntercept && Alpha>=1.))
        UpdatePulseSword(Volley,Position,Alpha);
    else if(Volley.PulseWave.IsValid()) ClearPulseSword(Volley);
    UStaticMeshComponent* Ball=Volley.Ball.Get();
    if(!Ball && !Volley.AstralBoltVisual.IsValid()) return;
    double OpacityScale=1.;
    if(APlayerController* Player=GetWorld()->GetFirstPlayerController())
    {
        FVector Eye;
        FRotator Look;
        Player->GetPlayerViewPoint(Eye,Look);
        const double Safe=Volley.bBrokePassage?13.:FMath::Min(30.,double(GuardReach)*.68);
        OpacityScale=FMath::SmoothStep(Safe,Safe+Radius,FVector::Dist(Position,Eye));
    }
    if(!Ball)
    {
        UpdateAstralBoltVisual(Volley,Position,OpacityScale);
        return;
    }
    const bool bEmpowered=IsEmpoweredGuard(Volley);
    const double CoreFraction=bEmpowered?EmpoweredCoreFraction:1.;
    Ball->SetWorldTransform(FTransform(Ball->GetComponentQuat(),Position,FVector(Radius/50.*OpacityScale*CoreFraction)));
    SetVolleyVisibility(*Ball,OpacityScale>.001);
    if(UStaticMeshComponent* Trail=Volley.Trail.Get())
    {
        const double TrailScale=bEmpowered?EmpoweredBallScale:1.;
        const double Length=FMath::Min((Volley.bBrokePassage?49.:28.)*TrailScale,FVector::Dist(Volley.Origin,Position));
        const bool bShow=Alpha<1. && Ball->IsVisible() && Length>2.;
        // Vehicle flames replace this trail; StyleCityMageProjectile turns
        // off its render passes. It has no children and no role in the sweep.
        if(bShow && (!Volley.CityMageNormalCore.IsValid() || Trail->bRenderInMainPass || Trail->bRenderInDepthPass))
        {
            const double Width=(Volley.bBrokePassage?.065:.045)*TrailScale;
            Trail->SetWorldTransform(FTransform(Direction.ToOrientationQuat(),
                Position-Direction*(.5*Length),FVector(Length/100.,Width,Width)));
        }
        Trail->SetVisibility(bShow);
    }
    if (Volley.CityMageNormalCore.IsValid())
        UpdateCityMageProjectile(Volley, Alpha);
}

void AJXWallConcert::BeginIncoming()
{
    bIncomingThreat = bIncomingBlockedAtCue = false;
    IncomingWaypointAlpha = 0.;
    IncomingWaypoint = FVector::ZeroVector;
    IncomingStop = Guard;
    InBall->SetVisibility(false);
    if (!Room || !Boss) return;

    // Lock the room crossing for this cue. Later head movement can change its approach to
    // the guard point only after the sphere passes the selected opening.
    int32 BlockedSide = INDEX_NONE;
    FVector BlockedContact;
    float BlockedFraction = 1.f;
    const bool bBlocked = Room->SweepStructure(Origin, Guard, BallRadiusCm, BlockedSide, BlockedContact, BlockedFraction);
    int32 PreferredSide = INDEX_NONE;
    FVector PreferredWay;
    const bool bCrossesRoom = Room->TraceWallSegment(Origin, Guard, PreferredSide, PreferredWay);
    FVector Waypoint = PreferredWay;
    bool bHasWaypoint = bCrossesRoom;
    if (bBlocked)
    {
        const double OpeningReach = FMath::Max(32., 3. * BallRadiusCm);
        bHasWaypoint = bCrossesRoom && Room->FindClearOpening(Origin, Guard, BallRadiusCm, Waypoint) &&
            FVector::Dist(Waypoint, PreferredWay) <= OpeningReach;
        if (!bHasWaypoint)
        {
            bIncomingBlockedAtCue = true;
            IncomingStop = FMath::Lerp(Origin, Guard, double(BlockedFraction));
            CueWall = BlockedSide;
            Impact = BlockedContact;
            UE_LOG(LogTemp, Display, TEXT("JX_V64 incoming cue note=%d threat=0 face=%d from=%s stop=%s"),
                Index, CueWall, *Origin.ToString(), *IncomingStop.ToString());
            return;
        }
    }

    bIncomingThreat = true;
    if (Playhead <= TutorialHoldUntil) bTutorialWallMarked = false;
    if (bHasWaypoint)
    {
        IncomingWaypoint = Waypoint;
        const double FirstLeg = FVector::Dist(Origin, Waypoint);
        const double SecondLeg = FVector::Dist(Waypoint, Guard);
        IncomingWaypointAlpha = FirstLeg / FMath::Max(FirstLeg + SecondLeg, UE_DOUBLE_SMALL_NUMBER);
        int32 CrossingSide = INDEX_NONE;
        FVector Crossing;
        const FVector OnInnerSide = Waypoint + (Guard - Waypoint).GetSafeNormal() * .2;
        CueWall = Room->TraceWallSegment(Origin, OnInnerSide, CrossingSide, Crossing) ? CrossingSide : PreferredSide;
        Impact = Waypoint;
    }
    InBall->SetVisibility(true);
    UE_LOG(LogTemp, Display, TEXT("JX_V64 incoming cue note=%d threat=1 face=%d from=%s via=%s endpoint=%s"),
        Index, CueWall, *Origin.ToString(), *IncomingWaypoint.ToString(), *Guard.ToString());
}

void AJXWallConcert::FlyIncoming(double Beat,double FlightSeconds)
{
    // Batched input can revisit earlier song times. Never rewind a sphere that has already swept this path.
    if (bReached || Playhead <= PreviousFlightTime) return;
    const double Lead = FMath::Max(FlightSeconds>0.?FlightSeconds:CueLead(Index), UE_DOUBLE_SMALL_NUMBER);
    const double T = FMath::Clamp(1. - (Beat - Playhead) / Lead, 0., 1.);
    const double PreviousT = FMath::Clamp(1. - (Beat - PreviousFlightTime) / Lead, 0., 1.);
    const double Dt = Playhead - PreviousFlightTime;
    PreviousFlightTime = Playhead;

    const auto StopAtStructure = [this](const FVector& Center, const FVector& Surface, const FVector& Direction, int32 Side)
    {
        bIncomingThreat = false;
        bInboundStruck = bReached = true;
        if(IsBreachBattle())
        {
            bBreachTargetVisible=false;
            BreachTrail->SetVisibility(false);
        }
        AcceptedStamp = -1.;
        bInputPerfect = false;
        InBall->SetWorldLocation(Center);
        InBall->SetVisibility(false);
        ShowProjectileContact(Surface, Direction);
        if (Playhead <= TutorialHoldUntil)
        {
            bTutorialWallMarked = true;
            TutorialWallPoint = Surface;
        }
        if (bQA) ++QAHitsIn;
        UE_LOG(LogTemp, Display, TEXT("JX_V64 incoming environment note=%d songTime=%.6f face=%d locked=%d at=%s shards=%d"),
            Index, Playhead, Side, bIncomingBlockedAtCue, *Surface.ToString(), Room->GetStruckShardCount());
    };

    if (bIncomingBlockedAtCue)
    {
        // The original intact barrier owns this cue even if a player shot opens it before the beat.
        InBall->SetWorldLocation(FMath::Lerp(Origin, IncomingStop, T));
        if (T >= 1.) StopAtStructure(IncomingStop, Impact, IncomingStop - Origin, CueWall);
        return;
    }
    if (!bIncomingThreat) return;

    FVector Eye, Forward;
    const FVector CameraGuard=ViewGuard(Eye,Forward);
    const bool bLockedTarget=IsBreachBattle();
    if(!bLockedTarget)
    {
        Guard=CameraGuard;
        bSightMoved |= !Eye.Equals(LaunchEye, .05) || !Forward.Equals(LaunchLook, .0001);
        FilteredGuard=FMath::Lerp(FilteredGuard, Guard, 1. - FMath::Exp(-16. * Dt));
    }
    const FVector Target=bLockedTarget?Guard:FMath::Lerp(FilteredGuard,Guard,FMath::SmoothStep(.55,1.,T));
    const bool bHasWaypoint = IncomingWaypointAlpha > UE_DOUBLE_SMALL_NUMBER && IncomingWaypointAlpha < 1.;
    const FVector Position = !bHasWaypoint ? FMath::Lerp(Origin, Target, T) :
        T <= IncomingWaypointAlpha ? FMath::Lerp(Origin, IncomingWaypoint, T / IncomingWaypointAlpha) :
        FMath::Lerp(IncomingWaypoint, Target, (T - IncomingWaypointAlpha) / (1. - IncomingWaypointAlpha));
    const FVector Previous = InBall->GetComponentLocation();
    const auto TestLeg = [this, &StopAtStructure](const FVector& From, const FVector& To)
    {
        if (From.Equals(To, .0001)) return false;
        int32 Side = INDEX_NONE;
        FVector Surface;
        float Fraction = 1.f;
        if (!Room->SweepStructure(From, To, BallRadiusCm, Side, Surface, Fraction)) return false;
        StopAtStructure(FMath::Lerp(From, To, double(Fraction)), Surface, To - From, Side);
        return true;
    };
    if (bHasWaypoint && PreviousT < IncomingWaypointAlpha && T >= IncomingWaypointAlpha)
    {
        if (TestLeg(Previous, IncomingWaypoint) || TestLeg(IncomingWaypoint, Position)) return;
        if (bQA) ++QAThrough;
    }
    else if (TestLeg(Previous, Position)) return;

    InBall->SetWorldLocation(Position);
    const double Distance = FVector::Dist(Position, Eye);
    const double Safe = FMath::Min(30., double(GuardReach) * .68);
    const double OpacityScale = FMath::SmoothStep(Safe, Safe + BallRadiusCm, Distance);
    const bool bCrossedEye = FMath::PointDistToSegment(Eye, Previous, Position) < Safe && T < 1.;
    InBall->SetVisibility(!bCrossedEye && OpacityScale > .001);
    InBall->SetWorldScale3D(FVector(BallRadiusCm / 50. * OpacityScale));
    if(bLockedTarget)
    {
        const FVector LegStart=bHasWaypoint && T>=IncomingWaypointAlpha?IncomingWaypoint:Origin;
        const FVector Leg=Position-LegStart;
        const double TailLength=FMath::Min(28.,Leg.Size());
        const bool bShowTail=InBall->IsVisible() && T<1. && TailLength>2.;
        if(bShowTail)
        {
            BreachTrail->SetWorldLocation(Position-Leg.GetSafeNormal()*(.5*TailLength));
            BreachTrail->SetWorldRotation(Leg.ToOrientationQuat());
            BreachTrail->SetWorldScale3D(FVector(TailLength/100.,.045,.045));
        }
        BreachTrail->SetVisibility(bShowTail);
    }
    if (bQA)
    {
        if (InBall->IsVisible()) QAMinEyeCm = FMath::Min(QAMinEyeCm, Distance);
        if (!bSightMoved && (!bHasWaypoint || FMath::PointDistToSegment(IncomingWaypoint, Origin, Guard) <= .01))
            QAStaticError = FMath::Max(QAStaticError, FMath::PointDistToSegment(Position, Origin, Guard));
    }
    if (T < 1.) return;
    bReached = true;
    DissolveTime = Playhead;
    UE_LOG(LogTemp, Display, TEXT("JX_V70 arrival run=%u cue=%s target=%.6f swept=%.6f frame=%.6f frameError=%.6f platform=%.6f"),
        PlaybackRun,*Notes[Index].Id.ToString(),Beat,Playhead,FrameSongTime,FrameSongTime-Beat,FPlatformTime::Seconds());
    if (bQA)
    {
        APlayerController* PC = GetWorld()->GetFirstPlayerController();
        int32 Width, Height;
        PC->GetViewportSize(Width, Height);
        FVector2D Pixel;
        const bool bProjected = PC->ProjectWorldLocationToScreen(Position, Pixel, true);
        const double Error = bProjected ? FVector2D::Distance(Pixel, FVector2D(Width * .5, Height * .5)) : 1.e6;
        QACenterErrorPx = FMath::Max(QACenterErrorPx, Error);
        ++QALines;
        UE_LOG(LogTemp, Display, TEXT("JX_V64 arrival note=%d target=%.6f moved=%d centeredPx=%.5f eyeCm=%.4f"),
            Index, Beat, bSightMoved, Error, Distance);
    }
}
