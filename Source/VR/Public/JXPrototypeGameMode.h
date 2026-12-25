#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "JXPrototypeGameMode.generated.h"

class AJXRhythmStage;

UCLASS()
class VR_API AJXPrototypeHUD : public AHUD
{
    GENERATED_BODY()
public:
    virtual void DrawHUD() override;
};

UCLASS()
class VR_API AJXPrototypeGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    AJXPrototypeGameMode();
    virtual void BeginPlay() override;
    virtual void RestartPlayer(AController* NewPlayer) override;
    virtual UClass* GetDefaultPawnClassForController_Implementation(AController* InController) override;
    AJXRhythmStage* GetRhythmStage() const { return RhythmStage; }

private:
    UPROPERTY(Transient) TObjectPtr<AJXRhythmStage> RhythmStage;
};
