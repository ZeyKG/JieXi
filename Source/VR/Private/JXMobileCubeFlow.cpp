#include "JXMobileCubeFlow.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineComponent.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "Materials/MaterialInterface.h"

// Only tagged, static, single-material wyr beams are eligible. Build once after
// level alignment so nonuniform authoring transforms stay in world space.
void UJXMobileCubeFlow::BatchBeams(ULevel& Level)
{
    TMap<FIntVector,TArray<UStaticMeshComponent*>> Groups;
    UStaticMesh* Shape=nullptr;
    UMaterialInterface* Surface=nullptr;
    for(AActor* Actor:Level.Actors)
    {
        auto* Prop=Cast<AStaticMeshActor>(Actor);
        if(!IsValid(Prop) || !Prop->ActorHasTag(TEXT("JX_WyrFarBeam")) || Prop->IsHidden()) continue;
        auto* Mesh=Prop->GetStaticMeshComponent();
        if(!Mesh || !Mesh->IsVisible() || !Mesh->GetStaticMesh() || Mesh->GetNumMaterials()!=1 ||
            Mesh->Mobility!=EComponentMobility::Static || !Mesh->GetMaterial(0)) continue;
        if(!Shape) { Shape=Mesh->GetStaticMesh(); Surface=Mesh->GetMaterial(0); }
        if(Shape!=Mesh->GetStaticMesh() || Surface!=Mesh->GetMaterial(0)) continue;
        const FVector Cell=Mesh->GetComponentLocation()/48000.;
        Groups.FindOrAdd(FIntVector(FMath::RoundToInt(Cell.X),FMath::RoundToInt(Cell.Y),
            FMath::RoundToInt(Cell.Z))).Add(Mesh);
    }
    int32 Instances=0,Batches=0;
    for(auto& Group:Groups)
    {
        auto& Parts=Group.Value;
        if(Parts.Num()<2) continue;
        auto* First=Parts[0];
        auto* Owner=First->GetOwner();
        auto* Batch=NewObject<UInstancedStaticMeshComponent>(Owner,NAME_None,RF_Transient);
        Batch->SetupAttachment(Owner->GetRootComponent());
        Batch->SetAbsolute(true,true,true);
        Batch->SetRelativeTransform(FTransform(FQuat::Identity,First->GetComponentLocation()));
        Batch->SetMobility(EComponentMobility::Static);
        Batch->SetStaticMesh(Shape);
        Batch->SetMaterial(0,Surface);
        Batch->SetCastShadow(First->CastShadow);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetGenerateOverlapEvents(false);
        Batch->SetCanEverAffectNavigation(false);
        TArray<FTransform> Poses;
        Poses.Reserve(Parts.Num());
        for(auto* Part:Parts)
        {
            FTransform Pose=Part->GetComponentTransform();
            Pose.AddToTranslation(-First->GetComponentLocation());
            Poses.Add(Pose);
        }
        Batch->AddInstances(Poses,false,false,false);
        Owner->AddInstanceComponent(Batch);
        Batch->RegisterComponent();
        if(!Batch->IsRegistered() || Batch->GetInstanceCount()!=Parts.Num())
        {
            Batch->DestroyComponent();
            continue;
        }
        for(auto* Part:Parts) Part->SetVisibility(false,false);
        Instances+=Parts.Num();
        ++Batches;
    }
    UE_LOG(LogTemp,Display,TEXT("JX_WYR_BEAMS instances=%d batches=%d"),Instances,Batches);
}

UJXMobileCubeFlow::UJXMobileCubeFlow()
{
    PrimaryComponentTick.bCanEverTick=false;
    PrimaryComponentTick.TickGroup=TG_PrePhysics;
}

bool UJXMobileCubeFlow::Bind()
{
    auto* Actor=GetOwner();
    Path=Actor->FindComponentByClass<USplineComponent>();
    Cubes=Actor->FindComponentByClass<UInstancedStaticMeshComponent>();
    if (!Path.IsValid() || !Cubes.IsValid()) return false;
    const auto Read=[Actor](FName Key,auto& Value)
    {
        const auto* P=FindFProperty<FNumericProperty>(Actor->GetClass(),Key);
        if (!P) return false;
        const auto* Data=P->ContainerPtrToValuePtr<void>(Actor);
        if (P->IsInteger()) Value=P->GetSignedIntPropertyValue(Data);
        else if (P->IsFloatingPoint()) Value=P->GetFloatingPointPropertyValue(Data);
        else return false;
        return true;
    };
    if (!Read(TEXT("CubeCount"),Count) || Count<1 || Count!=Cubes->GetInstanceCount() ||
        !Read(TEXT("Rows"),Rows) || !Read(TEXT("FlowSpeed"),Speed) || !Read(TEXT("SpinSpeed"),Spin) ||
        !Read(TEXT("DriftAmount"),Drift) || !Read(TEXT("CubeSize"),Size) ||
        !Read(TEXT("DepthSpread"),Spread) || !Read(TEXT("LaneSpacing"),Spacing)) return false;
    Rows=FMath::Clamp(Rows,1,16);
    Poses.SetNumUninitialized(Count);
    Constants.SetNumUninitialized(Count);
    for (int32 I=0;I<Count;++I)
        Constants[I]=FVector(FMath::Sin(I*7.13)*Spread,(I%Rows-(Rows-1)*.5)*Spacing,
            Size*(1.+FMath::Sin(I*12.9898)*.3)*.01);
    return true;
}

void UJXMobileCubeFlow::BeginPlay()
{
    Super::BeginPlay();
    if (!Bind())
    {
        SetComponentTickEnabled(false);
        UE_LOG(LogTemp,Display,TEXT("JX_FLOW unmatched layout, keeping authored tick"));
        return;
    }
    // The spline is distant scenery. Commit one populated pose before disabling
    // the Blueprint drive. A failed write leaves the original animation intact.
    Evaluate(0.);
    if (!Cubes->BatchUpdateInstancesTransforms(0,Poses,false,true,true)) return;
    GetOwner()->SetActorTickEnabled(false);
    UE_LOG(LogTemp,Display,TEXT("JX_FLOW frozen count=%d rows=%d spacing=%.2f"),Count,Rows,Spacing);
    Poses.Empty();
    Constants.Empty();
}

void UJXMobileCubeFlow::Evaluate(double Time)
{
    // Same local distance, right/up drift, roll/pitch/yaw and end taper as
    // CalculateCubeTransform. One spline transform supplies all three axes.
    const double Length=FMath::Max(1.,double(Path->GetSplineLength()));
    const double Travel=Time*Speed/Length, Turn=Time*Spin;
    for (int32 I=0;I<Count;++I)
    {
        const double Phase=FMath::Fractional(double(I)/Count+Travel);
        const FTransform Basis=Path->GetTransformAtDistanceAlongSpline(float(Phase*Length),ESplineCoordinateSpace::Local,false);
        const FVector& K=Constants[I];
        const FVector Point=Basis.TransformPositionNoScale(FVector(0.,
            K.X+FMath::Sin(I*2.82+Time*.27)*Drift,K.Y+FMath::Sin(I*3.73+Time*.35)*Drift));
        const double Scale=K.Z*FMath::Clamp(FMath::Min(Phase,1.-Phase)*22.,.001,1.);
        Poses[I]=FTransform(FRotator(float(I*73.+Turn*.7),float(I*103.+Turn*.43),float(I*37.+Turn)),Point,FVector(Scale));
    }
}

