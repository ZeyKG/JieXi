#include "JXEncounterLibrary.h"
#include "BWBallEmitter.h"
#include "BWEnergyBall.h"
#include "JXRepairNode.h"
#include "JXStabilityCore.h"
#include "JXAlignedWorld.h"
#include "JXWorldProgressSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"

void UJXEncounterLibrary::ResetCurrentEncounter(const UObject* Context)
{
    UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(Context,EGetWorldErrorMode::ReturnNull) : nullptr;
    if (!World) return;
    auto Visible = [](const AActor* Actor) { return IsValid(Actor) && !Actor->IsActorBeingDestroyed() && Actor->GetLevel() && Actor->GetLevel()->bIsVisible; };
    TArray<ABWBallEmitter*> Enemies;
    TArray<AJXRepairNode*> Nodes;
    TArray<AJXStabilityCore*> Cores;
    TSet<EJXPrototypeArea> Areas;
    for (TActorIterator<AJXAlignedWorld> It(World);It;++It) if (Visible(*It)) Areas.Add(It->Area);
    for (TActorIterator<AJXRepairNode> It(World);It;++It)
        if (Visible(*It)) { Nodes.Add(*It); Areas.Add(It->Area); }
    for (TActorIterator<AJXStabilityCore> It(World);It;++It) if (Visible(*It)) Cores.Add(*It);
    // Include hidden defeated guardians; level visibility defines the world,
    // ActorHiddenInGame defines a defeated actor's temporary state within it.
    for (TActorIterator<ABWBallEmitter> It(World);It;++It)
        if (Visible(*It) && It->bThemeActive) Enemies.Add(*It);
    for (TActorIterator<ABWEnergyBall> It(World);It;++It)
        if (Visible(*It)) It->Destroy(); // Also clear old returned shots before restoring health.
    if (UGameInstance* GI = World->GetGameInstance())
        if (UJXWorldProgressSubsystem* Progress = GI->GetSubsystem<UJXWorldProgressSubsystem>())
            for (EJXPrototypeArea Area : Areas) Progress->ClearRepair(Area);
    for (ABWBallEmitter* Enemy : Enemies) if (IsValid(Enemy)) Enemy->ResetForRetry();
    for (AJXRepairNode* Node : Nodes) if (IsValid(Node)) Node->ResetForRetry();
    for (AJXStabilityCore* Core : Cores) if (IsValid(Core)) Core->ResetForRetry();
    UE_LOG(LogTemp,Display,TEXT("JX encounter reset: %d guardians, %d repair nodes, %d cores; player pose unchanged"),Enemies.Num(),Nodes.Num(),Cores.Num());
}
