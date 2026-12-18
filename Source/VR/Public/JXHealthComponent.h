#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "JXHealthComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FJXHealthChanged, float, Current, float, Maximum);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FJXHealthDepleted);

/** Single-player damage resource. Its owner decides how to recover. */
UCLASS(ClassGroup=(JX), meta=(BlueprintSpawnableComponent))
class VR_API UJXHealthComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UJXHealthComponent();
    virtual void BeginPlay() override;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Health", meta=(ClampMin="1")) float MaxHealth = 3.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Health", meta=(ClampMin="0")) float HitProtectionSeconds = .8f;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="JX|Health") float CurrentHealth = 3.f;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="JX|Health") bool bInvulnerable = false;
    UPROPERTY(BlueprintAssignable) FJXHealthChanged OnHealthChanged;
    UPROPERTY(BlueprintAssignable) FJXHealthDepleted OnDepleted;
    UFUNCTION(BlueprintCallable, Category="JX|Health") float ReceiveDamage(float Amount);
    UFUNCTION(BlueprintCallable, Category="JX|Health") void Restore();
    UFUNCTION(BlueprintCallable, Category="JX|Health") void ProtectFor(float Seconds);
private:
    double ProtectedUntil = 0.;
};
