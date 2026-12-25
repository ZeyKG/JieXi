#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "JXRiftLens.h"
#include "JXXRInteraction.h"
#include "ProceduralMeshComponent.h"

class AJXWallConcert;
class APlayerController;
class UJXFractureRoom;
class UMaterialInstanceDynamic;

struct FJXRiftLayout
{
    static constexpr int32 Count = 4; // Four paired weave paths. History has its own aperture.
    static constexpr int32 PageCount = 2;
    static constexpr int32 Order[PageCount][2] = {{1,0},{2,3}};
    static constexpr double TrackedLiftDeg = 5.;
    double Radius = 26.;
    FVector Core{207.,0.,168.};
    bool AnchorAtEye(const FTransform& RoomPose,const FVector& Eye,const FVector& View,FTransform& OutFrame);
    int32 Page = 0;
    static int32 SlotFor(int32 PageNumber,int32 I)
    {
        if (PageNumber<0 || PageNumber>=PageCount) return INDEX_NONE;
        return I==Order[PageNumber][0] ? 0 : I==Order[PageNumber][1] ? 1 : INDEX_NONE;
    }
    int32 Slot(int32 I) const { return SlotFor(Page,I); }
    int32 Item(int32 Side) const { return Order[Page][Side]; }
    // Angular offset from this pair's nominal pose.
    float RelativeSpin = 0.f;
    double InletSpin() const { return FMath::DegreesToRadians(Page == 0 ? 30. : -30.) + RelativeSpin; }
    FVector Station[Count]{};
    FVector Heading[Count]{};
    double Rise[Count]{};
    bool bVault[Count]{};
    FVector Bounds{290.,250.,285.};
    double Scale = 1.;
    void Arrange(const UJXFractureRoom& Room, int32 Seed, float LocalAngle = 0.f);
};

// A stable, room-local aperture. Only its inner flow turns, never its bearing.
struct FJXRiftGate
{
    FVector Center = FVector::ZeroVector;
    FVector Normal = FVector::ForwardVector;
    float Radius = 0.f, Angle = 0.f, Phase = 0.f;
    float Growth = 0.f, Degrees = 0.f, Guide = 0.f;
};

struct FJXRiftWeave
{
    TWeakObjectPtr<UProceduralMeshComponent> Mesh;
    TStrongObjectPtr<UTexture2D> Glyphs, Labels;
    TSharedPtr<FJXRiftSurface> Surface;
    TWeakObjectPtr<UMaterialInstanceDynamic> Receiver;
    int32 Seed = 0;

    void Create(UJXFractureRoom& Room);
    void Update(const FJXRiftLayout& Layout, float Time, float Open, float LensScale = 1.f);
};

class FJXRiftSelect
{
public:
#if WITH_EDITOR
    void PreviewInEditor(UJXFractureRoom& Room);
#endif
    void Enter(AJXWallConcert& Concert, APlayerController& PC);
    void Leave(UJXFractureRoom& Room, APlayerController* PC);
    void ForgetSelection() { bResume=false; }
    bool Active() const { return bActive; }
    // The captured eye and upright dial plane outlive the selector's visuals.
    TOptional<FTransform> InitialFront() const { return RevealPose; }
    void SuspendForWrist(bool KeepLens=false);
    bool Closing() const { return Pending != INDEX_NONE; }
    TOptional<FBox2D> ShortcutButton(FVector2D View) const;
    bool WantsShortcut(APlayerController& PC, bool bHistory) const;
    int32 ApproachingSong() const;
    float Openness() const { return Open; }
    double MaxForward() const { return 111. * Layout.Scale; }
    void Turn(float Degrees);
    // View-local right wrist and finger flexion for the desktop arm solver.
    double TurnHand(const FVector& Eye,const FQuat& View,FVector& Wrist,FQuat& Rotation,double& Grip) const;
    bool TurnAt(const FVector& Origin, const FVector& Direction, float Degrees);
    bool Click(const FVector& Origin, const FVector& Direction);
    int32 Tick(APlayerController& PC, float Delta, bool bInputEnabled = true);
private:
    friend struct FJXRiftRegression;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FJXRiftAimTest;
#endif
    bool bTrackedLayout = false;
    double VisualRadius() const;
    float LensPower() const;
    void BuildVisuals(UJXFractureRoom& Room);
    void Home(APlayerController& PC);
    void Pointer(APlayerController& PC, float Dt);
    static constexpr float ConfirmDegrees = 60.f;
    static constexpr int32 GateCount = FJXRiftSurface::GateCount;
    static constexpr int32 MainDial = GateCount;
    FJXRiftGate Gates[GateCount];
    void Scatter();
    void DrawGates(float Dt);
#if PLATFORM_ANDROID
    TWeakObjectPtr<UProceduralMeshComponent> Mobile;
    struct FMobileSection;
    TSharedPtr<FMobileSection> MobileSection;
    void DrawMobile(float Visibility,APlayerController& PC);
    void StopLensCamera();
#if WITH_JX_PICO_ROOM_SCENE
    TWeakObjectPtr<class UJXGravityCamera> LensCamera;
#endif
    void MobileTurn(APlayerController& PC,float Dt);
    float GazeTime=0.f;
    JXXRInteraction::FDialHand DialHands[2];
    bool bSeenHands=false;
#endif
    bool ApplyTurn(int32 Target, float Degrees);
    void QueueTurn(int32 Target,float Degrees);
    void StepTurn(float Dt,bool Held);
    struct FTurnMotion
    {
        int32 Dial=INDEX_NONE;
        float Reach=0.f, Wait=0.f, PendingDegrees=0.f, Arc=0.f, Speed=0.f;
        bool Releasing=false;
    } Motion;
    int32 Hit(const FVector& Origin, const FVector& Direction) const;
    bool Near(int32 Index) const;
    void UpdateDial(UJXFractureRoom& Room);
    TWeakObjectPtr<UJXFractureRoom> ActiveRoom;
    TWeakObjectPtr<AJXWallConcert> AudioOwner;
    FJXRiftLayout Layout;
    FJXRiftWeave Weave;
    FJXRiftLens Lens;
    TWeakObjectPtr<UMaterialInterface> WhiteRoom;
    FTransform Frame;
    TOptional<FTransform> RevealPose;
    // Keep the first tracked dial direction through results and retries.
    TOptional<FVector> SessionView;
    uint32 SessionRevision=0;
    void CaptureFront(const FVector& Eye);
    FVector LocalEye;
    FVector2D PreviousMouse;
    float Open = 0.f, Age = 0.f, ExitAge = 0.f;
    double Travel = 0., RevealedTravel = 0.;
    float Spin = 0.f;
    int32 KeyTarget = INDEX_NONE, DragTarget = INDEX_NONE;
    bool bInspect = false, bResume = false;
    FVector ReturnFeet = FVector::ZeroVector;
    FRotator ReturnLook = FRotator::ZeroRotator;
    double GateEyeCm = 154.;
    bool bAwaitTrackedEye = false;
    float Reach = 0.f;
    int32 Hover = INDEX_NONE, Pending = INDEX_NONE;
    bool bActive = false, bDragging = false, bMouseValid = false, bLeftHeld = false;
};
