#pragma once

#include "Engine/DataAsset.h"
#include "JXPulseAttackLibrary.generated.h"

class UAnimSequenceBase;
class UNiagaraSystem;

/** Editable catalog for the Samurai and its sword effects in Pulse Grove. */
UCLASS(BlueprintType)
class UJXPulseAttackLibrary : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Samurai")
    TObjectPtr<UAnimSequenceBase> PatrolAnimation;

    /** The first detached Niagara strike on each clip sets its game release frame. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Samurai")
    TArray<TObjectPtr<UAnimSequenceBase>> AttackAnimations;

    /** Local-space layers with movement supplied by the rhythm projectile. Put the blade first. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Sword")
    TArray<TObjectPtr<UNiagaraSystem>> FlightEffects;
};
