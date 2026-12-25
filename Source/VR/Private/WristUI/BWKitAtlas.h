#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BWKitAtlas.generated.h"

class UTexture2D;
class UWidgetComponent;
namespace BWKit { void InstallPass(UWidgetComponent* Panel); }

// Per-world residency, shared by the canvas and both eyes of every widget.
// The contact surfaces never reference an editor file or an external renderer.
UCLASS()
class UBWKitAtlas final : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual void Deinitialize() override;
    UTexture2D* Resolve(int32 Index);
    void RegisterPlane(UWidgetComponent* Panel);
private:
    UPROPERTY(Transient) TArray<TObjectPtr<UTexture2D>> ActiveSheets;
    TArray<double> LastUse;
    FTimerHandle Collect;
    void Retire();
    void ReleasePlanes();
    TSharedPtr<class FBWKitView,ESPMode::ThreadSafe> KitView;
};
