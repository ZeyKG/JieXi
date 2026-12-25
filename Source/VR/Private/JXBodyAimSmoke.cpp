#include "BWBallEmitter.h"
#include "BWEnergyBall.h"
#include "JXDesktopCharacter.h"
#include "JXHealthComponent.h"
#include "JXStabilityCore.h"
#include "JXRepairNode.h"
#include "Components/SceneComponent.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "TimerManager.h"
#include "HAL/PlatformMisc.h"
#if WITH_EDITOR
#include "Editor.h"
#include "Containers/Ticker.h"
#endif

namespace JXBodyAimTest
{
struct FRun
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<AJXDesktopCharacter> Player;
    TWeakObjectPtr<ABWBallEmitter> Enemy;
    TWeakObjectPtr<ABWEnergyBall> Shot;
    FTimerHandle Timer;
    int32 Phase=0, Case=0;
    bool Passed=true;
    double Deadline=0.;
    float BeforeHealth=0.f, ShotDamage=1.f;
    FVector StartPosition, ReferenceTarget, ReferenceVelocity;
    const TArray<FRotator> Looks={FRotator(0,0,0),FRotator(0,90,0),FRotator(0,180,0),FRotator(0,270,0),
        FRotator(80,90,0),FRotator(-80,90,0),FRotator(80,180,0),FRotator(-80,270,0)};
    void Check(bool Good,const TCHAR* Message)
    {
        Passed &= Good;
        UE_LOG(LogTemp,Display,TEXT("JX_BODY_AIM %s case=%d %s"),Good?TEXT("PASS"):TEXT("FAIL"),Case,Message);
    }
    void Finish()
    {
        World->GetTimerManager().ClearTimer(Timer);
        UE_LOG(LogTemp,Display,TEXT("JX_BODY_AIM RESULT %s"),Passed?TEXT("PASS"):TEXT("FAIL"));
#if WITH_EDITOR
        if (World->WorldType==EWorldType::PIE && GEditor)
        {
            GEditor->RequestEndPlayMap(); const bool Result=Passed;
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Result](float){FPlatformMisc::RequestExitWithStatus(false,Result?0:1);return false;}),2.f);
            return;
        }
#endif
        FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
    }
    void Fire()
    {
        Shot.Reset();
        Enemy->Fire();
        for (TActorIterator<ABWEnergyBall> It(World.Get());It;++It)
            if (It->GetOwner()==Enemy.Get() && !It->IsActorBeingDestroyed()) Shot=*It;
        Check(Shot.IsValid(),TEXT("production emitter fires without a stability core"));
    }
    void Tick()
    {
        UWorld* W=World.Get(); if (!W) return;
        if (Phase==0)
        {
            AJXDesktopCharacter* P=Cast<AJXDesktopCharacter>(UGameplayStatics::GetPlayerPawn(W,0));
            Check(P!=nullptr,TEXT("configured player exists")); if (!P) { Finish(); return; }
            Player=P;
            for (TActorIterator<ABWBallEmitter> It(W);It;++It) It->bEmitterEnabled=false;
            P->GetCharacterMovement()->DisableMovement();
            P->SetActorLocation(FVector(8000,8000,1000)); StartPosition=P->GetActorLocation();
            P->GetController()->SetIgnoreLookInput(true);
            P->Shield->MaxHealth=100.f; P->Shield->HitProtectionSeconds=0.f; P->Shield->ProtectFor(0.f); P->Shield->Restore();
            UClass* Production=LoadClass<ABWBallEmitter>(nullptr,TEXT("/Game/BetweenWorlds/Blueprints/RealityPrototype/BP_JX_RealityEmitter.BP_JX_RealityEmitter_C"));
            Check(Production!=nullptr,TEXT("saved production emitter blueprint resolves")); if (!Production) { Finish(); return; }
            const FTransform Pose(StartPosition-FVector(600,0,0));
            ABWBallEmitter* E=W->SpawnActorDeferred<ABWBallEmitter>(Production,Pose);
            E->bAutoFire=false; E->bRespawnAfterDefeat=false; E->MaxTargetDistance=0.f; E->FinishSpawning(Pose); Enemy=E;
            Check(FMath::IsNearlyEqual(E->GetEffectiveIncomingSpeed(),1430.f,.02f),TEXT("production ball speed increased from 1100 to 1430 cm/s"));
            AJXRepairNode* Node=W->SpawnActor<AJXRepairNode>(AJXRepairNode::StaticClass(),StartPosition+FVector(0,2000,0),FRotator::ZeroRotator);
            const FTransform CorePose(StartPosition+FVector(0,1500,0));
            AJXStabilityCore* Core=W->SpawnActorDeferred<AJXStabilityCore>(AJXStabilityCore::StaticClass(),CorePose);
            Core->RequiredEnemy=E; Core->TargetNode=Node; Core->FinishSpawning(CorePose);
            Check(Core->State==EJXCoreState::Locked && Core->IsHidden(),TEXT("stability core is hidden while its guardian is alive"));
            UGameplayStatics::ApplyDamage(E,100.f,nullptr,nullptr,nullptr);
            Check(Core->State==EJXCoreState::Unstable && !Core->IsHidden(),TEXT("defeating the guardian reveals the stability core"));
            E->ResetForRetry(); Core->ResetForRetry();
            Check(Core->State==EJXCoreState::Locked && Core->IsHidden(),TEXT("retry hides and relocks the core"));
            Core->Destroy(); Node->Destroy();
            Phase=1; return;
        }
        AJXDesktopCharacter* P=Player.Get();
        if (!P || !Enemy.IsValid()) { Check(false,TEXT("test actors survived")); Finish(); return; }
        if (Phase==1)
        {
            P->SetActorRotation(FRotator(0,Looks[Case].Yaw,0));
            P->GetController()->SetControlRotation(Looks[Case]);
            // Give camera/hand attachments time to follow the look rotation;
            // the projectile must nevertheless target the same body point.
            Deadline=W->GetTimeSeconds()+.12; Phase=2; return;
        }
        if (Phase==2 && W->GetTimeSeconds()>=Deadline)
        {
            BeforeHealth=P->Shield->CurrentHealth; Fire();
            if (!Shot.IsValid()) { Finish(); return; }
            const FVector Target=Enemy->GetBodyAimPoint(P);
            if (Case==0) { ReferenceTarget=Target; ReferenceVelocity=Shot->Movement->Velocity; }
            Check(Target.Equals(ReferenceTarget,.001f),TEXT("body target is independent of yaw and pitch"));
            Check(Shot->Movement->Velocity.Equals(ReferenceVelocity,.02f),TEXT("actual launch path is independent of player facing"));
            Check(P->GetActorLocation().Equals(StartPosition,.001f),TEXT("player remains stationary"));
            ShotDamage=Shot->Damage;
            // Also rotate after firing, while leaving the body in place.
            P->GetController()->SetControlRotation(FRotator(-Looks[Case].Pitch,Looks[Case].Yaw+137.f,0));
            Deadline=W->GetTimeSeconds()+.75; Phase=3; return;
        }
        if (Phase==3 && W->GetTimeSeconds()>=Deadline)
        {
            Check(FMath::IsNearlyEqual(P->Shield->CurrentHealth,BeforeHealth-ShotDamage),TEXT("real projectile hits and reduces shield despite turning"));
            Check(!Shot.IsValid() || Shot->IsActorBeingDestroyed(),TEXT("projectile resolves body collision"));
            ++Case;
            if (Case<Looks.Num()) { Phase=1; return; }
            P->SetActorRotation(FRotator(0,180,0)); P->GetController()->SetControlRotation(FRotator(0,180,0));
            Deadline=W->GetTimeSeconds()+.15; Phase=4; return;
        }
        if (Phase==4 && W->GetTimeSeconds()>=Deadline)
        {
            BeforeHealth=P->Shield->CurrentHealth; Fire();
            if (!Shot.IsValid()) { Finish(); return; }
            Deadline=W->GetTimeSeconds()+1.f; Phase=5; return;
        }
        if (Phase==5)
        {
            if (Shot.IsValid() && Shot->TryGrab(P->SimulatedHand))
            {
                Check(FMath::IsNearlyEqual(P->Shield->CurrentHealth,BeforeHealth),TEXT("body-aimed shot can still be intercepted by the forward hand"));
                Shot->ReleaseWithoutThrow(); Finish(); return;
            }
            if (W->GetTimeSeconds()>=Deadline || !Shot.IsValid())
            { Check(false,TEXT("forward catch remained possible")); Finish(); }
        }
    }
};
}
void JXStartBodyAimSmoke(UWorld* World)
{
    TSharedRef<JXBodyAimTest::FRun> Run=MakeShared<JXBodyAimTest::FRun>(); Run->World=World;
    World->GetTimerManager().SetTimer(Run->Timer,[Run](){Run->Tick();},.01f,true,2.f);
}
