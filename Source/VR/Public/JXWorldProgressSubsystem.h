#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "JXPrototypeWorld.h"
#include "JXWorldProgressSubsystem.generated.h"

/** Session-only world state, retained when OpenLevel replaces the current map. */
UCLASS()
class VR_API UJXWorldProgressSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="JX|Progress") bool MarkRepaired(EJXPrototypeArea Area);
    UFUNCTION(BlueprintPure, Category="JX|Progress") bool IsRepaired(EJXPrototypeArea Area) const;
    /** Clear one failed world, leaving every other world's result intact. */
    UFUNCTION(BlueprintCallable, Category="JX|Progress") bool ClearRepair(EJXPrototypeArea Area);
    UFUNCTION(BlueprintCallable, Category="JX|Progress") void ResetProgress();
private:
    UPROPERTY() TSet<EJXPrototypeArea> RepairedAreas;
};
