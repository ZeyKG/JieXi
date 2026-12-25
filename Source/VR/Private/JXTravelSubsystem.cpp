#include "JXTravelSubsystem.h"
#include "JXSeamlessWorld.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "EngineUtils.h"

bool UJXTravelSubsystem::TravelTo(APlayerController* Controller, TSoftObjectPtr<UWorld> Destination, bool bPreservePlayerLocation)
{
    // The opt-in persistent-world lab owns map switching. Existing standalone
    // maps have no manager and retain their original OpenLevel behavior.
    if (IsValid(Controller) && Controller->GetWorld())
        if (TActorIterator<AJXSeamlessWorld> It{Controller->GetWorld()}; It)
            return It->RequestSwitch(Controller, Destination);
    // UE remaps soft references to UEDPIE_<n>_ names for worlds already loaded
    // in PIE. Existence checks and OpenLevel need the original package name.
    const FString Package = UWorld::RemovePIEPrefix(Destination.ToSoftObjectPath().GetLongPackageName());
    if (!IsValid(Controller) || Package.IsEmpty() || !FPackageName::DoesPackageExist(Package))
    {
        UE_LOG(LogTemp, Error, TEXT("JX travel failed: invalid controller or missing map '%s'"), *Package);
        if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 5.f, FColor::Red, FString::Printf(TEXT("Unable to load map: %s"), *Package));
        return false;
    }
    PendingRotation = Controller->GetControlRotation();
    bHasPendingRotation = true;
    bHasPendingLocation = bPreservePlayerLocation && IsValid(Controller->GetPawn());
    if (bHasPendingLocation) PendingLocation = Controller->GetPawn()->GetActorLocation();
    UGameplayStatics::OpenLevel(Controller, FName(*Package), true);
    return true;
}

bool UJXTravelSubsystem::ConsumeArrivalLocation(FVector& OutLocation)
{
    if (!bHasPendingLocation) return false;
    OutLocation = PendingLocation;
    bHasPendingLocation = false;
    return true;
}

bool UJXTravelSubsystem::ConsumeArrivalRotation(FRotator& OutRotation)
{
    if (!bHasPendingRotation) return false;
    OutRotation = PendingRotation;
    bHasPendingRotation = false;
    return true;
}
