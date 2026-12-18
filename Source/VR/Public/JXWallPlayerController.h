#pragma once

#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"

#include "JXWallPlayerController.generated.h"

UCLASS()
class VR_API AJXWallPlayerController : public APlayerController
{
    GENERATED_BODY()

public:
    virtual bool InputKey(const FInputKeyEventArgs& Params) override;
    virtual void FlushPressedKeys() override;

private:
    void ForwardDesktopEdge(FKey Key, bool bPressed, double PlatformSeconds);
    TSet<FKey> ForwardedControls;
};
