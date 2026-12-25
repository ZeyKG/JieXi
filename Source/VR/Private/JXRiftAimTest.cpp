#include "JXRiftSelect.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRiftAimTest,"JieXi.XR.RiftAim",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXRiftAimTest::RunTest(const FString&)
{
    // Check visible separation as well as competition ray selection.
    FJXRiftSelect R;
    R.bActive=R.bTrackedLayout=true;
    TestFalse(TEXT("No invented front before reveal"),R.InitialFront().IsSet());
    const FTransform Room(FRotator(0.,39.,0.),FVector(85.,-140.,3.));
    const FVector FirstEye=Room.TransformPosition(FVector(24.,-47.,132.));
    for(double Heading : {-153.,-12.,79.,176.})
    {
        const FRotator View(-9.,Heading,0.);
        TestTrue(TEXT("Capture after a fresh reveal"),R.Layout.AnchorAtEye(Room,FirstEye,View.Vector(),R.Frame));
        R.CaptureFront(FirstEye);
        R.LocalEye=R.Frame.InverseTransformPosition(FirstEye+FVector(8.,5.,3.));
        R.bActive=false;
        const auto Front=R.InitialFront();
        TestTrue(TEXT("The exact original eye and horizontal dial normal survive leaving the selector"),
            Front.IsSet() && Front->GetLocation().Equals(FirstEye,.001) &&
            Front->GetUnitAxis(EAxis::X).Equals(View.Vector().GetSafeNormal2D(),.0001) &&
            Front->GetUnitAxis(EAxis::Z).Equals(FVector::UpVector,.0001));
        R.bActive=true;
    }
    // Stand close to one wall as well as in the middle of the room.
    for(double EyeX : {190.,0.})
    for(double EyeHeight : {85.,114.,154.,192.})
    for(double Pitch : {-23.,-9.,0.,9.,23.})
    for(int32 Seed=1; Seed<=12;++Seed)
    {
        R.Weave.Seed=Seed;
        R.GateEyeCm=EyeHeight;
        const FVector Eye(EyeX,0.,EyeHeight);
        TestTrue(TEXT("Tracked room anchor"),R.Layout.AnchorAtEye(FTransform::Identity,Eye,FRotator(Pitch,0.,0.).Vector(),R.Frame));
        R.LocalEye=R.Frame.InverseTransformPosition(Eye);
        R.Scatter();
        // Looking steeply up or down may limit the range before the wall.
        const double Lifted=Pitch+5.;
        const double Slope=FMath::Tan(FMath::DegreesToRadians(Lifted));
        double Depth=EyeX>0. ? 88. : 150.;
        if(Slope<0.)Depth=FMath::Min(Depth,(EyeHeight-32.)/-Slope);
        if(Slope>0.)Depth=FMath::Min(Depth,(R.Layout.Bounds.Z-43.-EyeHeight)/Slope);
        const double Range=Depth/150.;
        TestTrue(TEXT("Dial raises five degrees without changing yaw"),
            FMath::IsNearlyEqual((R.Layout.Core-R.LocalEye).Rotation().Pitch,Lifted,.01));
        TestTrue(TEXT("Ten percent larger dial"),FMath::IsNearlyEqual(R.Layout.Radius,29.7*Range,.01));
        TestTrue(TEXT("History left and marks right"),R.Gates[4].Center.Y<0. && R.Gates[3].Center.Y>0.);
        int32 CentreCount=0;
        for(auto& Gate:R.Gates)Gate.Growth=1.f;
        for(int32 I=0; I<R.GateCount; ++I)
        {
            const auto& Gate=R.Gates[I];
            const FVector ToGate=Gate.Center-R.LocalEye;
            TestTrue(TEXT("Gate stays proportional to the expanded dial"),Gate.Radius>10.8*Range && Gate.Radius<14.2*Range && Gate.Center.Z>Gate.Radius*1.16);
            const double Yaw=FMath::Abs(FMath::RadiansToDegrees(FMath::Atan2(ToGate.Y,ToGate.X)));
            const double Elevation=FMath::RadiansToDegrees(FMath::Atan2(ToGate.Z,ToGate.Size2D()));
            TestTrue(TEXT("Gate label faces the viewer"),(Gate.Normal|ToGate.GetSafeNormal2D())>.999);
            TestTrue(TEXT("Expanded gate fits below ceiling"),Gate.Center.Z+1.16*Gate.Radius<R.Layout.Bounds.Z);
            if (I>=3)
            {
                TestTrue(TEXT("Utility occupies outer slot"),Yaw>60.99 && Yaw<63.01 && Elevation>=-14.01 && Elevation<=-10.99);
                TestTrue(TEXT("Outer labels stay legible at the original range"),ToGate.Size2D()<186.*Range);
                for(int32 J=0;J<3;++J)
                {
                    const auto& Song=R.Gates[J];
                    TestTrue(TEXT("Utility smaller than each song"),Gate.Radius<Song.Radius &&
                        Gate.Radius/ToGate.Size()<Song.Radius/(Song.Center-R.LocalEye).Size());
                }
            }
            else if (FMath::IsNearlyZero(Yaw))
            {
                ++CentreCount;
                TestTrue(TEXT("Centre song has its own vertical arc"),FMath::Abs(Elevation-Lifted)>27.99);
            }
            else TestTrue(TEXT("Inner songs above eye level"),Yaw>33.99 && Yaw<35.01 && Elevation>=7.99 && Elevation<=10.01);
            for(int32 J=0;J<I;++J)
                TestTrue(TEXT("All sizes distinct"),FMath::Abs(Gate.Radius-R.Gates[J].Radius)>.5*Range);
            TestEqual(TEXT("Centre targets only this gate"),R.Hit(Eye,ToGate),I);
            for(int32 J=I+1; J<=R.MainDial; ++J)
            {
                const FVector Other=(J==R.MainDial?R.Layout.Core:R.Gates[J].Center)-R.LocalEye;
                const double Radius=J==R.MainDial?R.Layout.Radius:R.Gates[J].Radius;
                const double Gap=FMath::Acos(ToGate.GetSafeNormal()|Other.GetSafeNormal());
                // Allow a full turn's 16% enlargement and still leave a visible gap.
                const double OtherScale=J==R.MainDial ? 1. : 1.16;
                TestTrue(TEXT("Expanded rims stay separated"),Gap>
                    FMath::Asin(1.16*Gate.Radius/ToGate.Size())+
                    FMath::Asin(OtherScale*Radius/Other.Size())+FMath::DegreesToRadians(8.));
            }
        }
        TestEqual(TEXT("One centre song"),CentreCount,1);
        TestEqual(TEXT("The core remains reachable"),R.Hit(Eye,R.Layout.Core-R.LocalEye),5);
    }
    R.Travel=0.;
    const double Full=R.Layout.Radius*R.Layout.Scale;
    TestTrue(TEXT("Compact starting radius"),FMath::IsNearlyEqual(R.VisualRadius(),.70*Full,.0001));
    const FVector Edge = R.Layout.Core-R.LocalEye+FVector(0.,Full*1.85,0.);
    for(auto& Gate:R.Gates) Gate.Growth=0.f;
    TestEqual(TEXT("Competition grab area before opening"),R.Hit(R.LocalEye,Edge),5);
    double Last=R.VisualRadius();
    for(int32 I=1; I<=120; ++I)
    {
        R.Travel=I;
        TestTrue(TEXT("Growth continues over the complete rotation"),R.VisualRadius()>Last);
        Last=R.VisualRadius();
    }
    TestTrue(TEXT("Returns to enlarged full size"),FMath::IsNearlyEqual(Last,Full,.0001));
    return true;
}
#endif
