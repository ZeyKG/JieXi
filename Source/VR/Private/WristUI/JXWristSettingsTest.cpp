#include "WristGesture.h"
#include "../JXPanelTouch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXWristSettingsTest,"JieXi.XR.WristSettings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXWristSettingsTest::RunTest(const FString&)
{
    for(double Yaw:{-175.,-60.,0.,70.,140.})
    {
        const FTransform Hand(FRotator(27.,Yaw,-45.),FVector(61.,-23.,127.));
        const FTransform Arm=JXWristDial::LeftForearm(Hand);
        const FVector Contact=Arm.TransformPosition(FVector(0.,-5.5,2.6));
        TestTrue(TEXT("Unanimated left arm follows wrist yaw and roll"),
            Contact.Equals(Hand.TransformPosition(FVector(-5.5,0.,2.6)),.001));
    }
    FWristGesture Dial;
    double Time=0.;
    auto Tap=[&](double Dist,bool Left=true,bool Front=true,bool Right=true,bool Enabled=true)
    {
        Time+=1./72.;
        return Dial.Update(Time,Left,Front,Right,Dist,4.5f,Enabled);
    };
    TestFalse(TEXT("Entering a page in contact is not a tap"),Tap(1.));
    TestFalse(TEXT("Pull away to arm"),Tap(6.));
    TestTrue(TEXT("Open settings"),Tap(1.));
    TestFalse(TEXT("Do not immediately close"),Tap(1.));
    Tap(6.);
    TestFalse(TEXT("Supporting hand lost"),Tap(1.,false));
    TestFalse(TEXT("Reacquisition cannot press"),Tap(1.));
    Tap(6.);
    TestFalse(TEXT("Do not equip and open settings together"),Tap(1.,true,true,true,false));
    TestFalse(TEXT("Releasing a card at the wrist is not a tap"),Tap(1.));
    Tap(6.);
    TestFalse(TEXT("Palm side stays available for cards"),Tap(1.,true,false));
    Tap(6.);
    TestFalse(TEXT("Missing right finger cannot press"),Tap(1.,true,true,false));
    Tap(6.);
    TestTrue(TEXT("New tap can close the overlay"),Tap(1.));

    JXPanelTouch::FTouch Underlying;
    Underlying.Update(2,8.,false,true,.014f);
    Underlying.Reset();
    TestFalse(TEXT("Return pinch cannot start the stage"),Underlying.Update(2,1.,true,true,.014f).Pressed);
    Underlying.Update(2,8.,false,true,.014f);
    TestTrue(TEXT("A new touch reaches the original page"),Underlying.Update(2,1.,false,true,.014f).Pressed);
    return true;
}
#endif
