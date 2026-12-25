#pragma once
#include "CoreMinimal.h"
#include "Components/WidgetComponent.h"
#include "JXHealthBarComponent.generated.h"

UCLASS(ClassGroup=(JX), meta=(BlueprintSpawnableComponent))
class VR_API UJXHealthBarComponent : public UWidgetComponent
{
    GENERATED_BODY()
public:
    UJXHealthBarComponent();
    virtual void BeginPlay() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|UI") FText DisplayLabel;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|UI") FLinearColor BarColor = FLinearColor(.15f,.8f,1.f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|UI") bool bFaceLocalCamera = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|UI") bool bKeepReadableSize = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|UI", meta=(ClampMin="50")) float ReferenceDistance = 400.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|UI", meta=(ClampMin="1")) float MaximumScaleMultiplier = 6.f;
    UFUNCTION(BlueprintCallable, Category="JX|UI") void UpdateHealth(float Current, float Maximum);
    UFUNCTION(BlueprintCallable, Category="JX|UI") void SetHint(FText NewHint);
private:
    float CachedHealth = 1.f, CachedMax = 1.f;
    FText Hint;
    FVector AuthoredScale = FVector::OneVector;
    void Refresh();
};
