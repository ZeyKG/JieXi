#include "JXWallConcert.h"
#include "JXRiftSelect.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "UnrealClient.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Sound/SoundBase.h"

// Run once per map with -game -Unattended -JXSongMenuQA -UserDir=<fresh absolute JXSongMenuQA_* dir> -JXRiftWav=<absolute WAV>.
struct FJXSongMenuRegression
{
    using EState = AJXWallConcert::EState;
    FString Map, Fixture;
    const double Started = FPlatformTime::Seconds();
    bool bImporting = false;
    bool bFinished = false;
    bool bReturning = false;
    const bool bUIAudio = FParse::Param(FCommandLine::Get(), TEXT("JXUIAudioQA"));
    bool bWaitingForRound = false;

    using FVoice = TWeakObjectPtr<UAudioComponent>;
    static bool Plays(FVoice Voice, const TArray<FJXUIClip>& Bank)
    {
        USoundBase* Sound = Voice.IsValid() ? Voice->GetSound() : nullptr;
        return Sound && Bank.ContainsByPredicate([Sound](const FJXUIClip& Clip){ return Clip.Sound == Sound; });
    }

    static bool KeyPlays(AJXWallConcert& C, FKey Key, EJXUISound Kind, EState Expected)
    {
        const FVoice Before = C.UIButtonVoice;
        C.InputKey(Key);
        if (C.State != Expected || !C.UIButtonVoice.IsValid() || C.UIButtonVoice == Before) return false;
        if (Kind == EJXUISound::Click) return Plays(C.UIButtonVoice, C.UIClicks);
        return C.UIButtonVoice->GetSound() == (Kind == EJXUISound::Accept ? C.UIAccept.Sound : C.UIBack.Sound);
    }

    // Repeated samples and a second hand must leave the first voice alone until both lift.
    static bool CheckHands(AJXWallConcert& C)
    {
        const auto Check = [](const FVoice& Voice, const TArray<FJXUIClip>& Bank, auto Sample)
        {
            const FName Id(TEXT("QA_TestControl"));
            Sample(Id, false);
            const FVoice First = Voice;
            if (!Plays(First, Bank)) return false;
            Sample(Id, false);
            Sample(Id, true);
            Sample(NAME_None, false);
            Sample(Id, true);
            if (Voice != First) return false;
            Sample(NAME_None, true);
            Sample(Id, true);
            if (Voice == First || !Plays(Voice, Bank)) return false;
            Sample(NAME_None, true);
            return true;
        };
        return Check(C.UIHoverVoice, C.UIHovers, [&](FName Id, bool Right){ C.SetUIIconHover(Id, Right); }) &&
            Check(C.UIButtonVoice, C.UIClicks, [&](FName Id, bool Right){ C.SetUIButtonContact(Id, EJXUISound::Click, Right); });
    }

    static bool CheckIcons(AJXWallConcert& C)
    {
        // At unit HUD scale the custom panel starts at (32,109), first symbol at (+50,+170).
        const FVector2D View(1120,630);
        const FVoice Button = C.UIButtonVoice;
        C.UpdateCustomIconHover(FVector2D(-1,-1), View);
        for (int32 I = 0; I < 3; ++I)
        {
            const FVector2D Point(82 + I * 163,279);
            const FVoice Before = C.UIHoverVoice;
            C.UpdateCustomIconHover(Point, View);
            const FVoice Hover = C.UIHoverVoice;
            if (Hover == Before || !Plays(Hover, C.UIHovers)) return false;
            C.UpdateCustomIconHover(Point, View);
            if (C.UIHoverVoice != Hover || C.UIButtonVoice != Button) return false;
        }
        C.UpdateCustomIconHover(FVector2D(-1,-1), View);
        return C.IconPointers[2].IsNone();
    }

    void Finish(const TCHAR* Error = nullptr)
    {
        bFinished = true;
        UE_LOG(LogTemp, Display, TEXT("JX_SONG_MENU_QA %s map=%s %s"),
            Error ? TEXT("FAIL") : TEXT("PASS"), *Map, Error ? Error : TEXT("rift=active internal-fixtures=ok chart=Y,T returns=ok"));
        FPlatformMisc::RequestExitWithStatus(false, Error ? 1 : 0);
    }

    bool IsIsolated() const
    {
        FString User;
        if (!FParse::Value(FCommandLine::Get(), TEXT("UserDir="), User) || FPaths::IsRelative(User)) return false;
        FPaths::NormalizeDirectoryName(User);
        FString Saved = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
        FPaths::NormalizeDirectoryName(Saved);
        return FPaths::GetCleanFilename(User).Contains(TEXT("JXSongMenuQA")) &&
            FPaths::IsSamePath(Saved, User / TEXT("Saved")) &&
            !FPaths::IsSamePath(Saved, FPaths::ProjectDir() / TEXT("Saved")) &&
            !FPaths::DirectoryExists(Saved / TEXT("JXV7Progress"));
    }

    static bool InMenu(const AJXWallConcert& C)
    {
        return C.State == EState::Songs && !C.IsTitleShowing() && C.RiftSelect && !C.PulseImport;
    }

    void Exercise(AJXWallConcert& C)
    {
        if (bUIAudio && !CheckHands(C)) return Finish(TEXT("UI two-hand contact/hover"));
        const auto Back = [&]() { C.InputKey(EKeys::R); return InMenu(C); };
        C.ActivateRiftEntry(1,true);
        if (C.State!=EState::Custom || C.bPulseHard) return Finish(TEXT("fixed difficulty"));
        C.InputKey(EKeys::Enter);
        if (C.State!=EState::Rules || !C.bRiftRound || C.Wave) return Finish(TEXT("gate guide"));
        C.InputKey(EKeys::Enter);
        if (C.State!=EState::Loading || !C.bRiftRound || C.Wave || !Back() || C.bRiftRound || C.Wave)
            return Finish(TEXT("cancel during silence"));
        for (int32 Row = 0; Row < 2; ++Row)
        {
            const int32 Song = Row == 0 ? 1 : 0;
            C.InputKey(Row == 0 ? EKeys::One : EKeys::Two);
            if (C.State != EState::Rules || C.Song != Song || !C.Track || C.RiftSelect->Active() || !Back())
                return Finish(TEXT("song shortcut"));
            C.InputKey(Row == 0 ? EKeys::Y : EKeys::T);
            if (C.State != EState::ChartAuthor || C.Song != Song || !Back()) return Finish(TEXT("chart shortcut"));
        }
        C.ActivateRiftEntry(3);
        if (C.State != EState::CityRewards || !Back()) return Finish(TEXT("achievements"));
        if (bUIAudio)
        {
            C.InputKey(EKeys::Two);
            if (C.State != EState::Rules || !KeyPlays(C, EKeys::Enter, EJXUISound::Accept, EState::Loading))
                return Finish(TEXT("UI rules start"));
            if (!KeyPlays(C, EKeys::R, EJXUISound::Back, EState::Songs)) return Finish(TEXT("UI return"));
        }
        C.InputKey(EKeys::Three);
        if (!C.bPulseLibrary || C.PulseImport) return Finish(TEXT("library"));
        C.InputKey(EKeys::Five);
        if (C.State != EState::Custom || C.Song != 2 || !C.bAnalyzingPulse ||
            !FPaths::IsSamePath(C.LocalPath, Fixture)) return Finish(TEXT("import start"));
        C.InputKey(EKeys::R);
        if (!C.bPulseLibrary || C.PulseImport || !Back()) return Finish(TEXT("import cancel"));
        C.InputKey(EKeys::Three);
        C.InputKey(EKeys::Five);
        bImporting = true;
    }


    // Capture real panels using the already-isolated QA fixture and command path.
    // No viewport commands or progress writes are added to regular sessions.
    int32 Shot = 0;
    double NextShot = 0.;
    void InspectKit(AJXWallConcert& C)
    {
        const double Time = FPlatformTime::Seconds();
        if (Time < NextShot || FScreenshotRequest::IsScreenshotRequested()) return;
        const auto Capture = [](const TCHAR* Name)
        {
            UE_LOG(LogTemp, Display, TEXT("BW_UI capture %s"), Name);
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/Name), false, false, false);
        };
        double Delay = .75;
        switch (Shot)
        {
            case 0:
                if (!InMenu(C) || !C.RiftSelect->Active()) return;
                C.InputKey(EKeys::Three);
                Delay = 1.45;
                break;
            case 1:
                if (!C.bPulseLibrary) return Finish(TEXT("library"));
                Capture(TEXT("Playlist.png"));
                Delay = .2;
                break;
            case 2:
                C.InputKey(EKeys::Five);
                if (!C.bAnalyzingPulse || !FPaths::IsSamePath(C.LocalPath,Fixture)) return Finish(TEXT("fixture"));
                Delay = 0.;
                break;
            case 3:
                Capture(TEXT("Reading.png"));
                break;
            case 4:
                if (C.bAnalyzingPulse) return;
                if (!C.Track || C.Notes.IsEmpty()) return Finish(TEXT("analysis"));
                Capture(TEXT("Confirm.png"));
                break;
            case 5:
                C.InputKey(EKeys::H);
                if (!C.bPulseHard) return Finish(TEXT("hard WAV"));
                break;
            case 6:
                Capture(TEXT("OwnHard.png"));
                break;
            case 7:
                C.InputKey(EKeys::R);
                if (!C.bPulseLibrary) return Finish(TEXT("back to list"));
                C.BeginPulseImport(FPaths::ProjectSavedDir()/TEXT("Missing.wav"));
                break;
            case 8:
                if (C.bAnalyzingPulse) return;
                if (C.Track || C.Message.IsEmpty()) return Finish(TEXT("error path"));
                Capture(TEXT("BadFile.png"));
                break;
            case 9:
                C.InputKey(EKeys::R);
                C.InputKey(EKeys::R);
                if (!InMenu(C)) return Finish(TEXT("back to songs"));
                C.OpenHistory();
                Delay = 1.3;
                break;
            case 10:
                if (!C.bHistory) return Finish(TEXT("empty history"));
                Capture(TEXT("Empty.png"));
                break;
            case 11:
                C.InputKey(EKeys::R);
                C.OpenChartPicker(true);
                Delay = 1.3;
                break;
            case 12:
                if (!C.bChartPicker) return Finish(TEXT("personal charts"));
                Capture(TEXT("Picker.png"));
                break;
            case 13:
                C.InputKey(EKeys::R);
                if (!InMenu(C)) return Finish(TEXT("return"));
                UE_LOG(LogTemp, Display, TEXT("BW_UI WAV and return paths passed"));
                bFinished = true;
                FPlatformMisc::RequestExitWithStatus(false, 0);
                return;
        }
        ++Shot;
        NextShot = Time + Delay;
    }

    void Tick()
    {
        if (bFinished) return;
        if (FPlatformTime::Seconds() - Started > 90.) return Finish(TEXT("timeout"));
        if (!GEngine) return;
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            if (!World || World->WorldType != EWorldType::Game || !World->HasBegunPlay()) continue;
            AJXWallMode* Mode = World->GetAuthGameMode<AJXWallMode>();
            if (!Mode || !Mode->Concert || !World->GetFirstPlayerController()) continue;
            Map = UGameplayStatics::GetCurrentLevelName(World, true);
            if (Map != TEXT("L_JX_WallRoom") && Map != TEXT("L_JX_RiftSelect")) return Finish(TEXT("unexpected map"));
            AJXWallConcert& C = *Mode->Concert;
            if (C.IsTitleShowing()) return Finish(TEXT("unexpected title before aperture"));
            if (FParse::Param(FCommandLine::Get(),TEXT("JXKitShots"))) return InspectKit(C);
            if (bWaitingForRound)
            {
                if (C.State == EState::Loading || C.State == EState::Preroll) return;
                if (C.State != EState::Playing || !KeyPlays(C, EKeys::P, EJXUISound::Click, EState::Paused) ||
                    !KeyPlays(C, EKeys::P, EJXUISound::Click, EState::Playing)) return Finish(TEXT("UI pause/resume"));
                C.FinishBattle(false);
                const FVoice Before = C.UIButtonVoice;
                C.OnResultClick(FVector2D(1001,74), FVector2D(1120,630));
                if (C.State != EState::Rules || !C.UIButtonVoice.IsValid() || C.UIButtonVoice == Before ||
                    C.UIButtonVoice->GetSound() != C.UIAccept.Sound) return Finish(TEXT("UI result retry"));
                if (!KeyPlays(C, EKeys::R, EJXUISound::Back, EState::Songs)) return Finish(TEXT("UI retry return"));
                UE_LOG(LogTemp, Display, TEXT("JX_UI_AUDIO_QA PASS hands=2 icons=3 rules=1 import=1 pause=1 resume=1 retry=1"));
                bWaitingForRound = false;
                bReturning = true;
                return;
            }
            if (!bImporting || bReturning)
            {
                if (!InMenu(C)) return Finish(TEXT("rift menu"));
                if (!C.RiftSelect->Active()) return;
                if (bReturning) return Finish();
                return Exercise(C);
            }
            if (C.State != EState::Custom || C.Song != 2 || !FPaths::IsSamePath(C.LocalPath, Fixture))
                return Finish(TEXT("import key"));
            if (C.bAnalyzingPulse) return;
            if (!C.Track || C.Notes.IsEmpty()) return Finish(TEXT("WAV analysis"));
            if (bUIAudio)
            {
                if (!CheckIcons(C)) return Finish(TEXT("UI custom icons"));
                if (!KeyPlays(C, EKeys::Enter, EJXUISound::Accept, EState::Rules) ||
                    !KeyPlays(C, EKeys::Enter, EJXUISound::Accept, EState::Loading)) return Finish(TEXT("UI custom start"));
                bWaitingForRound = true;
                return;
            }
            C.InputKey(EKeys::R);
            if (C.bPulseLibrary) C.InputKey(EKeys::R);
            bReturning = true;
            return;
        }
    }
};

namespace
{
const FDelegateHandle RegisterSongMenuQA = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([]
{
    const TCHAR* Args = FCommandLine::Get();
    if (GIsEditor || !FParse::Param(Args, TEXT("game")) || !FParse::Param(Args, TEXT("Unattended")) ||
        !FParse::Param(Args, TEXT("JXSongMenuQA"))) return;
    static FJXSongMenuRegression Test;
    if (!Test.IsIsolated()) return Test.Finish(TEXT("requires fresh absolute -UserDir containing JXSongMenuQA"));
    if (!FParse::Value(Args, TEXT("JXRiftWav="), Test.Fixture) || FPaths::IsRelative(Test.Fixture) ||
        !FPaths::FileExists(Test.Fixture)) return Test.Finish(TEXT("requires absolute -JXRiftWav fixture"));
    FCoreDelegates::OnEndFrame.AddLambda([] { Test.Tick(); });
});
}
#endif
