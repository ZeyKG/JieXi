#pragma once

#include "CoreMinimal.h"
#include "JXWallConcert.h"
#include "JXAstralPerformancePreview.generated.h"

class UCameraComponent;

// A separate, local review world. It never starts a song or writes a chart or score.
UCLASS()
class VR_API AJXAstralPreviewMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    AJXAstralPreviewMode();
};

UCLASS()
class VR_API AJXAstralPreviewHUD : public AJXWallHUD
{
    GENERATED_BODY()
public:
    virtual void DrawHUD() override;
};

UENUM()
enum class EJXAstralPreviewAngle : uint8
{
    Tracking, Profile, Player
};

/** Placed only in L_JX_AstralPerformancePreview. Uses the live stage and concert pose functions. */
UCLASS()
class VR_API AJXAstralPerformancePreview : public AActor
{
    GENERATED_BODY()
public:
    AJXAstralPerformancePreview();
    virtual void Tick(float DeltaSeconds) override;
    virtual void BeginPlay() override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Preview")
    TObjectPtr<UCameraComponent> Camera;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Preview")
    EJXAstralPreviewAngle Angle = EJXAstralPreviewAngle::Tracking;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Preview", meta=(ClampMin=".1",ClampMax="2.0"))
    float PlaybackRate = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Preview", meta=(ClampMin=".65",ClampMax="2.0"))
    float CameraDistanceScale = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Preview")
    bool bShowDischarge = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Preview")
    bool bShowControls = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Preview")
    bool bAutomaticHits = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Preview")
    bool bLoop = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Preview")
    bool bHitsOnly = false;
    UFUNCTION(BlueprintCallable, Category="Preview") void RestartPreview();
    UFUNCTION(BlueprintCallable, Category="Preview") void PreviewImpact(bool bLeft);
private:
    friend class AJXAstralPreviewHUD;
    UPROPERTY(Transient) TObjectPtr<AJXWallConcert> Concert;
    double Now=0., Start=0., HitsAt=0., End=0.;
    FVector TrackingBase = FVector::ZeroVector;
    int32 HitIndex=0;
    bool bReady=false, bPaused=false, bSlow=false;
    void Advance(double Target);
    void PlaceCamera();
    void ProcessInput(APlayerController& Player);
    FString StageLabel() const;
#if WITH_EDITOR
    FString Capture;
    int32 Checkpoint=0, CaptureFPS=0, FrameNumber=0, Preroll=0;
    bool bVerify=false, bRepeatCheck=false;
    bool SamplePreview();
#endif
};
