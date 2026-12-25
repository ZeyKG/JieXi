#include "JXYellowSplinePipe.h"
#include "Components/SplineComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"

AJXYellowSplinePipe::AJXYellowSplinePipe()
{
    PrimaryActorTick.bCanEverTick = false;
    PipeSpline = CreateDefaultSubobject<USplineComponent>(TEXT("PipeSpline"));
    SetRootComponent(PipeSpline);
    PipeSpline->SetMobility(EComponentMobility::Movable);
    PipeSpline->bInputSplinePointsToConstructionScript = true;
    PipeSpline->ReparamStepsPerSegment = 32;
    PipeSpline->SetSplinePoints({FVector(0,0,0), FVector(400,0,0), FVector(800,250,150), FVector(1200,250,150)}, ESplineCoordinateSpace::Local);
    Collars = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Collars"));
    Collars->SetupAttachment(PipeSpline);
    EndRims = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("EndRims"));
    EndRims->SetupAttachment(PipeSpline);
    for (auto* C : {Collars.Get(), EndRims.Get()})
    {
        C->SetMobility(EComponentMobility::Movable);
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->SetGenerateOverlapEvents(false);
        C->SetCanEverAffectNavigation(false);
    }
#if WITH_EDITOR
    bRunConstructionScriptOnDrag = true;
#endif
}

void AJXYellowSplinePipe::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    RebuildPipe();
}

void AJXYellowSplinePipe::SetPipePoints(const TArray<FVector>& Points, bool bClosedLoop)
{
    if (Points.Num() < 2) return;
    PipeSpline->SetSplinePoints(Points, ESplineCoordinateSpace::Local, false);
    PipeSpline->SetClosedLoop(bClosedLoop, false);
    PipeSpline->bSplineHasBeenEdited = true;
    PipeSpline->UpdateSpline();
    RebuildPipe();
}

void AJXYellowSplinePipe::SetPipeLength(float NewLength)
{
    const float Old = PipeSpline->GetSplineLength();
    if (Old < KINDA_SMALL_NUMBER || NewLength <= 0) return;
    const float Factor = NewLength / Old;
    const FVector Origin = PipeSpline->GetLocationAtSplinePoint(0, ESplineCoordinateSpace::Local);
    for (int32 I=0; I<PipeSpline->GetNumberOfSplinePoints(); ++I)
    {
        const FVector P = PipeSpline->GetLocationAtSplinePoint(I, ESplineCoordinateSpace::Local);
        const FVector A = PipeSpline->GetArriveTangentAtSplinePoint(I, ESplineCoordinateSpace::Local);
        const FVector L = PipeSpline->GetLeaveTangentAtSplinePoint(I, ESplineCoordinateSpace::Local);
        const auto Type = PipeSpline->GetSplinePointType(I);
        PipeSpline->SetLocationAtSplinePoint(I, Origin + (P-Origin)*Factor, ESplineCoordinateSpace::Local, false);
        if (Type == ESplinePointType::CurveCustomTangent)
            PipeSpline->SetTangentsAtSplinePoint(I,A*Factor,L*Factor,ESplineCoordinateSpace::Local,false);
    }
    PipeSpline->bSplineHasBeenEdited = true;
    PipeSpline->UpdateSpline();
    RebuildPipe();
}

void AJXYellowSplinePipe::RebuildPipe()
{
    // The construction system also removes UCS components; IsValid handles both paths.
    for (auto& C : GeneratedSegments) if (IsValid(C)) C->DestroyComponent();
    GeneratedSegments.Reset();
    Collars->ClearInstances(); EndRims->ClearInstances();
    ActualSegmentCount = 0; TotalLength = PipeSpline->GetSplineLength();
    BuildStatus = TEXT("Ready");
    if (!PipeMesh || TotalLength < .1f) { BuildStatus = TEXT("Assign Pipe Mesh and at least two distinct spline points."); return; }
    const int32 Spans = PipeSpline->IsClosedLoop() ? PipeSpline->GetNumberOfSplinePoints() : PipeSpline->GetNumberOfSplinePoints()-1;
    if (Spans < 1 || Spans > 512) { BuildStatus = TEXT("Supported spline span count: 1 to 512."); return; }
    TArray<float> Lengths; TArray<int32> Counts; int32 Requested=0;
    for (int32 I=0; I<Spans; ++I)
    {
        const float End = I+1 == Spans ? TotalLength : PipeSpline->GetDistanceAlongSplineAtSplinePoint(I+1);
        Lengths.Add(FMath::Max(0.f,End-PipeSpline->GetDistanceAlongSplineAtSplinePoint(I)));
        const int32 N = bAutoSegmentCount ? FMath::Clamp(FMath::CeilToInt(Lengths.Last()/FMath::Max(20.f,TargetSegmentLength)),1,512) : 1;
        Counts.Add(N); Requested += N;
    }
    const int32 Desired = bAutoSegmentCount ? FMath::Min(Requested,512) : FMath::Clamp(SegmentCount,Spans,512);
    if (!bAutoSegmentCount || Requested>512)
    {
        Counts.Init(1,Spans);
        for (int32 N=Spans; N<Desired; ++N)
        {
            int32 Best=0;
            for (int32 I=1;I<Spans;++I) if (Lengths[I]/Counts[I]>Lengths[Best]/Counts[Best]) Best=I;
            Counts[Best]++;
        }
    }
    if (Requested>512) BuildStatus = TEXT("Segment count limited to 512 for editor performance.");
    if (!bAutoSegmentCount && SegmentCount<Spans) BuildStatus = TEXT("Raised segment count to preserve every spline span.");
    const float Scale = FMath::Max(1.f,Diameter)/100.f;
    for (int32 Span=0; Span<Spans; ++Span)
    for (int32 Part=0; Part<Counts[Span]; ++Part)
    {
        const float K0 = Span + float(Part)/Counts[Span], K1 = Span + float(Part+1)/Counts[Span];
        const FVector P0 = PipeSpline->GetLocationAtSplineInputKey(K0,ESplineCoordinateSpace::Local);
        const FVector P1 = PipeSpline->GetLocationAtSplineInputKey(K1,ESplineCoordinateSpace::Local);
        if (P0.Equals(P1,.001f) && Lengths[Span]<.01f) continue;
        FVector T0 = PipeSpline->GetTangentAtSplineInputKey(K0,ESplineCoordinateSpace::Local)*(K1-K0);
        FVector T1 = PipeSpline->GetTangentAtSplineInputKey(K1,ESplineCoordinateSpace::Local)*(K1-K0);
        // Respect custom arrive/leave tangents at knots, including the closing seam.
        if (Part==0) T0=PipeSpline->GetLeaveTangentAtSplinePoint(Span,ESplineCoordinateSpace::Local)*(K1-K0);
        if (Part+1==Counts[Span]) T1=PipeSpline->GetArriveTangentAtSplinePoint((Span+1)%PipeSpline->GetNumberOfSplinePoints(),ESplineCoordinateSpace::Local)*(K1-K0);
        if (PipeSpline->GetSplinePointType(Span)==ESplinePointType::Linear) T0=T1=P1-P0;
        auto* C=NewObject<USplineMeshComponent>(this,NAME_None,RF_Transactional);
        C->CreationMethod=EComponentCreationMethod::UserConstructionScript;
        C->SetupAttachment(PipeSpline); C->SetMobility(EComponentMobility::Movable);
        C->SetStaticMesh(PipeMesh); C->SetForwardAxis(ESplineMeshAxis::X,false);
        FVector Up = FVector::UpVector;
        const FVector D0=T0.GetSafeNormal(), D1=T1.GetSafeNormal();
        if (FMath::Abs(FVector::DotProduct(Up,D0))>.92f || FMath::Abs(FVector::DotProduct(Up,D1))>.92f) Up=FVector::RightVector;
        C->SetSplineUpDir(Up,false);
        C->SetStartAndEnd(P0,T0,P1,T1,false);
        const FVector S0=PipeSpline->GetScaleAtSplineInputKey(K0), S1=PipeSpline->GetScaleAtSplineInputKey(K1);
        C->SetStartScale(FVector2D(FMath::Max(.01, S0.Y)*Scale,FMath::Max(.01,S0.Z)*Scale),false);
        C->SetEndScale(FVector2D(FMath::Max(.01,S1.Y)*Scale,FMath::Max(.01,S1.Z)*Scale),false);
        if (PipeMaterial) C->SetMaterial(0,PipeMaterial);
        if (InnerMaterial) C->SetMaterial(1,InnerMaterial);
        C->SetCollisionProfileName(bEnableCollision ? TEXT("BlockAll") : TEXT("NoCollision"));
        C->SetGenerateOverlapEvents(false); C->SetCanEverAffectNavigation(false);
        C->SetCastShadow(bPipeCastShadow); C->RegisterComponent(); C->UpdateMesh();
        GeneratedSegments.Add(C);
    }
    ActualSegmentCount=GeneratedSegments.Num();
    auto AddRing=[&](UInstancedStaticMeshComponent* C, float D)
    {
        FTransform T=PipeSpline->GetTransformAtDistanceAlongSpline(D,ESplineCoordinateSpace::Local,true);
        FVector S=T.GetScale3D();T.SetScale3D(FVector(Scale,FMath::Max(.01,S.Y)*Scale,FMath::Max(.01,S.Z)*Scale));
        C->AddInstance(T);
    };
    Collars->SetStaticMesh(CollarMesh); EndRims->SetStaticMesh(EndRimMesh);
    if (PipeMaterial) {Collars->SetMaterial(0,PipeMaterial); EndRims->SetMaterial(0,PipeMaterial);}
    Collars->SetCastShadow(bPipeCastShadow); EndRims->SetCastShadow(bPipeCastShadow);
    if (bShowCollars && CollarMesh)
    {
        const float Spacing=FMath::Max(25.f,CollarSpacing);
        const float Offset=FMath::Max(0.f,CollarOffset);
        for (int32 N=0;N<1024;++N) {const float D=Offset+N*Spacing;if(D>=TotalLength)break;AddRing(Collars,D);}
    }
    if (bShowEndRims && EndRimMesh && !PipeSpline->IsClosedLoop()) {AddRing(EndRims,0);AddRing(EndRims,TotalLength);}
}
