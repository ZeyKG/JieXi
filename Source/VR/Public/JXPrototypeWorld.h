#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXPrototypeWorld.generated.h"

class UStaticMesh;
class UMaterialInterface;
class ABWBallEmitter;
class UWorld;

UENUM(BlueprintType)
enum class EJXPrototypeArea : uint8
{
    LegacyAll UMETA(DisplayName="Legacy all-in-one"),
    Hub UMETA(DisplayName="Hub"),
    City UMETA(DisplayName="Inverted City"),
    Grove UMETA(DisplayName="Pulse Grove"),
    Astral UMETA(DisplayName="Astral Corridor")
};

/** Self-contained desktop blockout. Assets may be replaced on the placed actor. */
UCLASS(Blueprintable)
class VR_API AJXPrototypeWorld : public AActor
{
    GENERATED_BODY()
public:
    AJXPrototypeWorld();
    virtual void BeginPlay() override;
    /** Legacy keeps existing all-in-one assets working; new maps select one area. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|World") EJXPrototypeArea WorldArea = EJXPrototypeArea::LegacyAll;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Travel") TSoftObjectPtr<UWorld> HubMap;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Travel") TSoftObjectPtr<UWorld> CityMap;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Travel") TSoftObjectPtr<UWorld> GroveMap;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Travel") TSoftObjectPtr<UWorld> AstralMap;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Meshes") TObjectPtr<UStaticMesh> CubeMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Meshes") TObjectPtr<UStaticMesh> CylinderMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Meshes") TObjectPtr<UStaticMesh> SphereMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Materials") TObjectPtr<UMaterialInterface> HubMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Materials") TObjectPtr<UMaterialInterface> CityMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Materials") TObjectPtr<UMaterialInterface> GroveMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Materials") TObjectPtr<UMaterialInterface> AstralMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Materials") TObjectPtr<UMaterialInterface> CityAccent;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Materials") TObjectPtr<UMaterialInterface> GroveAccent;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Materials") TObjectPtr<UMaterialInterface> AstralAccent;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Gameplay") TSubclassOf<ABWBallEmitter> EmitterClass;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Gameplay", meta=(ClampMin="0.1")) float CityFireInterval = 3.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Gameplay", meta=(ClampMin="0.1")) float GroveFireInterval = 3.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Gameplay", meta=(ClampMin="0.1")) float AstralFireInterval = 3.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Gameplay", meta=(ClampMin="0")) float CityBallSpeed = 550.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Gameplay", meta=(ClampMin="0")) float GroveBallSpeed = 550.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Gameplay", meta=(ClampMin="0")) float AstralBallSpeed = 550.f;
private:
    void Block(UStaticMesh* Mesh, UMaterialInterface* Material, const FVector& Location, const FVector& Scale, const FRotator& Rotation = FRotator::ZeroRotator, bool bCollision = true);
    void MakePortal(const FVector& Location, const FVector& Destination, const FLinearColor& Color, const TCHAR* Text, UMaterialInterface* Material, TSoftObjectPtr<UWorld> Map = nullptr);
};
