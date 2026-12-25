#include "JXXRInteraction.h"
#include "JXStereoCoverage.h"
#include "JXWallCueLayout.h"
#include "JXActionHints.h"
#include "JXPanelTouch.h"
#include "JXPicoGuard.h"
#include "JXRoundFront.h"
#include "JXChartTouch.h"
#include "WristUI/ArmProjection.h"
#include "WristUI/DeckGrip.h"
#include "JXHandWindow.h"
#include "JXGloveTracking.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../../JXPicoScene/Public/JXWallBox.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRoundFrontTest,"JieXi.XR.RoundFront",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXRoundFrontTest::RunTest(const FString&)
{
    using namespace JXRoundFront;
    for (double Yaw : {0.,90.,180.,-90.,37.})
    {
        const FVector N=FRotator(0.,Yaw,0.).Vector();
        const FVector Side=FVector::UpVector^N;
        const FVector Eye(61.,-47.,151.);
        const FVector Ray=(N+Side*.3).GetSafeNormal();
        FHit Hit;
        Hit.Consider(Eye,Ray,Eye-N*140.,Side,600.,240.);
        Hit.Consider(Eye,Ray,Eye+N*90.+Side*190.,Side,120.,250.);
        Hit.Consider(Eye,Ray,Eye+N*95.+FVector::UpVector*230.,Side,400.,180.);
        TestEqual(TEXT("No wall behind, above or outside the segment"),Hit.Distance,0.);
        Hit.Consider(Eye,Ray,Eye+N*309.,Side,400.,250.);
        Hit.Consider(Eye,Ray,Eye+N*145.,-Side,400.,250.);
        TestTrue(TEXT("Near wall, projected normal and correct sign"),Hit.Forward.Equals(N,.0001) &&
            FMath::IsNearlyEqual(Hit.Depth,145.,.001));
        const auto Room=Fit(Hit,{},0.);
        TestTrue(TEXT("Measured wall and floor are independent"),
            Room.Floor.Z==0. && FMath::IsNearlyEqual(Room.Half.Y,200.) &&
            (Room.Floor+N*Room.Half.X+FVector::UpVector*Eye.Z).Equals(Hit.Center,.001) && Room.Walls==1);
        FHit Edge;
        const FVector Glance=(N+Side*.72).GetSafeNormal();
        Edge.Consider(Eye,Glance,Eye+N*200.,Side,180.,240.,true);
        TestTrue(TEXT("A near miss selects its finite segment and uses the normal"),
            Edge.Live && Edge.OffAxis>0. && Edge.Forward.Equals(N,.001));
        Edge.Consider(Eye,Glance,Eye+N*270.,Side,480.,260.);
        TestTrue(TEXT("A direct wall takes priority over a nearer edge"),
            Edge.OffAxis==0. && FMath::IsNearlyEqual(Edge.Depth,270.,.001));
        FHit None;
        None.Consider(Eye,N,Eye+Side*123.,N,450.,240.);
        TestTrue(TEXT("No heading fallback without a credible wall"),
            None.Forward.IsNearlyZero() && None.Distance==0.);
    }
    {
        // PICO 4 Ultra capture, 2026-12-24. The old projection treated the
        // box center as a corner, shifting it by half the width and height.
        const FVector OldCenter=FVector(4.510,-1.791,3.408)*100.;
        const double Width=2.526*100.,Height=3.043*100.;
        const FVector Along=FRotator(0.,-91.71,0.).Vector();
        const FVector Eye(-5.412,-2.421,121.816);
        const FVector Ray=FRotator(0.,13.3,0.).Vector();
        FHit Legacy;
        Legacy.Consider(Eye,Ray,OldCenter,Along,Width,Height);
        TestTrue(TEXT("Offset wall missed the recorded eye height"),Legacy.Distance==0.);

        // Express the actual box relative to the old center. Its Y axis is
        // the measured wall tangent, its Z axis follows gravity.
        const FVector LocalCenter(0.,-Width*.5,-Height*.5);
        const auto Points=JXWallBox::Corners(LocalCenter,Width,Height);
        TestEqual(TEXT("Local wall rectangle has four corners"),Points.Num(),4);
        FBox Bounds(ForceInit);
        for(const FVector& Point:Points)Bounds+=Point;
        if(!Bounds.IsValid)return false;
        TestTrue(TEXT("Centered YZ box preserves full measured dimensions"),
            Bounds.GetCenter().Equals(LocalCenter,.001) && Bounds.GetSize().Equals(FVector(0.,Width,Height),.001));
        const FVector Center=OldCenter+Along*Bounds.GetCenter().Y+FVector::UpVector*Bounds.GetCenter().Z;
        TestTrue(TEXT("Captured wall midpoint in centimeters"),
            Center.Equals(FVector(454.769,-52.856,188.650),.001));
        FHit Repaired;
        Repaired.Consider(Eye,Ray,Center,Along,Bounds.GetSize().Y,Bounds.GetSize().Z);
        TestTrue(TEXT("Recorded gaze now selects the finite wall"),
            Repaired.Distance>0. && FMath::IsNearlyEqual(Repaired.Depth,461.481,.01));
        TestTrue(TEXT("Level faces the wall normal independently of the start gaze"),
            Repaired.Forward.Equals(FRotator(0.,-1.71,0.).Vector(),.0001));
    }
    {
        // test.17 trace, 00:59-01:00. The scanner returned one rear
        // wall, even after a successful save and deliberate re-selection.
        const FVector Eye(-12.521,-4.319,107.906);
        const FVector Rear(-190.472,-73.001,230.401);
        const FVector Along=FRotator(0.,92.88,0.).Vector();
        for (double Yaw : {11.16,-3.77,-2.48,-6.25,-.58,5.77})
        {
            FHit Hit;
            const FVector Ray=FRotator(0.,Yaw,0.).Vector();
            Hit.Consider(Eye,Ray,Rear,Along,450.2,438.5);
            TestEqual(TEXT("A successful scan of the rear wall cannot start the level"),Hit.Distance,0.);
            // Simulate a later independent front measurement.
            const FVector N=FRotator(0.,18.,0.).Vector();
            Hit.Consider(Eye,Ray,Eye+N*185.,FVector::UpVector^N,260.,202.,true);
            TestTrue(TEXT("The later observation sets the stage normal, not the headset yaw"),
                Hit.Live && Hit.Forward.Equals(N,.0001) && FMath::IsNearlyEqual(Hit.Depth,185.,.01));
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXPalmReachTest,"JieXi.XR.PalmReach",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXPalmReachTest::RunTest(const FString&)
{
    using G=FJXGloveTracking::EGesture;
    using Sample=FJXGloveTracking::FHandSample;
    for (int32 Rate:{24,30,36,60,72,90})
    {
        FJXGloveTracking Hands;
        Hands.bPalmReach=true;
        const float Dt=1.f/Rate;
        const double Scale=Rate==60?1.5:1.;
        const FVector Eye(0.,0.,150.);
        const FVector F=FVector::ForwardVector;
        const FVector Up=FVector::UpVector;
        const FVector Side=FVector::RightVector;
        auto Step=[&](double Left,double Right,FVector LPalm,FVector RPalm,double Curl=.53)
        {
            const Sample L{Eye+FVector(Left,-16.,-25.)*Scale,F,{},-LPalm,Curl};
            const Sample R{Eye+FVector(Right,16.,-25.)*Scale,F,{},-RPalm,Curl};
            Hands.UpdateSamples(Eye,FRotator::ZeroRotator,Dt,L,R,100.*Scale,G::Throw);
            return int32(Hands.Attack(0,G::Throw,Eye,F,Dt))+2*int32(Hands.Attack(1,G::Throw,Eye,F,Dt));
        };
        // Neither hand ever cradled a ball. Start with a forward-facing and a
        // downward-facing palm. Fire independently and hold the extended pose.
        TestEqual(TEXT("Acquire ordinary palms"),Step(20.,20.,F,-Up),0);
        TestFalse(TEXT("No preview on either palm"),Hands.IsCradling(0)||Hands.IsCradling(1));
        TestEqual(TEXT("Small extensions no longer cast"),Step(27.,26.,F,-Up),0);
        TestEqual(TEXT("Below twelve centimetres"),Step(31.9,31.,F,-Up),0);
        TestEqual(TEXT("Deliberate left reach without preview"),Step(32.,31.,F,-Up),1);
        TestEqual(TEXT("Right reach without preview"),Step(34.,32.,F,-Up),2);
        TestEqual(TEXT("No repeat from further extension"),Step(40.,41.,F,-Up),0);
        TestEqual(TEXT("Small return keeps latch"),Step(34.,35.,F,-Up),0);
        TestEqual(TEXT("Push after shallow return is ignored"),Step(46.,47.,F,-Up),0);
        TestEqual(TEXT("Retraction releases latch"),Step(36.,37.,F,-Up),0);
        TestEqual(TEXT("Independent release after retract"),Step(36.,49.,F,-Up),2);
        TestEqual(TEXT("Other hand remains ready"),Step(48.,49.,F,-Up),1);
        TestEqual(TEXT("Relax"),Step(35.,36.,F,-Up),0);
        TestEqual(TEXT("Return near torso"),Step(20.,21.,F,-Up),0);
        TestEqual(TEXT("Reset reach"),Step(10.,10.,F,-Up),0);
        TestEqual(TEXT("Full stroke too close to torso"),Step(23.,23.,F,-Up),0);
        TestEqual(TEXT("Wrist reaches thirty centimetres"),Step(30.,30.,F,-Up),3);
        TestEqual(TEXT("Return"),Step(20.,20.,F,-Up),0);
        int32 Count=0;
        for(int32 I=0; I<=Rate; ++I) Count+=Step(20.+13.*I/Rate,20.+13.*I/Rate,Side,-Side,.77);
        TestEqual(TEXT("Slow relaxed sideways palms cast once each"),Count,3);
        for(int32 I=0; I<Rate; ++I)Count+=Step(33.,33.,Side,-Side);
        TestEqual(TEXT("Hold cannot auto-fire"),Count,3);
        TestEqual(TEXT("Turning a palm only affects preview"),Step(33.,33.,F,Up),0);
        TestTrue(TEXT("Only upturned palm has an orb"),!Hands.IsCradling(0) && Hands.IsCradling(1));
        TestEqual(TEXT("Return both hands"),Step(20.,20.,Up,Up),0);
        TestTrue(TEXT("Both palms can hold"),Hands.IsCradling(0) && Hands.IsCradling(1));
        TestEqual(TEXT("Two fast upturned palms cast too"),Step(32.,32.,Up,Up),3);
        TestEqual(TEXT("Retract"),Step(20.,20.,-Up,-Up),0);
        TestFalse(TEXT("Turning over hides orb"),Hands.IsCradling(0));
        TestEqual(TEXT("A closed fist cannot cast"),Step(33.,33.,F,F,1.),0);
        TestEqual(TEXT("Opening fingers has no banked reach"),Step(33.,33.,F,F),0);
        TestEqual(TEXT("Small drift"),Step(36.,36.,F,F),0);
        Hands.UpdateSamples(Eye,FRotator::ZeroRotator,Dt,{}, {},100.*Scale,G::Throw);
        TestFalse(TEXT("No tracked hand no orb"),Hands.IsCradling(1));
        TestEqual(TEXT("No cached motion on reacquisition"),Step(42.,42.,F,F),0);
        TestEqual(TEXT("Tracking jump rejected"),Step(71.,71.,F,F),0);

        auto Move=[&](double Head,double Hand, double Yaw=0.)
        {
            const FVector HeadPos=Eye+F*Head*Scale;
            const FRotator Facing(0.,Yaw,0.);
            const Sample L{Eye+FVector(Hand,-16.,-25.)*Scale,F,{},-Up,.53};
            Hands.UpdateSamples(HeadPos,Facing,Dt,L,{},100.*Scale,G::Throw);
            return Hands.Attack(0,G::Throw,HeadPos,Facing.Vector(),Dt);
        };
        Hands.ResetAttack(0);
        TestFalse(TEXT("Stationary wrist"), Move(0.,20.));
        TestFalse(TEXT("Lean back without extending"), Move(-13.,20.));
        TestFalse(TEXT("Drift after leaning back"), Move(-13.,22.));
        TestFalse(TEXT("Return to neutral"), Move(0.,20.));
        TestFalse(TEXT("Step forward with hand"), Move(11.,31.));
        TestTrue(TEXT("Reach after walking"), Move(11.,44.));
        Hands.ResetAttack(0);
        TestFalse(TEXT("Near torso"), Move(0.,15.));
        TestFalse(TEXT("Short of depth"), Move(0.,29.));
        TestFalse(TEXT("Turn toward hand with small drift"), Move(0.,29.1,-20.));
        TestTrue(TEXT("Finish the reach"), Move(0.,34.,-20.));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXPicoGuardTest,"JieXi.XR.PicoGuard",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXPicoGuardTest::RunTest(const FString&)
{
    using K=EHandKeypoint;
    using namespace JXPicoGuard;
    for(double Scale:{.72,1.,1.3})
    {
        TArray<FVector> J;
        J.Init(FVector::ZeroVector,EHandKeypointCount);
        for(auto Bone:{K::IndexProximal,K::MiddleProximal,K::RingProximal,K::LittleProximal})
            J[int32(Bone)]=FVector(0.,0.,8.)*Scale;
        for(auto Tip:{K::IndexTip,K::MiddleTip,K::RingTip,K::LittleTip})
            J[int32(Tip)]=FVector(-3.,0.,6.5)*Scale;
        TestTrue(TEXT("Closed fingers"),Closed(J,FVector::UpVector,false));
        for(auto Tip:{K::IndexTip,K::MiddleTip,K::RingTip,K::LittleTip})
        {
            const auto Saved=J[int32(Tip)];
            J[int32(Tip)]=FVector(0.,0.,14.)*Scale;
            TestFalse(TEXT("Open finger must release"),Closed(J,FVector::UpVector,true));
            J[int32(Tip)]=Saved;
        }
    }
    for(double Yaw:{-136.,0.,49.,155.})
    {
        const auto Q=FRotator(0.,Yaw,0.).Quaternion();
        const FVector L=Q.RotateVector(FVector(25,-10,-19)),R=Q.RotateVector(FVector(25,10,-19));
        const FVector Forward=Q.GetForwardVector(),Side=Q.GetRightVector();
        TestTrue(TEXT("Dorsal surfaces out"),FacingOut(L,R,Forward,Forward,false));
        TestFalse(TEXT("One reversed"),FacingOut(L,R,Forward,-Forward,true));
        TestFalse(TEXT("Boxing fists"),FacingOut(L,R,-Side,Side,false));
        TestFalse(TEXT("Both reversed"),FacingOut(L,R,-Forward,-Forward,false));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXChartHandTest,"JieXi.XR.ChartBoard",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXChartHandTest::RunTest(const FString&)
{
    using Pad=FJXChartTouch;
    using Button=FJXWallChartLayout::EButton;
    using Event=Pad::EEvent;
    const FJXWallChartLayout L(Pad::Extent());
    for(int32 Hand=0;Hand<2;++Hand)for(double Scale:{.8,1.,1.25})
    {
        const FTransform Board(FRotator(-10.,33.,0.),FVector(80.,22.,135.),FVector(Scale));
        const FVector Eye=Board.TransformPosition(FVector(-68.,0.,0.));
        auto Point=[&](FVector2D Pixel)
        {
            const FVector2D D=(Pixel-Pad::Extent()*.5)*(Pad::Cm/Pad::Width);
            return Board.TransformPosition(FVector(0.,D.X,-D.Y));
        };
        auto Check=[&](int32 Id,FVector2D Pixel)
        {
            Pad A;
            const FVector End=Point(Pixel),Half=(Eye+End)*.5;
            auto Move=[&](FVector Tip,double Gap,bool Valid=true)
            {return A.Step(Hand,Board,Eye,Tip,Gap,Valid,1.f/72);};
            TestTrue(TEXT("Target"),Pad::Hit(Pixel)==Id);
            TestTrue(TEXT("Acquisition"),Move(Half,6.)==Event::None);
            TestTrue(TEXT("Pinch"),Move(Half,1.)==Event::Down && A.Point.Equals(Pixel,.001));
            TestTrue(TEXT("Cannot steal"),A.Step(1-Hand,Board,Eye,End,1.,true,.015f)==Event::None);
            TestTrue(TEXT("Track drag"),Move(Half,1.)==Event::Move);
            TestTrue(TEXT("Release"),Move(Half,5.)==Event::Up);
            Move(Half,6.);
            TestTrue(TEXT("Direct touch"),Move(End,6.)==Event::Down && A.Owner==Hand);
            TestTrue(TEXT("Slide keeps owner"),Move(Point(L.Button(Button::Exit).GetCenter()),6.)==Event::Move);
            TestTrue(TEXT("Tracking loss"),Move(End,6.,false)==Event::Up && A.Owner==INDEX_NONE);
            TestTrue(TEXT("No click on return"),Move(End,1.)==Event::None);
        };
        for(int32 I=0;I<int32(Button::Count);++I)Check(I,L.Button(Button(I)).GetCenter());
        for(int32 I=Pad::Earlier;I<=Pad::Listen;++I)Check(I,Pad::Extra(L,I).GetCenter());
        Check(Pad::Timeline,L.Timeline().GetCenter());
        Check(Pad::Overview,L.Overview().GetCenter());
        Check(Pad::Record,L.RecordPad().GetCenter());
        Check(Pad::Seek,L.At(252,173));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXWristProjectionTest,"JieXi.XR.WristProjection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXWristProjectionTest::RunTest(const FString&)
{
    const FTransform Eye(FRotator(3.,-38.,0.),FVector(0.,0.,152.));
    FVector Previous=FVector::ZeroVector, Center=FVector::ZeroVector;
    for(int I=0;I<120;++I)
    {
        const double T=I/119.;
        const FVector D=Eye.TransformPosition(FVector(40.+9.*T,-16.+12.*T,-27.+8.*T));
        const auto P=JXArmProjection::Solve(D,Eye,Eye.GetUnitAxis(EAxis::X),Previous,Center,1./72.,60.,true);
        const auto N=P.GetUnitAxis(EAxis::X);
        TestTrue(TEXT("Stable front face"),((Eye.GetLocation()-P.GetLocation()).GetSafeNormal()|N)>.996);
        TestTrue(TEXT("Bottom edge clears supporting wrist"),P.TransformPosition(FVector(0.,0.,-540.)).Z>D.Z+8.);
        TestTrue(TEXT("An arm movement moves the floating page"),I==0 || FVector::Dist(P.GetLocation(),Center)>.015);
        const auto Local=FVector(0.,-422.,113.);
        const auto Aim=JXPanelTouch::Project(Eye.GetLocation(),P.TransformPosition(Local)+N,P.GetLocation(),N);
        TestTrue(TEXT("Contact moves with the menu"),Aim.Valid && P.InverseTransformPosition(Aim.Point).Equals(Local,.001));
        const FTransform Turned(FRotator(26.,7.,14.),Eye.GetLocation());
        const auto Steady=JXArmProjection::Solve(D,Turned,Eye.GetUnitAxis(EAxis::X),Previous,Center,1./72.,60.,true);
        TestTrue(TEXT("Looking aside does not drag the menu"),P.Equals(Steady,.0001));
        Previous=N;
        Center=P.GetLocation();
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXDeckGripTest,"JieXi.XR.DeckGrip",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXDeckGripTest::RunTest(const FString&)
{
    constexpr double Pixel=JXDeckGrip::XRPageScale*JXPanelTouch::PanelWidthCm/1920.;
    constexpr double Depth=JXPanelTouch::PanelDepthCm;
    const FVector Center(Depth,0.,0.);
    for(double Edge : {-1.,1.})
    {
        const FVector Back=Center+FVector(0.,(-745.5+Edge*92.5*JXDeckGrip::BackScale)*Pixel,-423.*Pixel);
        const auto Hit=JXPanelTouch::ProjectPanel(FVector::ZeroVector,Back.GetSafeNormal()*JXPanelTouch::ReachRadiusCm,
            Center,-FVector::ForwardVector);
        TestTrue(TEXT("Both ends of enlarged return label are reachable"),
            Hit.Valid && Hit.DepthCm<.01 && Hit.Point.Equals(Back,.001));
    }
    for(double Range : {68.,86.,101.})
    {
        TestTrue(TEXT("An extended pinch reaches an angled card"),JXDeckGrip::CanPinch(Range-63.,Range,Depth));
        TestFalse(TEXT("A resting hand cannot grab across the rack"),JXDeckGrip::CanPinch(Range-33.,Range,Depth));
    }
    TestFalse(TEXT("Pinch beyond card depth remains rejected"),JXDeckGrip::CanPinch(-18.,86.,Depth));
    for(int Side:{0,1})
    {
        JXDeckGrip::FHand Hands[2];
        auto& Owner=Hands[Side];
        const int Other=JXDeckGrip::Other(Side);
        Owner.Step(true,1.,false,.014f);
        TestFalse(TEXT("Acquisition cannot grab"),Owner.Pressed);
        Owner.Step(true,6.,false,.014f);
        Owner.Step(true,2.,false,.014f);
        JXDeckGrip::FChoice Choice;
        Choice.Offer(Other,3,FVector::ZeroVector,0.,false);
        Choice.Offer(Side,1,FVector::ZeroVector,2.,Owner.Pressed);
        TestTrue(TEXT("Pinch wins over other hand hover"),Choice.Side==Side && Choice.Card==1 && Choice.Pressed);
        Owner.Step(true,4.8,true,.014f);
        TestTrue(TEXT("Grip tolerates a small finger gap"),Owner.Down && !Owner.Pressed);
        Owner.Step(false,0.,true,.014f);
        Owner.Step(true,1.,false,.014f);
        TestFalse(TEXT("Reacquisition cannot regrab"),Owner.Pressed);
        const FVector Local(0.,-150.,85.);
        const FTransform Rack(FQuat::Identity,FVector::ZeroVector,FVector(JXDeckGrip::CardScale*Pixel));
        for(int I=0;I<90;++I)
        {
            const FVector Grip(66.-I*.46,Side?15.:-15.,119.+I*.17);
            const auto Pose=JXDeckGrip::Carry(Rack,FRotator(9.,I*3.,-11.).Quaternion(),Grip,Local);
            TestTrue(TEXT("Card and pinch stay registered"),Pose.TransformPosition(Local).Equals(Grip,.0001));
            TestTrue(TEXT("Rack and held card have equal dimensions"),Pose.GetScale3D().Equals(Rack.GetScale3D()));
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXActionHintTest,"JieXi.XR.ActionHints",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXActionHintTest::RunTest(const FString&)
{
    FJXActionHints Hints;
    for(int Song=0;Song<3;++Song)
    for(int Attempt=0;Attempt<2;++Attempt)
    {
        Hints={};
        double T=3.;
        for(auto Kind : {FJXActionHints::Single,FJXActionHints::Pair,FJXActionHints::Guard})
        {
            TestTrue(TEXT("First appearance in a new playthrough"),Hints.Offer(Kind,T));
            TestTrue(TEXT("Remains legible while paused"),Hints.Opacity(T+.5)>0.f);
            TestFalse(TEXT("Consecutive cues do not restart it"),Hints.Offer(Kind,T+.6));
            TestTrue(TEXT("Fades fully"),Hints.Opacity(T+1.25)==0.f);
            TestFalse(TEXT("Cannot repeat in the boss phase"),Hints.Offer(Kind,151.+T));
            T+=2.;
        }
        TestFalse(TEXT("A rewind does not rearm the round"),Hints.Offer(FJXActionHints::Single,0.));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXCompetitionCueTest,"JieXi.XR.CompetitionCues",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXCompetitionCueTest::RunTest(const FString&)
{
    using namespace JXWallCueLayout;
    const FVector2D View(1280.,1024.), Mid=View*.5;
    const FVector Target(380.,0.,0.);
    FVector2D P, Center=FVector2D::ZeroVector;
    double Last=-1., Key=-1.;
    for (double Yaw : {-63.,56.})
    {
        const FVector Ray=FRotator(0.,Yaw,0.).UnrotateVector(Target);
        TestTrue(TEXT("The same target projects through the current head pose"),ProjectHeadRay(Ray,View,P));
        TestTrue(TEXT("Primary survives outside the layer; secondary is culled"),
            ShowMob(P,View,true,true) && !ShowMob(P,View,false,true) && !ShowMob(P,View,true,false));
        const auto X=KeepVisible(P,View,true,Yaw,1.,Center,Last,Key);
        TestTrue(TEXT("Mob stays on the correct side with its entire rim visible"),
            (X.X-Mid.X)*Yaw<0. && FMath::Abs(X.X-Mid.X)+MobLimit*View.Y<.5*View.Y);
        const auto B=KeepVisible(P,View,false,-2.,1.01,Center,Last,Key);
        TestTrue(TEXT("Boss centres retain the competition margin"),
            (B.X-Mid.X)*Yaw<0. && FMath::Abs(B.X-Mid.X)+JXXRInteraction::BossOuterRatio*View.Y<.5*View.Y);
    }
    TestFalse(TEXT("No mirrored ring behind the head"),ProjectHeadRay(-Target,View,P));
    TestTrue(TEXT("Wider status layer preserves central 1024 square projection"),
        ProjectHeadRay({100.,33.,0.},View,P) && P.Equals(Mid+FVector2D(256.,0.),.001));
    TestTrue(TEXT("Projected eye follows lateral head translation"),
        ProjectHeadRay(Target-FVector(0.,25.,0.),View,P) && P.X<Mid.X);
    const auto A=KeepVisible({640.,-400.},View,true,1.,2.,Center,Last,Key);
    const auto B=KeepVisible({660.,1300.},View,true,1.,2.01,Center,Last,Key);
    const auto C=KeepVisible({660.,1300.},View,true,2.,2.02,Center,Last,Key);
    TestTrue(TEXT("Smooth only within a cue and snap on the next beat"),
        A.Y<B.Y && B.Y<C.Y && FMath::Abs(C.Y-(.704-MobLimit)*View.Y)<.001);
    TestTrue(TEXT("Long frames reset the target position"),
        KeepVisible({640.,-400.},View,true,2.,2.32,Center,Last,Key).Equals(A,.001));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXXRInteractionTest,"JieXi.XR.HandInteraction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXXRInteractionTest::RunTest(const FString&)
{
    using namespace JXXRInteraction;
    const double Goal=72.*BossRingScale/1120.;
    TestTrue(TEXT("More warning distance and faster boss approach"),
        BossOuterRatio-Goal > 1.4*(.231-Goal) &&
        (BossOuterRatio-Goal)/BossLead > 1.5*(.231-Goal)/1.95);
    TestTrue(TEXT("No text collision at either band; perfect and side rims remain visible"),
        BossRimVisibility(.5f,.195f)==0.f && BossRimVisibility(.5f,.737f)==0.f &&
        BossRimVisibility(.5f,.36f)==1.f && BossRimVisibility(.78f,.46f)==1.f);
    TestTrue(TEXT("Clockwise from top to right advances"),DialDegrees({0.,-8.},{4.,-7.},3.)>0.);
    TestTrue(TEXT("Reverse stroke has negative sign"),DialDegrees({4.,-7.},{0.,-8.},3.)<0.);
    TestTrue(TEXT("Jump across centre ignored"),DialDegrees({0.,-8.},{0.,8.},3.)==0.);
    const FVector2D Cinema=JXStereoCoverage::CinemaSize(400.);
    TestTrue(TEXT("Complete wide frame inside 70 by 40 degree viewing cone"),
        Cinema.X==2.*Cinema.Y && Cinema.X<560. && Cinema.Y<290.);
    for(int Rate : {30,60,72,90})
    {
        FDialHand Gate;
        const auto Ray=[](double Angle){return FVector2D(0.,-6.).GetRotated(Angle);};
        const float Dt=1.f/Rate;
        for(int I=0;I<Rate/2;++I)
            TestEqual(TEXT("Straight reach with natural wrist roll"),Gate.GateSample(2,Ray(0),Ray(150.*I/Rate),20.+56.*I/Rate,Dt),0.);
        for(int I=0;I<Rate;++I)
            TestEqual(TEXT("Hold and jitter"),Gate.GateSample(2,Ray(I%2),Ray(75.+I%2),48.,Dt),0.);
        TestTrue(TEXT("One tracking jump cannot select"),Gate.GateSample(2,Ray(44),Ray(120),48.,Dt)<1.);
        for(int Mode : {-1,0,1})
        {
            Gate={};
            double Progress=0.;
            for(int I=-Rate/3;I<=Rate/2;++I)
            {
                const double Angle=100.*FMath::Max(I,0)/Rate;
                Progress=Gate.GateSample(2,Ray(Mode*Angle),Ray(Mode?0.:Angle),48.,Dt);
            }
            TestEqual(TEXT("Only sustained clockwise orbit or twist confirms"),Progress,Mode<0?0.:1.);
            TestEqual(TEXT("No carry between gates"),Gate.GateSample(3,Ray(45),Ray(45),48.,Dt),0.);
        }
    }
    FTurn Dial;
    for (int I=0;I<16;++I)
        TestTrue(TEXT("Tracking jitter ignored"),Dial.Advance(I%2?1.:-1.,0.)==0.);
    double Turned=0.;
    for (int I=0;I<96;++I) Turned+=Dial.Advance(.5,0.);
    TestTrue(TEXT("48 degrees reveals every gate"),FMath::IsNearlyEqual(Turned,120.));
    TestEqual(TEXT("Backing off keeps progress"),Dial.Advance(-12.,0.),0.);
    FTurn Wrist;
    TestEqual(TEXT("Wrist alone advances main aperture"),Wrist.Advance(0.,24.),60.);
    FDialHand Palm;
    const FVector2D Up(0.,-6.), Right(3.,-5.19615242);
    TestEqual(TEXT("No turn on acquisition"),Palm.Sample(0,Up,Up,.014f),0.);
    TestEqual(TEXT("Switch resets stroke"),Palm.Sample(1,Right,Right,.014f),0.);
    TestEqual(TEXT("Counterclockwise cannot open"),Palm.Sample(1,Up,Up,.014f),0.);
    Palm={};
    Palm.Sample(1,Up,Up,.014f);
    TestTrue(TEXT("Simultaneous wrist and palm count once"),
        FMath::IsNearlyEqual(Palm.Sample(1,Right,Right,.014f),75.,.01));
    TArray<FVector> Skeleton,Points;
    TArray<int32> Triangles;
    TestFalse(TEXT("No window on tracking loss"),JXHandWindow::Build(Skeleton,1.,Points,&Triangles));
    Skeleton.Init(FVector(1.,0.,0.),EHandKeypointCount);
    Skeleton[int32(EHandKeypoint::IndexProximal)]=FVector(7.,-3.,0.);
    Skeleton[int32(EHandKeypoint::LittleProximal)]=FVector(7.,3.,0.);
    TestTrue(TEXT("Valid tracked joints build the aperture"),JXHandWindow::Build(Skeleton,1.,Points,&Triangles));
    TestTrue(TEXT("Fixed topology for all finger segments"),Points.Num()==224 && Triangles.Num()==1272);
    TestFalse(TEXT("Indices stay in range"),Triangles.ContainsByPredicate([&](int32 I){return !Points.IsValidIndex(I);}));
    TestTrue(TEXT("Real fingers composite after the held card and before wrist instruments"),
        JXHandWindow::PanelPriority>202 && JXHandWindow::PanelPriority<212);
    TestTrue(TEXT("Combat preserves the glove above the passthrough"),JXHandWindow::ScenePriority<JXHandWindow::LightPriority);
    Skeleton[int32(EHandKeypoint::IndexDistal)]=FVector(14.,-3.,0.);
    Skeleton[int32(EHandKeypoint::IndexTip)]=FVector(16.,-3.,0.);
    TArray<float> Radii;
    Radii.Init(.68f,EHandKeypointCount);
    TestTrue(TEXT("No extra contact halo beyond fingertip"),
        JXHandWindow::Build(Skeleton,1.,Points,nullptr,Radii) && Points.Num()==224 &&
        !Points.ContainsByPredicate([](const FVector& P){return P.X>15.25;}));
    const auto RuntimePoints=Points;
    TestTrue(TEXT("Fallback works without runtime radii"),JXHandWindow::Build(Skeleton,1.,Points,nullptr));
    TestTrue(TEXT("Runtime radii adjust the silhouette"),!Points[24].Equals(RuntimePoints[24]));
    Skeleton.Last()=FVector(250.,0.,0.);
    TestFalse(TEXT("A bad joint cannot cut the scene"),JXHandWindow::Build(Skeleton,1.,Points,nullptr,Radii));
    FJXGloveTracking Hands;
    Hands.bValid[0]=true;
    TestFalse(TEXT("A controller cannot pose as a real hand"),Hands.HasHand(0));
    TestTrue(TEXT("Socket accepts a near drop"),InSocket(11.,false,false));
    TestFalse(TEXT("No distant drop"),InSocket(16.,true,true));
    TestTrue(TEXT("Inside tolerates jitter"),InSocket(13.8,true,false));
    TestFalse(TEXT("Same jitter cannot start drop"),InSocket(13.8,false,false));
    const FVector Aim=FVector::ForwardVector;
    const FVector Wide=Aim.RotateAngleAxis(37.9,FVector::UpVector);
    const FVector Outside=Aim.RotateAngleAxis(38.1,FVector::UpVector);
    TestTrue(TEXT("Near shot accepts body"),AcceptsBossAim(Aim,{100.,9.,0.},FVector::ZeroVector));
    TestTrue(TEXT("37.9 degree punch accepts body"),AcceptsBossAim(Aim,Wide*700.,Outside));
    TestTrue(TEXT("Core visible beside torso accepts punch"),AcceptsBossAim(Aim,Outside,Wide*450.));
    TestFalse(TEXT("Both outside 38 degrees"),AcceptsBossAim(Aim,Outside,Outside*500.));
    TestFalse(TEXT("Invalid direction is never assisted"),AcceptsBossAim(FVector::ZeroVector,Aim,Aim));
    TestTrue(TEXT("Late opposite punch finishes a pair"),CanFinishPair(1,1,12.,12.96));
    TestFalse(TEXT("Repeated same hand cannot finish"),CanFinishPair(2,1,12.,12.1));
    TestFalse(TEXT("Pair timeout"),CanFinishPair(2,0,12.,13.01));
    TestFalse(TEXT("Earlier input cannot finish"),CanFinishPair(2,0,12.,11.99));
    TestFalse(TEXT("Closed pair cannot score twice"),CanFinishPair(3,1,12.,12.05));
    TestTrue(TEXT("Target behind player ignored"),!AcceptsBossAim(Aim,{-100.,1.,0.},-Aim));

    using EGesture = FJXGloveTracking::EGesture;
    using FSample = FJXGloveTracking::FHandSample;
    const FVector Eye(72.,23.,165.);
    const FVector Sky = FVector::UpVector;
    for (int32 Rate : {30,60,72,90})
    {
        const double Scale = Rate == 60 ? 2. : 1.;
        const float Dt = 1.f / Rate;
        const int32 Steps = Rate / 6;
        const auto Pose = [&](double Depth, const FVector& PalmNormal, double Curl)
        {
            const FVector Axis = FMath::Abs(PalmNormal.Z) > .5 ? Aim : Sky;
            return FSample{Eye + FVector(Depth,12.,-18.) * Scale, Axis, {}, -PalmNormal, Curl};
        };
        FJXGloveTracking Motion;
        const auto Frame = [&](EGesture Gesture, const FSample& Right)
        {
            Motion.UpdateSamples(Eye, FRotator::ZeroRotator, Dt, {}, Right, 100.*Scale, Gesture);
            return Motion.Attack(1, Gesture, Eye, Aim, Dt);
        };
        const auto Stroke = [&](EGesture Gesture, FVector Normal, double Curl, double Distance=20.)
        {
            Motion.Reset();
            Motion.bPalmReach=false;
            int32 Count = 0;
            for (int32 I=0; I<=Steps; ++I)
                Count += Frame(Gesture, Pose(22. + Distance*I/Steps, Normal, Curl));
            return Count;
        };
        TestEqual(TEXT("Wind and thunder retain the original reach"), Stroke(EGesture::Punch, Sky, 1.), 1);
        TestEqual(TEXT("A fist cannot cast fire"), Stroke(EGesture::Push, Aim, 1.), 0);
        TestEqual(TEXT("Back of the hand cannot cast fire"), Stroke(EGesture::Push, -Aim, .1), 0);
        TestEqual(TEXT("A push is not a throw"), Stroke(EGesture::Throw, Aim, .1), 0);
        TestEqual(TEXT("A fist cannot throw water"), Stroke(EGesture::Throw, Sky, 1.), 0);
        TestEqual(TEXT("Slowly offering the orb does not throw it"), Stroke(EGesture::Throw, Sky, .1, 11.), 0);
        TestEqual(TEXT("Cupped fingers must open to release"), Stroke(EGesture::Throw, Sky, .63), 0);
        TestEqual(TEXT("Open-hand underarm throw"), Stroke(EGesture::Throw, Sky, .1), 1);

        for (EGesture Gesture : {EGesture::Push, EGesture::Throw})
        {
            Motion.Reset();
            Motion.bPalmReach=false;
            int32 Hits[2] = {};
            for (int32 I=-1; I<=Steps; ++I)
            {
                const bool bCup = Gesture == EGesture::Throw && I<=0;
                const FSample R = Pose(22. + 20.*FMath::Max(0,I)/Steps, bCup ? Sky : Aim, bCup ? .60 : .12);
                FSample L = R;
                L.Wrist.Y -= 24.*Scale;
                Motion.UpdateSamples(Eye, FRotator::ZeroRotator, Dt, L, R, 100.*Scale, Gesture);
                TestFalse(TEXT("A two-hand cast does not raise the guard"), Motion.bRaised);
                for (int32 Side=0; Side<2; ++Side)
                    Hits[Side] += Motion.Attack(Side, Gesture, Eye, Aim, Dt);
                if (Gesture==EGesture::Throw && I==1)
                    TestTrue(TEXT("The ball survives wrist turnover"), Motion.IsCradling(1));
            }
            TestEqual(TEXT("One cast on each hand, left"), Hits[0], 1);
            TestEqual(TEXT("One cast on each hand, right"), Hits[1], 1);
            const auto Point = Motion.AimPoint(1);
            TestTrue(TEXT("Cast reticle follows gaze"), Point.IsSet() && Point->Equals(Eye + Aim*200.*Scale));
            const FVector Normal = Gesture == EGesture::Throw ? Sky : Aim;
            TestFalse(TEXT("Holding extension never repeats"), Frame(Gesture, Pose(43.,Normal,.1)));
            TestFalse(TEXT("No orb until the hand returns"), Motion.IsCradling(1));
            int32 Repeat = 0;
            for (int32 I=1; I<=Steps; ++I) Repeat += Frame(Gesture, Pose(43. - 20.*I/Steps,Normal,.1));
            for (int32 I=1; I<=Steps; ++I) Repeat += Frame(Gesture, Pose(23. + 20.*I/Steps,Normal,.1));
            TestEqual(TEXT("Retracting arms a second cast"), Repeat, 1);
            FSample Fist = Pose(25.,Aim,1.);
            FSample Other = Fist;
            Other.Wrist.Y -= 24.*Scale;
            Motion.UpdateSamples(Eye, FRotator::ZeroRotator, Dt, Other, Fist, 100.*Scale, Gesture);
            TestTrue(TEXT("Raised fists still guard with either imprint"), Motion.bRaised);
        }

        Motion.Reset();
        Frame(EGesture::Throw, Pose(22.,Sky,.2));
        Frame(EGesture::Throw, Pose(29.,Sky,.2));
        TestFalse(TEXT("Lost pose clears an unfinished throw"), Frame(EGesture::Throw, {}));
        TestFalse(TEXT("No cached ball without a hand"), Motion.IsCradling(1));
        TestFalse(TEXT("Reacquisition cannot release"), Frame(EGesture::Throw, Pose(44.,Aim,.1)));
        FSample Grip = Pose(50.,Aim,1.);
        Grip.bController = true;
        Frame(EGesture::Push, Grip);
        TestFalse(TEXT("An emulated grip cannot replace occluded joints"), Motion.IsFresh(1));
    }
    return true;
}
#endif
