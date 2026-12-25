#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "JXPulseFlightAnim.generated.h"

class UAnimSequenceBase;

/** The concert supplies both the sampled frame and the timeline for transitions. */
UCLASS(Transient)
class UJXPulseFlightAnim final : public UAnimInstance
{
    GENERATED_BODY()

public:
    // Use one stable non-zero MotionID per attack, including its wind-up and recovery.
    void SetFlightPose(UAnimSequenceBase* Clip, double ClipSeconds, double ClockSeconds,
        double BlendSeconds = .16, int32 MotionID = 0, bool bLoop = false);

protected:
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override;

private:
    friend struct FJXPulseFlightAnimProxy;

    UPROPERTY(Transient)
    TObjectPtr<UAnimSequenceBase> FlightClip;

    double FlightSample = 0., FlightClock = 0., FlightBlend = 0.;
    uint32 FlightRevision = 0;
    int32 FlightMotionID = 0;
    bool bFlightLoop = false;

    struct FTrailCursor
    {
        int32 Motion = 0;
        double Through = -1.;
    };
    TMap<TWeakObjectPtr<UAnimSequenceBase>, FTrailCursor> TrailCursors;
};
