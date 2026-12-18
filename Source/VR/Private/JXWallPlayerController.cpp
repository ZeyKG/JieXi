#include "JXWallPlayerController.h"

#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "InputKeyEventArgs.h"
#include "JXWallConcert.h"

bool AJXWallPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
    const bool bDesktopControl = Params.Key==EKeys::LeftMouseButton || Params.Key==EKeys::RightMouseButton ||
        Params.Key==EKeys::SpaceBar || Params.Key==EKeys::LeftShift || Params.Key==EKeys::RightShift ||
        Params.Key==EKeys::Q || Params.Key==EKeys::E;
    const bool bPressed = Params.Event == IE_Pressed || Params.Event == IE_DoubleClick;
    if (bDesktopControl && (bPressed || Params.Event == IE_Released))
    {
        const uint64 ReceivedCycles = FPlatformTime::Cycles64();
        const uint64 EventCycles = Params.EventTimestamp;
        const bool bValidTimestamp = EventCycles != 0 && EventCycles <= ReceivedCycles;
#if PLATFORM_WINDOWS
        const double PlatformSeconds = bValidTimestamp
            ? FPlatformTime::ToSeconds64(EventCycles) + FPlatformTime::GetSecondsTimeOffset()
            : FPlatformTime::Seconds();
#else
        const double EventAge = bValidTimestamp ? FPlatformTime::ToSeconds64(ReceivedCycles - EventCycles) : 0.0;
        const double PlatformSeconds = FPlatformTime::Seconds() - EventAge;
#endif
        ForwardDesktopEdge(Params.Key, bPressed, PlatformSeconds);
    }
    return Super::InputKey(Params);
}

void AJXWallPlayerController::FlushPressedKeys()
{
    const double Now = FPlatformTime::Seconds();
    const TArray<FKey> Held=ForwardedControls.Array();
    for(const FKey& Key:Held)ForwardDesktopEdge(Key,false,Now);
    Super::FlushPressedKeys();
}

void AJXWallPlayerController::ForwardDesktopEdge(FKey Key, bool bPressed, double PlatformSeconds)
{
    if(bPressed==ForwardedControls.Contains(Key))return;
    if(bPressed)ForwardedControls.Add(Key);
    else ForwardedControls.Remove(Key);
    UWorld* World = GetWorld();
    AJXWallMode* Mode = World && IsLocalController() ? World->GetAuthGameMode<AJXWallMode>() : nullptr;
    if (Mode && IsValid(Mode->Concert.Get()))
    {
        Mode->Concert->QueueMouseEdge(Key, bPressed, PlatformSeconds);
    }
}
