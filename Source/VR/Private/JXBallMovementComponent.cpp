#include "JXBallMovementComponent.h"
#include "BWEnergyBall.h"

bool UJXBallMovementComponent::CheckStillInWorld()
{
    const ABWEnergyBall* Ball = Cast<ABWEnergyBall>(GetOwner());
    if (Ball && Ball->State == EBWBallState::Thrown && Ball->bUnlimitedThrowRange)
        return !Ball->IsActorBeingDestroyed();
    return Super::CheckStillInWorld();
}
