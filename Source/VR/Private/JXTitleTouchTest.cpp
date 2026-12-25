#include "JXTitleTouch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXTitleTouchTest, "JieXi.Title.Fingertips",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXTitleTouchTest::RunTest(const FString& Parameters)
{
    constexpr float Dt = 1.f / 72.f;
    FJXTitleTouch Touch;
    Touch.Board = FTransform(FRotator(0., 71., 0.), FVector(327., -92., 188.));
    for (const double Scale : {.5, 1., 2.})
    {
        Touch.UnitsPerCm = Scale;
        const FVector Plane = Touch.Board.TransformPosition(FVector(0., 0., -.30 * Touch.QuadSize().Y));
        TestTrue(TEXT("Label centre equals physical target at any world scale"), Touch.LocalTip(Plane).IsNearlyZero());
        for (auto& Finger : Touch.Fingers)
        {
            Finger = {};
            TestFalse(TEXT("Already overlapping at acquisition"), Finger.Sample(FVector::ZeroVector, Dt, true));
            TestFalse(TEXT("First approach during title reveal"), Finger.Sample(FVector(-7.,0.,0.), Dt, false));
            TestFalse(TEXT("No hidden button"), Finger.Sample(FVector::ZeroVector, Dt, true));
            TestFalse(TEXT("Retracting arms the button"), Finger.Sample(FVector(-8.,0.,0.), Dt, true));
            TestTrue(TEXT("Cross the front in one frame"), Finger.Sample(FVector(3.,0.,0.), Dt, true));
            TestFalse(TEXT("No repeat while resting"), Finger.Sample(FVector(.8,0.,0.), Dt, true));
            Finger.Sample(FVector(-9.,0.,0.), Dt, true);
            TestFalse(TEXT("Reacquisition after a gap"), Finger.Sample(FVector::ZeroVector, .2f, true));
            Finger.Sample(FVector(-22.,0.,0.), Dt, true);
            TestFalse(TEXT("Reject pose discontinuity"), Finger.Sample(FVector::ZeroVector, Dt, true));
            for (const FVector Miss : {FVector(0.,10.5,0.), FVector(0.,0.,-3.5), FVector(0.,-11.,2.)})
            {
                const FVector Outside = Miss * FJXTitleTouch::ScaleFactor;
                Finger.Sample(Outside - FVector(6.,0.,0.), Dt, true);
                TestFalse(TEXT("Press outside the label"), Finger.Sample(Outside, Dt, true));
                TestFalse(TEXT("Side entry cannot press"), Finger.Sample(FVector::ZeroVector, Dt, true));
            }
        }
    }
    return true;
}
#endif
