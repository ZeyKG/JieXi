#include "../../JXPicoScene/Public/JXWallMesh.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXBoundaryEvidenceTest,"JieXi.XR.BoundaryEvidence",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXBoundaryEvidenceTest::RunTest(const FString&)
{
    using namespace JXWallMesh;
    const FWall Hint{FVector(2.,0.,1.2),FVector::RightVector,3.,2.4};
    const auto Patch=[](FBuilder& Fit,double Left,double Right)
    {
        const FVector A(2.04,Left,.1),B(2.04,Right,.1),C(2.04,Right,2.3),D(2.04,Left,2.3);
        Fit.Add(A,B,C);
        Fit.Add(C,D,A);
    };
    FBuilder Fit(true);
    TestTrue(TEXT("A boundary alone supplies no wall"),Fit.Resolve().IsEmpty());
    Patch(Fit,-.9,.9);
    const auto Walls=Fit.Resolve();
    if (!TestEqual(TEXT("Continuous independent measurements"),Walls.Num(),1)) return false;
    const FWall W=Walls[0];
    TestTrue(TEXT("The measurement supplies actual pose and width"),Corroborates(W,Hint) &&
        FMath::IsNearlyEqual(W.Center.X,2.04,.001) && FMath::IsNearlyEqual(W.Width,1.8,.001));
    FWall Other=W;
    Other.Center.X+=.08;
    TestTrue(TEXT("Two fresh observations must agree closely"),Corroborates(W,W,true) && !Corroborates(W,Other,true));
    Other.Center.X+=.3;
    TestFalse(TEXT("Furniture in front of a boundary"),Corroborates(W,Other));
    Other=W;
    Other.Along=FVector::ForwardVector;
    TestFalse(TEXT("Perpendicular boundary"),Corroborates(W,Other));
    Fit.Exclude(FBox(FVector(1.99,-.18,.1),FVector(2.05,.18,2.1)));
    TestTrue(TEXT("A labelled opening vetoes an overlapping scan"),Fit.Resolve().IsEmpty());
    FBuilder Gap(true);
    Patch(Gap,-.76,-.02);
    Patch(Gap,.02,.76);
    TestTrue(TEXT("A through gap cannot be repaired in strict mode"),Gap.Resolve().IsEmpty());
    return true;
}
#endif
