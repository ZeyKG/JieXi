#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "JXTravelSubsystem.generated.h"

class APlayerController;
class UWorld;

/** Keeps only travel state across map loads; gameplay progress can be added here later. */
UCLASS()
class VR_API UJXTravelSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    /** Starts map travel when the destination exists. Returns false and reports failures. */
    bool TravelTo(APlayerController* Controller, TSoftObjectPtr<UWorld> Destination, bool bPreservePlayerLocation = false);
    bool ConsumeArrivalRotation(FRotator& OutRotation);
    bool ConsumeArrivalLocation(FVector& OutLocation);
private:
    FRotator PendingRotation = FRotator::ZeroRotator;
    bool bHasPendingRotation = false;
    FVector PendingLocation = FVector::ZeroVector;
    bool bHasPendingLocation = false;
};
