#include "BWEnergyBall.h"
#include "BWBallEmitter.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "TimerManager.h"

// Opt-in standalone regression: travel farther than the previous 15-second limit.
void JXStartLongThrowSmoke(UWorld* World)
{
    FTimerHandle Start;
    World->GetTimerManager().SetTimer(Start, [World]()
    {
        const FVector Origin(100000.f, 100000.f, 1000.f);
        const FTransform TargetTransform(FRotator::ZeroRotator, Origin + FVector(26000.f, 0.f, 0.f));
        ABWBallEmitter* Enemy = World->SpawnActorDeferred<ABWBallEmitter>(ABWBallEmitter::StaticClass(), TargetTransform);
        if (!Enemy) { UE_LOG(LogTemp, Error, TEXT("JX_LONG_THROW FAIL target spawn")); FPlatformMisc::RequestExitWithStatus(false, 1); return; }
        Enemy->bAutoFire = false;
        Enemy->FinishSpawning(TargetTransform);
        const float InitialHealth = Enemy->Health;

        AActor* HandActor = World->SpawnActor<AActor>(AActor::StaticClass(), Origin, FRotator::ZeroRotator);
        if (!HandActor) { UE_LOG(LogTemp, Error, TEXT("JX_LONG_THROW FAIL hand spawn")); FPlatformMisc::RequestExitWithStatus(false, 1); return; }
        USceneComponent* Hand = NewObject<USceneComponent>(HandActor);
        HandActor->SetRootComponent(Hand);
        Hand->RegisterComponent();
        HandActor->SetActorLocation(Origin);
        FActorSpawnParameters Params;
        Params.Owner = Enemy;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        ABWEnergyBall* Ball = World->SpawnActor<ABWEnergyBall>(ABWEnergyBall::StaticClass(), Origin, FRotator::ZeroRotator, Params);
        if (!Ball) { UE_LOG(LogTemp, Error, TEXT("JX_LONG_THROW FAIL ball spawn")); FPlatformMisc::RequestExitWithStatus(false, 1); return; }
        Ball->LaunchTowards(Origin);
        if (!Ball->TryGrab(Hand)) { UE_LOG(LogTemp, Error, TEXT("JX_LONG_THROW FAIL grab")); FPlatformMisc::RequestExitWithStatus(false, 1); return; }
        Ball->Throw(FVector::ForwardVector, 1600.f);
        const bool bNoTimeLimit = Ball->GetLifeSpan() == 0.f;
        UE_LOG(LogTemp, Display, TEXT("JX_LONG_THROW %s no time limit"), bNoTimeLimit ? TEXT("PASS") : TEXT("FAIL"));
        TWeakObjectPtr<ABWBallEmitter> WeakEnemy(Enemy);
        FTimerHandle Verify;
        World->GetTimerManager().SetTimer(Verify, [WeakEnemy, InitialHealth, bNoTimeLimit]()
        {
            const bool bHit = WeakEnemy.IsValid() && WeakEnemy->Health < InitialHealth;
            const bool bPass = bNoTimeLimit && bHit;
            UE_LOG(LogTemp, Display, TEXT("JX_LONG_THROW %s hit at 26000cm after 16 seconds"), bHit ? TEXT("PASS") : TEXT("FAIL"));
            UE_LOG(LogTemp, Display, TEXT("JX_LONG_THROW RESULT %s"), bPass ? TEXT("PASS") : TEXT("FAIL"));
            FPlatformMisc::RequestExitWithStatus(false, bPass ? 0 : 1);
        }, 18.f, false);
    }, 1.f, false);
}
