#include "JXRoomGeometry.h"

namespace
{
    constexpr double PlaneWallThicknessMeters = 0.08;
}

bool JXRoomGeometry::MakeBox(const FJXRoomMeasurement& Measurement, double WorldToMeters, FJXScannedBox& OutBox)
{
    if (!FMath::IsFinite(WorldToMeters) || WorldToMeters <= UE_SMALL_NUMBER ||
        Measurement.CenterMeters.ContainsNaN() || Measurement.SizeMeters.ContainsNaN() ||
        Measurement.Rotation.ContainsNaN() || !Measurement.Rotation.IsNormalized())
    {
        return false;
    }

    const bool bWall = Measurement.Kind == EJXRoomObstacleKind::Wall;
    const FVector& MeasuredSize = Measurement.SizeMeters;
    if ((!bWall && Measurement.Kind != EJXRoomObstacleKind::Furniture) ||
        MeasuredSize.X <= UE_SMALL_NUMBER || MeasuredSize.Z <= UE_SMALL_NUMBER || MeasuredSize.Y < 0.0 ||
        (!bWall && MeasuredSize.Y <= UE_SMALL_NUMBER))
    {
        return false;
    }

    const double Depth = bWall && MeasuredSize.Y <= UE_SMALL_NUMBER ? PlaneWallThicknessMeters : MeasuredSize.Y;
    const double LargestCoordinate = FMath::Max3(Measurement.CenterMeters.GetAbsMax(), MeasuredSize.GetMax(), Depth);
    if (!FMath::IsFinite(WorldToMeters * LargestCoordinate * 3.0)) return false;
    const FVector WorldSize = FVector(MeasuredSize.X, Depth, MeasuredSize.Z) * WorldToMeters;

    const FQuat Rotation = Measurement.Rotation.GetNormalized();
    const FVector WidthAxis = Rotation.GetAxisX();
    const FVector DepthAxis = Rotation.GetAxisY();
    const FVector HeightAxis = Rotation.GetAxisZ();
    FVector Heading = WidthAxis.GetSafeNormal2D();
    if (Heading.IsNearlyZero()) Heading = FVector::CrossProduct(DepthAxis, FVector::UpVector).GetSafeNormal2D();
    const FQuat Upright(FVector::UpVector, FMath::Atan2(Heading.Y, Heading.X));

    // Sum the projection of each box axis on the upright axes to enclose all eight corners.
    const FVector Size = Upright.UnrotateVector(WidthAxis).GetAbs() * WorldSize.X +
        Upright.UnrotateVector(DepthAxis).GetAbs() * WorldSize.Y +
        Upright.UnrotateVector(HeightAxis).GetAbs() * WorldSize.Z;
    const FVector Center = Measurement.CenterMeters * WorldToMeters;
    if (Center.ContainsNaN() || Size.ContainsNaN() || Size.GetMin() <= UE_SMALL_NUMBER) return false;

    OutBox = {FTransform(Upright, Center), Size};
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRoomGeometryTest, "Project.JieXi.XR.RoomGeometry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FJXRoomGeometryTest::RunTest(const FString&)
{
    FJXRoomMeasurement Measurement;
    Measurement.CenterMeters = FVector(2.0, -0.5, 0.6);
    Measurement.Rotation = FRotator(0.0, 60.0, 0.0).Quaternion();
    Measurement.SizeMeters = FVector(1.0, 0.5, 0.2);

    FJXScannedBox Box;
    TestTrue(TEXT("Upright furniture is accepted"), JXRoomGeometry::MakeBox(Measurement, 80.0, Box));
    TestTrue(TEXT("Centre uses world units"), Box.TrackingPose.GetLocation().Equals(FVector(160.0, -40.0, 48.0)));
    TestTrue(TEXT("Yaw and unit scale are preserved"),
        Box.TrackingPose.GetRotation().Equals(Measurement.Rotation) && Box.TrackingPose.GetScale3D().Equals(FVector::OneVector));
    TestTrue(TEXT("Dimensions use world units"), Box.Size.Equals(FVector(80.0, 40.0, 16.0)));

    Measurement.Rotation = FRotator(0.0, 60.0, 30.0).Quaternion();
    TestTrue(TEXT("Tilted furniture is enclosed upright"), JXRoomGeometry::MakeBox(Measurement, 100.0, Box));
    TestTrue(TEXT("Tilt increases the necessary depth and height"), Box.Size.Equals(FVector(100.0, 53.301270, 42.320508)));
    TestTrue(TEXT("The output box remains upright"), Box.TrackingPose.GetUnitAxis(EAxis::Z).Equals(FVector::UpVector));

    Measurement.Rotation = FQuat::Identity;
    Measurement.Kind = EJXRoomObstacleKind::Wall;
    Measurement.SizeMeters = FVector(3.5, 0.0, 2.4);
    TestTrue(TEXT("A measured planar wall gets a thin slab"), JXRoomGeometry::MakeBox(Measurement, 100.0, Box));
    TestTrue(TEXT("The slab preserves measured width and height"), Box.Size.Equals(FVector(350.0, 8.0, 240.0)));

    Measurement.Kind = EJXRoomObstacleKind::Furniture;
    TestFalse(TEXT("A furniture measurement requires a depth"), JXRoomGeometry::MakeBox(Measurement, 100.0, Box));
    Measurement.SizeMeters.Y = 0.5;
    TestFalse(TEXT("Invalid scale is rejected"), JXRoomGeometry::MakeBox(Measurement, 0.0, Box));
    TestFalse(TEXT("Overflowing geometry is rejected"),
        JXRoomGeometry::MakeBox(Measurement, TNumericLimits<double>::Max(), Box));
    Measurement.Rotation = FQuat(0.0, 0.0, 0.0, 0.0);
    TestFalse(TEXT("A missing rotation is rejected"), JXRoomGeometry::MakeBox(Measurement, 100.0, Box));
    TestTrue(TEXT("Rejected geometry leaves the prior box intact"), Box.Size.Equals(FVector(350.0, 8.0, 240.0)));
    return true;
}
#endif
