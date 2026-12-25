#include "JXStabilityCore.h"
#include "JXRepairNode.h"
#include "JXWorldProgressSubsystem.h"
#include "BWBallEmitter.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"
#if WITH_EDITOR
#include "Editor.h"
#include "Containers/Ticker.h"
#endif

void JXStartCoreSmoke(UWorld* World)
{
    FTimerHandle Timer;
    World->GetTimerManager().SetTimer(Timer, [World]()
    {
        bool bPassed = true;
        auto Check = [&bPassed](bool bValue, const TCHAR* Message)
        {
            UE_LOG(LogTemp, Display, TEXT("JX_CORE %s %s"), bValue ? TEXT("PASS") : TEXT("FAIL"), Message);
            bPassed &= bValue;
        };
        UGameInstance* GI = World->GetGameInstance();
        UJXWorldProgressSubsystem* Progress = GI ? GI->GetSubsystem<UJXWorldProgressSubsystem>() : nullptr;
        Check(Progress != nullptr, TEXT("session progress subsystem exists"));
        if (Progress) Progress->ResetProgress();
        const FVector CorePosition(50000.f, 0.f, 300.f);
        const FTransform NodeTransform(FRotator::ZeroRotator, CorePosition + FVector(300.f, 0.f, 0.f));
        AJXRepairNode* Node = World->SpawnActorDeferred<AJXRepairNode>(AJXRepairNode::StaticClass(), NodeTransform);
        if (Node) { Node->Area = EJXPrototypeArea::Grove; UGameplayStatics::FinishSpawningActor(Node, NodeTransform); }
        const FTransform EnemyTransform(FRotator::ZeroRotator, CorePosition + FVector(1000.f, 0.f, 0.f));
        ABWBallEmitter* Enemy = World->SpawnActorDeferred<ABWBallEmitter>(ABWBallEmitter::StaticClass(), EnemyTransform);
        if (Enemy) { Enemy->bAutoFire = false; Enemy->Health = 1.f; UGameplayStatics::FinishSpawningActor(Enemy, EnemyTransform); }
        const FTransform CoreTransform(FRotator::ZeroRotator, CorePosition);
        AJXStabilityCore* Core = World->SpawnActorDeferred<AJXStabilityCore>(AJXStabilityCore::StaticClass(), CoreTransform);
        if (Core) { Core->RequiredEnemy = Enemy; Core->TargetNode = Node; UGameplayStatics::FinishSpawningActor(Core, CoreTransform); }
        Check(Node && Enemy && Core, TEXT("test actors spawned"));
        if (Node && Enemy && Core)
        {
            const FVector Left = CorePosition + FVector(0.f, -20.f, 0.f);
            const FVector Right = CorePosition + FVector(0.f, 20.f, 0.f);
            Core->UpdateHands(Left, Right, 1.f);
            Check(Core->State == EJXCoreState::Locked, TEXT("core remains locked before guardian defeat"));
            UGameplayStatics::ApplyDamage(Enemy, 1.f, nullptr, nullptr, nullptr);
            Check(Core->State == EJXCoreState::Unstable, TEXT("defeat unlocks core"));
            Core->UpdateHands(Left, Right + FVector(100.f, 0.f, 0.f), 1.f);
            Check(Core->State == EJXCoreState::Unstable && FMath::IsNearlyZero(Core->StabilizeProgress), TEXT("both hands must be in range"));
            Core->UpdateHands(Left, Right, .2f);
            Check(Core->State == EJXCoreState::Stabilizing, TEXT("both hands begin stabilization"));
            Core->EndHandInteraction();
            Check(Core->State == EJXCoreState::Unstable && FMath::IsNearlyZero(Core->StabilizeProgress), TEXT("interrupted stabilization resets"));
            Core->UpdateHands(Left, Right, .2f);
            Core->UpdateHands(Left, Right, .2f);
            Check(Core->State == EJXCoreState::Stable, TEXT("holding long enough stabilizes"));
            Check(!Node->TryInject(Core), TEXT("distant core cannot inject"));
            const FVector Destination = Node->GetActorLocation();
            Core->UpdateHands(Destination + FVector(0.f, -20.f, 0.f), Destination + FVector(0.f, 20.f, 0.f), .1f);
            Check(Core->State == EJXCoreState::Injected && Node->bRepaired, TEXT("carried core injects at matching node"));
            Check(Progress && Progress->IsRepaired(EJXPrototypeArea::Grove) && !Progress->IsRepaired(EJXPrototypeArea::City), TEXT("world progress is independent"));
            Check(!Node->TryInject(Core), TEXT("injection is not repeated"));
            const FTransform NewNodeTransform(FRotator::ZeroRotator, CorePosition + FVector(500.f, 0.f, 0.f));
            AJXRepairNode* Reloaded = World->SpawnActorDeferred<AJXRepairNode>(AJXRepairNode::StaticClass(), NewNodeTransform);
            if (Reloaded) { Reloaded->Area = EJXPrototypeArea::Grove; UGameplayStatics::FinishSpawningActor(Reloaded, NewNodeTransform); }
            Check(Reloaded && Reloaded->bRepaired, TEXT("new node restores session progress"));
            const FTransform NewEnemyTransform(FRotator::ZeroRotator, CorePosition + FVector(1500.f, 0.f, 0.f));
            ABWBallEmitter* ReloadedEnemy = World->SpawnActorDeferred<ABWBallEmitter>(ABWBallEmitter::StaticClass(), NewEnemyTransform);
            if (ReloadedEnemy) { ReloadedEnemy->bAutoFire = false; UGameplayStatics::FinishSpawningActor(ReloadedEnemy, NewEnemyTransform); }
            const FTransform NewCoreTransform(FRotator::ZeroRotator, CorePosition + FVector(700.f, 0.f, 0.f));
            AJXStabilityCore* ReloadedCore = World->SpawnActorDeferred<AJXStabilityCore>(AJXStabilityCore::StaticClass(), NewCoreTransform);
            if (ReloadedCore) { ReloadedCore->RequiredEnemy = ReloadedEnemy; ReloadedCore->TargetNode = Reloaded; UGameplayStatics::FinishSpawningActor(ReloadedCore, NewCoreTransform); }
            Check(ReloadedCore && ReloadedCore->State == EJXCoreState::Injected && ReloadedEnemy && !ReloadedEnemy->bEmitterEnabled && ReloadedEnemy->IsHidden() && !ReloadedEnemy->GetActorEnableCollision(), TEXT("restored world hides and disables guardian"));
        }
        UE_LOG(LogTemp, Display, TEXT("JX_CORE RESULT %s"), bPassed ? TEXT("PASS") : TEXT("FAIL"));
#if WITH_EDITOR
        if (World->WorldType == EWorldType::PIE && GEditor)
        {
            GEditor->RequestEndPlayMap();
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([bPassed](float)
            {
                FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
                return false;
            }), 2.f);
            return;
        }
#endif
        FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
    }, 1.f, false);
}
