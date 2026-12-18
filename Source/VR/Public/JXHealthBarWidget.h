#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "JXHealthBarWidget.generated.h"
class UProgressBar;
class UTextBlock;

/** Native fallback layout; a Widget Blueprint can replace the tree using these names. */
UCLASS(Blueprintable)
class VR_API UJXHealthBarWidget : public UUserWidget
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="JX|UI") void PresentHealth(float Current, float Maximum, FText Label, FLinearColor Color, FText Hint);
    UFUNCTION(BlueprintImplementableEvent, Category="JX|UI") void OnHealthPresented(float Current, float Maximum);
protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    UPROPERTY(BlueprintReadOnly, meta=(BindWidgetOptional)) TObjectPtr<UProgressBar> HealthProgress;
    UPROPERTY(BlueprintReadOnly, meta=(BindWidgetOptional)) TObjectPtr<UTextBlock> TitleText;
    UPROPERTY(BlueprintReadOnly, meta=(BindWidgetOptional)) TObjectPtr<UTextBlock> HintText;
private:
    float CachedCurrent = 1.f, CachedMaximum = 1.f;
    FText CachedLabel, CachedHint;
    FLinearColor CachedColor = FLinearColor::White;
    bool bPresentationReady = false;
    void ApplyPresentation();
};
