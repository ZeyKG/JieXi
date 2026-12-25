#include "JXWallConcert.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace JXPlayHistory
{
FString Path()
{
    return FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("JXV7Progress"),TEXT("PlayHistory.v1.tsv"));
}

// One self-contained row per settlement so an incomplete write never invalidates prior plays.
bool Parse(const FString& Line,FJXPlayResult& Out)
{
    TArray<FString> F;
    if (Line.Len()>512 || Line.ParseIntoArray(F,TEXT("\t"),false)!=9 || F[0]!=TEXT("1") ||
        F[3].IsEmpty() || F[3].Len()>240) return false;
    FDateTime Date;
    if (!FDateTime::Parse(F[1],Date) || F[1]!=Date.ToString()) return false;
    const auto Read=[](const FString& Field,int32& Value)
    {
        return Field.Len()<=10 && LexTryParseString(Value,*Field) && Value>=0 && Field==FString::FromInt(Value);
    };
    int32 Hard=0,Victory=0;
    if (!Read(F[2],Out.Stage) || Out.Stage>2 || !Read(F[4],Hard) || Hard>1 || !Read(F[5],Victory) || Victory>1 ||
        !Read(F[6],Out.Points) || !Read(F[7],Out.Perfects) || !Read(F[8],Out.BestStreak) || Out.BestStreak>Out.Perfects)
        return false;
    Out.PlayedAt=Date.ToString(TEXT("%Y.%m.%d  %H:%M"));
    Out.Title=F[3];
    Out.bHard=Hard!=0;
    Out.bVictory=Victory!=0;
    return true;
}
}

void AJXWallConcert::RecordResult()
{
    if (bSimulatedRun || bQA || bTimingQA || GIsAutomationTesting || !Songs.IsValidIndex(Song) || Song>2) return;
    // Store a snapshot of the title, never the path to an imported song.
    FString TrackTitle=Song==2?FPaths::GetBaseFilename(LocalPath):Songs[Song].Title;
    TrackTitle.ReplaceInline(TEXT("\t"),TEXT(" "));
    TrackTitle.ReplaceInline(TEXT("\r"),TEXT(" "));
    TrackTitle.ReplaceInline(TEXT("\n"),TEXT(" "));
    TrackTitle.TrimStartAndEndInline();
    if (TrackTitle.IsEmpty()) TrackTitle=TEXT("导入音乐");
    if (TrackTitle.Len()>240) TrackTitle=TrackTitle.Left(239)+TEXT("…");
    const FString File=JXPlayHistory::Path();
    IFileManager& Files=IFileManager::Get();
    const FString Row=FString::Printf(TEXT("1\t%s\t%d\t%s\t%d\t%d\t%d\t%d\t%d\n"),
        *FDateTime::Now().ToString(),Song,*TrackTitle,bPulseHard,bWon,Score,RunPerfects,BestPerfectStreak);
    if (!Files.MakeDirectory(*FPaths::GetPath(File),true) ||
        !FFileHelper::SaveStringToFile(Row,*File,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,&Files,FILEWRITE_Append))
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_HISTORY could not save result"));
        return;
    }
    UE_LOG(LogTemp,Display,TEXT("JX_HISTORY saved run=%u song=%d hard=%d won=%d score=%d perfect=%d best=%d"),
        PlaybackRun,Song,bPulseHard,bWon,Score,RunPerfects,BestPerfectStreak);
}

void AJXWallConcert::OpenHistory()
{
    if (State!=EState::Songs) return;
    CloseTitle();
    bHistory=true;
    State=EState::Custom;
    HistoryPage=0;
    PlayHistory.Reset();
    Message.Reset();
    const FString File=JXPlayHistory::Path();
    if (!IFileManager::Get().FileExists(*File)) return;
    TArray<FString> Lines;
    if (!FFileHelper::LoadFileToStringArray(Lines,*File))
    {
        Message=TEXT("暂时无法读取游玩记录");
        return;
    }
    for (int32 I=Lines.Num()-1; I>=0; --I)
    {
        if (Lines[I].IsEmpty()) continue;
        FJXPlayResult Result;
        if (JXPlayHistory::Parse(Lines[I],Result)) PlayHistory.Add(MoveTemp(Result));
        else Message=TEXT("已跳过不完整的记录");
    }
    UE_LOG(LogTemp,Display,TEXT("JX_HISTORY loaded count=%d pages=%d"),PlayHistory.Num(),HistoryPageCount());
}
