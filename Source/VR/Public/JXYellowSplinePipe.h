#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXYellowSplinePipe.generated.h"

class USplineComponent;
class USplineMeshComponent;
class UInstancedStaticMeshComponent;
class UStaticMesh;
class UMaterialInterface;

/** Editable environment pipe. Construction-only geometry: no Tick or replication. */
UCLASS(Blueprintable, BlueprintType)
class VR_API AJXYellowSplinePipe : public AActor
{
    GENERATED_BODY()
public:
    AJXYellowSplinePipe();
    virtual void OnConstruction(const FTransform& Transform) override;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pipe") TObjectPtr<USplineComponent> PipeSpline;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pipe") TObjectPtr<UInstancedStaticMeshComponent> Collars;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pipe") TObjectPtr<UInstancedStaticMeshComponent> EndRims;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Shape", meta=(ClampMin="1", UIMin="5", UIMax="600", Units="cm", ToolTip="Outer diameter. The supplied mesh has a 100 cm diameter.")) float Diameter = 100.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Segments", meta=(ToolTip="Automatically subdivide each spline span using Target Segment Length.")) bool bAutoSegmentCount = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Segments", meta=(ClampMin="20", UIMin="50", UIMax="600", Units="cm", EditCondition="bAutoSegmentCount")) float TargetSegmentLength = 200.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Segments", meta=(ClampMin="1", ClampMax="512", EditCondition="!bAutoSegmentCount", ToolTip="Total mesh segments, with at least one per spline span. See Actual Segment Count.")) int32 SegmentCount = 16;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Appearance") bool bShowCollars = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Appearance", meta=(ClampMin="25", Units="cm", EditCondition="bShowCollars")) float CollarSpacing = 300.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Appearance", meta=(ClampMin="0", Units="cm", EditCondition="bShowCollars")) float CollarOffset = 150.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Appearance") bool bShowEndRims = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Collision", meta=(ToolTip="Disabled by default for decorative VR pipes. Enable for query + physics collision.")) bool bEnableCollision = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Appearance") bool bPipeCastShadow = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Assets") TObjectPtr<UStaticMesh> PipeMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Assets") TObjectPtr<UStaticMesh> CollarMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Assets") TObjectPtr<UStaticMesh> EndRimMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Assets") TObjectPtr<UMaterialInterface> PipeMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipe|Assets") TObjectPtr<UMaterialInterface> InnerMaterial;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pipe|Statistics") int32 ActualSegmentCount = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pipe|Statistics", meta=(Units="cm")) float TotalLength = 0.f;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pipe|Statistics") FString BuildStatus;
    UFUNCTION(BlueprintCallable, CallInEditor, Category="Pipe") void RebuildPipe();
    UFUNCTION(BlueprintCallable, Category="Pipe", meta=(ToolTip="Replace the editable path with local-space points and rebuild.")) void SetPipePoints(const TArray<FVector>& LocalPoints, bool bClosedLoop = false);
    UFUNCTION(BlueprintCallable, Category="Pipe", meta=(ToolTip="Uniformly scale the path around its first point to a new length, preserving its shape.")) void SetPipeLength(float NewLength);
private:
    UPROPERTY() TArray<TObjectPtr<USplineMeshComponent>> GeneratedSegments;
};
