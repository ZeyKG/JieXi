#include "JXHealthComponent.h"
#include "Engine/World.h"

UJXHealthComponent::UJXHealthComponent() { PrimaryComponentTick.bCanEverTick = false; }
void UJXHealthComponent::BeginPlay()
{
    Super::BeginPlay();
    MaxHealth = FMath::Max(1.f, MaxHealth);
    CurrentHealth = MaxHealth;
}
float UJXHealthComponent::ReceiveDamage(float Amount)
{
    if (!FMath::IsFinite(Amount) || Amount <= 0.f || CurrentHealth <= 0.f || bInvulnerable ||
        (GetWorld() && GetWorld()->GetTimeSeconds() < ProtectedUntil)) return 0.f;
    const float Applied = FMath::Min(CurrentHealth, Amount);
    CurrentHealth -= Applied;
    ProtectFor(HitProtectionSeconds);
    OnHealthChanged.Broadcast(CurrentHealth, MaxHealth);
    if (CurrentHealth <= 0.f) OnDepleted.Broadcast();
    return Applied;
}
void UJXHealthComponent::Restore()
{
    CurrentHealth = FMath::Max(1.f, MaxHealth);
    OnHealthChanged.Broadcast(CurrentHealth, MaxHealth);
}
void UJXHealthComponent::ProtectFor(float Seconds)
{
    if (GetWorld()) ProtectedUntil = GetWorld()->GetTimeSeconds() + FMath::Max(0.f, Seconds);
}
