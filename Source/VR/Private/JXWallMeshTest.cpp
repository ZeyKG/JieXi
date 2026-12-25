#include "../../JXPicoScene/Public/JXWallMesh.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "JXRoundFront.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXWallMeshTest,"JieXi.XR.WallMesh",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXWallMeshTest::RunTest(const FString&)
{
    using JXWallMesh::FBuilder;
    const FVector Up=FVector::UpVector;
    const FVector Normal(.8,.6,0.);
    const FVector Along=Up^Normal;
    const FVector Base=Normal*2.;
    const auto Quad=[](FBuilder& Builder,FVector A,FVector U,FVector V)
    {
        Builder.Add(A,A+U,A+U+V);
        Builder.Add(A,A+V,A+U+V); // Adjacent mesh chunk with reversed winding.
    };
    {
        FBuilder Builder;
        // Each scan fragment is too narrow and too short on its own.
        for (int32 X=0; X<4; ++X)
        for (int32 Z=0; Z<3; ++Z)
        {
            const FVector Offset=Normal*((X%2) ? .008 : -.008);
            Quad(Builder,Base+Along*(X*.5-1.)+Up*(Z*.8)+Offset,Along*.5,Up*.8);
        }
        const auto Walls=Builder.Resolve();
        TestEqual(TEXT("One continuous measured wall"),Walls.Num(),1);
        if (Walls.Num()!=1) return false;
        const auto& Wall=Walls[0];
        TestTrue(TEXT("Tracking metres, horizontal unit tangent and measured bounds"),
            Wall.Center.Equals(Base+Up*1.2,.001) && FMath::Abs(Wall.Along|Along)>.999 &&
            FMath::IsNearlyEqual(Wall.Width,2.,.001) && FMath::IsNearlyEqual(Wall.Height,2.4,.001));
        JXRoundFront::FHit Hit;
        Hit.Consider(Up*150.,Normal,Wall.Center*100.,Wall.Along,Wall.Width*100.,Wall.Height*100.,true);
        TestTrue(TEXT("Real front resolver accepts the measured wall"),
            Hit.Live && Hit.Forward.Equals(Normal,.001) && FMath::IsNearlyEqual(Hit.Depth,200.,.001));
    }
    {
        FBuilder Builder;
        Quad(Builder,Base,Along*.79,Up*2.4);
        Quad(Builder,Base*2.,Along*2.,Up*.99);
        Quad(Builder,Base*3.,Along*2.,(Up+Normal*.35)*2.);
        Quad(Builder,Base,Along*2.,Normal*2.);
        Builder.Add(Base,Base,Base);
        TestTrue(TEXT("Narrow, shallow, inclined, horizontal and degenerate patches rejected"),
            Builder.Resolve().IsEmpty());
    }
    {
        FBuilder Builder;
        for (int32 I=0; I<20; ++I)
        {
            Quad(Builder,Base-Along,Along*.55,Up*2.);
            Quad(Builder,Base+Along*.45,Along*.55,Up*2.);
        }
        TestTrue(TEXT("Repeated scan data cannot bridge an unobserved gap"),Builder.Resolve().IsEmpty());
    }
    {
        // Small internal holes and depth variation from independently tracked
        // tiles. No unbroken rectangle in this scan is tall and wide enough.
        FBuilder Builder;
        for (int32 X=0; X<10; ++X)
        for (int32 Z=0; Z<10; ++Z)
        {
            if (X%3==1 && Z%3==1) continue;
            const double Sign=(X+Z)%2 ? 1. : -1.;
            Quad(Builder,Base+Along*(.15*X-.75)+Up*(.15*Z)+Normal*(Sign*.014),
                Along*.15-Normal*(Sign*.005),Up*.15);
        }
        const auto Walls=Builder.Resolve();
        TestTrue(TEXT("Measured support around holes on both axes"),Walls.Num()==1 &&
            Builder.Stats.ValidFaces==182 && Builder.Stats.Groups==1 &&
            Builder.Stats.Candidates==1 && Builder.Stats.Recovered==1);
        if (Walls.Num()!=1) return false;
        const auto& W=Walls[0];
        TestTrue(TEXT("Repaired scan retains the measured extent, depth and direction"),
            W.Center.Equals(Base+Up*.75,.02) && FMath::Abs(W.Along|Along)>.999 &&
            FMath::IsNearlyEqual(W.Width,1.5,.015) && FMath::IsNearlyEqual(W.Height,1.5,.015));
        JXRoundFront::FHit Hit;
        Hit.Consider(Up*110.,Normal,W.Center*100.,W.Along,W.Width*100.,W.Height*100.,true);
        TestTrue(TEXT("Recovered scan supplies the real front"),Hit.Live &&
            Hit.Forward.Equals(Normal,.01) && FMath::Abs(Hit.Depth-200.)<2.);
    }
    {
        FBuilder Builder;
        // A slot that runs to the floor must stay open even if narrow.
        Quad(Builder,Base-Along*.775,Along*.7,Up*2.);
        Quad(Builder,Base+Along*.075,Along*.7,Up*2.);
        Quad(Builder,Base-Along*.075+Up*2.,Along*.15,Up*.3);
        TestTrue(TEXT("No fill through an open slot"),Builder.Resolve().IsEmpty());
    }
    {
        FBuilder Builder;
        // Repeated strips can have high triangle area but low union coverage.
        for (int32 X=0; X<15; ++X)
            Quad(Builder,Base+Along*(X*.1),Along*.05,Up*1.5);
        TestTrue(TEXT("Sparse stripes cannot become a solid wall"),Builder.Resolve().IsEmpty());
        TestEqual(TEXT("No recovered sparse strips"),Builder.Stats.Recovered,0);
    }
    {
        FBuilder Builder;
        Quad(Builder,Base-Along*2.,Along*1.5,Up*2.5);
        Quad(Builder,Base+Along*.5,Along*1.5,Up*2.5);
        Quad(Builder,Base-Along*.5+Up*2.,Along,Up*.5);
        Quad(Builder,Along*2.-Normal,Normal*2.,Up*2.5);
        const auto Walls=Builder.Resolve();
        TestEqual(TEXT("Two sides of a doorway and a perpendicular wall"),Walls.Num(),3);
        for (const auto& Wall : Walls)
        {
            if (FMath::Abs(Wall.Along|Along)<.99) continue;
            TestTrue(TEXT("No projection across the doorway"),
                FMath::Abs((Wall.Center-Base)|Along)-Wall.Width*.5>.44);
        }
    }
    {
        FBuilder Unlabelled(true);
        Quad(Unlabelled,Base-Along,Along*2.,Up*2.25);
        Quad(Unlabelled,Base*2.,Along*3.,Up*1.2);
        Quad(Unlabelled,Base*3.,Along*.86,Up*2.2);
        Quad(Unlabelled,Base*4.,Along*3.,Normal*2.);
        const auto Surfaces=Unlabelled.Resolve();
        TestEqual(TEXT("Only one unlabelled structural surface among desk, door and wall"),
            Surfaces.FilterByPredicate(JXWallMesh::IsStructuralPatch).Num(),1);
        FBuilder Door(true);
        Quad(Door,Base-Along*1.55,Along*1.1,Up*2.4);
        Quad(Door,Base+Along*.45,Along*1.1,Up*2.4);
        TestTrue(TEXT("A gap between narrow measured sides cannot supply a front wall"),
            Door.Resolve().FilterByPredicate(JXWallMesh::IsStructuralPatch).IsEmpty());
    }
    return true;
}
#endif
