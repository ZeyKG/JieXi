#include "JXWallScore.h"

bool FJXWallScore::Read(const UDataTable* Table, double TrackLengthSeconds, TArray<FJXWallScoreRow>& OutRows,
    FString& OutError, const FJXWallScoreLimits& Limits)
{
    OutRows.Reset();
    OutError.Reset();
    if (!IsValid(Table))
    {
        OutError = TEXT("Score Data Table is missing.");
        return false;
    }

    const FString TableName = Table->GetPathName();
    if (Table->GetRowStruct() != FJXWallScoreRow::StaticStruct())
    {
        OutError = FString::Printf(TEXT("Score %s must use the JX Wall Score Row struct."), *TableName);
        return false;
    }
    const TMap<FName, uint8*>& RowMap = Table->GetRowMap();
    if (RowMap.IsEmpty())
    {
        OutError = FString::Printf(TEXT("Score %s has no cues."), *TableName);
        return false;
    }

    const double LatestTimeSeconds = TrackLengthSeconds - Limits.EndPaddingSeconds;
    if (!FMath::IsFinite(TrackLengthSeconds) || TrackLengthSeconds <= 0.0 ||
        !FMath::IsFinite(Limits.EarliestTimeSeconds) || Limits.EarliestTimeSeconds < 0.0 ||
        !FMath::IsFinite(Limits.EndPaddingSeconds) || Limits.EndPaddingSeconds < 0.0 ||
        !FMath::IsFinite(Limits.MinimumGapSeconds) || Limits.MinimumGapSeconds < 0.0 ||
        !FMath::IsFinite(Limits.OffsetSeconds) || LatestTimeSeconds < Limits.EarliestTimeSeconds)
    {
        OutError = FString::Printf(TEXT("Score %s has invalid track duration or gameplay timing limits."), *TableName);
        return false;
    }

    struct FTimedRow
    {
        FName Name;
        const FJXWallScoreRow* Row;
        double BeatSeconds;
    };
    TArray<FTimedRow> TimedRows;
    TimedRows.Reserve(RowMap.Num());
    for (const TPair<FName, uint8*>& Entry : RowMap)
    {
        const FJXWallScoreRow* Row = reinterpret_cast<const FJXWallScoreRow*>(Entry.Value);
        if (!Row || !FMath::IsFinite(Row->TimeSeconds) || Row->TimeSeconds < 0.0)
        {
            OutError = FString::Printf(TEXT("Score %s row '%s' requires a finite, nonnegative TimeSeconds."),
                *TableName, *Entry.Key.ToString());
            return false;
        }
        if (Row->Action != EJXWallAction::Block && Row->Action != EJXWallAction::Punch)
        {
            OutError = FString::Printf(TEXT("Score %s row '%s' must use Block or Punch."),
                *TableName, *Entry.Key.ToString());
            return false;
        }
        const double BeatSeconds = Row->TimeSeconds + Limits.OffsetSeconds;
        if (!FMath::IsFinite(BeatSeconds) || BeatSeconds < Limits.EarliestTimeSeconds ||
            BeatSeconds > LatestTimeSeconds || BeatSeconds >= TrackLengthSeconds)
        {
            OutError = FString::Printf(TEXT("Score %s row '%s' is at %.6f s after offset. It needs %.6f to %.6f s and must precede the end of the track."),
                *TableName, *Entry.Key.ToString(), BeatSeconds, Limits.EarliestTimeSeconds, LatestTimeSeconds);
            return false;
        }
        TimedRows.Add({Entry.Key, Row, BeatSeconds});
    }

    TimedRows.Sort([](const FTimedRow& A, const FTimedRow& B)
    {
        if (A.BeatSeconds == B.BeatSeconds)
        {
            return A.Name.LexicalLess(B.Name);
        }
        return A.BeatSeconds < B.BeatSeconds;
    });
    for (int32 Index = 1; Index < TimedRows.Num(); ++Index)
    {
        const FTimedRow& Previous = TimedRows[Index - 1];
        const FTimedRow& Current = TimedRows[Index];
        const double GapSeconds = Current.BeatSeconds - Previous.BeatSeconds;
        if (GapSeconds <= 0.0 || GapSeconds < Limits.MinimumGapSeconds)
        {
            OutError = FString::Printf(TEXT("Score %s rows '%s' and '%s' are %.6f s apart. Cues need distinct times and at least %.6f s between them."),
                *TableName, *Previous.Name.ToString(), *Current.Name.ToString(), GapSeconds, Limits.MinimumGapSeconds);
            return false;
        }
    }

    OutRows.Reserve(TimedRows.Num());
    for (const FTimedRow& TimedRow : TimedRows)
    {
        FJXWallScoreRow& OutputRow = OutRows.Add_GetRef(*TimedRow.Row);
        OutputRow.TimeSeconds = TimedRow.BeatSeconds;
        OutputRow.CueId = TimedRow.Name;
    }
    return true;
}
