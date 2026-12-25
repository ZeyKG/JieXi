#include "JXPanelTouch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXPanelTouchTest, "JieXi.XR.PanelTouch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXPanelTouchTest::RunTest(const FString&)
{
    using namespace JXPanelTouch;
    constexpr int32 Start = 3;
    constexpr int32 Next = 27;

    // The seated user can point through a distant corner. Near the board,
    // the pointer must instead follow the physical fingertip without parallax.
    const FQuat Orientation = FRotator(17., 124., -8.).Quaternion();
    const FVector Normal = Orientation.GetForwardVector();
    const FVector Eye(138., -201., 113.);
    const FVector Center = Eye - Normal * 49. - FVector::UpVector * 3.5;
    const FVector Corner = Center + Orientation.RotateVector(FVector(0., -35., 17.9));
    const FProjection Far = Project(Eye, FMath::Lerp(Eye, Corner, .51), Center, Normal);
    TestTrue(TEXT("Seated point reaches far corner without stretching"), Far.Valid &&
        Far.Point.Equals(Corner, .001) && Far.DepthCm > 3. && Far.DepthCm <= 18.);
    const FProjection Near = Project(Eye, Corner + Normal * 1.4, Center, Normal);
    TestTrue(TEXT("Direct touch on tilted panel preserves its point and signed depth"),
        Near.Valid && Near.Point.Equals(Corner, .001) && FMath::IsNearlyEqual(Near.DepthCm, 1.4, .001));
    const FProjection Mid = Project(Eye, Corner + Normal * 9., Center, Normal);
    TestTrue(TEXT("Blended cursor stays on the panel plane"),
        Mid.Valid && FMath::Abs((Mid.Point - Center) | Normal) < .001);
    TestFalse(TEXT("Hand too close to eyes"), Project(Eye, Eye - Normal * 6., Center, Normal).Valid);
    TestFalse(TEXT("Hand behind eyes"), Project(Eye, Eye + Normal * 4., Center, Normal).Valid);
    TestFalse(TEXT("Deep penetration rejected"), Project(Eye, Center - Normal * 9., Center, Normal).Valid);
    TestFalse(TEXT("Back-facing panel rejected"), Project(Eye, Corner, Center, -Normal).Valid);
    TestFalse(TEXT("Missing panel orientation rejected"), Project(Eye, Corner, Center, FVector::ZeroVector).Valid);
    TestFalse(TEXT("Missing pinch sample cannot confirm"), Pinched(-1., true));

    for (const int32 Rate : {30, 60, 72, 90})
    {
        const float Dt = 1.f / Rate;
        const auto Check = [this, Rate](const TCHAR* Message, bool Passed)
        {
            TestTrue(FString::Printf(TEXT("%d Hz / %s"), Rate, Message), Passed);
        };
        FTouch Finger;
        const auto Step = [&](int32 Target, double Depth, bool Pinch = false)
        {
            return Finger.Update(Target, Depth, Pinch, true, Dt);
        };

        const FResult Aim = Step(Start, 10.);
        Check(TEXT("Approach shows hover only"), Aim.Hover && !Aim.Contact && !Aim.Pressed);
        const FResult Ready = Step(Start, 2.7);
        Check(TEXT("Contact feedback before commit"), Ready.Hover && Ready.Contact && !Ready.Pressed);
        const FResult Press = Step(Start, Near.DepthCm);
        Check(TEXT("Front press fires"), Press.Hover && Press.Contact && Press.Pressed);
        Check(TEXT("Depth jitter cannot repeat"), !Step(Start, 2.8).Pressed && !Step(Start, 1.5).Pressed);
        Check(TEXT("Sliding directly to adjacent cell stays latched"), !Step(Next, 1.).Pressed);
        Step(INDEX_NONE, 1.);
        int32 Repeats = 0;
        for (int32 Frame = 0; Frame < Rate / 2; ++Frame)
            Repeats += Step(Next, 1.).Pressed ? 1 : 0;
        Check(TEXT("Sliding over a gutter and hovering stays latched"), Repeats == 0);
        Step(Next, 6.);
        Check(TEXT("Withdrawal enables a new fast press through the plane"), Step(Next, -4.).Pressed);

        Finger.Reset();
        Step(INDEX_NONE, 1.);
        int32 Count = 0;
        float FirstTime = 0.f;
        for (int32 Frame = 1; Frame <= Rate / 2; ++Frame)
        {
            if (Step(Start, 1.).Pressed)
            {
                if (++Count == 1) FirstTime = Frame * Dt;
            }
        }
        Check(TEXT("Side entry confirms once after a deliberate dwell"),
            Count == 1 && FirstTime >= .14f - .0001f && FirstTime <= .14f + Dt + .0001f);
        Finger.Reset();
        Step(INDEX_NONE, 1.);
        Count = 0;
        for (int32 Frame = 0; Frame < Rate / 10; ++Frame)
            Count += Step(Start, 1.).Pressed ? 1 : 0;
        for (int32 Frame = 0; Frame < Rate / 2; ++Frame)
            Count += Step(Next, 1.).Pressed ? 1 : 0;
        Check(TEXT("Brush across two buttons does not transfer dwell"), Count == 0);

        Finger.Reset();
        const auto PinchAt = [&](int32 Cell, double Distance)
        {
            return Step(Cell, Far.DepthCm, Pinched(Distance, Finger.IsPinching()));
        };
        Check(TEXT("Distant open hand only aims"), !PinchAt(Next, 4.).Pressed);
        const FResult Squeeze = PinchAt(Next, 2.1);
        Check(TEXT("Distant pinch confirms"), Squeeze.Pressed && Squeeze.Hover && Squeeze.Contact);
        Check(TEXT("Pinch hysteresis survives jitter"), !PinchAt(Next, 3.).Pressed && Finger.IsPinching());
        Check(TEXT("Held pinch over a new cell does not confirm"), !PinchAt(Start, 2.).Pressed);
        Finger.Reset();
        Check(TEXT("Page change cannot replay a held pinch"),
            !PinchAt(Start, 2.).Pressed && !PinchAt(Start, 2.).Pressed);
        Check(TEXT("A carried pinch cannot press by crossing the next panel"), !Step(Start, 1., true).Pressed);
        Check(TEXT("Release then pinch on new page confirms"), !PinchAt(Start, 4.).Pressed && PinchAt(Start, 2.).Pressed);
        PinchAt(INDEX_NONE, 4.);
        const FResult Miss = PinchAt(INDEX_NONE, 2.);
        Check(TEXT("Pinch on blank space stays silent"), !Miss.Hover && !Miss.Contact && !Miss.Pressed);
        Check(TEXT("Dragging an existing pinch onto a button stays silent"), !PinchAt(Next, 2.).Pressed);

        Finger.Reset();
        Step(Start, 7.);
        const FResult Lost = Finger.Update(Start, 1., true, false, Dt);
        Check(TEXT("Tracking loss clears interaction"), !Lost.Pressed && !Lost.Hover && !Lost.Contact && !Finger.IsPinching());
        Check(TEXT("Reacquiring on the surface does not press"), !Step(Start, 1.).Pressed);
        Step(Start, 7.);
        Check(TEXT("Long update gap cannot complete a tap"), !Finger.Update(Start, .5, false, true, .2f).Pressed);
        Check(TEXT("New page first contact cannot press"), !FTouch{}.Update(Start, 0., false, true, Dt).Pressed);

        FTouch OtherHand;
        Step(Start, 7.);
        OtherHand.Update(Next, 7., false, true, Dt);
        Check(TEXT("First hand confirms"), Step(Start, 1.).Pressed);
        Check(TEXT("Second hand can still confirm while first is latched"),
            OtherHand.Update(Next, 1., false, true, Dt).Pressed && !Step(Start, 1.).Pressed);
    }
    return true;
}
#endif
