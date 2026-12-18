#include "JXWallConcert.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace JXWallHUD
{
FBox2D RewardBox(FVector2D View, int32 Choice);
FBox2D RewardsBackBox(FVector2D View);
}

// Run WallRoom with -game -JXGloveQA -UserDir=<fresh absolute path ending in JXGloveQA_01>.
struct FJXGloveRewardRegression
{
    using EState = AJXWallConcert::EState;
    using EGlove = AJXWallConcert::ECityCosmetic;
    FString Output = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
    double Started = FPlatformTime::Seconds();
    int32 WarmupFrames = 5;
    int32 Step = 0;

    void Finish(const TCHAR* Error = nullptr)
    {
        Step = INDEX_NONE;
        UE_LOG(LogTemp, Display, TEXT("JX_GLOVE_QA %s %s"), Error ? TEXT("FAIL") : TEXT("PASS"), Error ? Error : *Output);
        FPlatformMisc::RequestExitWithStatus(false, Error ? 1 : 0);
    }

    bool IsIsolated()
    {
        FString User;
        if (!FParse::Value(FCommandLine::Get(), TEXT("UserDir="), User) || FPaths::IsRelative(User)) return false;
        User = FPaths::ConvertRelativePathToFull(User);
        FPaths::NormalizeDirectoryName(User);
        FPaths::NormalizeDirectoryName(Output);
        return FPaths::GetCleanFilename(User).Contains(TEXT("JXGloveQA")) &&
            FPaths::IsSamePath(Output, User / TEXT("Saved")) &&
            !FPaths::IsSamePath(Output, FPaths::ProjectDir() / TEXT("Saved")) &&
            !FPaths::FileExists(Output / TEXT("JXV7Progress/GloveMarks.v2.tsv"));
    }

    // Simulate the score events in one frame so the music transport stays idle.
    const TCHAR* Exercise(AJXWallConcert& C, FVector2D View)
    {
        using namespace JXWallHUD;
        const auto Click = [&](int32 I) { C.OnCityRewardsClick(RewardBox(View, I).GetCenter(), View); };
        const auto Unlocked = [&](EGlove G) { return C.IsCityCosmeticUnlocked(G); };
        if (C.State != EState::CityRewards || !C.bCityRewardsLoaded) return TEXT("open rewards");
        if (C.PerfectBossScore != 150 || C.GloveScoreGoal() != 2250) return TEXT("WallRoom scoring defaults");
        const FBox2D First = RewardBox(View, 0);
        for (int32 I = 1; I < 4; ++I)
        {
            const FBox2D Box = RewardBox(View, I);
            if (Box.Min.X != First.Min.X || Box.Max.X != First.Max.X || Box.Min.Y <= RewardBox(View, I-1).Max.Y ||
                Box.Max.Y > View.Y || Unlocked(EGlove(I))) return TEXT("row layout or initial lock");
            Click(I);
            if (C.CityRewards.Equipped != EGlove::Default) return TEXT("locked item equipped");
        }
        C.OnCityRewardsClick(RewardsBackBox(View).GetCenter(), View);
        if (C.State != EState::Songs) return TEXT("back button");

        const auto Begin = [&](int32 Song)
        {
            C.Song = Song;
            C.ResetCityRewardRun();
            C.Score = 0;
            C.State = EState::Playing;
        };
        C.Notes.SetNum(5);
        Begin(0);
        const int32 Initial = FPaths::FileExists(Output / TEXT("JXV7Progress/CityCosmetics.v1.tsv")) ? 3 : 0;
        if (C.CityRewards.Dodges != Initial) return TEXT("legacy dodge import");
        for (int32 I = Initial; I < 4; ++I) C.NoteGloveDodge(I);
        C.NoteGloveDodge(3);
        if (C.CityRewards.Dodges != 4 || Unlocked(EGlove::Thunder)) return TEXT("dodge deduplication");
        for (int32 I = 0; I < 9; ++I) C.AddRhythmScore(150, true);
        Begin(2);
        C.NoteGloveDodge(3);
        if (!Unlocked(EGlove::Thunder) || C.RunPerfects != 0) return TEXT("cross-round dodges and reset");
        for (int32 I = 0; I < 9; ++I) C.AddRhythmScore(150, true);
        C.AddRhythmScore(100, false);
        if (Unlocked(EGlove::Fire) || C.RunPerfects != 9) return TEXT("single-round perfect count");
        C.AddRhythmScore(100, true);
        if (!Unlocked(EGlove::Fire)) return TEXT("tenth perfect");
        if (!C.CityRewardStatus.Contains(TEXT("雷元素")) || !C.CityRewardStatus.Contains(TEXT("火元素")))
            return TEXT("multiple unlocks in one round");
        C.AddRhythmScore(1000, false);
        if (C.CityRewards.CityScore >= 2250 || C.CityRewards.AstralScore != 0) return TEXT("custom song credited");
        for (int32 Song = 0; Song < 2; ++Song)
        {
            Begin(Song);
            for (int32 I = 0; I < 14; ++I) C.AddRhythmScore(150, true);
            if (Unlocked(EGlove::Wind)) return TEXT("premature combined score");
            C.AddRhythmScore(150, true);
            if (C.Score != 2250 || Unlocked(EGlove::Wind) != (Song == 1)) return TEXT("two score thresholds");
        }
        C.OpenCityRewards(false);
        for (int32 I = 0; I < 4; ++I)
        {
            Click(I);
            if (C.CityRewards.Equipped != EGlove(I)) return TEXT("equip by row");
        }
        C.CityRewards = {};
        C.bCityRewardsLoaded = false;
        C.LoadCityRewards();
        if (C.CityRewards.Equipped != EGlove::Wind || !Unlocked(EGlove::Thunder) ||
            !Unlocked(EGlove::Fire) || !Unlocked(EGlove::Wind)) return TEXT("reload progress and equipment");
        return nullptr;
    }

    void Tick()
    {
        if (Step == INDEX_NONE || !GEngine) return;
        if (FPlatformTime::Seconds() - Started > 60.) return Finish(TEXT("timeout"));
        if (FScreenshotRequest::IsScreenshotRequested()) return;
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            if (!World || World->WorldType != EWorldType::Game || !World->HasBegunPlay()) continue;
            AJXWallMode* Mode = World->GetAuthGameMode<AJXWallMode>();
            APlayerController* PC = World->GetFirstPlayerController();
            if (!Mode || !Mode->Concert || !PC) continue;
            int32 Width, Height;
            PC->GetViewportSize(Width, Height);
            if (Width <= 0 || Height <= 0) continue;
            if (WarmupFrames > 0) { --WarmupFrames; return; }
            const FVector2D View(Width, Height);
            AJXWallConcert& C = *Mode->Concert;
            if (C.IsTitleShowing()) { C.InputKey(EKeys::Enter); return; }
            const TCHAR* Frames[] = {TEXT("Menu.png"), TEXT("Gloves.png"), TEXT("Unlocked.png")};
            if (Step == 1)
            {
                C.ActivateRiftEntry(3);
            }
            if (Step == 2)
            {
                if (const TCHAR* Error = Exercise(C, View)) return Finish(Error);
            }
            if (Step == 3)
            {
                for (const TCHAR* File : Frames)
                    if (!FPaths::FileExists(Output / File)) return Finish(TEXT("missing screenshot"));
                return Finish();
            }
            FScreenshotRequest::RequestScreenshot(Output / Frames[Step++], false, false);
            return;
        }
    }
};

namespace
{
const FDelegateHandle RegisterGloveQA = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([]
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("JXGloveQA")) || !FParse::Param(FCommandLine::Get(), TEXT("game"))) return;
    static FJXGloveRewardRegression Test;
    if (!Test.IsIsolated()) return Test.Finish(TEXT("requires a fresh absolute -UserDir with JXGloveQA in its name"));
    FCoreDelegates::OnEndFrame.AddLambda([] { Test.Tick(); });
});
}
#endif
