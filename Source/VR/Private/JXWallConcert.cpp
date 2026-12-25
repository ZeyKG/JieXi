#include "JXWallConcert.h"
#include "JXPanelTouch.h"
#include "JXCityTrial.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "JXOpeningSession.h"
#if WITH_JX_PICO_ROOM_SCENE
#include "PipelineStateCache.h"
#endif
#if PLATFORM_ANDROID
#include "JXOpenXR.h"
#include "IXRTrackingSystem.h"
#include "JXMobileCubeFlow.h"
#include "Engine/StaticMeshActor.h"
#include "Misc/PackageName.h"
#include "HeadMountedDisplayFunctionLibrary.h"
#endif
#include "JXPulseLibrary.h"
#include "JXPulseScore.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Engine/GameInstance.h"
#include "WristUI/JXWristUI.h"
#include "JXTitleTouch.h"
#include "JXRiftSelect.h"
#include "JXThunderGlove.h"
#include "Async/Async.h"
#include "JXAstralEyeSky.h"
#include "JXAstralOculusSwarm.h"
#include "JXAstralSceneTransition.h"
#include "JXCityHandPhase.h"
#include "JXCityCarThrow.h"
#include "JXWallScore.h"
#include "JXWallPlayerController.h"
#include "Algo/Count.h"
#include "AudioMixerBlueprintLibrary.h"
#include "Components/BoxComponent.h"
#include "Components/WidgetComponent.h"
#include "Misc/App.h"
#include "JXWallAudio.h"
#include "JXPulsePlayerStart.h"
#include "JXFractureRoom.h"
#include "BWBallEmitter.h"
#include "JXPortal.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/LightComponentBase.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "TimerManager.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Sound/SoundBase.h"
#include "UnrealClient.h"
#include "UObject/ConstructorHelpers.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogJXCombatSfx, Log, All);

struct FJXPulseImport
{
    TSharedPtr<FJXWallTrack,ESPMode::ThreadSafe> Data;
    FString Error;
    std::atomic<float> Progress{0.f};
    std::atomic<bool> Done{false};
};

namespace
{
TConstArrayView<FKey> TitleConfirmKeys()
{
    static const FKey Keys[] = {
        EKeys::Enter, EKeys::SpaceBar, EKeys::LeftMouseButton,
        EKeys::Gamepad_FaceButton_Bottom, EKeys::Gamepad_Special_Right,
        FKey(TEXT("PICO_Right_A_Click")), FKey(TEXT("OculusTouch_Right_A_Click")),
        FKey(TEXT("JXFocus3_Right_A_Click"))
    };
    return MakeArrayView(Keys);
}

FString MusicFile(const FString& Name)
{
    return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("RhythmRoom"), Name);
}
FString FixedWaveFile(const FString& Name)
{
    if(!FPaths::IsRelative(Name)) return Name;
    FString Relative=Name;
    FPaths::NormalizeFilename(Relative);
#if PLATFORM_ANDROID
    if(Relative.StartsWith(TEXT("Saved/JXV7Music/Playback/")))
        return FPaths::ProjectDir()/TEXT("External/JXMobile/Playback")/
            (Relative.Contains(TEXT("FAITHLESS"))?TEXT("City.wav"):TEXT("Astral.wav"));
#endif
    return Relative.StartsWith(TEXT("Saved/"))?FPaths::Combine(FPaths::ProjectDir(),Relative):MusicFile(Relative);
}
FString PickWav(FString& Error)
{
#if WITH_EDITOR && !UE_BUILD_SHIPPING
    // Exercise the normal import after confirmation without blocking offscreen QA on a modal dialog.
    if (FParse::Param(FCommandLine::Get(), TEXT("game")) &&
        (FParse::Param(FCommandLine::Get(), TEXT("JXRiftQA")) ||
         (FParse::Param(FCommandLine::Get(), TEXT("Unattended")) && FParse::Param(FCommandLine::Get(), TEXT("JXSongMenuQA")))))
    {
        FString Fixture;
        FParse::Value(FCommandLine::Get(),TEXT("JXRiftWav="),Fixture);
        return Fixture;
    }
#endif
#if PLATFORM_WINDOWS
    if (FSlateApplication::IsInitialized())
    {
        FSlateApplication& Slate = FSlateApplication::Get();
        TArray<WCHAR> Buffer;
        Buffer.SetNumZeroed(32768);
        OPENFILENAMEW Dialog{};
        Dialog.lStructSize = sizeof(Dialog);
        Dialog.hwndOwner = (HWND)Slate.FindBestParentWindowHandleForDialogs(nullptr);
        Dialog.lpstrFile = Buffer.GetData();
        Dialog.nMaxFile = Buffer.Num();
        Dialog.lpstrTitle = L"Select local rhythm track";
        Dialog.lpstrFilter = L"WAV audio (*.wav)\0*.wav\0\0";
        Dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
        Slate.ExternalModalStart();
        const bool bPicked = ::GetOpenFileNameW(&Dialog) != 0;
        const uint32 Code = bPicked ? 0 : ::CommDlgExtendedError();
        Slate.ExternalModalStop();
        if (bPicked) return FString(Buffer.GetData());
        if (Code) Error = FString::Printf(TEXT("File picker error 0x%X"),Code);
        return {};
    }
#endif
#if PLATFORM_ANDROID
    // App-owned drop folder, no access to shared media or other applications.
    const FString Folder=FPaths::ProjectSavedDir()/TEXT("JXV7Music/Import");
    IFileManager& Files=IFileManager::Get();
    Files.MakeDirectory(*Folder,true);
    TArray<FString> Mixes;
    Files.FindFiles(Mixes,*Folder,TEXT("wav"));
    if(!Mixes.IsEmpty())
    {
        Mixes.Sort([&](const FString& A,const FString& B)
        {
            const auto TA=Files.GetTimeStamp(*(Folder/A)),TB=Files.GetTimeStamp(*(Folder/B));
            return TA==TB?A<B:TA>TB;
        });
        return Folder/Mixes[0];
    }
    Error=TEXT("请将 WAV 放入 Saved/JXV7Music/Import，将读取最新一首");
#else
    Error = TEXT("Local file selection requires a Windows desktop.");
#endif
    return {};
}
}

AJXWallPawn::AJXWallPawn()
{
    PrimaryActorTick.bCanEverTick = true;
    Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("RoomEye"));
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Body")));
    Camera->SetupAttachment(RootComponent);
#if PLATFORM_ANDROID
    // XR supplies the head pose. A second controller rotation would
    // replace it in UCameraComponent::GetCameraView after HandleXRCamera.
    Camera->bLockToHmd=true;
    Camera->bUsePawnControlRotation=false;
    bUseControllerRotationYaw=false;
    bUseControllerRotationPitch=false;
    bUseControllerRotationRoll=false;
#else
    Camera->SetRelativeLocation(FVector(0,0,154));
    Camera->bUsePawnControlRotation = true;
#endif
    Camera->FieldOfView = 96.f;
}
void AJXWallPawn::Tick(float Dt)
{
    Super::Tick(Dt);
#if !PLATFORM_ANDROID
    if (auto* Mode=GetWorld()->GetAuthGameMode<AJXWallMode>(); Mode && Mode->Concert && Mode->Concert->IsOpeningPlaying()) return;
    APlayerController* PC = Cast<APlayerController>(GetController());
    if (!PC) return;
    FRotator R=PC->GetControlRotation();
    if (!PC->bShowMouseCursor)
    {
        float X=0.f,Y=0.f;
        PC->GetInputMouseDelta(X,Y);
        R.Yaw += X*.18f;
        R.Pitch = FMath::Clamp(FRotator::NormalizeAxis(R.Pitch)+Y*.18f,-65.f,65.f);
        PC->SetControlRotation(R);
    }
    const FVector2D Axes(float(PC->IsInputKeyDown(EKeys::W))-float(PC->IsInputKeyDown(EKeys::S)),
                         float(PC->IsInputKeyDown(EKeys::D))-float(PC->IsInputKeyDown(EKeys::A)));
    if(!Axes.IsNearlyZero())
        if(auto* Mode=GetWorld()->GetAuthGameMode<AJXWallMode>(); Mode && Mode->Concert)
            Mode->Concert->StepPlayer(*this,FRotator(0,R.Yaw,0).RotateVector(FVector(Axes.X,Axes.Y,0)).GetSafeNormal(),Dt);
#endif
}
void AJXWallPawn::SetEyeHeight(float Cm)
{
    StandingEyeHeight=FMath::Clamp(Cm,105.f,205.f);
    SetDodgeOffset(FVector::ZeroVector);
}

void AJXWallPawn::SetDodgeOffset(const FVector& Offset)
{
#if !PLATFORM_ANDROID
    Camera->SetRelativeLocation(FVector(0.,0.,StandingEyeHeight)+GetActorTransform().InverseTransformVectorNoScale(Offset));
#endif
}
AJXWallMode::AJXWallMode()
{
    DefaultPawnClass=AJXWallPawn::StaticClass();
    PlayerControllerClass=AJXWallPlayerController::StaticClass();
    HUDClass=AJXWallHUD::StaticClass();
}
void AJXWallMode::BeginPlay()
{
    Super::BeginPlay();
    const FString Level = UGameplayStatics::GetCurrentLevelName(this, true);
    const bool bCity = Level == TEXT("L_JX_OutdoorCity");
    if (bCity || Level == TEXT("L_JX_OutdoorAstral"))
    {
        // Standalone map play uses the same measured room and music transport as song selection.
        GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this,bCity]()
        {
            UGameplayStatics::OpenLevel(this, TEXT("/Game/BetweenWorlds/Maps/L_JX_WallRoom"), true,
                bCity ? TEXT("JXCityEntry") : TEXT("JXAstralEntry"));
        }));
        return;
    }
    if (TActorIterator<AJXWallConcert> It{GetWorld()}; It) Concert = *It;
    if (!Concert) Concert = GetWorld()->SpawnActor<AJXWallConcert>();
    const bool bCityEntry = GetWorld()->URL.HasOption(TEXT("JXCityEntry"));
    if (bCityEntry || GetWorld()->URL.HasOption(TEXT("JXAstralEntry")))
    {
        GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this,bCityEntry]()
        {
            if (Concert && Concert->SelectTrack(bCityEntry ? 0 : 1)) Concert->RequestRound();
        }));
    }
}
void AJXWallHUD::DrawHUD()
{
    Super::DrawHUD();
    bDrewStereoDamageOverlay = false;
    auto* Mode=GetWorld()->GetAuthGameMode<AJXWallMode>();
    if(Canvas && Mode && Mode->Concert)
    {
        if (!Mode->Concert->IsTitleShowing() && !Mode->Concert->IsOpeningPlaying())
        {
            if (OpeningLayerId) ReleaseOpeningStereo();
        }
        if (Mode->Concert->NeedsCueLayer() && PaintCueLayer(*Mode->Concert))
        {
            if (!bDrewStereoDamageOverlay) HideStereoDamageOverlay();
            return;
        }
        Mode->Concert->Draw(*this,Canvas->ClipX,Canvas->ClipY);
    }
    HideCueLayer(false);
    if (!bDrewStereoDamageOverlay) HideStereoDamageOverlay();
}

AJXWallConcert::AJXWallConcert()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.TickGroup=TG_PostUpdateWork;
    Room=CreateDefaultSubobject<UJXFractureRoom>(TEXT("Room"));
    SetRootComponent(Room);
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> EntranceBody(
        TEXT("/Game/BOSS/B1/DualGun/Entrance/MI_B1_Entrance_Body.MI_B1_Entrance_Body"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> EntranceLeftGun(
        TEXT("/Game/BOSS/B1/DualGun/Entrance/MI_B1_Entrance_LeftGun.MI_B1_Entrance_LeftGun"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> EntranceRightGun(
        TEXT("/Game/BOSS/B1/DualGun/Entrance/MI_B1_Entrance_RightGun.MI_B1_Entrance_RightGun"));
    AstralEntranceVariants = {EntranceBody.Object, EntranceLeftGun.Object, EntranceRightGun.Object};
    Audio=CreateDefaultSubobject<UAudioComponent>(TEXT("Song"));
    Audio->SetupAttachment(Room);
    Audio->bAutoActivate=false;
    Audio->bAllowSpatialization=false;
    Audio->bIsUISound=true;
    InitUIClips();
    const auto LoadCombatSound = [](const TCHAR* Name)
    {
        const FString Path = FString::Printf(TEXT("/Game/Audio/Combat/%s.%s"), Name, Name);
        ConstructorHelpers::FObjectFinder<USoundBase> Sound(*Path);
        return Sound.Object.Get();
    };
    GoodBossHitSounds = {LoadCombatSound(TEXT("S_JX_PunchHit_Good"))};
    PerfectBossHitSounds = {LoadCombatSound(TEXT("S_JX_BossHit_Perfect_01")),
        LoadCombatSound(TEXT("S_JX_BossHit_Perfect_03"))};
    WallBreakSounds = {LoadCombatSound(TEXT("S_JX_WallBreak_01")), LoadCombatSound(TEXT("S_JX_WallBreak_02"))};
    AstralFinaleImpactSounds = {LoadCombatSound(TEXT("S_JX_AstralDeathStorm_01")),
        LoadCombatSound(TEXT("S_JX_AstralDeathStorm_02")), LoadCombatSound(TEXT("S_JX_AstralDeathStorm_03"))};
    AstralFinaleChargeSound = LoadCombatSound(TEXT("S_JX_AstralDeathStorm_Charge"));
    auto* Light=CreateDefaultSubobject<UPointLightComponent>(TEXT("RoomLight"));
    RoomLamp=Light;
    Light->SetupAttachment(Room);
    Light->SetRelativeLocation(FVector(-45,5,225));
    Light->SetIntensity(4600.f);
    Light->SetAttenuationRadius(740.f);
    Light->SetLightColor(FLinearColor(.95f,.91f,.83f));
    Light->SetCastShadows(false);
    Light->SetLightingChannels(false,true,false);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Incoming(TEXT("/Game/BetweenWorlds/Materials/M_JX_CityAccent.M_JX_CityAccent"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> EmitterGlow(TEXT("/Game/BetweenWorlds/Materials/M_JX_GroveAccent.M_JX_GroveAccent"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Counter(TEXT("/Game/BetweenWorlds/Materials/M_JX_AstralAccent.M_JX_AstralAccent"));
    const auto Ball=[&](const TCHAR* Name, UMaterialInterface* Material)
    {
        auto* Part=CreateDefaultSubobject<UStaticMeshComponent>(Name);
        Part->SetupAttachment(Room);
        Part->SetStaticMesh(Sphere.Object);
        Part->SetMaterial(0,Material);
        Part->SetRelativeScale3D(FVector(.17));
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCastShadow(false);
        Part->SetVisibility(false);
        return Part;
    };
    InBall=Ball(TEXT("Incoming"),Incoming.Object);
    ImpactFlash=Ball(TEXT("BossHit"),Incoming.Object);
    ChargeCore=Ball(TEXT("EmitterLight"),EmitterGlow.Object);
    // The logical sphere still drives the hit sweep. Only the heavy diamond is rendered.
    ChargeCore->SetRenderInMainPass(false);
    ChargeCore->SetRenderInDepthPass(false);
    ChargeCore->SetRenderCustomDepth(false);
    ChargeCore->SetCastShadow(false);
    ContactFlash=Ball(TEXT("BarrierContact"),Counter.Object);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    BreachShield=Ball(TEXT("BreachShield"),Counter.Object);
    BreachShield->SetStaticMesh(Cube.Object);
    BreachTrail=Ball(TEXT("BreachTrail"),Incoming.Object);
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> GrayShield(TEXT("/Game/BetweenWorlds/Materials/M_JX_CityBreachGrayShield.M_JX_CityBreachGrayShield"));
    if(GrayShield.Succeeded()) BreachShield->SetMaterial(0,GrayShield.Object);
    const auto Entry=[](const TCHAR* Title,const TCHAR* Wav,const TCHAR* Chart,const TCHAR* Map,float BPM,float Offset)
    {
        FJXRoomSong S;
        S.Title=Title; S.Wav=Wav; S.ChartFile=Chart; S.BPM=BPM; S.Offset=Offset;
        S.World=TSoftObjectPtr<UWorld>(FSoftObjectPath(FString::Printf(TEXT("/Game/BetweenWorlds/Maps/%s.%s"),Map,Map)));
        return S;
    };
    Songs={Entry(TEXT("FAITHLESS / STRLGHT"),TEXT("Saved/JXV7Music/Playback/ES_FAITHLESS - STRLGHT.wav"),
            TEXT("V7/DT_JX_Faithless_EditorSeed.csv"),TEXT("L_JX_OutdoorCity"),91,0),
        Entry(TEXT("Chrome Dreams / Ben Elson"),TEXT("Saved/JXV7Music/Playback/ES_Chrome Dreams - Ben Elson.wav"),
            TEXT("V7/DT_JX_ChromeDreams_EditorSeed.csv"),TEXT("L_JX_OutdoorAstral"),95,0),
        Entry(TEXT("Local WAV"),TEXT(""),TEXT(""),TEXT("wyr"),120,0)};
    for(FJXRoomSong& EntrySong:Songs)EntrySong.bOpeningCounterplay=true;
    Songs[0].ChartGuardLeadSeconds=.140;
    Songs[1].ChartGuardLeadSeconds=.140;
    Songs[0].GuardSuccessSound=LoadCombatSound(TEXT("S_JX_CityGuardSuccess"));
    Songs[1].GuardSuccessSound=LoadCombatSound(TEXT("S_JX_AstralGuardSuccess"));
    Songs[2].GuardSuccessVariants={LoadCombatSound(TEXT("S_JX_WyrGuardSuccess_03")),
        LoadCombatSound(TEXT("S_JX_WyrGuardSuccess_05")), LoadCombatSound(TEXT("S_JX_WyrGuardSuccess_07"))};
    Songs[0].PlayerHurtSounds={LoadCombatSound(TEXT("S_JX_CityPlayerHurt_01")), LoadCombatSound(TEXT("S_JX_CityPlayerHurt_02"))};
    Songs[1].PlayerHurtSounds={LoadCombatSound(TEXT("S_JX_AstralPlayerHurt"))};
    Songs[2].PlayerHurtSounds={LoadCombatSound(TEXT("S_JX_WyrPlayerHurt"))};
    Songs[0].BossVolleyApproach=LoadCombatSound(TEXT("S_JX_CityVolleyApproach"));
    Songs[0].BossVolleyPass=LoadCombatSound(TEXT("S_JX_CityVolleyPass"));
    Songs[1].BossVolleyApproach=LoadCombatSound(TEXT("S_JX_AstralVolleyApproach"));
    Songs[1].BossVolleyPass=LoadCombatSound(TEXT("S_JX_AstralVolleyPass"));
    Songs[2].BossVolleyApproach=LoadCombatSound(TEXT("S_JX_WyrVolleyApproach"));
    Songs[2].BossVolleyPass=LoadCombatSound(TEXT("S_JX_WyrVolleyPass"));
    Songs[0].OutputLeadSeconds=.110f;
    Songs[1].OutputLeadSeconds=.110f;
    // Free play shares one clock for chart audition, rings and judgement.
    // Subtract 30 ms less from mixer time; leave stored PCM marks and manual offsets intact.
    Songs[2].OutputLeadSeconds=.080f;
    Songs[1].GuardianShell=TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Game/BetweenWorlds/Art/SM_JX_AstralArmillary.SM_JX_AstralArmillary")));
}
void AJXWallConcert::PostRegisterAllComponents()
{
    Super::PostRegisterAllComponents();
#if WITH_EDITOR
    if (Room && GetWorld() && GetWorld()->WorldType==EWorldType::Editor && !IsTemplate()) Room->BuildRoom();
#endif
}
void AJXWallConcert::BeginPlay()
{
    Super::BeginPlay();
#if WITH_JX_PICO_ROOM_SCENE
    JXOpenXR::BeginWorldLock();
#elif PLATFORM_ANDROID
    UHeadMountedDisplayFunctionLibrary::SetTrackingOrigin(EHMDTrackingOrigin::LocalFloor);
#endif
    UISoundRandom.Initialize(int32(FPlatformTime::Cycles()));
    LoadCityRewards();
    Room->BuildRoom();
    RiftSelect = MakeShared<FJXRiftSelect>();
    #if !UE_BUILD_SHIPPING
    bQA=GetWorld()->WorldType!=EWorldType::PIE && FParse::Param(FCommandLine::Get(),TEXT("JXWallQA"));
    bTimingQA=GetWorld()->WorldType!=EWorldType::PIE && FParse::Param(FCommandLine::Get(),TEXT("JXWallTimingQA"));
    if(bQA)
    {
        FApp::SetUnfocusedVolumeMultiplier(1.f);
        QAFloor=Room->GetFloor();
        QAFloorPose=QAFloor->GetComponentTransform();
        QAFloorMaterial=QAFloor->GetMaterial(0);
        bQAExpectLoss=FParse::Param(FCommandLine::Get(),TEXT("JXWallQALoss"));
        FParse::Value(FCommandLine::Get(),TEXT("JXWallQARecordAt="),QARecordAt);
        QARecordEnd=QARecordAt+10.;
    }
    #endif
    // The film ends on the title. Do not add a second interactive title screen.
    bTitleActive = false;
    TitleElapsed = 0.f;
    TitleExitElapsed = -1.f;
    Audio->OnAudioPlaybackPercentNative.AddUObject(this,&AJXWallConcert::OnAudioPercent);
    Audio->OnAudioFinishedNative.AddUObject(this,&AJXWallConcert::OnAudioFinish);
    PreparePlayerPresentation();
    if(GetNetMode()!=NM_DedicatedServer && FApp::CanEverRender())
    {
        FActorSpawnParameters Params;
        Params.Owner=this;
        Params.ObjectFlags|=RF_Transient;
        Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        WristUI=GetWorld()->SpawnActor<AJXWristUI>(AJXWristUI::StaticClass(),GetActorTransform(),Params);
        UWorld* World = GetWorld();
        bool bRoomEntry = World->GetMapName().EndsWith(TEXT("L_JX_WallRoom")) &&
            !World->URL.HasOption(TEXT("JXCityEntry")) && !World->URL.HasOption(TEXT("JXAstralEntry"));
#if WITH_EDITOR
        // Existing isolated fixtures start immediately in the selector.
        if (World->WorldType != EWorldType::PIE)
        {
            TArray<FString> Tokens, Switches;
            FCommandLine::Parse(FCommandLine::Get(), Tokens, Switches);
            for (const FString& Flag : Switches)
                if (Flag.StartsWith(TEXT("JX")) && Flag.EndsWith(TEXT("QA"))) bRoomEntry = false;
        }
#endif
        if (bRoomEntry && World->GetGameInstance())
        {
            OpeningSession = World->GetGameInstance()->GetSubsystem<UJXOpeningSession>();
            if (OpeningSession) OpeningSession->Begin(*this);
        }
    }
    UE_LOG(LogTemp,Display,TEXT("JX_V6 room ready map=%s floor=%s"),*GetWorld()->GetMapName(),*GetNameSafe(Room->GetFloor()));
}
bool AJXWallConcert::WristCapturesInput() const
{
    return WristUI && (WristUI->Capture() || WristUI->DialBusy());
}

bool AJXWallConcert::IsOpeningPlaying() const
{
    return OpeningSession && OpeningSession->Blocking();
}

void AJXWallConcert::UpdateLobbyMusic()
{
    if (!OpeningSession || IsOpeningPlaying()) return;
    const bool bEntering = RiftSelect && RiftSelect->Closing() && RiftSelect->ApproachingSong() != INDEX_NONE;
    const bool bMenu = State==EState::Songs || State==EState::Custom || State==EState::Rules || State==EState::CityRewards;
    const bool bListen = bMenu && !bEntering && !bPreview;
    OpeningSession->SetLobby(bListen, bListen ? 1.65f : .54f);
}

void AJXWallConcert::EndPlay(const EEndPlayReason::Type Reason)
{
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
    EndCityProbe();
#endif
#if PLATFORM_ANDROID
    SetStagePerformance(false);
    JXOpenXR::ShowPassthrough(false);
#endif
    // Normal PIE shutdown can bypass the timeline's Back/Discard prompt.
    if (State==EState::ChartAuthor && Song==2 && Track && bCityRecorderDirty)
        SaveChartRecording(true);
    if (OpeningSession) OpeningSession->End();
    OpeningSession = nullptr;
    if(IsValid(WristUI)) WristUI->Destroy();
    WristUI=nullptr;
    StopUIAudio();
    CloseTitle();
    if (RiftSelect) RiftSelect->Leave(*Room, nullptr);
    RiftSelect.Reset();
    if (bCityRewardsDirty) SaveCityRewards();
    CancelPulseImport();
    if(PausedSong)
    {
        PausedSong->OnAudioFinishedNative.RemoveAll(this);
        PausedSong->OnAudioPlaybackPercentNative.RemoveAll(this);
        PausedSong->Stop();
    }
    Audio->OnAudioFinishedNative.RemoveAll(this);
    Audio->OnAudioPlaybackPercentNative.RemoveAll(this);
    StopAudio();
    ClearBreachVolleys();
    ClearAstralDeathFX();
    ResetCityMagePresentation();
    ResetPlayerPresentation();
    Super::EndPlay(Reason);
}
void AJXWallConcert::StopAudio()
{
    Wave=nullptr;
    Audio->Stop();
    Audio->SetPaused(false);
    Audio->SetSound(nullptr);
    bAudioDone=false;
    bAwaitingPCM=false;
    bPreview=false;
}
void AJXWallConcert::CloseTitle()
{
    if (!bTitleActive) return;
    bTitleActive = false;
    TitleTouch.Reset();
    if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
    {
        PC->CurrentMouseCursor = PC->DefaultMouseCursor;
        if (AJXWallHUD* HUD = Cast<AJXWallHUD>(PC->GetHUD())) HUD->ReleaseOpeningStereo();
    }
}

void AJXWallConcert::Menu()
{
    LockedFront.Reset();
    ResetStartPanel();
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
    EndCityProbe();
#endif
    if(PracticeBoard)
    {
        PracticeBoard->SetVisibility(false);
        PracticeBoard->SetSlateWidget(nullptr);
    }
    Practice.Reset();
    ClearUIFocus();
    PreloadRiftStage(INDEX_NONE);
    bRiftRound = false;
    RiftRestoredAt = -1.;
    CloseTitle();
    if (bCityRewardsDirty) SaveCityRewards();
    CancelPulseImport();
    bHistory=false;
    PlayHistory.Empty();
    bPlayerCharts=bChartPicker=bPulseLibrary=bPulseHard=false;
    PulsePreset=INDEX_NONE;
    if (AJXAstralEyeSky* Sky = AstralEyeSky.Get()) Sky->HideForRound();
    ResetAstralPhase(true);
    if (AJXCityHandPhase* Phase = CityHandPhase.Get()) Phase->Reset();
    CityHandPhase.Reset();
    AstralOculus.Reset();
    AstralScene.Reset();
    AstralEyeSky.Reset();
    AstralGroundRoute.Reset();
    ResetAstralReaction();
    StopAudio();
    ResetCityPose();
    ResetCityEffects();
    ResetCityMagePresentation();
    if(Stream){Stream->SetShouldBeVisible(false);Stream->SetIsRequestingUnloadAndRemoval(true);}
    Boss=nullptr; Stream=nullptr; Track.Reset(); Notes.Reset(); ManualBeats.Reset();
    State=EState::Songs; bGuard=false; bWon=false;
    PlayerHP=GetPlayerMaxHP(); BossHP=FMath::Max(1,MaxBossHP); Score=0;
    LastCue=INDEX_NONE; Index=Blocks=Attacks=Misses=0;
    Playhead=LastPCMTime=PostAudioVisualSeconds=0.;
    GuardOn=GuardOff=-100.; bGuardConsumed=false; bTutorialWallMarked=false;
    ResetProjectiles();
    ResetBreach();
    Room->SetAstralFractureEnabled(false);
    Room->SetComponentTickEnabled(true);
    MouseEdges.Reset();AcceptedStamp=-1.;DissolveTime=-10.;
    ChargeCore->SetVisibility(false);ContactFlash->SetVisibility(false);Muzzle=nullptr;
    bPulsePlayerOpened=false;
    PulseChairs.Reset();
    PulseChairAssets.Reset();
    PulseRoute.Reset();
    PulseStrikes.Reset();
    PulsePlaybackClips.Reset();
    PulseWaveMaterials.Reset();
    PulseAttackLibrary=nullptr;
    Room->ResetWalls();
    InBall->SetVisibility(false);
    ImpactFlash->SetVisibility(false);
    Message.Reset();Feedback.Reset();
}
double AJXWallConcert::MinimumBeatGap() const
{
    return GoodSeconds + FMath::Max(GoodSeconds, MinimumCueLead) + .002;
}
double AJXWallConcert::CueLead(int32 NoteIndex) const
{
    const FNote& Note=Notes[NoteIndex];
    const double Desired=Note.Lead>0.?Note.Lead:TelegraphSeconds;
    if(NoteIndex==0 || IsBreachBattle()) return Desired;
    const FNote& Previous=Notes[NoteIndex-1];
    return FMath::Min(Desired,Note.Time-Previous.Time-CueTail(Previous)-.002);
}
double AJXWallConcert::CueEarly(const FNote& Note) const
{
    return Note.Early>0.?Note.Early:GoodSeconds;
}
double AJXWallConcert::CueLate(const FNote& Note) const
{
    return Note.Late>0.?Note.Late:GoodSeconds;
}
FJXPunchTiming AJXWallConcert::GetPunchTiming() const
{
    return {PerfectPunchSeconds, GoodPunchEarlySeconds, GoodPunchLateSeconds};
}
bool AJXWallConcert::ReadFixedChart(bool bPreferManual)
{
    Notes.Reset();
    ManualBeats.Reset();
    const auto LogFixedMix=[this](bool bManual)
    {
        if(!IsCityPrototype())return;
        int32 Singles=0,Doubles=0,Blocks=0,HeavyBlocks=0;
        for(const FNote& Note:Notes)
        {
            if(Note.bHeavyOnly)++HeavyBlocks;
            else if(!Note.Attack)++Blocks;
            else if(Note.Response>Note.Time)++Doubles;
            else ++Singles;
        }
        UE_LOG(LogTemp,Display,TEXT("JX_FIXED chartMix song=%d manual=%d single=%d dual=%d block=%d heavyOnly=%d"),
            Song,bManual,Singles,Doubles,Blocks,HeavyBlocks);
    };
    if(bPreferManual && Song<2)
    {
        FString ManualError;
        if(LoadManualChart(Notes,ManualError)) { SpaceBreachChart(Notes); LogFixedMix(true); return true; }
        if(!ManualError.IsEmpty())
        {
            Message=MoveTemp(ManualError);
            return false;
        }
    }
    const FJXRoomSong& Selection=Songs[Song];
    const bool bRetimeGuard=IsBreachBattle() && Selection.ChartGuardLeadSeconds>0. &&
        FMath::IsFinite(Selection.ChartGuardLeadSeconds);
    const double TrackEnd=Track->Seconds();
    const double GuardLead=GuardPerfectLead();
    const auto RetimeGuardArrival=[&](double AuthoredArrival)
    {
        if(!bRetimeGuard)return AuthoredArrival;
        const double Press=FMath::Max(0.,AuthoredArrival-Selection.ChartGuardLeadSeconds);
        return FMath::Min(TrackEnd,Press+GuardLead);
    };
    const auto AuthoredGuardBeat=[&](double AuthoredArrival)
    {
        return bRetimeGuard?FMath::Max(0.,AuthoredArrival-Selection.ChartGuardLeadSeconds):GuardPerfectCueTime(AuthoredArrival);
    };
    const FString ChartPath=MusicFile(Selection.ChartFile);
    UDataTable* Table=Selection.Score.LoadSynchronous();
    if(Selection.Score.IsNull() && !Selection.ChartFile.IsEmpty())
    {
        FString CSV;
        const int64 Bytes=IFileManager::Get().FileSize(*ChartPath);
        if(Bytes<=0 || Bytes>1024*1024 || !FFileHelper::LoadFileToString(CSV,*ChartPath))
        {
            Message=FString::Printf(TEXT("Unable to read score CSV: %s"),*Selection.ChartFile);
            return false;
        }
        Table=NewObject<UDataTable>(this,NAME_None,RF_Transient);
        Table->RowStruct=FJXWallScoreRow::StaticStruct();
        Table->bIgnoreMissingFields=!IsBreachBattle();
        const TArray<FString> Problems=Table->CreateTableFromCSVString(CSV);
        if(!Problems.IsEmpty())
        {
            Message=Problems[0];
            return false;
        }
    }
    TArray<FJXWallScoreRow> Rows;
    const FJXWallScoreLimits Limits{0.,IsBreachBattle()?.15:.4,0.,Selection.Offset};
    if(!FJXWallScore::Read(Table,Track->Seconds(),Rows,Message,Limits)) return false;
    TArray<FNote> Validated;
    Validated.Reserve(Rows.Num());
    int32 PreviousPunch=INDEX_NONE;
    for(const FJXWallScoreRow& Row:Rows)
    {
        const bool bStandalone=Row.ResponseTimeSeconds==0. && Row.ResponseReferenceId.IsEmpty();
        FNote Note{Row.TimeSeconds,Row.Action==EJXWallAction::Punch,INDEX_NONE,0.f,0.f,
            Row.CueId,Row.ReferenceId,Row.LeadSeconds,Row.EarlySeconds,Row.LateSeconds,
            bStandalone?0.:Row.ResponseTimeSeconds+Selection.Offset,Row.ResponseReferenceId};
        const double Lead=Note.Lead>0.?Note.Lead:TelegraphSeconds;
        const double NeededLead=FMath::Max(CueEarly(Note),double(MinimumCueLead));
        if(!FMath::IsFinite(Note.Lead) || Note.Lead<0. || Note.Lead>2. ||
            !FMath::IsFinite(Note.Early) || Note.Early<0. || Note.Early>.32 ||
            !FMath::IsFinite(Note.Late) || Note.Late<0. || Note.Late>.32 ||
            Lead<NeededLead || (!Row.Direction.IsEmpty() && !Row.Direction.Equals(TEXT("Auto"),ESearchCase::IgnoreCase)))
        {
            Message=FString::Printf(TEXT("Score cue %s has invalid timing or direction."),*Note.Id.ToString());
            return false;
        }
        if(!IsBreachBattle() && (Validated.IsEmpty()?Note.Time<Lead:
            Note.Time-Validated.Last().Time<CueTail(Validated.Last())+NeededLead+.002))
        {
            Message=FString::Printf(TEXT("Score cue %s needs more time for its warning."),*Note.Id.ToString());
            return false;
        }
        if(Note.Attack)
        {
            if(IsBreachBattle() && !(IsCityPrototype() && bStandalone) && (!FMath::IsFinite(Note.Response) || Note.Response<Note.Time+1.13 ||
                Note.Response>Note.Time+3. || Note.Response>=Track->Seconds() || Note.ResponseReferenceId.IsEmpty()))
            {
                Message=FString::Printf(TEXT("Score cue %s needs a musical heavy impact after its shot window."),*Note.Id.ToString());
                return false;
            }
            if(Validated.IsValidIndex(PreviousPunch))
            {
                const FNote& Previous=Validated[PreviousPunch];
                const double Separation=CueLate(Previous)+CueEarly(Note)+.04;
                if(Note.Time-Previous.Time<Separation)
                {
                    Message=FString::Printf(TEXT("Score attacks %s and %s need %.3f s between them."),
                        *Previous.Id.ToString(),*Note.Id.ToString(),Separation);
                    return false;
                }
            }
            PreviousPunch=Validated.Num();
            if(Note.Response>Note.Time)
            {
                Note.ResponseBeat=AuthoredGuardBeat(Note.Response);
                Note.Response=RetimeGuardArrival(Note.Response);
            }
        }
        else
        {
            Note.DefenseBeat=AuthoredGuardBeat(Note.Time);
            Note.Time=RetimeGuardArrival(Note.Time);
        }
        Validated.Add(Note);
    }
    if(bRetimeGuard)Validated.StableSort([](const FNote& A,const FNote& B){return A.Time<B.Time;});
    Notes=MoveTemp(Validated);
    if(bPreferManual)SpaceBreachChart(Notes);
    LogFixedMix(false);
    const FString ScoreSource=Selection.Score.IsNull()?Selection.ChartFile:Selection.Score.ToString();
    UE_LOG(LogTemp,Display,TEXT("JX_V70 score source=%s rows=%d offset=%.6f first=%.6f last=%.6f"),
        *ScoreSource,Notes.Num(),Selection.Offset,Notes[0].Time,Notes.Last().Time);
    return true;
}
bool AJXWallConcert::MakeCustomChart(bool UseEdits)
{
    Notes.Reset();
    ManualBeats.Reset();
    PulseBeatTimes.Reset();
    if(!Track) return false;
    double Offset=0.;
    TArray<FJXWallNote> Generated;
    TOptional<double> Override;
    if(bManualOffset) Override=LocalOffset;
    const double GuardAdvance=GuardPerfectLead();
    FJXWallChartLimits Limits;
    Limits.MinimumLead=TelegraphSeconds;
    Limits.MinimumCueGap=MinimumBeatGap();
    Limits.EndMargin=FMath::Max(.28,GuardAdvance+.02);
    const bool bPulse=IsPulseGroveStage();
    if (bPulse)
    {
        const double SwordLead=PulseSwordMaxTravelSeconds+PulseSwordWindupSeconds;
        Limits.MinimumLead=FMath::Max(18.1,PulseFreeBreakSeconds+FMath::Max(ReactionPreviewSeconds,SwordLead));
        Limits.MinimumCueGap=.49;
        Limits.bHard=bPulseHard;
        Limits.PulseTail=GetPunchTiming().Late+DoubleContactReserve;
        Limits.HeavyGap=Limits.PulseTail+MinimumBluePreviewSeconds+ActionSwitchSeconds+.02;
        Limits.EndMargin=FMath::Max(.65,Limits.PulseTail);
    }
    const bool bReady=bPulse
        ? JXWallAudio::PulseChart(*Track,Override,Generated,PulseBeatTimes,Offset,Message,Limits)
        : JXWallAudio::Chart(*Track,LocalBPM,Override,Generated,Offset,Confidence,Message,Limits);
    LocalOffset=Offset;
    if(!bReady)return false;
    if(bPulse)
    {
        const auto& Clock=Track->Pulse.Beats.empty()?Track->Pulse.Onsets:Track->Pulse.Beats;
        const FJXWallNote* GuardNote=Generated.FindByPredicate([](const FJXWallNote& N){return !N.bAttack;});
        const double Anchor=PulsePreset!=INDEX_NONE?Track->Pulse.GuardAnchor:
            (GuardNote && !Clock.empty()?GuardNote->Time-Offset+Clock.front().Time:Track->Seconds());
        // A movable gap between the actual cues, not a fixed dead zone before the anchor.
        const double Split=Anchor-.30;
        ChartWindow={0.,Split,Split};
    }
    if(UseEdits && bPulse && !ApplyPresetEdits(Generated,Limits,Offset))return false;
    const double Beat=60./FMath::Max(30.,LocalBPM);
    const double HeavyDelay=Beat*FMath::CeilToInt(1.22/Beat)+GuardAdvance;
    for(int32 NoteIndex=0; NoteIndex<Generated.Num(); ++NoteIndex)
    {
        const FJXWallNote& N=Generated[NoteIndex];
        const double At=N.bAttack?N.Time:N.Time+GuardAdvance;
        double Response=!bPulse && N.bAttack && N.Time+HeavyDelay<Track->Seconds()?N.Time+HeavyDelay:0.;
        FNote& Note=Notes.Add_GetRef({At,N.bAttack,FMath::Clamp(N.Wall,0,3),0.f,0.f,
            FName(*FString::Printf(TEXT("%s_%04d"),N.bPulseChair?TEXT("Chair"):TEXT("Local"),Notes.Num()+1)),N.bPulseChair?TEXT("PulseChair"):TEXT("LocalBeat"),
            N.bAttack?1.40:1.10,0.,0.,Response,TEXT("LocalHeavyBeat")});
        if(!N.bAttack)Note.DefenseBeat=N.Time;
        else if(Response>0.)Note.ResponseBeat=Response-GuardAdvance;
        Note.bChairDouble=N.bPulseChair && N.bDoublePunch;
        Note.bPulseDouble=bPulse && N.bDoublePunch && !N.bPulseChair;
        Note.PulseVariation=N.PulseVariation;
        Note.PulseRelease=N.PulseRelease;
        if (bPulse) UE_LOG(LogJXCombatSfx,Verbose,TEXT("JX_PULSE mapped cue=%s kind=%s beat=%.6f arrival=%.6f release=%.6f"),
            *Note.Id.ToString(),Note.bChairDouble?TEXT("chairDouble"):N.bPulseChair?TEXT("chair"):!N.bAttack?TEXT("guard"):N.bDoublePunch?TEXT("double"):TEXT("single"),N.Time,At,N.PulseRelease);
    }
    if(!bPulse)SpaceBreachChart(Notes);
    if(bPulse)
    {
        Confidence=Track->Pulse.Confidence;
        const TCHAR* Mode=PulsePreset!=INDEX_NONE?TEXT("分轨排谱"):Track->Pulse.BPM<=0.?TEXT("按明显起音排谱"):
            Track->Pulse.DrumSections>0?TEXT("自动识别鼓点"):TEXT("自动跟拍");
        const int32 AttackCues=Algo::CountIf(Notes,[](const FNote& Note){return Note.Attack;});
        const int32 Doubles=Algo::CountIf(Notes,[](const FNote& Note){return Note.HasHeavyProjectile();});
        const int32 Pairs=Algo::CountIf(Notes,[](const FNote& Note){return Note.bChairDouble;});
        const int32 Chairs=Notes.IndexOfByPredicate([](const FNote& N){ return N.ReferenceId!=TEXT("PulseChair"); });
        const double FirstBoss=Chairs>=0?(Notes[Chairs].Attack?Notes[Chairs].Time:Notes[Chairs].DefenseBeat):-1.;
        if (Chairs>0)
            Message=FString::Printf(TEXT("%s  ·  飞椅 %d 拍（双拳 %d） · BOSS %.2f 秒 · 终结 %.2f 秒"),Mode,Chairs,Pairs,FirstBoss,Notes.Last().Time);
        else Message=FString::Printf(TEXT("%s  ·  %d 个提示"),Mode,Notes.Num());
        UE_LOG(LogTemp,Display,TEXT("JX_PULSE cueMix guards=%d singles=%d doubles=%d chairDoubles=%d"),Notes.Num()-AttackCues,AttackCues-Doubles-Pairs,Doubles+Pairs,Pairs);
        UE_LOG(LogTemp,Display,TEXT("JX_LIBRARY preset=%d hard=%d cues=%d first=%.4f boss=%.4f end=%.4f"),
            PulsePreset,bPulseHard,Notes.Num(),Notes[0].Time,FirstBoss,Notes.Last().Time);
        UE_LOG(LogTemp,Display,TEXT("JX_PULSE rhythm mode=%s bpm=%.3f offset=%.6f onsets=%d subdivisions=%d drumSections=%d tracked=%d cues=%d"),
            Mode,Track->Pulse.BPM,LocalOffset,int32(Track->Pulse.Onsets.size()),int32(Track->Pulse.Subdivisions.size()),
            Track->Pulse.DrumSections,PulseBeatTimes.Num(),Notes.Num());
    }
    else Message=FString::Printf(TEXT("%d cues  |  onset confidence %.0f%% %s"),Notes.Num(),Confidence*100,
        Confidence<.18f?TEXT("  Low: preview and adjust offset."):TEXT(""));
    UE_LOG(LogTemp,Display,TEXT("JX_V70 local chart bpm=%.3f offset=%.6f confidence=%.3f manual=%d cues=%d"),
        LocalBPM,LocalOffset,Confidence,bManualOffset,Notes.Num());
    return true;
}
static bool ReadPresetScore(FJXWallTrack& Data,const FString& Path)
{
    Data.Pulse.Signature=FCrc::MemCrc32(Data.PCM.GetData(),Data.PCM.Num()*sizeof(int16));
    FString ScoreText;
    return Data.Rate==48000 && Data.Channels==2 &&
        FFileHelper::LoadFileToString(ScoreText,*FPaths::ChangeExtension(Path,TEXT("pulse"))) &&
        JXPulseScore::Read(TCHAR_TO_UTF8(*ScoreText),Data.Pulse.Signature,Data.PCM.Num()/2,Data.Pulse);
}

bool AJXWallConcert::SelectTrack(int32 Choice,bool bAudioOnly)
{
    if(!Songs.IsValidIndex(Choice)) return false;
    CloseTitle();
    StopAudio();Notes.Reset();ManualBeats.Reset(); Track.Reset();
    Song=Choice;
    const bool bLocal=Song==2;
    const bool bPulse=IsPulseGroveStage();
    const FString Path=bLocal?LocalPath:FixedWaveFile(Songs[Song].Wav);
    auto Data=MakeShared<FJXWallTrack,ESPMode::ThreadSafe>();
    if(!JXWallAudio::Load(Path,*Data,Message,bLocal && !bPulse))
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_V70 WAV error song=%d file=%s error=%s"),Song,*FPaths::GetCleanFilename(Path),*Message);
        return false;
    }
    if(bPulse && PulsePreset!=INDEX_NONE)
    {
        if(!ReadPresetScore(*Data,Path)){Message=TEXT("预置曲与分轨谱不匹配");return false;}
    }
    else if(bPulse) JXWallAudio::AnalyzePulse(*Data);
    Track=Data;
    UE_LOG(LogTemp,Display,TEXT("JX_V70 WAV song=%d file=%s sampleRate=%d channels=%d frames=%d duration=%.9f"),
        Song,*FPaths::GetCleanFilename(Path),Track->Rate,Track->Channels,Track->PCM.Num()/Track->Channels,Track->Seconds());
    if(bAudioOnly) return true;
    if(bLocal) return PrepareCustomTrack();
    if(ReadFixedChart()) return true;
    UE_LOG(LogTemp,Warning,TEXT("JX_V70 score error song=%d error=%s"),Song,*Message);
    Track.Reset();
    return false;
}
bool AJXWallConcert::PrepareCustomTrack()
{
    bManualOffset=false;
    LocalOffset=0.;
    LocalBPM=IsPulseGroveStage()?Track->Pulse.BPM:Songs[Song].BPM;
    State=EState::Custom;
    MakeCustomChart();
    return true;
}

void AJXWallConcert::CancelPulseImport()
{
    if(PulseImport) PulseImport->Progress.store(-1.f);
    PulseImport.Reset();
    bAnalyzingPulse=false;
    PulseProgress=0.f;
}

void AJXWallConcert::OpenPulseLibrary()
{
    CloseTitle();
    CancelPulseImport();
    StopAudio();
    Track.Reset();
    Notes.Reset();
    ManualBeats.Reset();
    PulseBeatTimes.Reset();
    LocalPath.Reset();
    Message.Reset();
    Song=2;
    State=EState::Custom;
    bPulseLibrary=true;
    bPulseHard=false;
    PulsePreset=INDEX_NONE;
}

void AJXWallConcert::BeginPulseImport(const FString& Path,int32 Preset)
{
    bPulseLibrary=false;
    bPulseHard=false;
    PulsePreset=Preset;
    CancelPulseImport();
    StopAudio();
    Track.Reset();
    Notes.Reset();
    ManualBeats.Reset();
    PulseBeatTimes.Reset();
    LocalPath=Path;
    Song=2;
    State=EState::Custom;
    Message.Reset();
    bAnalyzingPulse=true;
    PulseImport=MakeShared<FJXPulseImport,ESPMode::ThreadSafe>();
    // No UObject or actor references on the worker. A cancelled job cannot
    // publish into the next song even if it finishes after a second import.
    Async(EAsyncExecution::ThreadPool,[Job=PulseImport,Path,Preset]()
    {
        auto Data=MakeShared<FJXWallTrack,ESPMode::ThreadSafe>();
        if(JXWallAudio::Load(Path,*Data,Job->Error,false) && Job->Progress.load()>=0.f)
        {
            if (Preset==INDEX_NONE)
            {
                JXWallAudio::AnalyzePulse(*Data,&Job->Progress);
                Job->Data=Data;
            }
            else
            {
                // Never substitute a different tempo analysis for a mismatched master.
                if (ReadPresetScore(*Data,Path))
                    Job->Data=Data;
                else Job->Error=TEXT("Preset PCM or stem map mismatch");
            }
        }
        Job->Done.store(true,std::memory_order_release);
    });
}

void AJXWallConcert::PollPulseImport()
{
    if(!PulseImport) return;
    PulseProgress=FMath::Clamp(PulseImport->Progress.load(),0.f,.99f);
    if(!PulseImport->Done.load(std::memory_order_acquire)) return;
    auto Job=MoveTemp(PulseImport);
    bAnalyzingPulse=false;
    PulseProgress=1.f;
    if(!Job->Data)
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_LIBRARY load failed preset=%d error=%s"),PulsePreset,*Job->Error);
        Message=PulsePreset==INDEX_NONE?TEXT("无法读取 WAV，请检查文件格式"):TEXT("预置曲或谱面无法读取");
        return;
    }
    Track=MoveTemp(Job->Data);
    UE_LOG(LogTemp,Display,TEXT("JX_PULSE import file=%s sampleRate=%d channels=%d duration=%.6f"),
        *FPaths::GetCleanFilename(LocalPath),Track->Rate,Track->Channels,Track->Seconds());
    PrepareCustomTrack();
}

void AJXWallConcert::OpenCustom()
{
    CloseTitle();
    FString Error;
    const FString Path=PickWav(Error);
    if(FSlateApplication::IsInitialized())
        FSlateApplication::Get().SetAllUserFocusToGameViewport(EFocusCause::SetDirectly);
    if(Path.IsEmpty())
    {
        if (Error.IsEmpty()) PlayUISound(EJXUISound::Back);
#if PLATFORM_ANDROID
        Message=Error;
#else
        Message=Error.IsEmpty()?FString():TEXT("此设备暂不支持本地导入");
#endif
        return;
    }
    BeginPulseImport(Path);
}
void AJXWallConcert::PlayAudio(bool Preview,double StartSeconds)
{
    if(!Track) return;
    if (OpeningSession) OpeningSession->SetLobby(false, .12f);
    StopAudio();
    Wave=NewObject<UJXWallWave>(this);
    const float Fade = bRiftRound && !Preview && (State == EState::Playing || State == EState::Loading)
        ? RiftFadeSeconds : 0.f;
    // Android may batch mixer percentages during the first impact. Validate jumps
    // against samples rendered by this wave, including the City track.
    const bool bVerifyPCM = IsPulseGroveStage() || (!Preview && (PLATFORM_ANDROID || IsAstralBossStage()));
    Wave->Init(Track.ToSharedRef(),bVerifyPCM,Fade);
    Audio->SetSound(Wave);
    const double LastSample=Track->Seconds()-1./Track->Rate;
    StartSeconds=FMath::Clamp(StartSeconds,0.,LastSample);
    Playhead=LastPCMTime=FrameSongTime=StartSeconds;
    AudioFinishedAt=0.;
    PostAudioVisualSeconds=0.;
    LastAudioUpdate=FPlatformTime::Seconds();
    bPreview=Preview;
    bAwaitingPCM=true;
    ++PlaybackRun;
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
    if (StartSeconds<=0. && !Preview) { bSimulatedRun=false; SimVisualGlove=INDEX_NONE; }
#endif
    UE_LOG(LogTemp,Display,TEXT("JX_V70 audio request run=%u song=%d preview=%d platform=%.6f start=%.6f"),
        PlaybackRun,Song,bPreview,LastAudioUpdate,StartSeconds);
    Audio->Play(float(StartSeconds));
}
void AJXWallConcert::OnAudioPercent(const UAudioComponent*,const USoundWave* Sound,float Percent)
{
    if(!Wave || Sound!=Wave || !Track || State==EState::Paused || !FMath::IsFinite(Percent))return;
    const double Seconds=FMath::Clamp(double(Percent),0.,1.)*Track->Seconds();
    const double Now=FPlatformTime::Seconds();
    // A reused mixer voice may briefly report its previous cursor on retry.
    // PCM remains authoritative. Allow several render buffers of reporting jitter.
    constexpr double BufferSlackSeconds=.085;
    const bool bLargeJump=Seconds-LastPCMTime > Now-LastAudioUpdate+BufferSlackSeconds;
    if(!Wave->ConfirmMixerCursor(Seconds,bLargeJump,Now) || Seconds<=LastPCMTime)return;
    if(bAwaitingPCM)
    {
        UE_LOG(LogTemp,Display,TEXT("JX_V70 audio anchor run=%u songTime=%.6f callbackDelay=%.6f platform=%.6f"),
            PlaybackRun,Seconds,Now-LastAudioUpdate,Now);
        if(IsBreachBattle())
            UE_LOG(LogTemp,Display,TEXT("JX_BREACH clock run=%u pcm=%.6f outputLead=%.6f origin=%.6f platform=%.6f"),
                PlaybackRun,Seconds,OutputLead(),Now-Seconds+OutputLead(),Now);
    }
    bAwaitingPCM=false;
    LastPCMTime=Seconds;
    LastAudioUpdate=Now;
}
void AJXWallConcert::OnAudioFinish(UAudioComponent* Source)
{
    if(Source!=Audio)return;
    if(!Wave || !Track || bAudioDone || Audio->IsPlaying() || LastPCMTime<=0.)return;
    bAudioDone=true;
    AudioFinishedAt=FPlatformTime::Seconds();
    if(Track->Seconds()-LastPCMTime>.2)
        UE_LOG(LogTemp,Warning,TEXT("JX_V70 audio end had stale PCM cursor run=%u reportGap=%.6f"),PlaybackRun,Track->Seconds()-LastPCMTime);
    UE_LOG(LogTemp,Display,TEXT("JX_V70 audio end run=%u lastCursor=%.6f duration=%.6f platform=%.6f"),
        PlaybackRun,LastPCMTime,Track->Seconds(),AudioFinishedAt);
}

TOptional<FTransform> AJXWallConcert::SelectorFront() const
{
    if(RiftSelect)
    {
        const auto Pose=RiftSelect->InitialFront();
        if(Pose.IsSet() && Pose->IsValid())return Pose;
    }
    return LockedFront;
}

FTransform AJXWallConcert::StageFrame() const
{
    const FTransform& Real=Room->GetComponentTransform();
    if(!LockedFront.IsSet() || !Room->MeasuredFaces)return Real;
    // Place the stage directly behind the measured aperture. Its forward
    // axis stays parallel to the main dial's normal, even on an oblique wall.
    const FVector Axis=LockedFront->GetUnitAxis(EAxis::X);
    const FVector N=Real.GetUnitAxis(EAxis::X);
    const FVector Eye=LockedFront->GetLocation();
    const FVector Surface=Real.TransformPosition(FVector(Room->HalfSizeCm.X,0.,0.));
    const double Incidence=N|Axis;
    if(Incidence<.4)return Real;
    FVector StageOrigin=Eye+Axis*(((Surface-Eye)|N)/Incidence-Room->HalfSizeCm.X);
    StageOrigin.Z=Real.GetLocation().Z;
    return FTransform(LockedFront->GetRotation(),StageOrigin,Real.GetScale3D());
}

void AJXWallConcert::ResetStartPanel()
{
    StartPanelPose.Reset();
    StartPanelRevision=0;
    bWaitingForWall=bStartOnWall=bWallPractice=false;
    LastWallRevision=0;
    bNextProbeIsMesh=true;
    NextWallProbe=0.;
#if WITH_EDITOR
    SimulatedWallReadyAt=0.;
#endif
}

void AJXWallConcert::CaptureStartPanel(bool bNewStart)
{
    if(bNewStart) ResetStartPanel();
    uint32 Revision=0;
#if PLATFORM_ANDROID
    Revision=JXOpenXR::GetRoomOriginRevision();
    if((FApp::UseVRFocus() && !FApp::HasVRFocus()) || !GEngine ||
        !GEngine->XRSystem.IsValid() || !GEngine->XRSystem->HasValidTrackingPosition())return;
#endif
    if(StartPanelPose.IsSet() && StartPanelRevision==Revision)return;
    auto* PC=GetWorld()->GetFirstPlayerController();
    if(!PC)return;
    FVector Eye;
    FRotator Look;
    PC->GetPlayerViewPoint(Eye,Look);
    if(Eye.ContainsNaN() || Look.ContainsNaN())return;
    const auto Dial=SelectorFront();
    if(Dial.IsSet())Look=Dial->Rotator();
    const FTransform View(FRotator(0.,Look.Yaw,0.),Eye);
    if(JXPanelTouch::CaptureStart(StartPanelPose,StartPanelRevision,View,Revision))
    {
        bNextProbeIsMesh=true;
        NextWallProbe=0.;
        UE_LOG(LogTemp,Display,TEXT("JX_PANEL start revision=%u anchor=%s yaw=%.2f"),
            Revision,*View.GetLocation().ToString(),View.Rotator().Yaw);
    }
}

void AJXWallConcert::RequestRound()
{
    // Keep a preloaded instance only when its transform still matches the room.
    // A retry is a new round. Resuming a pause never comes through here.
    if(State!=EState::Custom)bRiftRound=false;
    if(!Track)return;
    LockedFront.Reset();
    bStartOnWall=bWallPractice=false;
    CaptureStartPanel();
    // Room acquisition overlaps the existing rhythm guide. Never route
    // through an extra screen or make the user choose a wall.
    LockRoundFront();
    if (State == EState::Results)
    {
        ClearOutgoingShots();
        ContactFlash->SetVisibility(false);
    }
    StopAudio();
    State=EState::Rules;
    MouseEdges.Reset();
    UE_LOG(LogTemp,Display,TEXT("JX_FIXED rules song=%d previousRun=%u"),Song,PlaybackRun);
}

bool AJXWallConcert::IsPulseGroveStage() const
{
    return Song == 2 && Songs.IsValidIndex(Song) && Songs[Song].World.GetAssetName() == TEXT("wyr");
}

void AJXWallConcert::Start()
{
    if(!Track || (Song==2 && Notes.IsEmpty()))return;
    ResetStartPanel();
    PrecacheDeadline=0.;
    if (OpeningSession) OpeningSession->SetLobby(false, .54f);
    ClearUIFocus();
    if (AJXAstralEyeSky* Sky = AstralEyeSky.Get()) Sky->HideForRound();
    ResetAstralReaction();
    ResetAstralPhase(false);
    if (AJXCityHandPhase* Phase = CityHandPhase.Get()) Phase->Reset();
    bPulsePlayerOpened=false;
    PulseChairs.Reset();
    PulseChairAssets.Reset();
    PulseRoute.Reset();
    Room->SetAstralFractureEnabled(IsPulseGroveStage() || IsAstralBossStage() ||
        Songs[Song].World.ToSoftObjectPath().GetAssetName()==TEXT("L_JX_OutdoorCity"));
    State=EState::Loading;
    ActionHints = {};
    // Start the silence when the player confirms the difficulty.
    if (bRiftRound) RiftRestoredAt = GetWorld()->GetTimeSeconds();
    ResetCityPose();
    ResetCityEffects();
    ResetCityMagePresentation();
    ResetCityRewardRun();
    StopAudio(); Room->SetComponentTickEnabled(true); Room->ResetWalls();
    Playhead=LastPCMTime=PostAudioVisualSeconds=0.;
    PlayerHP=GetPlayerMaxHP(); BossHP=FMath::Max(1,MaxBossHP); Score=0;
    ResetProjectiles(); ResetBreach(); bTutorialWallMarked=false;
    if(CityCosmeticForStage()==ECityCosmetic::Wind) PrepareWaterGloves();
    if(CityCosmeticForStage()==ECityCosmetic::Fire) PrepareFireGloves();
    int32 OpeningVolleys=0;
    TutorialHoldUntil=0.;
    for(const FNote& Note:Notes)
    {
        if(Note.Attack)continue;
        TutorialHoldUntil=Note.Time+GoodSeconds+.2;
        if(++OpeningVolleys==2)break;
    }
    if(APlayerController* PC=GetWorld()->GetFirstPlayerController())PC->FlushPressedKeys();
    ChargeCore->SetVisibility(false);ContactFlash->SetVisibility(false);
    LastPatrolTime=-1.;ContactTime=-10.;CueWall=INDEX_NONE;
    LastCue=INDEX_NONE; Index=Blocks=Attacks=Misses=0;
    FeedbackTime=-10.; Feedback.Reset(); Message.Reset();bGuard=bWon=false;GuardOn=GuardOff=-100.;bGuardConsumed=false;
    InBall->SetVisibility(false);
    MouseEdges.Reset();AcceptedStamp=-1.;DissolveTime=-10.;bReached=false;
    QAMinEyeCm=QAMinBodyClearance=QAMinForward=1.e9;
    QAHitsIn=QAHitsOut=QAThrough=QALines=0;
    QACenterErrorPx=QAStaticError=QAMaxSpeed=QAMaxAccel=QALastDt=0.;
    ImpactFlash->SetVisibility(false);
    LoadStarted=FPlatformTime::Seconds();
    if(Stream && Boss)
    {
        if(!IsPulseGroveStage() && RoomFrame.Equals(StageFrame())){bPrepared=true;return;}
        // A replay facing a different wall must not reuse actors in the old frame.
        ResetAstralPhase(true);
        AstralOculus.Reset();
        AstralScene.Reset();
        AstralEyeSky.Reset();
        AstralGroundRoute.Reset();
        CityHandPhase.Reset();
        Stream->SetShouldBeVisible(false);
        Stream->SetIsRequestingUnloadAndRemoval(true);
        Stream=nullptr;
        Boss=nullptr;
        Muzzle=nullptr;
    }
    if (bRiftRound && RiftPreload && RiftPreloadSong==Song)
    {
        Stream=RiftPreload;
        RiftPreload=nullptr;
        RiftPreloadSong=INDEX_NONE;
    }
    else Stream=LoadHiddenStage(Song);
    bPrepared=false;
    if (!Stream){Menu();Message=TEXT("Unable to load the song world.");}
}

// At most one hidden level. Do not run its actors, take over the player's room
// or touch the persistent song/PCM until the user finishes the local turn.
void AJXWallConcert::PreloadRiftStage(int32 Choice)
{
    if (RiftPreloadSong==Choice) return;
    if (RiftPreload)
    {
        RiftPreload->SetShouldBeVisible(false);
        RiftPreload->SetIsRequestingUnloadAndRemoval(true);
        RiftPreload=nullptr;
    }
    RiftPreloadSong=Choice;
    if (Choice==0 || Choice==1)
    {
        RiftPreload=LoadHiddenStage(Choice);
        UE_LOG(LogTemp,Display,TEXT("JX_RIFT preload song=%d hidden=%d"),Choice,RiftPreload!=nullptr);
    }
}

ULevelStreamingDynamic* AJXWallConcert::LoadHiddenStage(int32 Choice)
{
    if (!Songs.IsValidIndex(Choice)) return nullptr;
    const FTransform Frame=StageFrame();
    const bool bGrove=Songs[Choice].World.ToSoftObjectPath().GetAssetName()==TEXT("L_JX_OutdoorGrove");
    const FVector FloorShift(0,0,bGrove?80.:-10.);
    // The hidden wyr instance supplies its own player start in PrepareWorld.
    const FTransform SceneTransform=Choice==2 && IsPulseGroveStage() ? FTransform::Identity :
        FTransform(Frame.GetRotation(),Frame.TransformPosition(FloorShift));
    FString Package=Songs[Choice].World.ToSoftObjectPath().GetLongPackageName();
#if PLATFORM_ANDROID || WITH_EDITOR
    if ((PLATFORM_ANDROID || JXCityTrial::Enabled()) && Choice==0 &&
        Package==TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorCity"))
    {
        const FString Baked=TEXT("/Game/BetweenWorlds/MobileGeometry/Arena/L_JX_CityMobile");
        if (FPackageName::DoesPackageExist(Baked)) Package=Baked;
        UE_LOG(LogTemp,Display,TEXT("JX_ARENA city=%s"),*Package);
    }
#endif
    ULevelStreamingDynamic::FLoadLevelInstanceParams Params(GetWorld(),Package,SceneTransform);
    Params.bInitiallyVisible=false; Params.bLoadAsTempPackage=true;
    bool Ok=false;
    ULevelStreamingDynamic* Stage=ULevelStreamingDynamic::LoadLevelInstance(Params,Ok);
    return Ok ? Stage : nullptr;
}
namespace
{
// Called only on the hidden, unregistered city cells. Keep the same component,
// material overrides, instance transforms and authored collision source.
bool ApplyCityTrialMesh(UStaticMeshComponent& Part)
{
    const UStaticMesh* Source = Part.GetStaticMesh();
    if (!Source || Part.IsRegistered()) return false;
    // The baked mobile level already supplies the reference geometry. Never
    // switch the car, stair treads or marking strips to a collapsed mesh.
    static const TSet<FName> KeepFirstLOD = {
        TEXT("SM_Brutalist_01_Stairs_C"),
        TEXT("SM_R1"),
        TEXT("SM_S4_BowedLuminaire"),
        TEXT("SM_SUV_01a"),
        TEXT("SM_Sedan_01a")
    };
    // Each variant has a single LOD, including instanced building batches.
    // Only triangles entirely inside a closed opaque solid may be removed.
    static const TSet<FName> InteriorOnly = {
        TEXT("SM_B11_Tower"),
        TEXT("SM_B7_BroadcastTower"),
        TEXT("SM_B8_Tower"),
        TEXT("SM_B9_Tower"),
        TEXT("SM_S4_ArmSignal"),
        TEXT("SM_S4_SignalBridge"),
        TEXT("SM_S6_Carmine_Key_1"),
        TEXT("SM_S6_Carmine_Key_3"),
        TEXT("SM_S6_Crosshead_Residence"),
        TEXT("SM_S6_Fractured_Clerestory"),
        TEXT("SM_S6_Hanging_Foundation_1"),
        TEXT("SM_S6_Lantern_Keep"),
        TEXT("SM_S6_Lightwell_Tooth_2"),
        TEXT("SM_S6_Lightwell_Tooth_3"),
        TEXT("SM_S6_Lightwell_Tooth_4"),
        TEXT("SM_S6_Lower_Court_Abutment"),
        TEXT("SM_S6_Registry_Ward"),
        TEXT("SM_S6_Relay_Ward")
    };
    const FName Name = Source->GetFName();
    if (InteriorOnly.Contains(Name))
    {
        const FString MeshName = Name.ToString();
        const FString Path = FString::Printf(TEXT("/Game/BetweenWorlds/MobileGeometry/CityShape/%s.%s"),
            *MeshName, *MeshName);
        UStaticMesh* Variant = LoadObject<UStaticMesh>(nullptr, *Path);
        if (!Variant || Variant->GetNumLODs() != 1 ||
            Variant->GetStaticMaterials().Num() != Source->GetStaticMaterials().Num() ||
            Variant->GetNumSections(0) != Source->GetNumSections(0) || !Part.SetStaticMesh(Variant))
        {
            // Keep the original at full detail if a cook omits a variant.
            UE_LOG(LogTemp, Warning, TEXT("JX_GEOMETRY fallback=%s"), *MeshName);
        }
    }
    else if (!KeepFirstLOD.Contains(Name)) return false;

    Part.bOverrideMinLOD = true;
    Part.MinLOD = 0;
    Part.SetForcedLodModel(1); // This API is one-based.
#if !UE_BUILD_SHIPPING
    const auto* Batch = Cast<UInstancedStaticMeshComponent>(&Part);
    const UStaticMesh* Active = Part.GetStaticMesh();
    UE_LOG(LogTemp, Display, TEXT("JX_GEOMETRY city=%s count=%d lods=%d minLOD=0 forced=%d triangles=%d asset=%s"),
        *Name.ToString(), Batch ? Batch->GetInstanceCount() : 1, Active->GetNumLODs(),
        Part.GetForcedLodModel(), Active->GetNumTriangles(0), *Active->GetPathName());
#endif
    return true;
}
}

void AJXWallConcert::PrepareWorld()
{
    if(!Stream || !Stream->GetLoadedLevel())return;
    const bool bPulseGrove=IsPulseGroveStage();
    if(!bPrepared)
    {
        AJXPulsePlayerStart* PulseStart=nullptr;
        const bool bTrialCity = Song == 0 && JXCityTrial::Enabled();
#if PLATFORM_ANDROID
        int32 RetiredDetails=0, RetiredBeams=0, RetiredPreview=0, FarMeshes=0, RetiredFill=0, PropLODs=0;
#endif
        for(AActor* A:Stream->GetLoadedLevel()->Actors)
        {
            if(!IsValid(A))continue;
            if (AJXAstralEyeSky* Sky = Cast<AJXAstralEyeSky>(A)) AstralEyeSky = Sky;
            if (AJXAstralSceneTransition* Scene = Cast<AJXAstralSceneTransition>(A)) AstralScene = Scene;
            if (AJXAstralOculusSwarm* Eyes = Cast<AJXAstralOculusSwarm>(A)) AstralOculus = Eyes;
            if (AJXCityHandPhase* Phase = Cast<AJXCityHandPhase>(A)) CityHandPhase = Phase;
            A->SetActorEnableCollision(false);
            if (bPulseGrove)
            {
                if (auto* Start=Cast<AJXPulsePlayerStart>(A))
                {
                    if (PulseStart){Menu();Message=TEXT("wyr 中有多个自由选曲玩家出生点，请只保留一个。");return;}
                    PulseStart=Start;
                }
            }
#if WITH_EDITOR
            // Opt-in editor preview. Normal desktop play uses the original art.
            if (bTrialCity)
                for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(A))
                    ApplyCityTrialMesh(*Part);
#endif
            // Each streamed arena is moved into the tracked room before registration.
            // Stationary interactions baked for the source level are invalid there.
            for (ULightComponentBase* Light : TInlineComponentArray<ULightComponentBase*>(A))
            {
#if PLATFORM_ANDROID
                // Only fixed distant luminaires with valid component-space lightmaps.
                if (Light->Mobility==EComponentMobility::Static && A->ActorHasTag(TEXT("JX_FarBaked"))) continue;
#endif
                if (Light->Mobility!=EComponentMobility::Movable)
                    Light->SetMobility(EComponentMobility::Movable);
#if PLATFORM_ANDROID
#if WITH_JX_PICO_ROOM_SCENE
                Light->SetCastShadows(false);
                // Cull fixed decorative fills in arena coordinates, never attached
                // boss, projectile or interaction lights. Leave key and baked lighting.
                if (auto* Fill=Cast<UPointLightComponent>(Light);
                    Fill && A->GetRootComponent()==Fill && !Fill->GetAttachParent() &&
                    Fill->GetClass()==UPointLightComponent::StaticClass())
                {
                    const FVector Pos=Fill->GetRelativeLocation();
                    const double Edge=Fill->AttenuationRadius;
                    const double Keep=bPulseGrove || IsAstralBossStage() ? 1800. : 950.;
                    if (Pos.Z+Edge < -80. || FVector::DistSquared(Pos,FVector(0.,0.,165.))>FMath::Square(Keep+Edge))
                    {
                        Fill->SetVisibility(false,false);
                        ++RetiredFill;
                    }
                }
#else
                if (Light->IsA<UPointLightComponent>()) Light->SetCastShadows(false);
#endif
#endif
            }
#if PLATFORM_ANDROID
            if (bPulseGrove && A->GetClass()->GetFName()==TEXT("BP_SplineCubeFlow_C") &&
                !A->FindComponentByClass<UJXMobileCubeFlow>())
            {
                auto* Flow=NewObject<UJXMobileCubeFlow>(A,NAME_None,RF_Transient);
                Flow->RegisterComponent();
            }
            if (A->ActorHasTag(TEXT("JX_PulseSamuraiBoss")) || A->ActorHasTag(TEXT("JX_AstralDualGunBoss")))
            {
                for (auto* Part : TInlineComponentArray<USkeletalMeshComponent*>(A))
                {
                    const auto* Src=Part->GetSkeletalMeshAsset();
                    if (!Src || (Src->GetFName()!=TEXT("SK_TripoSamurai") && Src->GetFName()!=TEXT("B1_Rig") &&
                        Src->GetFName()!=TEXT("SK_JX_GunLight") && Src->GetFName()!=TEXT("SK_JX_FiveEyes"))) continue;
                    const FString Path=FString::Printf(TEXT("/Game/BetweenWorlds/MobileGeometry/%s/%s.%s"),
                        Src->GetFName()==TEXT("SK_JX_FiveEyes") ? TEXT("Tempo") : TEXT("Arena"),*Src->GetName(),*Src->GetName());
                    auto* Variant=LoadObject<USkeletalMesh>(nullptr,*Path);
                    if (!Variant || Variant->GetSkeleton()!=Src->GetSkeleton() || Variant->GetLODNum()<2) continue;
                    Part->SetSkeletalMesh(Variant,false);
                    // Preserve the complete skeleton, clips and weapon sockets.
                    Part->OverrideMinLOD(Variant->GetLODNum()-1);
                    if(Src->GetFName()==TEXT("SK_JX_GunLight") || Src->GetFName()==TEXT("SK_JX_FiveEyes"))
                        Part->SetCastShadow(false);
                    UE_LOG(LogTemp,Display,TEXT("JX_ARENA body=%s lods=%d"),*Variant->GetName(),Variant->GetLODNum());
                }
            }
            // Keep original material slots, transforms and per-instance overrides.
            for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(A))
            {
                const UStaticMesh* Original=Part->GetStaticMesh();
                if (!Original) continue;
                const FName Name=Original->GetFName();
                const FString MeshName=Original->GetName();
                const bool bInstanced=Part->IsA<UInstancedStaticMeshComponent>();
                // Inspect the authored bounds before moving the streamed level. Never
                // discard actors by the current head direction or touch the real floor.
                // These components haven't registered yet. Their component-to-world
                // cache can still be identity, but the serialized root pose is valid.
                const bool bSourceRoot=A->GetRootComponent()==Part && !Part->GetAttachParent();
                const FTransform Pose=bSourceRoot ? Part->GetRelativeTransform() : Part->GetComponentTransform();
                if (!bInstanced && A->IsA<AStaticMeshActor>() && bSourceRoot)
                {
                    const bool bPreview=A->ActorHasTag(TEXT("JX_PreviewReality"));
                    const FBox Bounds=Original->GetBoundingBox().TransformBy(Pose);
                    const bool bBeam=bPulseGrove && A->ActorHasTag(TEXT("JX_WyrFarBeam")) &&
                        Part->Mobility==EComponentMobility::Static && Bounds.Max.Z<0. &&
                        Bounds.ComputeSquaredDistanceToPoint(FVector(136,153,380))>FMath::Square(25000.);
                    const bool bDistantHousing=Name==TEXT("SM_S5_Cowl_Projector") &&
                        Bounds.GetExtent().Size()<75. && Bounds.ComputeSquaredDistanceToPoint(FVector(0,0,165))>FMath::Square(6000.);
                    const bool bBuriedTrim=Name==TEXT("SM_Brutalist_01_Stairs_C") &&
                        Part->Mobility==EComponentMobility::Static && Bounds.Max.Z < -15. &&
                        FMath::Abs(Bounds.GetCenter().Y)<250. && Bounds.GetCenter().X>500. && Bounds.GetCenter().X<2500.;
                    const bool bUnderStage=bPulseGrove && Name==TEXT("SM_LiftGuideMast") &&
                        Part->Mobility==EComponentMobility::Static && Bounds.Max.Z < -300.;
                    // Cull only static scenery, never flying cars, combat proxies or room geometry.
                    bool bBackdrop=false;
#if WITH_JX_PICO_ROOM_SCENE
                    if (Part->Mobility==EComponentMobility::Static)
                    {
                        const bool bTrim=MeshName.StartsWith(TEXT("SM_Brutalist_")) ||
                            MeshName.StartsWith(TEXT("SM_S6_")) || MeshName.StartsWith(TEXT("SM_S1_")) ||
                            MeshName.StartsWith(TEXT("SM_S5_")) || MeshName.StartsWith(TEXT("SM_S2_"));
                        const double D2=Bounds.ComputeSquaredDistanceToPoint(FVector(0,0,165));
                        bBackdrop=(bTrim && (Bounds.Max.Z < -180. ||
                            (D2>FMath::Square(1350.) && Bounds.GetExtent().SizeSquared()<D2*.0144))) ||
                            (bPulseGrove && A->ActorHasTag(TEXT("JX_WyrFarBeam")) && D2>FMath::Square(12000.));
                    }
#endif
                    if (bPreview || bBeam || bDistantHousing || bBuriedTrim || bUnderStage || bBackdrop)
                    {
                        Part->SetVisibility(false,false);
                        Part->SetCastShadow(false);
                        Part->SetStaticMesh(nullptr);
                        if(bPreview) ++RetiredPreview;
                        else if(bBeam) ++RetiredBeams;
                        else ++RetiredDetails;
                        continue;
                    }
                }
                static const TSet<FName> Tempo={TEXT("SM_WyrChair"),TEXT("SM_Sedan_01a"),TEXT("SM_SUV_01a"),
                    TEXT("SM_Circular_Dais"),TEXT("SM_StoneDebris_Scatter"),TEXT("SM_LiftGuideMast"),
                    TEXT("SM_Silver_Reference_Tree"),TEXT("SM_S2_FaultMonolith")};
                static const TSet<FName> Arena={TEXT("SM_IndustrialLiftPlatform"),TEXT("SM_B7_BroadcastTower"),TEXT("SM_R1")};
                static const TSet<FName> Towers={TEXT("SM_B9_Tower"),TEXT("SM_B8_Tower"),TEXT("SM_B11_Tower")};
                const bool bSet=MeshName.StartsWith(TEXT("SM_S2_")) || MeshName.StartsWith(TEXT("SM_S6_")) ||
                    MeshName.StartsWith(TEXT("SM_S1_")) || MeshName.StartsWith(TEXT("SM_S5_")) ||
                    MeshName.StartsWith(TEXT("SM_S4_")) || MeshName.StartsWith(TEXT("SM_Brutalist_01_"));
                if(!bSet && !Tempo.Contains(Name) && !Arena.Contains(Name) && !Towers.Contains(Name)) continue;
                // Keep the baked lightmap and per-instance transforms of the city batches.
                const bool bTrialMesh = bTrialCity && ApplyCityTrialMesh(*Part);
                if(!bTrialMesh && !bInstanced && (!bSet || Tempo.Contains(Name)))
                {
                    const TCHAR* Folder=Tempo.Contains(Name)?TEXT("Tempo/"):Arena.Contains(Name)?TEXT("Arena/"):TEXT("");
                    const FString Path=FString::Printf(TEXT("/Game/BetweenWorlds/MobileGeometry/%s%s.%s"),Folder,*MeshName,*MeshName);
                    if(auto* Reduced=LoadObject<UStaticMesh>(nullptr,*Path); Reduced && Reduced!=Original)
                        Part->SetStaticMesh(Reduced);
                }
                const int32 Last=Part->GetStaticMesh()->GetNumLODs()-1;
                const FBox Box=bInstanced ? Part->CalcBounds(Pose).GetBox() :
                    Part->GetStaticMesh()->GetBoundingBox().TransformBy(Pose);
                const bool bBuried=Box.Max.Z < -100.;
                const double DistanceSq=Box.ComputeSquaredDistanceToPoint(FVector(0.,0.,165.));
                const bool bFar=DistanceSq>FMath::Square(1700.) || Towers.Contains(Name) ||
                    (bInstanced && MeshName.StartsWith(TEXT("SM_S6_")));
                // Flying props approach the player. Never lock those to their distant shape.
                const bool bProp=Name==TEXT("SM_Sedan_01a") || Name==TEXT("SM_SUV_01a") || Name==TEXT("SM_WyrChair");
#if WITH_JX_PICO_ROOM_SCENE
                if(!bTrialMesh && bProp && Last>0 && !bInstanced)
                {
                    // At rest these vehicles and chairs are far scenery. One step
                    // below full detail still retains their close-range silhouette.
                    Part->bOverrideMinLOD=true;
                    Part->MinLOD=1;
                    ++PropLODs;
                }
#endif
                if(!bProp && (bFar || bBuried)) Part->SetCastShadow(false);
                if(!bTrialMesh && !bProp && Last>0 && (bFar || bBuried || (bSet && DistanceSq>FMath::Square(800.))))
                {
                    Part->bOverrideMinLOD=true;
                    Part->MinLOD=(bFar || bBuried)?Last:1;
                    ++FarMeshes;
                }
            }
#endif
            if (bPulseGrove && A->ActorHasTag(TEXT("JX_PulseSamuraiBoss")) && A->IsA<ASkeletalMeshActor>())
            {
                if(Boss){Menu();Message=TEXT("自由选曲场景有多个武士 Boss。");return;}
                Boss=A;
            }
            if(auto* E=Cast<ABWBallEmitter>(A))
            {
                E->SetEmitterEnabled(false);
                if(!bPulseGrove && !IsAstralBossStage() && E->GetFName()==Songs[Song].BossName)Boss=E;
                else E->SetActorHiddenInGame(true);
            }
            if(A->IsA<AJXPortal>() || A->ActorHasTag(TEXT("JX_PortalReferenceFrame")))A->SetActorHiddenInGame(true);
            if(auto* P=FindFProperty<FStructProperty>(A->GetClass(),TEXT("PlaybackSettings")))
                if(auto* B=FindFProperty<FBoolProperty>(P->Struct,TEXT("bAutoPlay")))
                    B->SetPropertyValue_InContainer(P->ContainerPtrToValuePtr<void>(A),false);
            for(auto* C:TInlineComponentArray<UAudioComponent*>(A)){C->bAutoActivate=false;C->Stop();}
        }
#if PLATFORM_ANDROID
        UE_LOG(LogTemp,Display,TEXT("JX_ARENA pruned preview=%d detail=%d belowBeams=%d lodOverrides=%d fills=%d propLOD=%d"),
            RetiredPreview,RetiredDetails,RetiredBeams,FarMeshes,RetiredFill,PropLODs);
#endif
        if (!bPulseGrove)
            if (AJXCityHandPhase* Phase = CityHandPhase.Get())
                if (ABWBallEmitter* CityBoss = Phase->ResolveBoss(true)) Boss = CityBoss;
        if(IsAstralBossStage())
        {
            if(!PrepareAstralBoss(Stream->GetLoadedLevel())){Menu();Message=TEXT("The Astral dual-gun performer is missing or incomplete.");return;}
            if (!IsAstralPhaseRound())
            {
                Menu();
                Message=TEXT("Astral 缺少场景转场、开场天空或眼球编队。");
                return;
            }
            AstralScene->Prepare();
            AstralOculus->Reset();
        }
        else if(!Boss){Menu();Message=TEXT("The configured Boss is missing.");return;}
        // The streamed actor still has the source level's transform at this point.
        Boss->SetActorHiddenInGame(true);
        if (bPulseGrove)
        {
            if (!PulseStart || PulseStart->GetRootComponent()->GetAttachParent())
            {
                Menu();Message=TEXT("请在 wyr 中放置一个独立的自由选曲玩家出生点。");return;
            }
            // Move the stage as a unit before visibility. Keep the tracked room,
            // player, walls and camera together in their calibrated frame.
            const FTransform Source=PulseStart->GetAuthoredFloor();
            const FTransform Frame=StageFrame();
            Stream->LevelTransform=Source.Inverse()*FTransform(Frame.GetRotation(),Frame.GetLocation());
            UE_LOG(LogTemp,Display,TEXT("JX_PULSE spawn marker=%s feet=%s yaw=%.3f height=%.3f room=%s"),
                *PulseStart->GetRootComponent()->GetRelativeLocation().ToString(), *Source.GetLocation().ToString(),
                Source.Rotator().Yaw,PulseStart->HeightAboveFloor,*Frame.GetLocation().ToString());

            auto* Samurai = CastChecked<ASkeletalMeshActor>(Boss);
            auto* Mesh = Samurai->GetSkeletalMeshComponent();
            if(!Mesh || !Mesh->GetSkeletalMeshAsset())
            {
                Menu();Message=TEXT("The Pulse Grove Samurai Boss has no skeletal mesh.");return;
            }
            Muzzle=NewObject<USceneComponent>(Samurai, NAME_None, RF_Transient);
            Muzzle->SetupAttachment(Mesh);
            Muzzle->SetRelativeLocation(Mesh->GetSkeletalMeshAsset()->GetBounds().Origin);
            Muzzle->RegisterComponent();
        }
        else if(ABWBallEmitter* Emitter=Cast<ABWBallEmitter>(Boss))
        {
            BreachShield->SetMaterial(0,GetDefault<AJXWallConcert>()->BreachShield->GetMaterial(0));
            if(UStaticMesh* Shell=Songs[Song].GuardianShell.LoadSynchronous())
            {
                auto* Face=NewObject<UStaticMeshComponent>(Emitter,NAME_None,RF_Transient);
                Face->SetStaticMesh(Shell);
                Face->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Face->SetupAttachment(Emitter->GetRootComponent());
                Face->RegisterComponent();
                const FVector Extent=Shell->GetBounds().BoxExtent;
                Face->SetRelativeRotation(FRotator(0,Extent.X>Extent.Y?90.:0.,0));
                Face->SetWorldScale3D(FVector(72./FMath::Max(1.,Extent.GetAbsMax())));
                Face->AddWorldOffset(-Face->GetComponentTransform().TransformVector(Shell->GetBounds().Origin));
                Emitter->Visual->SetVisibility(false,false);
            }
            Muzzle=Emitter->Muzzle;
            FBox BodyBounds(ForceInit);
            for(UMeshComponent* Mesh:TInlineComponentArray<UMeshComponent*>(Boss))
                if(Mesh->IsVisible() && Mesh->IsRegistered() && Mesh->Bounds.SphereRadius>1. && !Mesh->IsA<UWidgetComponent>())
                    BodyBounds+=Mesh->Bounds.GetBox();
            if(BodyBounds.IsValid)Muzzle->SetWorldLocation(BodyBounds.GetCenter());
        }
        for(UPrimitiveComponent* Part:TInlineComponentArray<UPrimitiveComponent*>(Boss))Part->SetRenderCustomDepth(false);
        if (AJXCityHandPhase* Phase = CityHandPhase.Get()) Phase->PrepareOpeningActors(*Boss);
        Stream->SetShouldBeVisible(true);bPrepared=true;
        return;
    }
    if(!Stream->IsLevelVisible())return;
#if WITH_EDITOR
    // The City render has large textures and distance fields. Keep their cold-cache
    // work ahead of the short music-clock stall watchdog when opening from the editor.
    if (CityHandPhase.IsValid() && FPlatformTime::Seconds()-LoadStarted < 18. &&
        FAssetCompilingManager::Get().GetNumRemainingAssets()>0) return;
#endif
#if PLATFORM_ANDROID
    if(bPulseGrove) UJXMobileCubeFlow::BatchBeams(*Stream->GetLoadedLevel());
#endif
    if(bPulseGrove && !PreparePulseBoss())
    {
        Menu();
        Message=TEXT("自由选曲武士初始化失败，请检查 B3/Flight 飞行动画、武士骨架和攻击资源。");
        return;
    }
    State=EState::Playing;
    if(auto* Pawn=Cast<AJXWallPawn>(UGameplayStatics::GetPlayerPawn(this,0)))
    {
        Pawn->SetEyeHeight(DesktopEyeHeight);
        StandingOrigin=Pawn->GetActorLocation();
    }
    RoomFrame=StageFrame();
    if (IsAstralPhaseRound())
    {
        if (!SetupAstralPhaseChart())
        {
            const FString Error=Message;
            Menu(); Message=Error;
            return;
        }
        // The existing route samples visible static surfaces at their authored positions.
        AstralScene->Reset();
        // Read the placed Blueprint root after streaming has registered its components.
        // Retrying keeps the original placement even though the Boss has since moved.
        if (!AstralGroundRoute)
            AstralBossAuthoredPose = Boss->GetActorTransform().GetRelativeTransform(AstralScene->GetActorTransform());
        AstralBossLandedTransform = AstralBossAuthoredPose * AstralScene->GetActorTransform();
        Boss->SetActorTransform(AstralBossLandedTransform);
        AstralGroundRoute.Reset();
    }
    else if (CityHandPhase.IsValid() && !SetupCityHandChart())
    {
        const FString Error = Message;
        Menu(); Message = Error;
        return;
    }
    if (bPulseGrove)
    {
        if (!PreparePulseChairs())
        {
            Menu(); Message=TEXT("自由选曲缺少椅阵、出场标记、动画或 B3 材质，请检查 wyr 关卡和谱面。");return;
        }
        Patrol.Reset();
        PatrolPeriod=0.;
        UE_LOG(LogTemp,Display,TEXT("JX_PULSE ready boss=%s scale=%s feet=%s"),
            *Boss->GetActorLocation().ToString(),*Boss->GetActorScale3D().ToString(),*StandingOrigin.ToString());
    }
    else
    {
        BuildPatrol();
        if(Patrol.IsEmpty()){Menu();Message=TEXT("The configured Boss has no usable visible mesh bounds.");return;}
    }
    if (IsAstralPhaseRound())
    {
        AstralScene->Prepare();
    }
    else if (AJXCityHandPhase* Phase = CityHandPhase.Get())
    {
        AstralOculus = Muzzle ? Phase->Prepare(*Boss,*Muzzle,AstralEyeBeats.Num()) : nullptr;
        if (!AstralOculus.IsValid())
        {
            Menu(); Message = TEXT("City 缺少手部模型或无法建立手怪编队。");
            return;
        }
        PrepareCityMagePresentation();
    }
    Playhead=0.;
    if (AJXAstralEyeSky* Sky = AstralEyeSky.Get())
    {
        FVector Eye = StandingOrigin + FVector::UpVector * DesktopEyeHeight;
        FRotator InitialView = RoomFrame.Rotator();
        if (APlayerController* PC = GetWorld()->GetFirstPlayerController()) PC->GetPlayerViewPoint(Eye, InitialView);
        // Any hole, including an early player punch, reveals the sky on the same frame as the broken wall.
        if(const FTransform* Front=RoundFront())
        {
            Eye=Front->GetLocation();
            InitialView=Front->Rotator();
        }
        Sky->StartRound(Eye, InitialView.Yaw, Room);
    }
    if (!HasManualBreachOpening())
    {
        if (!bPulseGrove) { MoveBoss(); Boss->SetActorHiddenInGame(false); }
    }
    UE_LOG(LogTemp,Display,TEXT("JX_V62 calibration roomFloor=%s forward=%s standing=%s eyeCm=%.1f muzzle=%s legs=%d cycle=%.2f perfect=%.6f good=%.6f punchPerfect=%.6f punchEarly=%.6f punchLate=%.6f"),
        *RoomFrame.GetLocation().ToString(),*RoomFrame.GetUnitAxis(EAxis::X).ToString(),*StandingOrigin.ToString(),DesktopEyeHeight,*GetNameSafe(Muzzle),Patrol.Num(),PatrolPeriod,PerfectSeconds,GoodSeconds,
        PerfectPunchSeconds,GoodPunchEarlySeconds,GoodPunchLateSeconds);
    if(IsCityPrototype())PrepareCityEffects();
    if (bRiftRound && !Wave)
    {
        State = EState::Preroll;
        MouseEdges.Reset();
        return;
    }
    BeginRoundAudio();
}

void AJXWallConcert::BeginRoundAudio()
{
#if WITH_JX_PICO_ROOM_SCENE
    // A cold Vulkan pipeline cache can outlast the portal fade. PrepareWorld
    // enters Preroll when the room can take input. Let that tick start the
    // original PCM at zero instead of losing the first seconds behind loading.
    if (State==EState::Loading) return;
    // The first visible frame can still queue hundreds of pipelines. Give the
    // worker pool a bounded head start while the room is already rendering.
    // Never stall the game thread or change the playback clock after it starts.
    if (State==EState::Preroll && !Wave && PipelineStateCache::NumActivePrecacheRequests()>0)
    {
        const double Now=FPlatformTime::Seconds();
        if (PrecacheDeadline==0.) PrecacheDeadline=Now+1.5;
        if (Now<PrecacheDeadline) return;
    }
#endif
    // A chart starting at sample zero still needs a playable breach and count-in.
    // Wait for the room only for these early openings. PCM and chart times stay unchanged.
    if (!Wave && IsPulseGroveStage() && !Notes.IsEmpty() && Notes[0].Time<4.1)
    {
        if (State==EState::Loading) return;
        if (State==EState::Preroll) State=EState::Playing;
        Playhead=LastPCMTime=FrameSongTime=Notes[0].Time-4.1;
        bAwaitingPCM=bAudioDone=false;
        UE_LOG(LogTemp,Display,TEXT("JX_PULSE countIn first=%.6f from=%.6f"),Notes[0].Time,Playhead);
    }
    if (State==EState::Preroll) State = EState::Playing;
    MouseEdges.Reset();
    // A cold exterior may need the first part of the fade to finish streaming.
    // Run one voice from the room clock. Never restart it when the level appears.
    if (!Wave && (State==EState::Loading || Playhead>=0.))
    {
        if (bRiftRound)
            UE_LOG(LogTemp,Display,TEXT("JX_RIFT music song=%d silence=%.3f fade=%.1f start=0 loading=%d"),
                Song,GetWorld()->GetTimeSeconds()-RiftRestoredAt,RiftFadeSeconds,State==EState::Loading);
        PlayAudio(false);
    }
    if (State==EState::Loading) return;
    if (RiftSelect) RiftSelect->ForgetSelection();
    UE_LOG(LogTemp,Display,TEXT("JX_V70 start run=%u song=%d world=%s seconds=%.9f notes=%d boss=%s floor=%s"),
        PlaybackRun,Song,*Songs[Song].World.ToString(),Track->Seconds(),Notes.Num(),*Boss->GetPathName(),*GetNameSafe(Room->GetFloor()));
}

bool AJXWallConcert::SetMeasuredRoom(FVector FloorCenter,float FloorYaw,FVector2D HalfExtentCm,float WallHeightCm)
{
    if(State!=EState::Songs || FloorCenter.ContainsNaN() || HalfExtentCm.ContainsNaN() ||
        !FMath::IsFinite(FloorYaw) || !FMath::IsFinite(WallHeightCm) ||
        HalfExtentCm.X<100. || HalfExtentCm.Y<100. || WallHeightCm<190.f)return false;
    if (RiftSelect) RiftSelect->Leave(*Room, nullptr);
    PreloadRiftStage(INDEX_NONE);
    SetActorLocationAndRotation(FloorCenter,FRotator(0,FloorYaw,0));
    Room->HalfSizeCm=HalfExtentCm;
    Room->HeightCm=WallHeightCm;
    Room->RebuildRoom();
    return true;
}
void AJXWallConcert::Cue()
{
    const FNote& N=Notes[Index];
    Guard=ViewGuard(LaunchEye,LaunchLook);
    FilteredGuard=Guard;
    Origin=Muzzle->GetComponentLocation();
    CueWall=INDEX_NONE;
    Impact=Guard;
    Room->TraceWallSegment(Origin,Guard,CueWall,Impact);
    LastCue=Index;
    bInboundStruck=false;bReached=false;bSightMoved=false;DissolveTime=-10.;
    PreviousFlightTime=N.Time-CueLead(Index);
    InBall->SetVisibility(!N.Attack);
    InBall->SetWorldScale3D(FVector(BallRadiusCm/50.));
    InBall->SetWorldLocation(Origin);
    bIncomingThreat=false; bIncomingBlockedAtCue=false;
    if(!N.Attack)BeginIncoming();
    UE_LOG(LogTemp,Display,TEXT("JX_V70 cue run=%u cue=%s ref=%s attack=%d target=%.6f scheduled=%.6f observed=%.6f frame=%.6f face=%d threat=%d"),
        PlaybackRun,*N.Id.ToString(),*N.ReferenceId,N.Attack,N.Time,PreviousFlightTime,Playhead,FrameSongTime,CueWall,bIncomingThreat);
    if(bQA)UE_LOG(LogTemp,Display,TEXT("JX_V62 launch note=%d incoming=%d target=%.6f surface=%d from=%s aim=%s muzzleError=%.5f broken=%d"),
        Index,!N.Attack,N.Time,CueWall,*Origin.ToString(),*Guard.ToString(),FVector::Dist(Origin,Muzzle->GetComponentLocation()),Room->GetStruckShardCount());
}
void AJXWallConcert::TurnRift(float Degrees)
{
    if (!IsOpeningPlaying() && RiftSelect && State == EState::Songs && !WristCapturesInput()) RiftSelect->Turn(Degrees);
}

bool AJXWallConcert::TurnRiftAt(FVector OriginWorld, FVector DirectionWorld, float Degrees)
{
    return !IsOpeningPlaying() && RiftSelect && State == EState::Songs && !WristCapturesInput() && RiftSelect->TurnAt(OriginWorld,DirectionWorld,Degrees);
}

bool AJXWallConcert::ClickRift(FVector OriginWorld, FVector DirectionWorld)
{
    return !IsOpeningPlaying() && RiftSelect && State == EState::Songs && !WristCapturesInput() && RiftSelect->Click(OriginWorld, DirectionWorld);
}

void AJXWallConcert::StepPlayer(APawn& Pawn,const FVector& Direction,float DeltaSeconds) const
{
    if(WristCapturesInput())return;
    const bool bSelecting = RiftSelect && State == EState::Songs && RiftSelect->Active() && !RiftSelect->Closing();
    if(!Room || (!bSelecting && State!=EState::Playing && State!=EState::Tail && State!=EState::Results && State!=EState::Practice) ||
        Direction.ContainsNaN() || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds<=0.f)return;

    constexpr double FootprintRadiusCm=18.;
    constexpr double WalkSpeedCmPerSecond=68.;
    const FTransform& Frame = bSelecting ? Room->GetComponentTransform() : RoomFrame;
    const FVector LocalFeet=Frame.InverseTransformPosition(Pawn.GetActorLocation());
    const FVector LocalStep=Frame.InverseTransformVector(Direction.GetClampedToMaxSize(1.))*
        (WalkSpeedCmPerSecond*FMath::Min(DeltaSeconds,.08f));
    const double LimitX=FMath::Max(0.,Room->HalfSizeCm.X-FootprintRadiusCm);
    const double LimitY=FMath::Max(0.,Room->HalfSizeCm.Y-FootprintRadiusCm);
    const FVector NextFeet(FMath::Clamp(LocalFeet.X+LocalStep.X,-LimitX,bSelecting ? RiftSelect->MaxForward() : LimitX),
        FMath::Clamp(LocalFeet.Y+LocalStep.Y,-LimitY,LimitY),LocalFeet.Z);
    Pawn.SetActorLocation(Frame.TransformPosition(NextFeet));
}

void AJXWallConcert::Judge(bool Hit,bool IsPerfect)
{
    if(State!=EState::Playing || !bIncomingThreat || !bReached || !Notes.IsValidIndex(Index))return;
    if(Hit)
    {
        ++Blocks;
        bGuardConsumed=true;
        Feedback=IsPerfect?TEXT("PERFECT  /  格挡"):TEXT("GOOD  /  格挡");
        PlayPlayerGuardContact(Guard);
    }
    else
    {
        ++Misses;
        BreakPerfectStreak();
        PlayerHP=FMath::Max(0,PlayerHP-1);
        Feedback=TEXT("未挡住  /  生命 −1");
    }
    FeedbackTime=Playhead;
    UE_LOG(LogTemp,Display,TEXT("JX_V70 guard run=%u cue=%s target=%.6f stamp=%.6f decision=%.6f frame=%.6f hit=%d perfect=%d hp=%d score=%d"),
        PlaybackRun,*Notes[Index].Id.ToString(),Notes[Index].Time,AcceptedStamp,Playhead,FrameSongTime,Hit,IsPerfect,PlayerHP,Score);
    AcceptedStamp=-1.;
    bIncomingThreat=false;
    ++Index;
    if(PlayerHP==0)FinishBattle(false);
}
void AJXWallConcert::PlayGuardSound(FBreachVolley& Volley, bool bPerfect, bool bOnInput)
{
    if (Volley.bPlayedGuardSound || !Songs.IsValidIndex(Song) || !Notes.IsValidIndex(Volley.Cue)) return;
    const FJXRoomSong& SongEntry=Songs[Song];
    const float Volume=1.7f*(bPerfect?3.f:2.f);
    if (const USoundBase* Sound=PlayRandomCombatSound(SongEntry.GuardSuccessVariants,Volume,SongEntry.GuardSuccessSound.Get()))
    {
        Volley.bPlayedGuardSound=true;
        UE_LOG(LogJXCombatSfx, Verbose, TEXT("JX_DEFENSE_SFX play run=%u song=%d cue=%s contact=%.6f decision=%.6f asset=%s volume=%.2f perfect=%d input=%d press=%.6f"),
            PlaybackRun,Song,*Notes[Volley.Cue].Id.ToString(),Volley.Arrival,Playhead,*Sound->GetName(),Volume,bPerfect,bOnInput,GuardOn);
    }
}

void AJXWallConcert::JudgeBreach(FBreachVolley& Volley,bool Hit,EJXPunchGrade Grade)
{
    const int32 CueIndex=Volley.Cue;
    const double Arrival=Volley.Arrival;
    if(State!=EState::Playing || !Notes.IsValidIndex(CueIndex))return;
    const FNote& Note=Notes[CueIndex];
    const bool bDoubleDamage=EmpoweredGuardCues.Contains(CueIndex) || (Note.Attack && !IsPulseGroveStage()) || Note.bHeavyOnly;
    const int32 Damage=Hit?0:(bDoubleDamage?2:1);
    const bool Perfect=Hit && Grade==EJXPunchGrade::Perfect;
    const int32 Points=Hit && Perfect?FMath::Max(0,PerfectGuardScore):0;
    bBreachFlashPerfect=Perfect;
    if(Hit)
    {
        ++Blocks;
        bGuardConsumed=true;
        AddRhythmScore(Points, Perfect);
        Feedback=Perfect?FString::Printf(TEXT("PERFECT  /  格挡 +%d"),Points):
            Grade==EJXPunchGrade::Good?TEXT("GOOD  /  格挡"):TEXT("格挡成功");
        // Holding across beats still blocks damage. Only a graded block emits a contact wave or fallback sparks.
        if (Grade!=EJXPunchGrade::Miss && !PlayPlayerGuardContact(BreachFlashTarget) &&
            UsesSharedDefenseTiming() && GetWorld()->GetFirstPlayerController())
        {
            PrepareCityEffects();
            FVector Eye,Forward;
            const FVector Center=ViewGuard(Eye,Forward);
            const FVector Right=FVector::CrossProduct(FVector::UpVector,Forward)
                .GetSafeNormal(UE_SMALL_NUMBER,RoomFrame.GetUnitAxis(EAxis::Y));
            const FVector Up=FVector::CrossProduct(Forward,Right).GetSafeNormal();
            const FLinearColor Cyan(.12f,.84f,1.f);
            const FLinearColor Gold(1.f,.66f,.20f);
            const int32 RayCount=Perfect?8:6;
            for (int32 Ray=0;Ray<RayCount;++Ray)
            {
                const double Angle=(Ray+.5)*UE_DOUBLE_TWO_PI/RayCount;
                const FVector Radial=Right*FMath::Cos(Angle)+Up*FMath::Sin(Angle);
                const bool bAccent=Ray%2==0;
                const FLinearColor& Tint=Perfect && bAccent?Gold:Cyan;
                const float Strength=bAccent?(Perfect?1.15f:.88f):.54f;
                EmitCityEffect(Center+Radial*8.,Radial,Radial*(Perfect?17.:13.),
                    FVector(.105,.025,.025),Perfect?.26:.21,Tint,Strength,bAccent);
            }
        }
        // A held shield can block later arrivals without a new press.
        PlayGuardSound(Volley,Perfect,false);
    }
    else
    {
        ++Misses;
        BreakPerfectStreak();
        ApplyRhythmDamage(Damage, Note.Id);
        Feedback=FString::Printf(TEXT("未挡住  /  生命 −%d"),Damage);
    }
    FeedbackTime=Playhead;
    UE_LOG(LogTemp,Display,TEXT("JX_V70 guard run=%u cue=%s target=%.6f stamp=%.6f decision=%.6f frame=%.6f hit=%d perfect=%d hp=%d score=%d damage=%d points=%d"),
        PlaybackRun,*Note.Id.ToString(),Arrival,AcceptedStamp,Playhead,FrameSongTime,Hit,Perfect,PlayerHP,Score,Damage,Points);
    AcceptedStamp=-1.;
    if(PlayerHP<=0) EnterFixedDefeat(Arrival);
}

void AJXWallConcert::EnterFixedDefeat(double SongSeconds)
{
    State=EState::CityDefeated;
    if(GetAstralBoss()) { StopAstralAttackPose(); SetAstralPaused(true); }
    bWon=bGuard=false;
    ClearBreachVolleys();
    ResetProjectiles();
    ResetCityPose();
    ResetCityEffects();
    BreachShield->SetVisibility(false);
    ChargeCore->SetVisibility(false);
    ContactFlash->SetVisibility(false);
    ImpactFlash->SetVisibility(false);
    UE_LOG(LogTemp,Display,TEXT("JX_CITY defeated run=%u songTime=%.6f audioContinues=%d scores=%d hits=%d"),
        PlaybackRun,SongSeconds,!bAudioDone,Score,Attacks);
}
void AJXWallConcert::ApplyRhythmDamage(int32 Damage, FName Cue)
{
    if (Damage<=0 || PlayerHP<=0) return;
    const int32 HealthLost=FMath::Min(Damage,PlayerHP);
    PlayerHP-=HealthLost;
    if (!Songs.IsValidIndex(Song)) return;

    constexpr float Volume=2.f;
    if (const USoundBase* Sound=PlayRandomCombatSound(Songs[Song].PlayerHurtSounds,Volume))
        UE_LOG(LogJXCombatSfx, Verbose, TEXT("JX_HURT_SFX play run=%u song=%d cue=%s decision=%.6f damage=%d hp=%d asset=%s volume=%.2f"),
            PlaybackRun,Song,*Cue.ToString(),Playhead,HealthLost,PlayerHP,*Sound->GetName(),Volume);
}

USoundBase* AJXWallConcert::PlayRandomCombatSound(const TArray<TObjectPtr<USoundBase>>& Sounds, float Volume, USoundBase* Fallback)
{
    TArray<USoundBase*, TInlineAllocator<4>> Available;
    for (USoundBase* Sound : Sounds)
    {
        if (Sound) Available.Add(Sound);
    }
    USoundBase* Sound = Available.IsEmpty() ? Fallback : Available[FMath::RandHelper(Available.Num())];
    if (!Sound) return nullptr;
    UGameplayStatics::PlaySound2D(this, Sound, Volume, 1.f, 0.f, nullptr, this, false);
    return Sound;
}

void AJXWallConcert::PlayCombatSound(const TArray<TObjectPtr<USoundBase>>& Sounds, double ImpactSeconds, float Volume)
{
    if (const USoundBase* Sound=PlayRandomCombatSound(Sounds,Volume))
        UE_LOG(LogJXCombatSfx, Verbose, TEXT("JX_COMBAT_SFX play run=%u contact=%.6f asset=%s volume=%.2f"),
            PlaybackRun, ImpactSeconds, *Sound->GetName(), Volume);
}

void AJXWallConcert::PlayPunchHitSound(bool bPerfect, double ImpactSeconds)
{
    UE_LOG(LogJXCombatSfx, Verbose, TEXT("JX_ATTACK_SFX run=%u song=%d stamp=%.6f decision=%.6f perfect=%d"),
        PlaybackRun,Song,ImpactSeconds,Playhead,bPerfect);
    PlayCombatSound(bPerfect ? PerfectBossHitSounds : GoodBossHitSounds, ImpactSeconds, bPerfect ? 3.3f : 3.f);
}

void AJXWallConcert::PlayWallBreakSound(double ImpactSeconds)
{
    PlayCombatSound(WallBreakSounds, ImpactSeconds, .8f);
}

void AJXWallConcert::OnPhysicalBossHit(const FOutgoingShot& Shot,int32 CueIndex)
{
    const bool bCity=IsBreachBattle();
    if(State!=EState::Playing || (!bCity && BossHP<=0))return;
    ++Attacks;
    if(!bCity)--BossHP;
    const bool bOnBeat=Shot.bOnBeat && Shot.Cue==CueIndex && !ScoredShotNotes.Contains(CueIndex);
    const bool bPerfect=bOnBeat && Shot.bPerfect;
    if(!Shot.bPlayedPunchSound) PlayPunchHitSound(bPerfect, ShotImpactTime);
    if(bOnBeat)ScoredShotNotes.Add(CueIndex);
    const int32 Points=bOnBeat || bCity?FMath::Max(0,bPerfect?PerfectBossScore:GoodBossScore):0;
    AddRhythmScore(Points, bPerfect);
    const TCHAR* Grade=bOnBeat?(bPerfect?TEXT("PERFECT"):TEXT("GOOD")):TEXT("命中");
    Feedback=Points>0?FString::Printf(TEXT("%s  +%d"),Grade,Points):TEXT("命中");
    FeedbackTime=Playhead;
    const FNote* HitCue=Notes.IsValidIndex(CueIndex)?&Notes[CueIndex]:nullptr;
    UE_LOG(LogTemp,Display,TEXT("JX_V70 boss hit run=%u cue=%s points=%d hp=%d score=%d raw=%.6f calibrated=%.6f target=%.6f contact=%.6f"),
        PlaybackRun,HitCue?*HitCue->Id.ToString():TEXT("none"),Points,BossHP,Score,Shot.Raw,
        Shot.Calibrated,HitCue?HitCue->Time:-1.,ShotImpactTime);
    if(!bCity && BossHP==0)FinishBattle(true);
}
void AJXWallConcert::FinishBattle(bool bVictory)
{
    if(State!=EState::Playing && State!=EState::CityDefeated)return;
    if (bCityRewardsDirty) SaveCityRewards();
    // Defeat removed the round's effects. Results allow punching the remaining walls.
    if(State==EState::CityDefeated && CityCosmeticForStage()==ECityCosmetic::Wind) PrepareWaterGloves();
    if(State==EState::CityDefeated && CityCosmeticForStage()==ECityCosmetic::Fire) PrepareFireGloves();
    bWon=bVictory;
    State=EState::Results;
    RecordResult();
    if (CityCars) CityCars->StopMarking();
    StopAudio();
    bIncomingThreat=bShotActive=bGuard=false;
    AcceptedStamp=-1.;
    InBall->SetVisibility(false);
    ClearOutgoingShots();
    ChargeCore->SetVisibility(false);
    ClearBreachVolleys();
    BreachShield->SetVisibility(false);
    BreachTrail->SetVisibility(false);
    ContactFlash->SetVisibility(false);
    ImpactFlash->SetVisibility(false);
    ResetCityPose();
    ResetCityEffects();
    if (IsPulseGroveStage() && Boss)
    {
        GetWorldTimerManager().ClearAllTimersForObject(Boss);
        Boss->SetActorTickEnabled(false);
        if (auto* Samurai = Cast<ASkeletalMeshActor>(Boss)) Samurai->GetSkeletalMeshComponent()->bPauseAnims=true;
    }
    if(bWon && Boss && !IsBreachBattle())Boss->SetActorHiddenInGame(true);
    UE_LOG(LogTemp,Display,TEXT("JX_V70 result run=%u song=%d win=%d hp=%d boss=%d score=%d guard=%d hits=%d time=%.6f"),
        PlaybackRun,Song,bWon,PlayerHP,BossHP,Score,Blocks,Attacks,Playhead);
}
void AJXWallConcert::OnResultClick(FVector2D P,FVector2D Size)
{
    if(State!=EState::Results)return;
    const int32 Button=ResultButtonAt(P,Size);
    if(Button==0)InputKey(EKeys::Enter);
    else if(Button==1)InputKey(EKeys::R);
}
void AJXWallConcert::FinishChart()
{
    const bool bOpeningComplete = IsPulseGroveStage() ? bPulsePlayerOpened : !HasManualBreachOpening() || bAstralPlayerOpened;
    const bool bVictory = bOpeningComplete && (IsBreachBattle() ? PlayerHP > 0 : BossHP == 0);
    if (bVictory && IsAstralPhaseRound() && bAstralBossReady && bAstralBossHit && GetAstralBoss())
    {
        // As in City, a missed last note cannot leave the player waiting for another punch.
        AstralFinalPhase=EAstralFinalPhase::Settling;
        UpdateAstralFinale(Playhead+PostAudioVisualSeconds);
        return;
    }
    if (IsCityPrototype() && bVictory && CityMageHitAt >= 0.) StartCityMageDefeat(Playhead + PostAudioVisualSeconds);
    FinishBattle(bVictory);
}
void AJXWallConcert::UpdateRound()
{
    if(AstralFinalPhase!=EAstralFinalPhase::None)
    {
        UpdateAstralFinale(Playhead+PostAudioVisualSeconds);
        return;
    }
    if (PulseChairs)
    {
        if (UpdatePulseFinale(Playhead+PostAudioVisualSeconds)) return;
        TickPulseEntrance();
        if (State!=EState::Playing) return;
    }
    AdvanceAstralEyes();
    if(State!=EState::Playing)return;
    UpdateAstralFlinch(Playhead);
    UpdateAstralRecovery(Playhead);
    if(!IsBreachBattle() && !IsPulseGroveStage())MoveBoss();
    const double VisualTime=Playhead+PostAudioVisualSeconds;
    if(DissolveTime>=0.)
    {
        const double Fade=FMath::Clamp((Playhead-DissolveTime)/.095,0.,1.);
        FVector Eye,Direction;
        InBall->SetWorldLocation(IsBreachBattle()?Guard:ViewGuard(Eye,Direction));
        InBall->SetWorldScale3D(FVector(BallRadiusCm/50.*(1.-Fade)));
        if(Fade>=1.){DissolveTime=-10.;InBall->SetVisibility(false);}
    }
    if(IsBreachBattle())
    {
        UpdateNotesAt(Playhead);
        if(State==EState::Playing && (!HasManualBreachOpening() || bAstralBossReady))
        {
            if (IsPulseGroveStage()) { if (IsBreachBossCombatOpen()) MoveBreachBoss(); }
            else MoveBoss();
        }
    }
    TickOutgoing(VisualTime);
    if (PulseChairs && State==EState::Playing && UpdatePulseFinale(VisualTime)) return;
    if(State!=EState::Playing)return;
    if(AstralFinalPhase!=EAstralFinalPhase::None)
    {
        UpdateAstralFinale(VisualTime);
        return;
    }
    if(!IsBreachBattle()) UpdateNotesAt(Playhead);
    if(State==EState::Playing && bAudioDone && Track && Playhead>=Track->Seconds() && !bShotActive &&
        (IsBreachBattle() || Index>=Notes.Num()))FinishChart();
}
void AJXWallConcert::UpdateNotesAt(double SongSeconds)
{
    if(State!=EState::Playing || AstralFinalPhase!=EAstralFinalPhase::None)return;
    TGuardValue<double> Timestamp(Playhead,SongSeconds);
    if(IsBreachBattle())
    {
        if(IsBreachBossCombatOpen())TickBreachCues();
        return;
    }
    while(State==EState::Playing && Notes.IsValidIndex(Index))
    {
        const FNote& N=Notes[Index];
        if(Playhead<N.Time-CueLead(Index))break;
        if(LastCue!=Index)Cue();
        if(!N.Attack)FlyIncoming(N.Time);
        if(Playhead<N.Time)break;
        if(N.Attack)
        {
            if(Playhead<=N.Time+CueLate(N)+.000002)break;
            ++Index;
            continue;
        }
        if(!bIncomingThreat || !bReached)
        {
            AcceptedStamp=-1.;
            ++Index;
            continue;
        }
        if(!bGuardConsumed && AcceptedStamp<0. && GuardOn>=0. && GuardOn<=N.Time && (bGuard || GuardOff>=N.Time))
        {
            AcceptedStamp=N.Time;
            bInputPerfect=true;
        }
        if(AcceptedStamp>=0.){Judge(true,bInputPerfect);continue;}
        if(Playhead<=N.Time+CueLate(N)+.000002)break;
        Judge(false);
    }
}
void AJXWallConcert::TogglePause()
{
    if(State==EState::Paused)
    {
        LastAudioUpdate=FPlatformTime::Seconds();
        bAwaitingPCM=Wave && !bAudioDone;
        Room->SetComponentTickEnabled(true);
        SetAstralPaused(false);
        if (AJXCityHandPhase* Phase = CityHandPhase.Get()) Phase->SetOpeningAudioPaused(false);
        State=EState::Playing;
        Audio->SetPaused(false);
        UE_LOG(LogTemp,Display,TEXT("JX_V70 resume run=%u songTime=%.6f pcm=%.6f"),PlaybackRun,Playhead,LastPCMTime);
    }
    else if(State==EState::Playing)
    {
        MouseEdges.Reset();
        Audio->SetPaused(true);State=EState::Paused;
        SetBossVolleyAudioPaused(true);
        Room->SetComponentTickEnabled(false);SetGuardPose(false);
        SetAstralPaused(true);
        if (AJXCityHandPhase* Phase = CityHandPhase.Get()) Phase->SetOpeningAudioPaused(true);
        UE_LOG(LogTemp,Display,TEXT("JX_V70 pause run=%u songTime=%.6f pcm=%.6f"),PlaybackRun,Playhead,LastPCMTime);
    }
}
// The rift returns the persistent song index, not the left-to-right shortcut number.
void AJXWallConcert::ActivateRiftEntry(int32 Entry, bool bFromGate)
{
    if (State != EState::Songs || Entry < 0 || Entry >= FJXRiftSurface::GateCount) return;
    if (!bFromGate || Entry!=RiftPreloadSong) PreloadRiftStage(INDEX_NONE);
    if (RiftSelect) RiftSelect->Leave(*Room, GetWorld()->GetFirstPlayerController());
    Message.Reset();
    bRiftRound = bFromGate && Entry < 3;
    RiftRestoredAt = bRiftRound ? GetWorld()->GetTimeSeconds() : -1.;
    if (Entry == 4) OpenHistory();
    else if (Entry == 3) OpenCityRewards(false);
    else if (Entry == 2) OpenPulseLibrary();
    else if (SelectTrack(Entry))
    {
        if (bFromGate) State=EState::Custom;
        else RequestRound();
    }
    if (State == EState::Songs) { bRiftRound = false; PreloadRiftStage(INDEX_NONE); }
}

void AJXWallConcert::InputKey(FKey Key)
{
    if(State==EState::Practice)
    {
        if(Key==EKeys::Escape||Key==EKeys::R)EndPractice();
        return;
    }
    if(State==EState::CityRewards)
    {
        if(Key==EKeys::R)CloseCityRewards();
        return;
    }
    if(State==EState::Songs)
    {
        if (IsTitleShowing() && TitleConfirmKeys().Contains(Key))
        {
            if (TitleExitElapsed < 0.f)
            {
                PlayUISound(EJXUISound::Accept);
                TitleExitElapsed = 0.f;
            }
            return;
        }
        if (RiftSelect && RiftSelect->Closing()) return;
#if WITH_EDITOR
        if (Key == EKeys::B) { OpenChartPicker(); return; }
        if (Key == EKeys::T || Key == EKeys::Y)
        {
            OpenChartRecorder(Key == EKeys::T ? 0 : 1);
            if (State == EState::ChartAuthor) PlayUISound(EJXUISound::Click);
            return;
        }
#endif
        if (Key == EKeys::One) ActivateRiftEntry(1);
        else if (Key == EKeys::Two) ActivateRiftEntry(0);
        else if (Key == EKeys::Three) ActivateRiftEntry(2);
        return;
    }
    if(State==EState::ChartAuthor){ChartRecorderKey(Key);return;}
    if(State==EState::Custom && bHistory)
    {
        if(Key==EKeys::R || Key==EKeys::Escape)
        {
            PlayUISound(EJXUISound::Back);
            Menu();
        }
        else if(Key==EKeys::Left || Key==EKeys::Right)
        {
            const int32 Page=FMath::Clamp(HistoryPage+(Key==EKeys::Left?-1:1),0,HistoryPageCount()-1);
            if(Page!=HistoryPage) PlayUISound(EJXUISound::Click);
            HistoryPage=Page;
        }
        return;
    }
    if(Key==EKeys::R || (Key==EKeys::Escape && (State==EState::Rules || State==EState::Custom)))
    {
        PlayUISound(EJXUISound::Back);
        if(State==EState::Custom && Song==2 && !bPulseLibrary && !bChartPicker) OpenPulseLibrary();
        else Menu();
        return;
    }
    if(State==EState::Custom && bChartPicker)
    {
        const FKey Choices[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,
            EKeys::Six,EKeys::Seven,EKeys::Eight,EKeys::Nine,EKeys::Zero};
        for(int32 I=0;I<UE_ARRAY_COUNT(Choices);++I)
        {
            if(Key!=Choices[I])continue;
            const int32 Row=I%5;
            OpenChartRecorder(Row<2?1-Row:2,I>=5,Row<2?INDEX_NONE:Row-2);
            PlayUISound(EJXUISound::Click);
            break;
        }
        return;
    }
    if(Key==EKeys::Enter && (State==EState::Custom || State==EState::Rules))
    {
        if(!Track || bAnalyzingPulse || (Song==2 && Notes.IsEmpty()))return;
        PlayUISound(EJXUISound::Accept);
        if (UIButtonVoice.IsValid()) UIButtonVoice->FadeOut(.54f, 0.f);
        if(State==EState::Custom)RequestRound();
        else if(!QueueRoomEntry(false))Start();
        return;
    }
    if(State==EState::Rules)return;
    if(State==EState::Custom)
    {
        if(bPulseLibrary)
        {
            const FKey Rows[]={EKeys::One,EKeys::Two,EKeys::Three};
            static_assert(UE_ARRAY_COUNT(Rows)==UE_ARRAY_COUNT(JXPulseLibrary::Songs));
            for(int32 I=0;I<UE_ARRAY_COUNT(Rows);++I)
                if(Key==Rows[I])
                {
                    PlayUISound(EJXUISound::Click);
                    BeginPulseImport(JXPulseLibrary::Wave(I),I);
                    return;
                }
            if(Key==EKeys::Five){PlayUISound(EJXUISound::Click);OpenCustom();}
            return;
        }
        if(bAnalyzingPulse || !Track)return;
        if(Key==EKeys::D || Key==EKeys::H)
        {
            const bool Hard=Key==EKeys::H;
            if(Hard!=bPulseHard)
            {
                bPulseHard=Hard;
                if(Song<2)
                {
                    Message.Reset();
                    if(!ReadFixedChart())
                    {
                        const FString Failure=Message;
                        bPulseHard=!Hard;
                        ReadFixedChart();
                        Message=Failure;
                    }
                    UE_LOG(LogTemp,Display,TEXT("JX_FIXED difficulty song=%d hard=%d marks=%d"),Song,bPulseHard,ManualBeats.Num());
                }
                else if(!MakeCustomChart()){bPulseHard=!Hard;MakeCustomChart();}
                PlayUISound(EJXUISound::Click);
            }
            return;
        }
        if(Song<2)return;
        if(Key==EKeys::SpaceBar)
        {
            if(bPreview)StopAudio();else PlayAudio(true);
            PlayUISound(EJXUISound::Click);
            return;
        }
        if(Key==EKeys::Left || Key==EKeys::Right)
        {
            const auto& Clock=Track->Pulse.Beats.empty()?Track->Pulse.Onsets:Track->Pulse.Beats;
            if(Clock.empty())return;
            const double PreviousOffset=LocalOffset;
            LocalOffset=FMath::Clamp(LocalOffset+(Key==EKeys::Left?-.005:.005),Clock.front().Time-.30,Clock.front().Time+.30);
            bManualOffset=true;
            if(!MakeCustomChart())
            {
                LocalOffset=PreviousOffset;
                MakeCustomChart();
            }
            PlayUISound(EJXUISound::Click);
        }
        if(Key==EKeys::Home){bManualOffset=false;MakeCustomChart();PlayUISound(EJXUISound::Click);}
        return;
    }
    if(Key==EKeys::P && (State==EState::Playing || State==EState::Paused))
    {
        TogglePause();
        PlayUISound(EJXUISound::Click);
        return;
    }
    if(Key==EKeys::Enter && (State==EState::Results || State==EState::Paused) && Track)
    {
        PlayUISound(EJXUISound::Accept);
        if (Song==2 && UIButtonVoice.IsValid()) UIButtonVoice->FadeOut(.54f, 0.f);
        RequestRound();
        return;
    }
    if(Key==EKeys::LeftBracket || Key==EKeys::RightBracket)
        AVOffsetSeconds=FMath::Clamp(AVOffsetSeconds+(Key==EKeys::LeftBracket?-.005f:.005f),-.3f,.3f);

}
void AJXWallConcert::Tick(float Dt)
{
    Super::Tick(Dt);
#if WITH_JX_PICO_ROOM_SCENE
    JXOpenXR::UpdateWorldLock();
#endif
#if PLATFORM_ANDROID
    UpdateXRRoom();
#elif WITH_EDITOR
    if(bWaitingForWall && SimulatedWallReadyAt>0. && FPlatformTime::Seconds()>=SimulatedWallReadyAt)
        CompleteRoomEntry();
#endif
#if !UE_BUILD_SHIPPING
    if(LockedFront.IsSet() && Room && Stream && (State==EState::Playing || State==EState::Practice) &&
        FPlatformTime::Seconds()>=NextStagePoseLog)
    {
        NextStagePoseLog=FPlatformTime::Seconds()+.5;
        if(const auto* ViewPC=GetWorld()->GetFirstPlayerController())
        {
            FVector Eye;
            FRotator Look;
            ViewPC->GetPlayerViewPoint(Eye,Look);
            UE_LOG(LogTemp,Display,TEXT("JX_FRONT lock cameraYaw=%.2f fixedYaw=%.2f roomYaw=%.2f levelYaw=%.2f levelCm=%s"),
                Look.Yaw,RoomFrame.Rotator().Yaw,Room->GetComponentRotation().Yaw,
                Stream->LevelTransform.Rotator().Yaw,*Stream->LevelTransform.GetLocation().ToString());
        }
    }
#endif
    if (IsOpeningPlaying())
    {
        APlayerController* Viewer=GetWorld()->GetFirstPlayerController();
        if (!Viewer || !Viewer->PlayerCameraManager) return;
        Viewer->CurrentMouseCursor=EMouseCursor::None;
        bool bSkip = false;
        for (const FKey& Key : TitleConfirmKeys())
            if (Key.IsValid() && Viewer->WasInputKeyJustPressed(Key)) { bSkip = true; break; }
        const bool bIntroWrist=WristUI && UsesGloveAim() && WristUI->Frame(Viewer,Dt);
        OpeningSession->Advance(Dt,!bIntroWrist && (bSkip || OpeningSession->SwipeToSkip(*Viewer)));
        if (OpeningSession->Revealing() && RiftSelect)
        {
            if (!RiftSelect->Active()) RiftSelect->Enter(*this,*Viewer);
            RiftSelect->Tick(*Viewer,Dt,false);
        }
        MouseEdges.Reset();
        if (!IsOpeningPlaying())
        {
            Viewer->CurrentMouseCursor=Viewer->DefaultMouseCursor;
            Viewer->FlushPressedKeys();
        }
        return;
    }
    UpdateLobbyMusic();
    if(bAnalyzingPulse)PollPulseImport();
    SongBefore=Playhead;PlatformBefore=PlatformNow;PlatformNow=FPlatformTime::Seconds();
    const bool bRiftAudioLoading=bRiftRound && State==EState::Loading && Wave!=nullptr;
    if (State==EState::Playing && !Wave && Playhead<0. && IsPulseGroveStage())
    {
        Playhead=FMath::Min(0.,Playhead+Dt);
        if (Playhead>=0.) PlayAudio(false);
    }
    else if(bPreview||State==EState::Playing||State==EState::CityDefeated||bRiftAudioLoading)
    {
        const double Now=FPlatformTime::Seconds();
        double RendererPCM;
        if (!bAudioDone && !bAwaitingPCM && (State == EState::Playing || bRiftAudioLoading || (bPreview && IsPulseGroveStage())) && Wave &&
            Wave->RecoverRenderedCursor(LastPCMTime,Now,RendererPCM))
        {
            LastPCMTime = RendererPCM;
            LastAudioUpdate = Now;
        }
        const double Interpolation=!bAwaitingPCM && (!Wave || !Wave->IsFollowingRenderFrames()) ?
            FMath::Clamp(Now-LastAudioUpdate,0.,.035) : 0.;
        if(!bAwaitingPCM)Playhead=FMath::Max(Playhead,FMath::Clamp(LastPCMTime+Interpolation-OutputLead(),0.,Track?Track->Seconds():0.));
        if(bAudioDone && Track)
            Playhead=FMath::Max(Playhead,Track->Seconds()-FMath::Max(0.,OutputLead()-(Now-AudioFinishedAt)));
        if(!bAudioDone && Now-LastAudioUpdate>3.)
        {
            UE_LOG(LogTemp,Warning,TEXT("JX_V70 audio stall run=%u songTime=%.6f lastPCM=%.6f"),PlaybackRun,Playhead,LastPCMTime);
            if(bPreview)StopAudio();else Menu();
            Message=TEXT("Audio playback clock stalled. Check your output device and retry.");
            if(State==EState::ChartAuthor)CityRecorderMessage=Message;
            return;
        }
    }
    FrameSongTime=Playhead;
    // Audio callbacks can arrive in bursts. Filter only the drawn radius,
    // never the playhead, shot timestamps, scoring or audio playback.
    if(UsesGloveAim() && State==EState::Playing && !bAwaitingPCM && !bAudioDone)
    {
        const double Now=FPlatformTime::Seconds();
        const double Elapsed=Now-RingFrameAt;
        const double Predicted=RingClock+Elapsed;
        if(RingFrameAt<0. || Elapsed>.09 || FMath::Abs(Predicted-Playhead)>.045)
            RingClock=Playhead;
        else
            RingClock=FMath::Max(RingClock,Playhead+FMath::Clamp(.76*(Predicted-Playhead),-.014,.014));
        RingFrameAt=Now;
    }
    else { RingClock=Playhead; RingFrameAt=-1.; }
    UpdateBossDodgeTracking();
    if (State == EState::Playing || State == EState::CityDefeated)
    {
        if (AJXAstralEyeSky* Sky = AstralEyeSky.Get()) Sky->SetSongTime(Playhead);
        SetAstralPhaseTime(Playhead);
        UpdateCityHandTransition(Playhead);
        UpdateAstralJumpFX(Playhead);
    }
    auto* PC=GetWorld()->GetFirstPlayerController();
    if(!PC || !PC->PlayerCameraManager)return;
    // Keep GameAndUI capture during the title so a mouse move cannot turn the camera.
    // Consume the last frame of the exit as well, even if a menu button lies under the pointer.
    const bool bTitleFrame = IsTitleShowing();
    if (bTitleFrame)
    {
        PC->CurrentMouseCursor = EMouseCursor::None;
        TitleElapsed += Dt;
        if (TitleExitElapsed >= 0.f)
        {
            TitleExitElapsed += Dt;
            if (TitleExitElapsed >= .85f) CloseTitle();
        }
        else
        {
            if (GEngine && GEngine->IsStereoscopic3D())
            {
                if (!TitleTouch) TitleTouch = MakeShared<FJXTitleTouch>();
                if (!WristCapturesInput() && TitleTouch->Update(this, TitleElapsed, Dt)) InputKey(EKeys::Enter);
            }
            else TitleTouch.Reset();
            for (const FKey& Key : TitleConfirmKeys())
            {
                if (TitleExitElapsed >= 0.f || WristCapturesInput()) break;
                if (!Key.IsValid() || !PC->WasInputKeyJustPressed(Key)) continue;
                InputKey(Key);
                break;
            }
        }
    }
    else if (bTitleActive) CloseTitle();
    const bool OpeningWrist=State==EState::Results && !WristCapturesInput() && PC->WasInputKeyJustPressed(EKeys::M);
    const bool bToggleResultsPointer=State==EState::Results && !WristCapturesInput() && !OpeningWrist && PC->WasInputKeyJustPressed(EKeys::Tab);
    if(State!=EState::Results) bResultsPointer=false;
    else if(bToggleResultsPointer)
    {
        bResultsPointer=!bResultsPointer;
        PlayUISound(EJXUISound::Click);
    }
    if(bToggleResultsPointer || OpeningWrist)
    {
        // A click received on the switch frame must not cross into the other input mode.
        MouseEdges.RemoveAll([](const FMouseEdge& E){return E.CityControl==ECityDesktopInput::None;});
    }
    const bool MenuCursor=PracticePointer() || WristCapturesInput() || State==EState::Songs || State==EState::Custom || State==EState::ChartAuthor ||
        bResultsPointer || State==EState::CityRewards || State==EState::Rules;
    if(PC->bShowMouseCursor!=MenuCursor)
    {
        PC->bShowMouseCursor=MenuCursor;
        if(MenuCursor){FInputModeGameAndUI Mode;Mode.SetHideCursorDuringCapture(false);PC->SetInputMode(Mode);}
        else
        {
            FInputModeGameOnly Mode;
            if(State==EState::Results||State==EState::Practice) Mode.SetConsumeCaptureMouseDown(false);
            PC->SetInputMode(Mode);
        }
    }
    if(!WristUI && (State==EState::CityRewards || State==EState::Rules) &&
        !bTitleFrame && !bToggleResultsPointer && PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))
    {
        float MX,MY;
        int32 Width,Height;
        PC->GetViewportSize(Width,Height);
        if(PC->GetMousePosition(MX,MY))
        {
            const FVector2D Point(MX,MY), Size(Width,Height);
            if(State==EState::CityRewards)OnCityRewardsClick(Point,Size);
            else if(State==EState::Rules)
            {
                const int32 Button=RulesButtonAt(Point,Size);
                if(Button==0)InputKey(EKeys::Enter);
                else if(Button==1)InputKey(EKeys::R);
            }
        }
    }
    if(bTimingQA)RunTimingQA();
    // Synthetic Enhanced Input keys can bypass the viewport/controller callback. On that path use the observed edge.
    const auto QueueObservedPunch=[&](FKey Key,bool bLeft)
    {
        if(PC->WasInputKeyJustPressed(Key) && !MouseEdges.ContainsByPredicate([bLeft](const FMouseEdge& E)
            {return E.CityControl==ECityDesktopInput::None && E.Left==bLeft && E.Down;}))
            QueueMouseEdge(Key,true,PlatformNow);
    };
    if(State==EState::Playing && !WristCapturesInput() && !bQA && !bTimingQA)
    {
        const bool bSpaceGuard=UsesSpaceGuard();
        if(!MouseEdges.ContainsByPredicate([](const FMouseEdge& E){return E.CityControl==ECityDesktopInput::Shield;}))
        {
            const bool Held=PC->IsInputKeyDown(EKeys::SpaceBar);
            // When no timestamped key edge arrived, reconcile an already-held Space key before processing punches.
            bDesktopSpaceGuardHeld=Held;
            if(bSpaceGuard && !bGuardPoseRaised && (!CityHandPhase.IsValid() || IsBreachBossCombatOpen()) &&
                Held!=(UsesGuardTap()?bAstralSpaceHeld:bGuard))
                QueueMouseEdge(EKeys::SpaceBar,Held,PlatformNow);
        }
        if(bSpaceGuard) QueueObservedPunch(EKeys::LeftMouseButton,true);
        else if(bMouseGuard && !bGuardPoseRaised && !MouseEdges.ContainsByPredicate([](const FMouseEdge& E){return E.Left;}))
        {
            const bool Held=PC->IsInputKeyDown(EKeys::LeftMouseButton);
            if(Held!=bGuard)QueueMouseEdge(EKeys::LeftMouseButton,Held,PlatformNow);
        }
        if(UsesBossDodgeInput())
        {
            static const FKey DodgeKeys[]={EKeys::LeftShift,EKeys::RightShift,EKeys::Q,EKeys::E};
            for(int32 KeyIndex=0;KeyIndex<UE_ARRAY_COUNT(DodgeKeys);++KeyIndex)
            {
                const bool Held=PC->IsInputKeyDown(DodgeKeys[KeyIndex]);
                if(Held==((CityPoseKeys&(1u<<KeyIndex))!=0))continue;
                const ECityDesktopInput Control=ECityDesktopInput(uint8(ECityDesktopInput::ShiftLeft)+KeyIndex);
                if(!MouseEdges.ContainsByPredicate([Control](const FMouseEdge& E){return E.CityControl==Control;}))
                    QueueMouseEdge(DodgeKeys[KeyIndex],Held,PlatformNow);
            }
        }
        QueueObservedPunch(EKeys::RightMouseButton,false);
    }
    else if(State==EState::Results||State==EState::Practice)
    {
        if(!MouseEdges.ContainsByPredicate([](const FMouseEdge& E){return E.CityControl==ECityDesktopInput::Shield;}))
            bDesktopSpaceGuardHeld=PC->IsInputKeyDown(EKeys::SpaceBar);
        if(!PracticePointer() && !bResultsPointer && !bToggleResultsPointer && !WristCapturesInput() && !OpeningWrist)
        {
            QueueObservedPunch(EKeys::LeftMouseButton,true);
            QueueObservedPunch(EKeys::RightMouseButton,false);
        }
    }
    if(WristUI)WristUI->AdvancePress(Dt);
    if(State!=EState::ChartAuthor)DrainMouseEdges();
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
    TickSimHands();
#endif
    if(State==EState::Playing && UsesGuardTap())ExpireAstralGuardTap(Playhead);
    if(UsesBossDodgeInput() && State==EState::Playing)
        if(AJXWallPawn* Pawn=Cast<AJXWallPawn>(PC->GetPawn()))Pawn->SetDodgeOffset(CityDodgeOffsetAt(Playhead));
    UpdatePlayerPresentation(*PC,Dt);
    const bool bWristFrame=WristUI && (UsesGloveAim() ||
        (!bTitleFrame && !(RiftSelect && RiftSelect->Closing()))) && WristUI->Frame(PC,Dt);
    if(State==EState::ChartAuthor && !bWristFrame && !WristCapturesInput())
    {
        TickChartRecorder(*PC);
        if(State!=EState::ChartAuthor)return;
    }
    else if(State==EState::ChartAuthor && UsesGloveAim())
    {
        ChartTouch.Reset();
        ChartDrag=EChartDrag::None;
        MouseEdges.Reset();
    }
    static const FKey Keys[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,EKeys::Six,EKeys::Seven,EKeys::Eight,EKeys::Nine,EKeys::Zero,
        EKeys::Period,EKeys::BackSpace,EKeys::B,EKeys::SpaceBar,EKeys::D,EKeys::H,EKeys::Home,EKeys::Left,EKeys::Right,EKeys::LeftBracket,EKeys::RightBracket,
        EKeys::Enter,EKeys::P,EKeys::R,EKeys::T,EKeys::Y,EKeys::K,EKeys::J,EKeys::Up,EKeys::Down,EKeys::End,EKeys::Z,EKeys::Delete,EKeys::M,EKeys::Escape};
    const bool bRiftTools=!bTitleFrame && !bWristFrame && State==EState::Songs && !WristCapturesInput() && RiftSelect;
    const bool bOpenHistory=bRiftTools && RiftSelect->WantsShortcut(*PC,true);
    if (bTitleFrame && !bWristFrame)
    {
        // A direct stage or chart shortcut still works. A simultaneous Enter cannot skip Rules.
        static const FKey Shortcuts[] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::T, EKeys::Y};
        for (const FKey& Key : Shortcuts)
        {
            if (!PC->WasInputKeyJustPressed(Key)) continue;
            InputKey(Key);
            break;
        }
    }
    else if(bRiftTools && WristUI && WristUI->Contact(AJXWristUI::EPress::Shortcut)>=0)
    {
        PlayUISound(EJXUISound::Click);
        OpenChartPicker(true);
    }
    else if (bOpenHistory || (bRiftTools && RiftSelect->WantsShortcut(*PC,false)))
    {
        // Consume this edge before dial dragging or the new page can process it.
        if(!bOpenHistory && WristUI)
        {
            int32 W,H;
            PC->GetViewportSize(W,H);
            const auto Button=RiftSelect->ShortcutButton(FVector2D(W,H));
            if(Button.IsSet())WristUI->RequestPress(AJXWristUI::EPress::Shortcut,0,
                WristUI->ScreenPoint(*PC,Button->GetCenter()));
        }
        else
        {
            PlayUISound(EJXUISound::Click);
            if(bOpenHistory)OpenHistory();else OpenChartPicker(true);
        }
    }
    else if(!bWristFrame) for (FKey Key:Keys)
    {
        if (!PC->WasInputKeyJustPressed(Key)) continue;
        // Numerical song commands belong to isolated regression fixtures.
        // Preserve number bindings in chart editing, import and gameplay.
        if (State==EState::Songs && (Key==EKeys::One || Key==EKeys::Two || Key==EKeys::Three))
        {
#if WITH_EDITOR
            if (!FParse::Param(FCommandLine::Get(),TEXT("JXCityHandPhaseQA")) &&
                !FParse::Param(FCommandLine::Get(),TEXT("JXAstralIntegrationQA")) &&
                !FParse::Param(FCommandLine::Get(),TEXT("JXAstralPhaseQA"))) continue;
#else
            continue;
#endif
        }
        InputKey(Key);
    }
    // The title and its release frame own input. A confirmed round clears the dial, a subpage preserves it.
    if (RiftSelect)
    {
        if (State == EState::Songs && !bTitleFrame && !bWristFrame && !WristCapturesInput())
        {
            if (!RiftSelect->Active()) RiftSelect->Enter(*this, *PC);
            const int32 Entry = RiftSelect->Tick(*PC, Dt);
            if (Entry != INDEX_NONE) ActivateRiftEntry(Entry,true);
#if !PLATFORM_ANDROID
            // Hand tracking can oscillate across a portal boundary every frame.
            // Android only streams on RequestRound, after Start is confirmed.
            else PreloadRiftStage(RiftSelect->ApproachingSong());
#endif
        }
        else if (RiftSelect->Active() && State==EState::Songs && WristCapturesInput())
        {
            const bool Reaching=WristUI && WristUI->DialBusy();
            RiftSelect->SuspendForWrist(Reaching);
            if(Reaching)RiftSelect->Tick(*PC,Dt,false);
        }
        else if (RiftSelect->Active() && State!=EState::Songs)
        {
            PreloadRiftStage(INDEX_NONE);
            RiftSelect->Leave(*Room, PC);
        }
    }
    if(State==EState::Practice)TickPractice(*PC,Dt);
    // Only dim the local room lighting while reading. No changes to
    // exposure, the level lights, or the physical passthrough image.
    if(RoomLamp)
    {
        const bool Reading=State==EState::Rules||State==EState::Custom||State==EState::ChartAuthor||
            State==EState::Loading||State==EState::Practice||State==EState::CityRewards||WristCapturesInput();
        const float Target=Reading?1200.f:4600.f;
        if(RoomLamp->Intensity!=Target)
            RoomLamp->SetIntensity(FMath::FInterpConstantTo(RoomLamp->Intensity,Target,Dt,11600.f));
    }
    TickUIAudio(*PC, Dt);
    if (bRiftRound && !Wave && (State == EState::Preroll || State == EState::Loading) &&
        GetWorld()->GetTimeSeconds()-RiftRestoredAt >= RiftSilence)
        BeginRoundAudio();
    if(State==EState::Loading)
    {
        PrepareWorld();
        if(State==EState::Loading && FPlatformTime::Seconds()-LoadStarted>30.){Menu();Message=TEXT("World load timed out.");}
    }
    if(bQA)RunQA();
    if(State==EState::Playing && (!bAwaitingPCM || bAudioDone))
    {
        // An authored last punch can still be in flight when the PCM reaches EOF.
        // Only its presentation runs on. Judgement stays on the recorded audio time.
        if(bAudioDone && Track && Playhead>=Track->Seconds()) PostAudioVisualSeconds+=Dt;
        UpdateRound();
        if(State==EState::Playing)TickBossVolleyAudio();
    }
    if(bQA)QAView();
    if(PausedSong)return; // Preview time must never drive the suspended encounter.
    if(IsCityPrototype())TickCityEffects();
    TickCityMagePresentation();
    // Settle after combat callbacks have unwound. On a headset the waiting
    // state obscures the wrist menu and can last several minutes.
    if(State==EState::CityDefeated && (UsesGloveAim() || (bAudioDone && Track && Playhead>=Track->Seconds())))
        FinishChart();
    if(State==EState::Results||State==EState::Practice)TickOutgoing(GetWorld()->GetTimeSeconds());
    // Present the resolved position and contact together, including sweeps within one tick.
    if(ThunderGlove) ThunderGlove->Render(Dt);
    if(!WaterCasts.IsEmpty()) PresentWaterCasts(Dt);
    if(State!=EState::ChartAuthor && bPreview && (bAudioDone || Playhead>=12.))StopAudio();
}


