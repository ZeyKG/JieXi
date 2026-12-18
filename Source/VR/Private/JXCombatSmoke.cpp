#include "JXDesktopCharacter.h"
#include "JXHealthComponent.h"
#include "JXHealthBarComponent.h"
#include "JXHealthBarWidget.h"
#include "JXWorldProgressSubsystem.h"
#include "JXStabilityCore.h"
#include "JXRepairNode.h"
#include "BWEnergyBall.h"
#include "BWBallEmitter.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/ProgressBar.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "TimerManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "Editor.h"
#include "Containers/Ticker.h"
#endif

namespace JXCombatTest
{
struct FRun
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<AJXDesktopCharacter> Player;
    TWeakObjectPtr<ABWBallEmitter> FarEnemy;
    TWeakObjectPtr<ABWBallEmitter> CloseEnemy;
    TWeakObjectPtr<ABWEnergyBall> FarBall;
    TWeakObjectPtr<ABWBallEmitter> DefeatedGuardian;
    TWeakObjectPtr<AJXRepairNode> ResetNode;
    TWeakObjectPtr<AJXStabilityCore> ResetCore;
    FTransform CoreStart;
    FTimerHandle Timer;
    int32 Step = 0;
    bool Passed = true;
    FVector Location;
    FRotator Rotation;
    void Check(bool Good, const TCHAR* Message) { Passed &= Good; UE_LOG(LogTemp,Display,TEXT("JX_COMBAT %s %s"),Good?TEXT("PASS"):TEXT("FAIL"),Message); }
    void Finish()
    {
        World->GetTimerManager().ClearTimer(Timer);
        UE_LOG(LogTemp,Display,TEXT("JX_COMBAT RESULT %s"),Passed?TEXT("PASS"):TEXT("FAIL"));
#if WITH_EDITOR
        if (World->WorldType == EWorldType::PIE && GEditor)
        {
            GEditor->RequestEndPlayMap();
            const bool Result = Passed;
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Result](float){FPlatformMisc::RequestExitWithStatus(false,Result?0:1);return false;}),2.f);
            return;
        }
#endif
        FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
    }
    void Tick()
    {
        UWorld* W = World.Get();
        if (!W) return;
        if (Step == 0)
        {
            AJXDesktopCharacter* P = Cast<AJXDesktopCharacter>(UGameplayStatics::GetPlayerPawn(W,0));
            Check(P != nullptr,TEXT("configured player exists"));
            if (!P) { Finish(); return; }
            Player = P;
            for (TActorIterator<ABWBallEmitter> It(W); It; ++It) It->bEmitterEnabled = false;
            P->GetCharacterMovement()->DisableMovement();
            P->SetActorLocation(FVector(8000,8000,1000));
            P->GetController()->SetControlRotation(FRotator(0,37,0));
            Location = P->GetActorLocation(); Rotation = P->GetController()->GetControlRotation();
            P->Shield->HitProtectionSeconds = 0.f;
            P->RecoverySeconds = .15f; P->RetryProtectionSeconds = .15f;
            Check(P->ShieldDisplay && Cast<UJXHealthBarWidget>(P->ShieldDisplay->GetUserWidgetObject()),TEXT("player UMG health widget is instantiated"));
            // Real swept projectile collision with the capsule, rather than direct damage only.
            ABWEnergyBall* Incoming = W->SpawnActor<ABWEnergyBall>(ABWEnergyBall::StaticClass(),Location+FVector(400,0,0),FRotator::ZeroRotator);
            Incoming->IncomingSpeed = 1000.f; Incoming->LaunchTowards(Location);
            ++Step; return;
        }
        AJXDesktopCharacter* P = Player.Get();
        if (!P) { Check(false,TEXT("player survived")); Finish(); return; }
        if (Step == 1)
        {
            Check(P->Shield->CurrentHealth == P->Shield->MaxHealth-1.f,TEXT("incoming projectile actually damages player"));
            ABWBallEmitter* Enemy = W->SpawnActorDeferred<ABWBallEmitter>(ABWBallEmitter::StaticClass(),FTransform(Location+FVector(6000,0,0)));
            Enemy->bAutoFire = false; Enemy->IncomingSpeed = 700.f; Enemy->MaxTargetDistance = 0.f;
            Enemy->FinishSpawning(FTransform(Location+FVector(6000,0,0)));
            CloseEnemy = Enemy;
            Check(FMath::IsNearlyEqual(Enemy->GetEffectiveIncomingSpeed(),1820.f,.02f),TEXT("enemy speed includes the additional 30 percent"));
            Check(Cast<UJXHealthBarWidget>(Enemy->HealthBar->GetUserWidgetObject()) != nullptr,TEXT("enemy UMG health widget is instantiated"));
            Enemy->Fire();
            bool HasDoubledBall = false;
            for (TActorIterator<ABWEnergyBall> It(W); It; ++It)
                if (It->GetOwner() == Enemy) HasDoubledBall |= FMath::IsNearlyEqual(It->Movement->Velocity.Size(),1820.f,1.f);
            Check(HasDoubledBall,TEXT("actual fired projectile has updated velocity"));
            UJXWorldProgressSubsystem* Progress = W->GetGameInstance()->GetSubsystem<UJXWorldProgressSubsystem>();
            Progress->MarkRepaired(EJXPrototypeArea::Grove);
            const FTransform NodePose(Location+FVector(3000,2000,0));
            AJXRepairNode* Node = W->SpawnActorDeferred<AJXRepairNode>(AJXRepairNode::StaticClass(),NodePose);
            Node->Area=EJXPrototypeArea::City; Node->FinishSpawning(NodePose); ResetNode=Node;
            const FTransform GuardianPose(Location+FVector(6000,3000,0));
            ABWBallEmitter* Guardian=W->SpawnActorDeferred<ABWBallEmitter>(ABWBallEmitter::StaticClass(),GuardianPose);
            Guardian->bAutoFire=false; Guardian->bRespawnAfterDefeat=false; Guardian->FinishSpawning(GuardianPose); DefeatedGuardian=Guardian;
            const FTransform CorePose(Location+FVector(-500,0,0));
            AJXStabilityCore* Core=W->SpawnActorDeferred<AJXStabilityCore>(AJXStabilityCore::StaticClass(),CorePose);
            Core->RequiredEnemy=Guardian; Core->TargetNode=Node; Core->FinishSpawning(CorePose); ResetCore=Core; CoreStart=Core->GetActorTransform();
            UGameplayStatics::ApplyDamage(Guardian,100.f,nullptr,nullptr,nullptr);
            Check(IsValid(Guardian) && Guardian->IsDefeated() && Guardian->IsHidden(),TEXT("defeated guardian remains available for retry"));
            Core->UpdateHands(Core->GetActorLocation()+FVector(0,-20,0),Core->GetActorLocation()+FVector(0,20,0),1.f);
            Core->UpdateHands(Node->GetActorLocation()+FVector(0,-20,0),Node->GetActorLocation()+FVector(0,20,0),.1f);
            Check(Node->bRepaired && Core->State==EJXCoreState::Injected && Progress->IsRepaired(EJXPrototypeArea::City),TEXT("fixture completes an actual repair before failing"));
            ABWEnergyBall* OldReturn=W->SpawnActor<ABWEnergyBall>(ABWEnergyBall::StaticClass(),P->SimulatedHand->GetComponentLocation(),FRotator::ZeroRotator);
            OldReturn->LaunchTowards(OldReturn->GetActorLocation()); OldReturn->TryGrab(P->SimulatedHand); OldReturn->Throw(FVector::UpVector);
            UGameplayStatics::ApplyDamage(Enemy,1.f,nullptr,nullptr,nullptr);
            P->Shield->ProtectFor(0.f);
            UGameplayStatics::ApplyDamage(P,100.f,nullptr,nullptr,nullptr);
            Check(P->RecoveryState == EJXRecoveryState::Recovering,TEXT("depletion enters in-place recovery"));
            Check(P->GetActorLocation().Equals(Location) && P->GetController()->GetControlRotation().Equals(Rotation),TEXT("depletion preserves position and view"));
            Check(Enemy->Health == Enemy->GetMaxHealth(),TEXT("damaged guardian resets to full health"));
            Check(Guardian->Health==Guardian->GetMaxHealth() && !Guardian->IsDefeated() && !Guardian->IsHidden() && Guardian->GetActorEnableCollision(),TEXT("defeated guardian revives with full health and collision"));
            Check(!Progress->IsRepaired(EJXPrototypeArea::City) && !Node->bRepaired,TEXT("current world completed repair is cleared"));
            Check(Progress->IsRepaired(EJXPrototypeArea::Grove),TEXT("other world's completed repair is preserved"));
            Check(Core->State==EJXCoreState::Locked && Core->IsHidden() && FMath::IsNearlyZero(Core->StabilizeProgress) && Core->GetActorTransform().Equals(CoreStart,.01f),TEXT("core resets at its authored position, relocks and hides until guardian defeat"));
            Check(OldReturn->IsActorBeingDestroyed(),TEXT("stale returned shots cannot chip reset enemy health"));
            Enemy->SetActorLocation(Location+Rotation.Vector()*600.f);
            int32 Count = 0; for (TActorIterator<ABWEnergyBall> It(W); It; ++It) if (It->State == EBWBallState::Incoming && !It->IsActorBeingDestroyed()) ++Count;
            Check(Count == 0,TEXT("incoming threats are cleared"));
            Enemy->Fire();
            int32 After = 0; for (TActorIterator<ABWEnergyBall> It(W); It; ++It) if (It->State == EBWBallState::Incoming && !It->IsActorBeingDestroyed()) ++After;
            Check(After == 0,TEXT("enemy firing pauses during recovery"));
            P->ResumeEncounter(); Check(P->IsCombatPaused(),TEXT("recovery cannot be skipped before ready"));
            ++Step; return;
        }
        if (Step == 2)
        {
            Check(P->RecoveryState == EJXRecoveryState::AwaitingRetry && P->Shield->CurrentHealth == P->Shield->MaxHealth,TEXT("restored shield waits for explicit player retry"));
            Check(P->GetActorLocation().Equals(Location) && P->GetController()->GetControlRotation().Equals(Rotation),TEXT("recovery does not teleport or rotate player"));
            UJXHealthBarWidget* EnemyUI=CloseEnemy.IsValid()?Cast<UJXHealthBarWidget>(CloseEnemy->HealthBar->GetUserWidgetObject()):nullptr;
            UProgressBar* DisplayedBar=EnemyUI?Cast<UProgressBar>(EnemyUI->GetWidgetFromName(TEXT("HealthProgress"))):nullptr;
            Check(DisplayedBar && FMath::IsNearlyEqual(DisplayedBar->GetPercent(),1.f),TEXT("rendered enemy health bar resets to 100 percent"));
            P->ResumeEncounter();
            const float Before = P->Shield->CurrentHealth;
            UGameplayStatics::ApplyDamage(P,1.f,nullptr,nullptr,nullptr);
            Check(!P->IsCombatPaused() && P->Shield->CurrentHealth == Before,TEXT("retry grants temporary protection"));
            // Give the enemy and both render-target widgets a full frame to
            // become visible before requesting the UI evidence screenshot.
            FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/TEXT("BetweenWorldsReports/EncounterResetHUD.png"),false,false);
            ++Step; return;
        }
        if (Step == 3)
        {
            if (DefeatedGuardian.IsValid() && ResetCore.IsValid() && ResetNode.IsValid())
            {
                UGameplayStatics::ApplyDamage(DefeatedGuardian.Get(),100.f,nullptr,nullptr,nullptr);
                Check(ResetCore->State==EJXCoreState::Unstable,TEXT("restored guardian still unlocks the core on defeat"));
                ResetCore->UpdateHands(ResetCore->GetActorLocation()+FVector(0,-20,0),ResetCore->GetActorLocation()+FVector(0,20,0),1.f);
                ResetCore->UpdateHands(ResetNode->GetActorLocation()+FVector(0,-20,0),ResetNode->GetActorLocation()+FVector(0,20,0),.1f);
                Check(ResetNode->bRepaired && ResetCore->State==EJXCoreState::Injected,TEXT("repair can be completed again after in-place retry"));
            }
            // The near UI-test guardian otherwise legitimately occludes the far
            // guardian. Remove it before verifying an unobstructed 1 km throw.
            if (CloseEnemy.IsValid()) CloseEnemy->Destroy();
            const FVector Origin = P->SimulatedHand->GetComponentLocation();
            const FTransform Target(FRotator::ZeroRotator,Origin+Rotation.Vector()*100000.f);
            ABWBallEmitter* Enemy = W->SpawnActorDeferred<ABWBallEmitter>(ABWBallEmitter::StaticClass(),Target);
            Enemy->bAutoFire = false; Enemy->FinishSpawning(Target); FarEnemy = Enemy;
            FActorSpawnParameters Params; Params.Owner=Enemy;
            ABWEnergyBall* Ball = W->SpawnActor<ABWEnergyBall>(ABWEnergyBall::StaticClass(),Origin,FRotator::ZeroRotator,Params);
            // Intentionally bad serialized values must not impose a throw range.
            Ball->ThrownLifetime=.05f; Ball->Movement->ProjectileGravityScale=5.f; Ball->Movement->MaxSpeed=100.f;
            Ball->LaunchTowards(Origin); Check(Ball->TryGrab(P->SimulatedHand),TEXT("long-range ball caught"));
            const FVector Aim = P->GetThrowDirection();
            Check(Aim.Equals((Enemy->Visual->Bounds.Origin-Origin).GetSafeNormal(),.0001f),TEXT("gaze assist corrects hand parallax without a distance cutoff"));
            Ball->Throw(Aim,20000.f); FarBall=Ball;
            Check(Ball->GetLifeSpan()==0.f && Ball->Movement->ProjectileGravityScale==0.f && Ball->Movement->MaxSpeed==0.f,TEXT("unlimited throw overrides stale lifetime, gravity and speed clamp"));
            Step=4; return;
        }
        if (Step < 10) { ++Step; return; }
        Check(FarEnemy.IsValid() && FarEnemy->Health == 2.f,TEXT("returned ball hits guardian 1000 metres away"));
        Check(!FarBall.IsValid() || FarBall->IsActorBeingDestroyed(),TEXT("ball still resolves an actual collision"));
        P->Shield->ProtectFor(0.f); const float Before=P->Shield->CurrentHealth;
        UGameplayStatics::ApplyDamage(P,1.f,nullptr,nullptr,nullptr);
        Check(P->Shield->CurrentHealth==Before-1.f,TEXT("protection expires and combat remains playable"));
        Finish();
    }
};
}
void JXStartCombatSmoke(UWorld* World)
{
    TSharedRef<JXCombatTest::FRun> Run = MakeShared<JXCombatTest::FRun>();
    Run->World = World;
    World->GetTimerManager().SetTimer(Run->Timer,[Run](){Run->Tick();},1.f,true,2.f);
}
