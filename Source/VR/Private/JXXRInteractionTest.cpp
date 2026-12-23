#include "JXXRInteraction.h"
#include "JXStereoCoverage.h"
#include "JXHandWindow.h"
#include "JXGloveTracking.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXXRInteractionTest,"JieXi.XR.HandInteraction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXXRInteractionTest::RunTest(const FString&)
{
    using namespace JXXRInteraction;
    const double Goal=72.*BossRingScale/1120.;
    TestTrue(TEXT("More warning distance and faster boss approach"),
        BossOuterRatio-Goal > 1.4*(.231-Goal) &&
        (BossOuterRatio-Goal)/BossLead > 1.5*(.231-Goal)/1.95);
    TestTrue(TEXT("Boss anchor clamp is ordered and rim stays on quad"),
        .228+BossAnchorInset < .704-BossAnchorInset && BossOuterRatio < .228+BossAnchorInset);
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
    TestTrue(TEXT("Fixed topology for all finger segments"),Points.Num()==240 && Triangles.Num()==1200);
    TestFalse(TEXT("Indices stay in range"),Triangles.ContainsByPredicate([&](int32 I){return !Points.IsValidIndex(I);}));
    Skeleton.Last()=FVector(250.,0.,0.);
    TestFalse(TEXT("A bad joint cannot cut the scene"),JXHandWindow::Build(Skeleton,1.,Points,nullptr));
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
    return true;
}
#endif
