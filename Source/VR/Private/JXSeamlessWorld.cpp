#include "JXSeamlessWorld.h"
#include "JXAuxiliaryPreview.h"
#include "JXDesktopCharacter.h"
#include "JXOpenXR.h"
#include "JXRhythmStage.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#if PLATFORM_ANDROID
#include "CoreGlobals.h"
#include "UObject/UObjectGlobals.h"
#endif

AJXSeamlessWorld::AJXSeamlessWorld()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    for (const TCHAR* Name : { TEXT("Reality"), TEXT("City"), TEXT("Grove"), TEXT("Astral") })
    {
        const FString Package = FString::Printf(TEXT("/Game/BetweenWorlds/Maps/L_JX_Outdoor%s"), Name);
        WorldMaps.Add(TSoftObjectPtr<UWorld>(FSoftObjectPath(Package + TEXT(".") + FPackageName::GetShortName(Package))));
    }
}

FString AJXSeamlessWorld::PackageName(const TSoftObjectPtr<UWorld>& Map)
{
    return UWorld::RemovePIEPrefix(Map.ToSoftObjectPath().GetLongPackageName());
}

int32 AJXSeamlessWorld::FindMapIndex(const TSoftObjectPtr<UWorld>& Map) const
{
    const FString Name = PackageName(Map);
    if (Name.IsEmpty()) return INDEX_NONE;
    for (int32 Index = 0; Index < WorldMaps.Num(); ++Index)
        if (PackageName(WorldMaps[Index]) == Name) return Index;
    return INDEX_NONE;
}

TSoftObjectPtr<UWorld> AJXSeamlessWorld::GetActiveMap() const
{
    return WorldMaps.IsValidIndex(ActiveIndex) ? WorldMaps[ActiveIndex] : TSoftObjectPtr<UWorld>();
}

ULevel* AJXSeamlessWorld::GetActiveVisibleLevel() const
{
    return IsLevelReady(ActiveIndex) ? StreamedLevels[ActiveIndex]->GetLoadedLevel() : nullptr;
}

void AJXSeamlessWorld::SetState(EJXSeamlessWorldState NewState)
{
    State = NewState;
    StateElapsedSeconds = 0.0;
#if PLATFORM_ANDROID
    StreamCleanup = EStreamCleanup::RequestCollection;
#endif
}

void AJXSeamlessWorld::HoldInitialPlayer()
{
    ACharacter* Character = UGameplayStatics::GetPlayerCharacter(this, 0);
    if (!IsValid(Character) || InitiallyHeldCharacter.Get() == Character) return;
    RestoreInitialPlayer();
    if (UCharacterMovementComponent* Movement = Character->GetCharacterMovement())
    {
        InitiallyHeldCharacter = Character;
        SavedMovementMode = static_cast<uint8>(Movement->MovementMode.GetValue());
        SavedCustomMovementMode = Movement->CustomMovementMode;
        SavedVelocity = Movement->Velocity;
        Movement->DisableMovement();
        UE_LOG(LogTemp, Display, TEXT("JX seamless: holding player movement while reality prewarms"));
    }
}

void AJXSeamlessWorld::RestoreInitialPlayer()
{
    if (ACharacter* Character = InitiallyHeldCharacter.Get())
        if (UCharacterMovementComponent* Movement = Character->GetCharacterMovement())
        {
            Movement->SetMovementMode(static_cast<EMovementMode>(SavedMovementMode), SavedCustomMovementMode);
            Movement->Velocity = SavedVelocity;
        }
    InitiallyHeldCharacter.Reset();
}

void AJXSeamlessWorld::Fail(const TCHAR* Reason)
{
    UE_LOG(LogTemp, Error, TEXT("JX seamless: failed: %s"), Reason);
    RestoreInitialPlayer();
    SetState(EJXSeamlessWorldState::Failed);
}

void AJXSeamlessWorld::BeginPlay()
{
    Super::BeginPlay();
    SetState(EJXSeamlessWorldState::Prewarming);
    HoldInitialPlayer();
    const bool bRhythm = AJXRhythmStage::IsRhythmWorld(GetWorld());
    bUseIndependentPreviews = !PLATFORM_ANDROID && !JXOpenXR::IsHeadsetAvailable() &&
        !bRhythm && !FParse::Param(FCommandLine::Get(), TEXT("JXFlatPortals"));
    UWorld* World = GetWorld();
    UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
    PreviewSubsystem = GI ? GI->GetSubsystem<UJXAuxiliaryPreviewSubsystem>() : nullptr;
    if (!World || !World->IsGameWorld() || (bUseIndependentPreviews && !PreviewSubsystem) || WorldMaps.Num() != 4)
    { Fail(TEXT("requires a game root, four maps and a preview subsystem when captures are enabled")); return; }

    TSet<FString> Unique;
    const FString RootPackage = UWorld::RemovePIEPrefix(World->GetOutermost()->GetName());
    for (const TSoftObjectPtr<UWorld>& Map : WorldMaps)
    {
        const FString Package = PackageName(Map);
        if (Package.IsEmpty() || Unique.Contains(Package) || Package == RootPackage)
        { Fail(TEXT("world map paths must be unique and different from the persistent root")); return; }
        Unique.Add(Package);
    }

    // The rhythm stage owns the one selected battle layer. Only prewarm its persistent room here.
    const int32 InitialStreamCount = bRhythm ? 1 : WorldMaps.Num();
    for (int32 MapIndex = 0; MapIndex < InitialStreamCount; ++MapIndex)
    {
        const TSoftObjectPtr<UWorld>& Map = WorldMaps[MapIndex];
        if (bUseIndependentPreviews)
        {
            UWorld* Preview = PreviewSubsystem->AcquireWorld(Map);
            if (!IsValid(Preview)) { Fail(TEXT("preview-world request was rejected")); return; }
            PreviewWorlds.Add(Preview);
        }
        ULevelStreamingDynamic::FLoadLevelInstanceParams Params(World, PackageName(Map), FTransform::Identity);
        Params.bInitiallyVisible = false;
        Params.bLoadAsTempPackage = true;
        bool bAccepted = false;
        ULevelStreamingDynamic* Level = ULevelStreamingDynamic::LoadLevelInstance(Params, bAccepted);
        if (!bAccepted || !IsValid(Level)) { Fail(TEXT("level preload request was rejected")); return; }
        if (PLATFORM_ANDROID && !StreamedLevels.IsEmpty()) Level->SetShouldBeLoaded(false);
        StreamedLevels.Add(Level);
    }
#if PLATFORM_ANDROID
    GarbageCollectCompleteHandle = FCoreUObjectDelegates::GarbageCollectComplete.AddUObject(
        this, &AJXSeamlessWorld::OnGarbageCollectComplete);
#endif
    UE_LOG(LogTemp, Display, TEXT("JX seamless: requested %d hidden levels (independent previews=%d)"),
        PLATFORM_ANDROID ? 1 : StreamedLevels.Num(), bUseIndependentPreviews);
}

bool AJXSeamlessWorld::IsLevelReady(int32 Index) const
{
    const ULevelStreamingDynamic* Level = StreamedLevels.IsValidIndex(Index) ? StreamedLevels[Index].Get() : nullptr;
    return IsValid(Level) && Level->GetLoadedLevel() && Level->IsLevelVisible();
}

#if PLATFORM_ANDROID
bool AJXSeamlessWorld::IsUnloaded(const ULevelStreamingDynamic* Level)
{
    return !IsValid(Level) || (!Level->HasLoadedLevel() && Level->GetLevelStreamingState() != ELevelStreamingState::Loading);
}

void AJXSeamlessWorld::OnGarbageCollectComplete()
{
    if (StreamCleanup == EStreamCleanup::WaitingForCollection)
        StreamCleanup = EStreamCleanup::StartRenderFence;
}

bool AJXSeamlessWorld::CanLoadAfterStreamCleanup()
{
    // Streamed maps share shaders. Starting async loading while the previous map
    // purges can reacquire a shader map whose render resource is being destroyed.
    switch (StreamCleanup)
    {
        case EStreamCleanup::RequestCollection:
            if (!IsAsyncLoading() && GEngine)
            {
                StreamCleanup = EStreamCleanup::WaitingForCollection;
                GEngine->ForceGarbageCollection(true);
            }
            return false;
        case EStreamCleanup::WaitingForCollection:
            return false;
        case EStreamCleanup::StartRenderFence:
            StreamCleanupFence.BeginFence(FRenderCommandFence::ESyncDepth::RHIThread);
            StreamCleanup = EStreamCleanup::WaitingForRenderFence;
            return false;
        case EStreamCleanup::WaitingForRenderFence:
            if (StreamCleanupFence.IsFenceComplete())
            {
                // The engine collects deferred render deletions at frame end and
                // destroys the previous frame's collection after the thread sync.
                FirstSafeLoadFrame = GFrameCounter + 2;
                StreamCleanup = EStreamCleanup::WaitingForFrameCleanup;
            }
            return false;
        case EStreamCleanup::WaitingForFrameCleanup:
            return GFrameCounter >= FirstSafeLoadFrame && !IsAsyncLoading();
    }
    return false;
}
#endif

bool AJXSeamlessWorld::RequestSwitch(APlayerController* Controller, TSoftObjectPtr<UWorld> Destination)
{
    if (AJXRhythmStage::IsRhythmWorld(GetWorld())) return false;
    if (!IsReady())
    {
        UE_LOG(LogTemp, Warning, TEXT("JX seamless: switch rejected; manager is not ready (state=%d)"), static_cast<int32>(State));
        return false;
    }
    const int32 Index = FindMapIndex(Destination);
    APawn* Pawn = IsValid(Controller) ? Controller->GetPawn() : nullptr;
    UWorld* World = GetWorld();
    if (!World || !IsValid(Controller) || Controller->GetWorld() != World || !IsValid(Pawn) || Pawn->GetLevel() != World->PersistentLevel ||
        !StreamedLevels.IsValidIndex(Index) || !IsValid(StreamedLevels[Index]) ||
        (!PLATFORM_ANDROID && !StreamedLevels[Index]->GetLoadedLevel()) ||
        !StreamedLevels.IsValidIndex(ActiveIndex) || !IsLevelReady(ActiveIndex))
    {
        UE_LOG(LogTemp, Warning, TEXT("JX seamless: switch rejected; invalid target, persistent pawn or loaded level"));
        return false;
    }
    if (Index == ActiveIndex)
    {
        UE_LOG(LogTemp, Display, TEXT("JX seamless: requested world is already active"));
        return true;
    }
    if (AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn)) Player->PrepareForStreamedWorldSwitch();
    SwitchingController = Controller;
    RequestLocation = Pawn->GetActorLocation();
    RequestRotation = Controller->GetControlRotation();
    TargetIndex = Index;
    SetState(EJXSeamlessWorldState::Switching);
    StreamedLevels[ActiveIndex]->SetShouldBeVisible(false);
    if (PLATFORM_ANDROID)
        StreamedLevels[ActiveIndex]->SetShouldBeLoaded(false);
    else StreamedLevels[TargetIndex]->SetShouldBeVisible(true);
    UE_LOG(LogTemp, Display, TEXT("JX seamless: visibility switch requested %s -> %s"), *PackageName(WorldMaps[ActiveIndex]), *PackageName(WorldMaps[TargetIndex]));
    return true;
}

void AJXSeamlessWorld::BeginRollback(const TCHAR* Reason)
{
    UE_LOG(LogTemp, Warning, TEXT("JX seamless: reverting visibility switch: %s"), Reason);
    if (!StreamedLevels.IsValidIndex(ActiveIndex) || !IsValid(StreamedLevels[ActiveIndex]))
    { Fail(TEXT("source level unavailable during rollback")); return; }
    if (StreamedLevels.IsValidIndex(TargetIndex) && IsValid(StreamedLevels[TargetIndex]))
    {
        StreamedLevels[TargetIndex]->SetShouldBeVisible(false);
        if (PLATFORM_ANDROID) StreamedLevels[TargetIndex]->SetShouldBeLoaded(false);
    }
    if (!PLATFORM_ANDROID) StreamedLevels[ActiveIndex]->SetShouldBeVisible(true);
    SetState(EJXSeamlessWorldState::Restoring);
}

void AJXSeamlessWorld::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    // Android can suspend the game with an initialized world while the headset is asleep.
    StateElapsedSeconds += FMath::Min(DeltaSeconds, .25f);
    const float VisibilityTimeout = FMath::Max(PLATFORM_ANDROID ? 35.f : .5f, SwitchTimeoutSeconds);
    if (State == EJXSeamlessWorldState::Prewarming || State == EJXSeamlessWorldState::ActivatingInitial) HoldInitialPlayer();
    if (State == EJXSeamlessWorldState::Prewarming)
    {
        const int32 ExpectedStreamCount = AJXRhythmStage::IsRhythmWorld(GetWorld()) ? 1 : WorldMaps.Num();
        if (StreamedLevels.Num() != ExpectedStreamCount || (bUseIndependentPreviews &&
            (!IsValid(PreviewSubsystem) || PreviewWorlds.Num() != ExpectedStreamCount)))
        { Fail(TEXT("prewarm resources incomplete")); return; }
        bool bAllReady = true;
        const int32 PreloadedCount = PLATFORM_ANDROID ? 1 : StreamedLevels.Num();
        for (int32 Index = 0; Index < PreloadedCount; ++Index)
        {
            ULevelStreamingDynamic* Level = StreamedLevels[Index];
            if (!IsValid(Level) || Level->GetLevelStreamingState() == ELevelStreamingState::FailedToLoad)
            { Fail(TEXT("world preload failed")); return; }
            bAllReady &= Level->GetLoadedLevel() != nullptr && !Level->IsLevelVisible();
            if (bUseIndependentPreviews)
            {
                bool bPreviewFailed = false;
                bAllReady &= PreviewSubsystem->PollWorld(PreviewWorlds[Index], bPreviewFailed);
                if (bPreviewFailed) { Fail(TEXT("preview preload failed")); return; }
            }
        }
        if (bAllReady)
        {
            UE_LOG(LogTemp, Display, TEXT("JX seamless: prewarm complete in %.2f ms"), StateElapsedSeconds * 1000.0);
            TargetIndex = 0;
            StreamedLevels[0]->SetShouldBeVisible(true);
            SetState(EJXSeamlessWorldState::ActivatingInitial);
        }
        else if (StateElapsedSeconds > FMath::Max(1.f, PrewarmTimeoutSeconds)) Fail(TEXT("prewarm timed out"));
        return;
    }
    if (State == EJXSeamlessWorldState::ActivatingInitial)
    {
        if (IsLevelReady(0))
        {
            ActiveIndex = 0;
            TargetIndex = INDEX_NONE;
            RestoreInitialPlayer();
            SetState(EJXSeamlessWorldState::Ready);
            UE_LOG(LogTemp, Display, TEXT("JX seamless: reality is visible; player movement restored"));
        }
        else if (StateElapsedSeconds > VisibilityTimeout) Fail(TEXT("initial reality visibility timed out"));
        return;
    }
    if (State == EJXSeamlessWorldState::Switching)
    {
        ULevelStreamingDynamic* Old = StreamedLevels.IsValidIndex(ActiveIndex) ? StreamedLevels[ActiveIndex].Get() : nullptr;
        ULevelStreamingDynamic* New = StreamedLevels.IsValidIndex(TargetIndex) ? StreamedLevels[TargetIndex].Get() : nullptr;
        if (!IsValid(Old) || !IsValid(New) || New->GetLevelStreamingState() == ELevelStreamingState::FailedToLoad)
        { BeginRollback(TEXT("target level invalid or failed")); return; }
#if PLATFORM_ANDROID
        if (!New->ShouldBeLoaded() && IsUnloaded(Old) && CanLoadAfterStreamCleanup())
        {
            UE_LOG(LogTemp, Display, TEXT("JX seamless: stream purge and render cleanup complete, loading %s"),
                *PackageName(WorldMaps[TargetIndex]));
            New->SetShouldBeLoaded(true);
            New->SetShouldBeVisible(true);
        }
#endif
        if (New->IsLevelVisible() && !Old->IsLevelVisible())
        {
            const int32 Completed = TargetIndex;
            const double ElapsedMs = StateElapsedSeconds * 1000.0;
            if (APlayerController* PC = SwitchingController.Get())
                if (APawn* Pawn = PC->GetPawn())
                {
                    if (AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn)) Player->bSuppressPortalUntilClear = true;
                    UE_LOG(LogTemp, Display, TEXT("JX seamless: switch settled in %.2f ms; player moved %.2f cm, view yaw changed %.2f deg"),
                        ElapsedMs, FVector::Dist(RequestLocation, Pawn->GetActorLocation()),
                        FMath::Abs(FRotator::NormalizeAxis(PC->GetControlRotation().Yaw - RequestRotation.Yaw)));
                }
            ActiveIndex = Completed;
            TargetIndex = INDEX_NONE;
            SwitchingController.Reset();
            SetState(EJXSeamlessWorldState::Ready);
            OnSwitchFinished.Broadcast(FName(*PackageName(WorldMaps[Completed])), true);
        }
        else if (StateElapsedSeconds > VisibilityTimeout) BeginRollback(TEXT("visibility switch timed out"));
        return;
    }
    if (State == EJXSeamlessWorldState::Restoring)
    {
        ULevelStreamingDynamic* Old = StreamedLevels.IsValidIndex(ActiveIndex) ? StreamedLevels[ActiveIndex].Get() : nullptr;
        ULevelStreamingDynamic* FailedTarget = StreamedLevels.IsValidIndex(TargetIndex) ? StreamedLevels[TargetIndex].Get() : nullptr;
#if PLATFORM_ANDROID
        if (IsValid(Old) && !Old->ShouldBeLoaded() && IsUnloaded(Old) && IsUnloaded(FailedTarget) && CanLoadAfterStreamCleanup())
        {
            UE_LOG(LogTemp, Display, TEXT("JX seamless: stream purge and render cleanup complete, restoring %s"),
                *PackageName(WorldMaps[ActiveIndex]));
            Old->SetShouldBeLoaded(true);
            Old->SetShouldBeVisible(true);
        }
#endif
        if (IsValid(Old) && Old->ShouldBeLoaded() && Old->IsLevelVisible() && (!IsValid(FailedTarget) || !FailedTarget->IsLevelVisible()))
        {
            const FName FailedName = WorldMaps.IsValidIndex(TargetIndex) ? FName(*PackageName(WorldMaps[TargetIndex])) : NAME_None;
            if (APlayerController* PC = SwitchingController.Get())
                if (AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(PC->GetPawn())) Player->bSuppressPortalUntilClear = true;
            TargetIndex = INDEX_NONE;
            SwitchingController.Reset();
            SetState(EJXSeamlessWorldState::Ready);
            UE_LOG(LogTemp, Warning, TEXT("JX seamless: source level restored after failed switch"));
            OnSwitchFinished.Broadcast(FailedName, false);
        }
        else if (StateElapsedSeconds > VisibilityTimeout) Fail(TEXT("source level restoration timed out"));
    }
}

void AJXSeamlessWorld::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
#if PLATFORM_ANDROID
    FCoreUObjectDelegates::GarbageCollectComplete.Remove(GarbageCollectCompleteHandle);
#endif
    RestoreInitialPlayer();
    // Main world owns its streaming level objects. On normal root teardown the
    // engine unloads them; on explicit manager removal ask for removal too.
    if (EndPlayReason == EEndPlayReason::Destroyed)
        for (ULevelStreamingDynamic* Level : StreamedLevels)
            if (IsValid(Level)) { Level->SetShouldBeVisible(false); Level->SetShouldBeLoaded(false); Level->SetIsRequestingUnloadAndRemoval(true); }
    Super::EndPlay(EndPlayReason);
}
