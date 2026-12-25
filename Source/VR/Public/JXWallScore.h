#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "JXWallScore.generated.h"

UENUM(BlueprintType)
enum class EJXWallAction : uint8
{
    Block,
    Punch
};

USTRUCT(BlueprintType)
struct VR_API FJXWallScoreRow : public FTableRowBase
{
    GENERATED_BODY()

    /** Target beat on the source audio timeline. Row names are stable cue IDs. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score", meta=(ClampMin="0", Units="s"))
    double TimeSeconds = 0.0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score")
    EJXWallAction Action = EJXWallAction::Block;

    /** Optional description of the musical section or the reason for this cue. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score", meta=(MultiLine=true))
    FString Section;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score")
    FString ReferenceId;

    /** Auto uses the existing Boss and wall geometry to determine the telegraph direction. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score")
    FString Direction = TEXT("Auto");

    /** Zero inherits the concert's Timing value. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score", meta=(ClampMin="0", Units="s"))
    double LeadSeconds = 0.;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score", meta=(ClampMin="0", Units="s"))
    double EarlySeconds = 0.;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score", meta=(ClampMin="0", Units="s"))
    double LateSeconds = 0.;

    /** Music reference for the fallback impact if the heavy shot is not interrupted. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score", meta=(ClampMin="0", Units="s"))
    double ResponseTimeSeconds = 0.;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Score")
    FString ResponseReferenceId;

    FName CueId;
};

struct FJXWallScoreLimits
{
    double EarliestTimeSeconds = 0.0;
    double EndPaddingSeconds = 0.0;
    double MinimumGapSeconds = 0.0;
    double OffsetSeconds = 0.0;
};

class VR_API FJXWallScore
{
public:
    /** Copies rows in ascending beat time, applying Limits.OffsetSeconds to the copied times.
     *  Clears OutRows and reports the invalid table or cue when reading fails.
     */
    static bool Read(const UDataTable* Table, double TrackLengthSeconds, TArray<FJXWallScoreRow>& OutRows,
        FString& OutError, const FJXWallScoreLimits& Limits = {});
};
