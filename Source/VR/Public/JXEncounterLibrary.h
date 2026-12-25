#pragma once
#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "JXEncounterLibrary.generated.h"

/** Single-player encounter reset shared by desktop and future XR pawns. */
UCLASS()
class VR_API UJXEncounterLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    /** Reset visible gameplay levels only. Never travel, recreate or move the player. */
    UFUNCTION(BlueprintCallable,Category="JX|Encounter",meta=(WorldContext="WorldContextObject"))
    static void ResetCurrentEncounter(const UObject* WorldContextObject);
};
