#include "JXRhythmGateCrossing.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmGateCrossingDirectionTest, "JieXi.Rhythm.Gates.BidirectionalCrossing",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmGateCrossingDirectionTest::RunTest(const FString& Parameters)
{
    const FJXRhythmGateOpening CenterDoor;
    FJXRhythmGateCrossing Center;
    TestTrue(TEXT("The first sample only establishes a side"),
        Center.Sample(CenterDoor, FVector(-20., 0., 0.), false) == EJXRhythmGateCrossing::None);
    for (const double X : {-2., 2., -2., 7.9})
    {
        TestTrue(TEXT("Head movement around the plane stays inside the hysteresis band"),
            Center.Sample(CenterDoor, FVector(X, 0., 0.), false) == EJXRhythmGateCrossing::None);
    }
    TestTrue(TEXT("Passing the far threshold enters the parallel layer"),
        Center.Sample(CenterDoor, FVector(8., 0., 0.), false) == EJXRhythmGateCrossing::EnterWorld);
    TestTrue(TEXT("Remaining beyond the doorway does not immediately switch back"),
        Center.Sample(CenterDoor, FVector(18., 0., 0.), true) == EJXRhythmGateCrossing::None);
    TestTrue(TEXT("The same doorway can be traversed in reverse"),
        Center.Sample(CenterDoor, FVector(-12., 0., 0.), true) == EJXRhythmGateCrossing::ExitWorld);

    FJXRhythmGateOpening SideDoor;
    SideDoor.Plane = FTransform(FRotator(0., -90., 0.), FVector(240., -160., 125.), FVector(2.));
    FJXRhythmGateCrossing Side;
    const auto SideSample = [&SideDoor, &Side](double Depth, bool bInside)
    {
        const FVector Body = SideDoor.Plane.TransformPositionNoScale(FVector(Depth, 0., -24.));
        return Side.Sample(SideDoor, Body, bInside);
    };
    TestTrue(TEXT("Crossing a different gate from the hub-facing side is available while inside"),
        SideSample(-15., true) == EJXRhythmGateCrossing::None && SideSample(12., true) == EJXRhythmGateCrossing::ExitWorld);
    TestTrue(TEXT("The opposite physical direction can also enter the parallel world"),
        SideSample(-14., false) == EJXRhythmGateCrossing::EnterWorld);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmGateCrossingApertureTest, "JieXi.Rhythm.Gates.SweptAperture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmGateCrossingApertureTest::RunTest(const FString& Parameters)
{
    FJXRhythmGateOpening Door;
    FJXRhythmGateCrossing Sensor;
    const auto TestPath = [&Sensor, &Door](const FVector& From, const FVector& To)
    {
        Sensor.Reset();
        Sensor.Sample(Door, From, false);
        return Sensor.Sample(Door, To, false);
    };

    TestTrue(TEXT("A body that would overlap the jamb does not transition"),
        TestPath(FVector(-20., 80., 0.), FVector(20., 80., 0.)) == EJXRhythmGateCrossing::None);
    TestTrue(TEXT("An apparent corner inside the bounds is outside the visible ellipse"),
        TestPath(FVector(-20., 54., 96.), FVector(20., 54., 96.)) == EJXRhythmGateCrossing::None);
    TestTrue(TEXT("Passing beneath the doorway does not transition"),
        TestPath(FVector(-20., 0., -132.), FVector(20., 0., -132.)) == EJXRhythmGateCrossing::None);
    TestTrue(TEXT("Ordinary off-center passage can transition"),
        TestPath(FVector(-20., 35., -38.), FVector(20., 32., -44.)) == EJXRhythmGateCrossing::EnterWorld);

    Door.HalfSizeCm = FVector2D(45., 90.);
    Door.BodyClearanceCm = FVector2D(10., 8.);
    Door.MaxStepCm = 125.;
    TestTrue(TEXT("The segment may begin and end outside the frame beyond the doorway slab"),
        TestPath(FVector(-20., -55., 0.), FVector(20., 55., 0.)) == EJXRhythmGateCrossing::EnterWorld);
    TestTrue(TEXT("A segment that only fits at the central plane is rejected"),
        TestPath(FVector(-9., -45., 0.), FVector(9., 45., 0.)) == EJXRhythmGateCrossing::None);

    Sensor.Reset();
    Sensor.Sample(Door, FVector(-20., 0., 0.), false);
    Sensor.Sample(Door, FVector(-4., 0., 0.), false);
    Sensor.Sample(Door, FVector(0., 39., 0.), false);
    Sensor.Sample(Door, FVector(4., 0., 0.), false);
    TestTrue(TEXT("Leaving the opening inside the doorway invalidates the unfinished crossing"),
        Sensor.Sample(Door, FVector(12., 0., 0.), false) == EJXRhythmGateCrossing::None);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmGateTrackingTest, "JieXi.Rhythm.Gates.TrackingReset",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmGateTrackingTest::RunTest(const FString& Parameters)
{
    FJXRhythmGateOpening Door;
    FJXRhythmGateCrossing Sensor;
    Sensor.Sample(Door, FVector(-20., 0., 0.), false);
    Sensor.Sample(Door, FVector(-3., 0., 0.), false);
    Sensor.Sample(Door, FVector(3., 0., 0.), false, false);
    TestTrue(TEXT("Acquiring tracking beyond the gate does not complete an earlier path"),
        Sensor.Sample(Door, FVector(15., 0., 0.), false) == EJXRhythmGateCrossing::None);
    TestTrue(TEXT("Discontinuous displacement cannot switch layers"),
        Sensor.Sample(Door, FVector(-90., 0., 0.), false) == EJXRhythmGateCrossing::None);
    TestTrue(TEXT("A subsequently observed continuous path works"),
        Sensor.Sample(Door, FVector(-12., 0., 0.), false) == EJXRhythmGateCrossing::None
        && Sensor.Sample(Door, FVector(12., 0., 0.), false) == EJXRhythmGateCrossing::EnterWorld);

    Door.HalfSizeCm.X = 0.;
    TestTrue(TEXT("An invalid opening cannot confirm a crossing"),
        Sensor.Sample(Door, FVector(-12., 0., 0.), true) == EJXRhythmGateCrossing::None);
    Door.HalfSizeCm.X = 90.;
    TestTrue(TEXT("Repairing an invalid opening reacquires instead of inferring movement"),
        Sensor.Sample(Door, FVector(-15., 0., 0.), true) == EJXRhythmGateCrossing::None);
    return true;
}

#endif
