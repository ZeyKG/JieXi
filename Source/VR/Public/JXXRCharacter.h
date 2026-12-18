#pragma once

#include "CoreMinimal.h"
#include "JXDesktopCharacter.h"
#include "JXMRScene.h"
#include "JXRoomObstacles.h"
#include "JXXRCharacter.generated.h"

class AJXPortal;
class AJXSeamlessWorld;
class UCapsuleComponent;
class UMotionControllerComponent;
class UStaticMeshComponent;
class UTextRenderComponent;
class UInputAction;

/** Single-player OpenXR controls for the persistent game map. */
UCLASS()
class VR_API AJXXRCharacter : public AJXDesktopCharacter
{
    GENERATED_BODY()

public:
    AJXXRCharacter();
    void BeginPlay() override;
    void EndPlay(EEndPlayReason::Type Reason) override;
    void Tick(float DeltaSeconds) override;
    void PawnClientRestart() override;
    void SetupPlayerInputComponent(UInputComponent* Input) override;
    void PrepareForStreamedWorldSwitch() override;
    bool TryCatchBall(ABWEnergyBall* Ball) override;
    bool UsesTrackedXR() const override { return true; }
    bool CanReceiveIncomingBall() const;
    bool CanUseRhythmGate(const FVector& Eye, const FVector& Gate, const FVector& GateNormal) const;
    FVector GetTrackedBodyAim() const;
    float GetIncomingSpeedLimit() const { return IncomingSpeed; }

protected:
    UPROPERTY(EditDefaultsOnly, Category="JX|XR", meta=(ClampMin="1", Units="cm/s"))
    float IncomingSpeed = 340.f;

private:
    UPROPERTY() TObjectPtr<USceneComponent> TrackingOrigin;
    UPROPERTY() TObjectPtr<UMotionControllerComponent> LeftController;
    UPROPERTY() TObjectPtr<UMotionControllerComponent> RightController;
    UPROPERTY() TObjectPtr<UCapsuleComponent> TrackedBody;
    UPROPERTY() TObjectPtr<UTextRenderComponent> Instructions;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> ObstacleMarkPoint;
    UPROPERTY() TObjectPtr<AJXSeamlessWorld> Streaming;
    UPROPERTY() TObjectPtr<ABWEnergyBall> HeldTrackedBall;
    UPROPERTY() TObjectPtr<UInputAction> LeftGrab;
    UPROPERTY() TObjectPtr<UInputAction> RightGrab;
    UPROPERTY() TObjectPtr<UInputAction> Confirm;

    struct FHandState
    {
        bool bPressed = false;
        bool bTracked = false;
        bool bBareHand = false;
        bool bPinching = false;
        float CatchRemaining = 0.f;
        FVector Position = FVector::ZeroVector;
        FVector Velocity = FVector::ZeroVector;
    };
    FHandState Hands[2];
    int32 HoldingHand = INDEX_NONE;
    bool bCalibrated = false;
    bool bPoseValid = false;
    bool bTestMode = false;
    bool bHavePreviousHead = false;
    bool bPortalClearRequired = false;
    bool bPlayAreaTooSmall = false;
    bool bNeedsRoomscaleBoundary = false;
    float RetryGestureSeconds = 0.f;
    FString LastPrompt;
    FJXMRScene MRScene;
    FJXRoomObstacles RoomObstacles;
    TOptional<FVector> FirstObstacleCorner;
    uint32 RoomOriginRevision = 0;
    uint32 SceneTrackingRevision = 0;
    uint64 AppliedSceneRevision = 0;
    bool bRoomLayoutDirty = false;
    FString ScannedRoomStatus;
    bool bShowingHubCamera = false;
    FString ObstacleFeedback;
    double ObstacleFeedbackUntil = 0.;
    double ObstaclePreviewUntil = 0.;
    TMap<TWeakObjectPtr<AJXPortal>, FVector> PortalApproaches;
    TMap<TSoftObjectPtr<UWorld>, FTransform> DoorPlacements;
    TMap<TSoftObjectPtr<UWorld>, FTransform> AuthoredDoors;
    TOptional<FTransform> RoomBoundary;
    FVector2D RoomBoundarySize = FVector2D::ZeroVector;
    double NextBoundaryCheck = 0.;
    FTransform CrossedDoor;
    FVector PreviousHeadLocation = FVector::ZeroVector;
    FVector RoomCenter = FVector::ZeroVector;
    FVector HeadLocation = FVector::ZeroVector;
    FVector HeadForward = FVector::ForwardVector;
    FVector EncounterForward = FVector::ForwardVector;
    FVector EncounterChest = FVector::ZeroVector;

    USceneComponent* GetHandAnchor(int32 Index) const;
    bool UpdateTrackedPose(float DeltaSeconds);
    void UpdateHands(float DeltaSeconds);
    void UpdateRoomscalePortals();
    void RefreshRoomBoundary();
    void UpdateScannedRoom(bool bHubReady, bool bAllowRoomPrompts = true);
    void UpdatePortalCrossing();
    void UpdatePassthrough(bool bInHub);
    void MarkObstacle(const FVector& Sample);
    void SetObstacleFeedback(const TCHAR* Message);
    void SetPrompt(const FString& Prompt);
    void PressGrab(int32 Index);
    void ControllerGrab(int32 Index);
    void ControllerRelease(int32 Index, bool bThrow);
    void ReleaseGrab(int32 Index, bool bThrow);
    void ConfirmAction();
    UFUNCTION() void OnLevelSwitched(FName Destination, bool bSucceeded);
};
