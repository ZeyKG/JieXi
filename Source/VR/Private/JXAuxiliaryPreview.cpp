#include "JXAuxiliaryPreview.h"
#include "PreviewScene.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "JXPortal.h"
#include "JXStabilityCore.h"
#include "BWBallEmitter.h"
#include "Misc/PackageName.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_EDITOR
#include "UObject/Linker.h"
#include "UObject/Package.h"
#endif

struct FJXAuxiliaryPreviewEntry
{
    TUniquePtr<FPreviewScene> Scene;
    TStrongObjectPtr<ULevelStreamingDynamic> Stream;
    uint64 LastPumpedFrame = MAX_uint64;
    bool bCaptureLightingUpdated = false;
    bool bFailed = false;
};

struct FJXAuxiliaryPreviewCache
{
    TMap<FString, TUniquePtr<FJXAuxiliaryPreviewEntry>> Entries;
};

UJXAuxiliaryPreviewSubsystem::UJXAuxiliaryPreviewSubsystem() = default;
UJXAuxiliaryPreviewSubsystem::~UJXAuxiliaryPreviewSubsystem() = default;

void UJXAuxiliaryPreviewSubsystem::Deinitialize()
{
#if WITH_EDITOR
    // Streamed preview instances read the authored .umap through separately
    // named /Temp packages. CleanupWorld alone leaves those loaders attached
    // in the editor, so saving the authored map after PIE fails with Windows
    // sharing violation 32. Release only this cache's loaded package readers
    // while the streamed levels are still alive; keep the authored map intact.
    if (Cache)
    {
        TArray<UObject*> PreviewPackages;
        for (const auto& Pair : Cache->Entries)
        {
            const FJXAuxiliaryPreviewEntry* Entry = Pair.Value.Get();
            ULevelStreamingDynamic* Stream = Entry ? Entry->Stream.Get() : nullptr;
            ULevel* Level = IsValid(Stream) ? Stream->GetLoadedLevel() : nullptr;
            if (IsValid(Level)) PreviewPackages.AddUnique(Level->GetOutermost());
        }
        if (!PreviewPackages.IsEmpty())
        {
            ResetLoaders(PreviewPackages);
            UE_LOG(LogTemp, Display, TEXT("JX auxiliary preview: released %d map readers at session shutdown"), PreviewPackages.Num());
        }
    }
#endif
    // FPreviewScene teardown in UE 5.8 can force global GC. This cache is
    // released on GameInstance shutdown, never on ordinary portal EndPlay.
    Cache.Reset();
    Super::Deinitialize();
}

UWorld* UJXAuxiliaryPreviewSubsystem::AcquireWorld(const TSoftObjectPtr<UWorld>& Destination)
{
    if (!IsInGameThread() || !GEngine || Destination.IsNull()) return nullptr;
    const FString PackageName = UWorld::RemovePIEPrefix(Destination.ToSoftObjectPath().GetLongPackageName());
    if (PackageName.IsEmpty()) return nullptr;
    if (!Cache) Cache = MakeShared<FJXAuxiliaryPreviewCache>();
    if (const TUniquePtr<FJXAuxiliaryPreviewEntry>* Found = Cache->Entries.Find(PackageName))
        return (*Found && !(*Found)->bFailed && (*Found)->Scene) ? (*Found)->Scene->GetWorld() : nullptr;

    TUniquePtr<FJXAuxiliaryPreviewEntry> Entry = MakeUnique<FJXAuxiliaryPreviewEntry>();
    FPreviewScene::ConstructionValues Options;
    Options.SetEditor(false).SetCreateDefaultLighting(false).SetCreatePhysicsScene(false)
           .SetForceMipsResident(false).SetTransactional(false).AllowAudioPlayback(false);
    Entry->Scene = MakeUnique<FPreviewScene>(Options);
    UWorld* AuxWorld = Entry->Scene->GetWorld();
    if (!AuxWorld || !AuxWorld->Scene)
    {
        UE_LOG(LogTemp, Error, TEXT("JX auxiliary preview: unable to create scene for %s"), *PackageName);
        Entry->bFailed = true;
        Cache->Entries.Add(PackageName, MoveTemp(Entry));
        return nullptr;
    }
    bool bAccepted = false;
    // Empty override gives each streamed instance a unique package name. Using
    // the on-disk package path avoids referencing the editor's PIE duplicate.
    const FString ObjectPath = PackageName + TEXT(".") + FPackageName::GetShortName(PackageName);
    const TSoftObjectPtr<UWorld> Source{FSoftObjectPath(ObjectPath)};
    ULevelStreamingDynamic* Stream = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(
        AuxWorld, Source, FVector::ZeroVector, FRotator::ZeroRotator, bAccepted, FString(), nullptr, true);
    if (!bAccepted || !Stream)
    {
        UE_LOG(LogTemp, Error, TEXT("JX auxiliary preview: load request rejected for %s"), *PackageName);
        Entry->bFailed = true;
        Cache->Entries.Add(PackageName, MoveTemp(Entry));
        return nullptr;
    }
    Entry->Stream.Reset(Stream);
    Cache->Entries.Add(PackageName, MoveTemp(Entry));
    UE_LOG(LogTemp, Display, TEXT("JX auxiliary preview: asynchronous load requested for %s"), *PackageName);
    return AuxWorld;
}

bool UJXAuxiliaryPreviewSubsystem::PollWorld(UWorld* PreviewWorld, bool& bOutFailed)
{
    bOutFailed = false;
    if (!IsInGameThread() || !Cache || !IsValid(PreviewWorld)) { bOutFailed = true; return false; }
    for (const TPair<FString, TUniquePtr<FJXAuxiliaryPreviewEntry>>& Pair : Cache->Entries)
    {
        FJXAuxiliaryPreviewEntry* Entry = Pair.Value.Get();
        if (!Entry || !Entry->Scene || Entry->Scene->GetWorld() != PreviewWorld) continue;
        ULevelStreamingDynamic* Stream = Entry->Stream.Get();
        if (!IsValid(Stream)) { bOutFailed = true; return false; }
        // No FlushLevelStreaming, no BeginPlay and no gameplay tick. UE async
        // loading performs IO; this advances visibility at most once per frame.
        if (Entry->LastPumpedFrame != GFrameCounter)
        {
            Entry->LastPumpedFrame = GFrameCounter;
            PreviewWorld->UpdateLevelStreaming();
        }
        if (Stream->GetLevelStreamingState() == ELevelStreamingState::FailedToLoad)
        {
            bOutFailed = true;
            UE_LOG(LogTemp, Error, TEXT("JX auxiliary preview: failed to load %s"), *Pair.Key);
            return false;
        }
        if (!Stream->GetLoadedLevel() || !Stream->IsLevelVisible()) return false;
        if (!Entry->bCaptureLightingUpdated)
        {
            Entry->Scene->UpdateCaptureContents();
            Entry->bCaptureLightingUpdated = true;
        }
        return true;
    }
    bOutFailed = true;
    return false;
}

UJXAuxiliaryPreviewComponent::UJXAuxiliaryPreviewComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

bool UJXAuxiliaryPreviewComponent::BeginLoad(const TSoftObjectPtr<UWorld>& Destination, UTextureRenderTarget2D* InTarget)
{
    if (!IsInGameThread() || !IsRegistered() || !IsValid(InTarget) || Destination.IsNull()) return false;
    Shutdown();
    bFailed = false;
    UWorld* MainWorld = GetWorld();
    UGameInstance* GI = MainWorld ? MainWorld->GetGameInstance() : nullptr;
    Manager = GI ? GI->GetSubsystem<UJXAuxiliaryPreviewSubsystem>() : nullptr;
    if (!IsValid(Manager)) { bFailed = true; return false; }
    Target = InTarget;
    PreviewWorld = Manager->AcquireWorld(Destination);
    if (!IsValid(PreviewWorld)) { bFailed = true; return false; }
    SetComponentTickEnabled(true);
    return true;
}

void UJXAuxiliaryPreviewComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (bFailed || IsValid(Capture)) { SetComponentTickEnabled(false); return; }
    if (!IsValid(Manager) || !IsValid(PreviewWorld) || !IsValid(Target))
    {
        bFailed = true;
        SetComponentTickEnabled(false);
        return;
    }
    bool bLoadFailed = false;
    if (Manager->PollWorld(PreviewWorld, bLoadFailed))
    {
        bFailed = !CreateCapture();
        SetComponentTickEnabled(false);
    }
    else if (bLoadFailed)
    {
        bFailed = true;
        SetComponentTickEnabled(false);
    }
}

bool UJXAuxiliaryPreviewComponent::CreateCapture()
{
    if (!IsValid(PreviewWorld) || !IsValid(Target) || PreviewWorld->HasBegunPlay()) return false;
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    CaptureOwner = PreviewWorld->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
    if (!IsValid(CaptureOwner)) return false;
    Capture = NewObject<USceneCaptureComponent2D>(CaptureOwner, NAME_None, RF_Transient);
    if (!IsValid(Capture)) { CaptureOwner->Destroy(); CaptureOwner = nullptr; return false; }
    Capture->bCaptureEveryFrame = false;
    Capture->bCaptureOnMovement = false;
    Capture->CaptureSource = SCS_FinalColorLDR;
    Capture->TextureTarget = Target;
    CaptureOwner->AddInstanceComponent(Capture);
    Capture->RegisterComponentWithWorld(PreviewWorld);

    for (TActorIterator<AActor> It(PreviewWorld); It; ++It)
    {
        AActor* Actor = *It;
        bool bHide = Actor->IsA<AJXPortal>() || Actor->ActorHasTag(TEXT("JX_PortalReferenceFrame"));
        if (const AJXStabilityCore* Core = Cast<AJXStabilityCore>(Actor))
            bHide |= Core->bHideWhileLocked && IsValid(Core->RequiredEnemy);
        for (const FName& Tag : Actor->Tags) bHide |= Tag.ToString().StartsWith(TEXT("JX_Preview"));
        if (bHide) Capture->HideActorComponents(Actor, true);
    }
    UE_LOG(LogTemp, Display, TEXT("JX auxiliary preview: real static destination scene ready"));
    return Capture->GetWorld() == PreviewWorld;
}

bool UJXAuxiliaryPreviewComponent::IsReady() const
{
    return !bFailed && IsValid(PreviewWorld) && IsValid(Capture) && Capture->GetWorld() == PreviewWorld;
}

void UJXAuxiliaryPreviewComponent::Shutdown()
{
    SetComponentTickEnabled(false);
    if (IsValid(Capture)) Capture->DestroyComponent();
    if (IsValid(CaptureOwner)) CaptureOwner->Destroy();
    Capture = nullptr;
    CaptureOwner = nullptr;
    Target = nullptr;
    PreviewWorld = nullptr;
    Manager = nullptr;
}

void UJXAuxiliaryPreviewComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    Shutdown();
    Super::EndPlay(EndPlayReason);
}
