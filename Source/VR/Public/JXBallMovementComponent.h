#pragma once
#include "CoreMinimal.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "JXBallMovementComponent.generated.h"

UCLASS()
class VR_API UJXBallMovementComponent : public UProjectileMovementComponent
{
    GENERATED_BODY()
protected:
    virtual bool CheckStillInWorld() override;
};
