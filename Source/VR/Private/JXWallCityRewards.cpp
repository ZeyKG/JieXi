#include "JXWallConcert.h"

#include "Algo/AllOf.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace
{
constexpr TCHAR CityRewardSignature[] = TEXT("JXGloveMarks\t2");
constexpr TCHAR LegacyRewardSignature[] = TEXT("JXCityCosmetics\t1\tL_JX_OutdoorCity");
constexpr TCHAR CityRewardInvalidSlot[] = TEXT("拳套印记存档无法识别，原文件已保留。");
constexpr TCHAR CityRewardWriteError[] = TEXT("印记暂未保存，本次游戏仍保留进度。");
constexpr int64 CityRewardSlotByteLimit = 512;
FCriticalSection CityRewardSlotLock;

void AppendGloveUnlock(FString& Status, const TCHAR* Label)
{
    Status += Status.IsEmpty() ? TEXT("本局解锁  ") : TEXT("、");
    Status += Label;
}

enum class ECityRewardSlotRead : uint8 { Missing, Valid, Invalid };

struct FCityRewardSlotData
{
    int32 Dodges = 0;
    int32 BestPerfects = 0;
    int32 CityScore = 0;
    int32 AstralScore = 0;
    int32 Equipped = 0;
};

FString CityRewardSlotPath(bool bLegacy = false)
{
    return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
        TEXT("JXV7Progress"), bLegacy ? TEXT("CityCosmetics.v1.tsv") : TEXT("GloveMarks.v2.tsv")));
}

ECityRewardSlotRead ReadCityRewardSlot(const FString& Path, FCityRewardSlotData& OutData, bool bLegacy = false)
{
    IFileManager& Files = IFileManager::Get();
    if (!Files.FileExists(*Path)) return ECityRewardSlotRead::Missing;
    const int64 Bytes = Files.FileSize(*Path);
    FString Text;
    if (Bytes <= 0 || Bytes > CityRewardSlotByteLimit || !FFileHelper::LoadFileToString(Text, *Path))
        return ECityRewardSlotRead::Invalid;

    TArray<FString> Lines, Fields;
    Text.ParseIntoArrayLines(Lines);
    if (Lines.Num() != 2 || Lines[0] != (bLegacy ? LegacyRewardSignature : CityRewardSignature))
        return ECityRewardSlotRead::Invalid;
    Lines[1].ParseIntoArray(Fields, TEXT("\t"), false);
    if (Fields.Num() != (bLegacy ? 4 : 5)) return ECityRewardSlotRead::Invalid;
    int32 Values[5] = {};
    for (int32 I = 0; I < Fields.Num(); ++I)
    {
        if (Fields[I].IsEmpty() || Fields[I].Len() > 9 ||
            !Algo::AllOf(Fields[I], [](TCHAR Ch) { return Ch >= '0' && Ch <= '9'; }) ||
            !LexTryParseString(Values[I], *Fields[I]))
            return ECityRewardSlotRead::Invalid;
    }
    if (Values[Fields.Num()-1] > 3) return ECityRewardSlotRead::Invalid;
    if (bLegacy)
    {
        // Only the recorded best dodge count is evidence for a new task.
        // Old survival, interrupts and equipped indices describe different rewards.
        if (Values[0] > 1 || Values[1] > 1000000 || Values[2] > 1000000 ||
            (Values[3] == 1 && !Values[0]) || (Values[3] == 2 && Values[1] < 3) ||
            (Values[3] == 3 && Values[2] < 2)) return ECityRewardSlotRead::Invalid;
        OutData.Dodges = Values[1];
    }
    else OutData = {Values[0], Values[1], Values[2], Values[3], Values[4]};
    return ECityRewardSlotRead::Valid;
}

bool WriteCityRewardSlot(const FString& Path, const FCityRewardSlotData& Data, bool bReplace)
{
    IFileManager& Files = IFileManager::Get();
    const FString Directory = FPaths::GetPath(Path);
    if (!Files.DirectoryExists(*Directory) && !Files.MakeDirectory(*Directory, true)) return false;
    const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
    const FString Text = FString::Printf(TEXT("%s\n%d\t%d\t%d\t%d\t%d\n"),
        CityRewardSignature, Data.Dodges, Data.BestPerfects, Data.CityScore, Data.AstralScore, Data.Equipped);
    if (!FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Files.Delete(*Temp, false, false, true);
        return false;
    }

#if PLATFORM_WINDOWS
    const DWORD Flags = MOVEFILE_WRITE_THROUGH | (bReplace ? MOVEFILE_REPLACE_EXISTING : 0);
    const bool bWritten = ::MoveFileExW(*Temp, *Path, Flags) != 0;
#else
    const bool bWritten = Files.Move(*Path, *Temp, bReplace, false, false, true);
#endif
    if (!bWritten) Files.Delete(*Temp, false, false, true);
    return bWritten;
}
}

bool AJXWallConcert::IsCityRewardStage() const
{
    static const FName CityWorld(TEXT("L_JX_OutdoorCity"));
    return IsCityPrototype() &&
        Songs[Song].World.ToSoftObjectPath().GetAssetFName() == CityWorld;
}

const TCHAR* AJXWallConcert::GloveLabel(ECityCosmetic Choice)
{
    switch (Choice)
    {
    case ECityCosmetic::Thunder: return TEXT("雷元素");
    case ECityCosmetic::Fire: return TEXT("火元素");
    case ECityCosmetic::Wind: return TEXT("水元素");
    default: return TEXT("风元素");
    }
}

bool AJXWallConcert::IsCityCosmeticUnlocked(ECityCosmetic Choice) const
{
    switch (Choice)
    {
    case ECityCosmetic::Default: return true;
    case ECityCosmetic::Thunder: return CityRewards.Dodges >= GloveDodgeGoal;
    case ECityCosmetic::Fire: return CityRewards.BestPerfects >= GlovePerfectGoal;
    case ECityCosmetic::Wind:
        return CityRewards.CityScore >= GloveScoreGoal() && CityRewards.AstralScore >= GloveScoreGoal();
    }
    return false;
}

AJXWallConcert::ECityCosmetic AJXWallConcert::CityCosmeticForStage() const
{
#if WITH_EDITOR
    if(ReviewStyle!=INDEX_NONE)return ECityCosmetic(ReviewStyle);
#endif
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
    if(bSimulatedRun && SimVisualGlove!=INDEX_NONE) return ECityCosmetic(SimVisualGlove);
#endif
    const bool bSupported=IsCityPrototype() || IsPulseGroveStage();
    return bSupported && IsCityCosmeticUnlocked(CityRewards.Equipped)
        ? CityRewards.Equipped : ECityCosmetic::Default;
}

void AJXWallConcert::LoadCityRewards()
{
    if (bCityRewardsLoaded) return;
    bCityRewardsLoaded = true;
    FScopeLock Lock(&CityRewardSlotLock);
    FCityRewardSlotData Stored;
    FString Path = CityRewardSlotPath();
    ECityRewardSlotRead Result = ReadCityRewardSlot(Path, Stored);
    if (Result == ECityRewardSlotRead::Missing)
    {
        Path = CityRewardSlotPath(true);
        Result = ReadCityRewardSlot(Path, Stored, true);
    }
    if (Result != ECityRewardSlotRead::Valid)
    {
        if (Result == ECityRewardSlotRead::Invalid)
        {
            CityRewardStatus = CityRewardInvalidSlot;
            UE_LOG(LogTemp, Warning, TEXT("JX_GLOVE load invalid path=%s"), *Path);
        }
        return;
    }
    CityRewards.Dodges = FMath::Min(GloveDodgeGoal, Stored.Dodges);
    CityRewards.BestPerfects = Stored.BestPerfects;
    CityRewards.CityScore = Stored.CityScore;
    CityRewards.AstralScore = Stored.AstralScore;
    const auto Choice = static_cast<ECityCosmetic>(Stored.Equipped);
    CityRewards.Equipped = IsCityCosmeticUnlocked(Choice) ? Choice : ECityCosmetic::Default;
    UE_LOG(LogTemp, Display, TEXT("JX_GLOVE load dodges=%d perfects=%d city=%d astral=%d equipped=%d path=%s"),
        CityRewards.Dodges, CityRewards.BestPerfects, CityRewards.CityScore, CityRewards.AstralScore,
        int32(CityRewards.Equipped), *Path);
}

bool AJXWallConcert::SaveCityRewards(bool bEquipChange)
{
    if (!bCityRewardsLoaded) return false;
    const FString Path = CityRewardSlotPath();
    FCityRewardSlotData Stored;
    FScopeLock Lock(&CityRewardSlotLock);
    const ECityRewardSlotRead Result = ReadCityRewardSlot(Path, Stored);
    if (Result == ECityRewardSlotRead::Invalid)
    {
        CityRewardStatus = CityRewardInvalidSlot;
        UE_LOG(LogTemp, Warning, TEXT("JX_GLOVE save protected path=%s"), *Path);
        return false;
    }

    CityRewards.Dodges = FMath::Min(GloveDodgeGoal, FMath::Max(CityRewards.Dodges, Stored.Dodges));
    CityRewards.BestPerfects = FMath::Max(CityRewards.BestPerfects, Stored.BestPerfects);
    CityRewards.CityScore = FMath::Max(CityRewards.CityScore, Stored.CityScore);
    CityRewards.AstralScore = FMath::Max(CityRewards.AstralScore, Stored.AstralScore);
    const auto Choice = bEquipChange || Result == ECityRewardSlotRead::Missing
        ? CityRewards.Equipped : static_cast<ECityCosmetic>(Stored.Equipped);
    const FCityRewardSlotData Data{CityRewards.Dodges, CityRewards.BestPerfects,
        CityRewards.CityScore, CityRewards.AstralScore, IsCityCosmeticUnlocked(Choice) ? int32(Choice) : 0};
    if (!WriteCityRewardSlot(Path, Data, Result == ECityRewardSlotRead::Valid))
    {
        CityRewardStatus = CityRewardWriteError;
        UE_LOG(LogTemp, Warning, TEXT("JX_GLOVE save write_error path=%s"), *Path);
        return false;
    }

    CityRewards.Equipped = static_cast<ECityCosmetic>(Data.Equipped);
    bCityRewardsDirty = false;
    if (CityRewardStatus == CityRewardInvalidSlot || CityRewardStatus == CityRewardWriteError)
        CityRewardStatus.Reset();
    return true;
}

bool AJXWallConcert::EquipCityCosmetic(ECityCosmetic Choice)
{
    if (!bCityRewardsLoaded) return false;
    if (!IsCityCosmeticUnlocked(Choice))
    {
        if (CityRewardStatus != CityRewardInvalidSlot && CityRewardStatus != CityRewardWriteError)
            CityRewardStatus = FString::Printf(TEXT("完成对应任务后即可装备「%s」。"), GloveLabel(Choice));
        return false;
    }
    const ECityCosmetic Previous = CityRewards.Equipped;
    CityRewards.Equipped = Choice;
    if (!SaveCityRewards(true))
    {
        CityRewards.Equipped = Previous;
        return false;
    }
    CityRewardStatus = FString::Printf(TEXT("已装备「%s」拳套。"), GloveLabel(Choice));
    return true;
}

void AJXWallConcert::ResetCityRewardRun()
{
    if (bCityRewardsDirty) SaveCityRewards();
    if (CityRewardStatus != CityRewardInvalidSlot && CityRewardStatus != CityRewardWriteError)
        CityRewardStatus.Reset();
    RunPerfects = BestPerfectStreak = 0;
    BreakPerfectStreak();
    GloveDodgeCues.Reset();
    CityPreciseDodgeCues.Reset();
    CityDualHandInterruptCues.Reset();
}

void AJXWallConcert::NoteGloveDodge(int32 CueIndex)
{
    if (bSimulatedRun || !bCityRewardsLoaded || State != EState::Playing || !UsesBossDodgeInput() ||
        CityRewards.Dodges >= GloveDodgeGoal || !Notes.IsValidIndex(CueIndex) || GloveDodgeCues.Contains(CueIndex)) return;
    GloveDodgeCues.Add(CueIndex);
    ++CityRewards.Dodges;
    bCityRewardsDirty = true;
    if (SaveCityRewards() && CityRewards.Dodges == GloveDodgeGoal)
        AppendGloveUnlock(CityRewardStatus, GloveLabel(ECityCosmetic::Thunder));
}

void AJXWallConcert::BreakPerfectStreak()
{
    PerfectStreak = 0;
    PerfectNoticeTime = -10.;
}

void AJXWallConcert::AddRhythmScore(int32 Points, bool bPerfect)
{
    Score += Points;
    if (State != EState::Playing || !UsesSpaceGuard()) return;
    // Use the committed grade, independent of the score, bonus and localized feedback.
    if (bPerfect)
    {
        PerfectNoticeTime = Playhead;
        ++RunPerfects;
        ++PerfectStreak;
        BestPerfectStreak = FMath::Max(BestPerfectStreak, PerfectStreak);
    }
    else BreakPerfectStreak();
    if (bSimulatedRun || !bCityRewardsLoaded) return;

    // Only committed grades count. A Good core hit can also be worth 150.
    const bool bNewFire = RunPerfects >= GlovePerfectGoal && CityRewards.BestPerfects < GlovePerfectGoal;
    if (RunPerfects > CityRewards.BestPerfects)
    {
        CityRewards.BestPerfects = RunPerfects;
        bCityRewardsDirty = true;
    }
    int32* Best = IsCityRewardStage() ? &CityRewards.CityScore :
        (Song == 1 && IsAstralBossStage()) ? &CityRewards.AstralScore : nullptr;
    const bool bCrossedGoal = Best && *Best < GloveScoreGoal() && Score >= GloveScoreGoal();
    if (Best && Score > *Best)
    {
        *Best = Score;
        bCityRewardsDirty = true;
    }

    // Persist milestones immediately. Flush other high scores on results, retry or exit.
    if ((bNewFire || bCrossedGoal) && SaveCityRewards())
    {
        if (bNewFire) AppendGloveUnlock(CityRewardStatus, GloveLabel(ECityCosmetic::Fire));
        if (bCrossedGoal && IsCityCosmeticUnlocked(ECityCosmetic::Wind))
            AppendGloveUnlock(CityRewardStatus, GloveLabel(ECityCosmetic::Wind));
    }
}

void AJXWallConcert::NoteCityPreciseDodge(int32 CueIndex)
{
    if (UsesBossDodgeInput() && State == EState::Playing && Notes.IsValidIndex(CueIndex))
        CityPreciseDodgeCues.Add(CueIndex);
}

void AJXWallConcert::NoteCityDualHandInterrupt(int32 CueIndex)
{
    if (IsCityPrototype() && State == EState::Playing && Notes.IsValidIndex(CueIndex) && Notes[CueIndex].Attack)
        CityDualHandInterruptCues.Add(CueIndex);
}
