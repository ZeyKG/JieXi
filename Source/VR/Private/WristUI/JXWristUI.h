#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Styling/SlateTypes.h"
#include "WristGesture.h"
#include "JXWristUI.generated.h"

class AJXWallConcert;
class USceneComponent;
class UProceduralMeshComponent;
class UWidgetComponent;
class UUserWidget;
class UWidget;

// UI only. The concert owns input, progression, timing and every round transition.
UCLASS()
class AJXWristUI : public AActor
{
    GENERATED_BODY()
public:
    AJXWristUI();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    bool Frame(APlayerController* PC,float Dt);
    bool DesktopArm(int32 Side, FTransform& Frame, double& Pinch) const;
    bool Capture() const {return bSettingsOpen || bDeckOpen || bInLobby;}
    bool CanPause() const;
    bool CanTeach() const;
    bool InPractice() const;
    bool LightOnDark() const;
    void InitImportPage();
    void UpdateImportPage(APlayerController* PC,float Dt);
    UPROPERTY() TObjectPtr<UWidgetComponent> ImportPage;

    UFUNCTION(BlueprintPure,Category="Score") int32 GetWristScore() const {return LiveScore;}
    UFUNCTION(BlueprintCallable, Category="Wrist") void ToggleSettings();
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Wrist") int32 Lives = 10;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Wrist") bool bSettingsOpen = false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Wrist") bool bLeftValid = false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Wrist") bool bRightValid = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Wrist", meta=(ClampMin="1", ClampMax="6")) float TouchRadiusCm = 4.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Wrist") FVector DialOffsetCm = FVector(-3,0,2.6);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Wrist") FVector VitalOffsetCm = FVector(-2.6,0,-2.55);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Wrist") float VitalSpacingCm = 1.22f;
    UPROPERTY(BlueprintReadOnly,Category="Rules") bool bReadingRules = false;
    UFUNCTION(BlueprintCallable,Category="Rules") void StartShow();
    UFUNCTION(BlueprintCallable,Category="Rules") void BackToSongs();
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Wrist") bool bInLobby = false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Wrist") int32 VolumeSteps = 10;
    bool bXR = false, bSuspended = false;
    bool bRoom=false;
    bool bGuide=false;
    float SeenHands=0, FocusTime=0;
    int32 Hover = -1;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Wrist") int32 PictureQuality=1;
    float WristFocus[11]={};
    int32 WristSelection=4;
    float Phase = 0.f;
    FVector Dial = FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly,Category="Imprints") int32 EquippedImprint=0;
    UPROPERTY(BlueprintReadOnly,Category="Imprints") bool bDeckOpen=false;
    UPROPERTY(EditAnywhere,Category="Imprints",meta=(ClampMin="38",ClampMax="65")) float DeckDistance=49;
    UPROPERTY(EditAnywhere,Category="Imprints",meta=(ClampMin="12",ClampMax="22")) float CardSpacing=17;
    UPROPERTY(EditAnywhere,Category="Imprints",meta=(ClampMin="3",ClampMax="9")) float DropRadius=5.8f;
    UPROPERTY(BlueprintReadOnly,Category="Wrist") TObjectPtr<class UFont> InterfaceFont;
    UPROPERTY(BlueprintReadOnly, Category="Score") bool bShowingResults=false;
    UPROPERTY(BlueprintReadOnly, Category="Rules") bool bLoadingWorld=false;
    FString Prompt;
    float LastAwardTime=0;
    FString Award;
    FLinearColor MarkColor(int Index) const;
    FSlateFontInfo LabelFont(int Size) const;
    float ActionEmphasis(bool Deck,bool Start) const;
    bool TriedPage(int32 State) const { return LastPageState==State; }

private:
    friend class AJXWallConcert;
    enum class EPress : uint8 { None, Dial, Panel, Page, Rules, DeckBack, Tutorial, Shortcut, Chart };
    struct FPress
    {
        EPress Kind=EPress::None;
        int32 Action=-1, State=-1, Page=-1;
        FVector Goal=FVector::ZeroVector, Pad=FVector::ZeroVector;
        double Time=0., Contact=.42;
        bool Sent=false, Reached=false;
    } Press;
    static FVector IndexPad(){return FVector(2.82,14.72,-1.31);}
    void AdvancePress(float Dt);
    void RequestPress(EPress Kind,int32 Action,FVector Goal,int32 Page=-1);
    int32 Contact(EPress Kind,int32 Page=-1);
    void RequestPanel(int32 Action);
    FVector ScreenPoint(APlayerController& PC,FVector2D Pixel) const;
    bool DialBusy() const {return Press.Kind==EPress::Dial && !Press.Sent;}
    double ReachPose(int32 Side,const FVector& ViewOrigin,const FQuat& View,FVector& Wrist,FQuat& Rotation,double& Grip,double& Point);
    bool bPageCommand=false;
    TSharedPtr<class SJXImportPage> ImportView;
    int32 LastPageState=INDEX_NONE;
    float BackEmphasis=0.f;
    UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Eye;
    UPROPERTY() TObjectPtr<AJXWallConcert> Game;
    APlayerController* GetController() const;
    void Dismiss();
    void Home();
    void HideRules();
    FTransform PinchFrame;
    double DeckTurn=0.;
    double DialDepth() const;
    double DialAngle() const;
    double VitalDepth() const;
    double VitalAngle() const;
    void UpdateWristInstruments(float Dt);
    void HideInstruments();
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> MusicStrip;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> SettingsEmblem;
    float PetalOpening=0.f;
    int32 LastMusicStep=-1;
    int32 LastPetalStep=-1;
    bool bDorsalVisible=false;
    double TanHalfHeight=.62;
    bool bCombatOverlay=false, bFromGate=false, bSaveFailed=false, bPauseShortcut=false;
    int32 LiveScore=0, MaxLives=10;
    float ViewFov=90, DesktopFit=1;
    int Goals[4]={};
    UPROPERTY(VisibleAnywhere) TObjectPtr<UProceduralMeshComponent> Left;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UProceduralMeshComponent> Right;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UWidgetComponent> Menu;
    UPROPERTY(VisibleAnywhere,Category="Rules") TArray<TObjectPtr<UWidgetComponent>> RulePlanes;
    UPROPERTY() TObjectPtr<class URulesArc> Arc;
    UPROPERTY(Transient) TArray<TObjectPtr<class UPrimitiveComponent>> RuleSigns;
    UPROPERTY(Transient) TArray<TObjectPtr<UUserWidget>> RuleSignSources;
    void BuildSign(int32 Index);
    bool bRulesAnchored=false, bRulesArmed[3][2]={};
    float FocusWeight[8]={};
    FVector LastGaze=FVector::ZeroVector, LastEyeOffset=FVector::ZeroVector;
    float WithoutGaze=1, CandidateAge=0;
    int32 GazeSource=-1, Candidate=-1;
    bool ReadGaze(float Dt,FVector& Origin,FVector& Direction);
    int32 FindLookTarget(FVector Origin,FVector Direction) const;
    int32 Choice=-1, MouseDownRow=-1, HoloFrame=0;
    FVector2D PrevCursor=FVector2D(-10,-10);
    FVector Anchor, Heading;
    double TargetHeight=0;
    void TrackHeight(double Height,float Dt);
    bool CursorMoved(APlayerController* PC);
    void AnimateRules();
    void PositionRules(bool FloorSpace);
    float ReadSeconds=0;
    void OpenRules();
    void UpdateRules(float Dt,FVector Tip,FVector LeftTip);
    UPROPERTY(VisibleAnywhere) TObjectPtr<UProceduralMeshComponent> Projector;
    FVector ProjectionStart, ProjectionEnd;
    void AnimateProjection(float Dt);
    void ApplyVolume(bool Preview);
    FTransform Frames[2];
    bool Facing[2]={false,false};
    FWristGesture Gesture;
    bool bArmed = false, bPanelArmed = false, bNear = false;
    float Cooldown = 0;

    int32 PreviousStyle = -1;
    int32 LastHover = -1;
    void Select(int32 Action);
    UPROPERTY() TObjectPtr<UUserWidget> ImprintSource;
    UPROPERTY() TArray<TObjectPtr<UWidgetComponent>> Cards;
    UPROPERTY() TObjectPtr<UWidgetComponent> DeckHeader;
    UPROPERTY() TObjectPtr<UWidgetComponent> ReturnCard;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Particles;
    FVector DeckEye=FVector::ZeroVector,DeckForward=FVector::ForwardVector,Socket=FVector::ZeroVector;
    float CardTime=0,CardFocus[4]={},Dissolve=0,InsideTime=0,LostTime=0,InfoTime=0;
    int Held=-1,Highlight=-1;
    float LastCardAge=1.f, SocketAge=1.f;
    int32 LastCard=INDEX_NONE;
    FVector PickupPoint=FVector::ZeroVector;
    bool bMovedCard=false;
    // Screenshot, pinch and mouse rays always use the live, eased card pose.
    FTransform PullStart,InsertStart,ReturnStart[4];
    float PullTime=0,RackFade=0,ReturnTime[4]={};
    FVector FilteredPinch=FVector::ZeroVector;
    FVector HandTarget=FVector::ZeroVector;
    TSharedPtr<class FDeckPress> DeckPress;
    float PinchBlend=0;
    void PreviewPinch(float Dt,bool Holding);
    bool bReleaseReady=false,bDissolving=false,bHasSocket=false,bReturnReady=false;
    bool bDropReady=false,bFocusReady=false;
    void OpenImprints();
    UPROPERTY() TObjectPtr<UWidgetComponent> ShowPage;
    bool ShowTextPage(bool Loading);
    void PresentResults(int32 Blocks,int32 Misses,int32 Interrupts);
    void TickShowPage(float Dt);
    TSharedPtr<class SJXStagePrint> StagePrint;
    bool bPageAnchored=false,bScoreDismissed=false,bReturnToExploration=false;
    float ScanTime=0;
    int32 DisplayedScore=0;
    int Progress[4]={};
    void LoadMarks();
    bool CanEquip(int Index) const;
    void RefreshMarks();
    void CloseImprints(bool Back);
    void TickImprints(float Dt,FVector Tip,FVector Thumb);
    int32 SocketFrom=0;
    bool LocateSocket();
    void DrawSocket(float Dt);
    void InitDeck();
    void UpdateScore(float Dt);

    void DrawVitals(int32 Side);
};
