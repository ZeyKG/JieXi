#include "JXWristUI.h"
#include "Misc/ConfigCacheIni.h"
#include "../JXXRInteraction.h"
#include "../JXGloveTracking.h"
#include "ArmSurface.h"
#include "JXWallConcert.h"
#include "RulePoster.h"
#include "EyeTrackerFunctionLibrary.h"
#include "Components/SceneComponent.h"
#include "ProceduralMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "JXWallAudio.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/World.h"
#include "Engine/LevelStreamingDynamic.h"
#include "GameFramework/PlayerController.h"
#include "HeadMountedDisplayFunctionLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/Canvas.h"
#include "CanvasItem.h"
#include "Engine/Engine.h"
#include "Sound/SoundBase.h"
#include "AudioDevice.h"
#include "Misc/App.h"
#include "Components/SkeletalMeshComponent.h"
#include "Camera/PlayerCameraManager.h"

AJXWristUI::AJXWristUI()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
    Eye = CreateDefaultSubobject<USceneComponent>(TEXT("View"));
    Eye->SetupAttachment(RootComponent);
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Ink(TEXT("/Game/WristLab/M_Ink.M_Ink"));
    MusicStrip=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SongProgress"));
    SettingsEmblem=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SunDial"));
    Left = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Watch"));
    Right = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Vitals"));
    for (auto* Mesh : {Left.Get(),Right.Get()})
    {
        Mesh->SetupAttachment(RootComponent);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCastShadow(false);
        Mesh->SetMaterial(0, Ink.Object);
    }
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Glow(TEXT("/Game/WristLab/M_Phosphor.M_Phosphor"));
    Left->SetMaterial(1,Glow.Object);
    for(auto* Symbol : {MusicStrip.Get(),SettingsEmblem.Get()})
    {
        Symbol->SetupAttachment(RootComponent);
        Symbol->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Symbol->SetCastShadow(false);
        Symbol->SetMaterial(0,Glow.Object);
        Symbol->SetVisibility(false);
    }
    Right->SetMaterial(1,Glow.Object);
    Projector=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Projection"));
    Projector->SetupAttachment(RootComponent);
    Projector->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Projector->SetCastShadow(false);
    Projector->SetMaterial(0,Glow.Object);
    ShowPage=CreateDefaultSubobject<UWidgetComponent>(TEXT("ShowText"));
    ShowPage->SetupAttachment(RootComponent);
    ShowPage->SetDrawSize({1600,900});
    ShowPage->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ShowPage->SetCastShadow(false);
    ShowPage->SetBlendMode(EWidgetBlendMode::Transparent);
    ShowPage->SetBackgroundColor(FLinearColor::Transparent);
    ShowPage->SetTickableWhenPaused(true);
    ShowPage->SetVisibility(false);
    Menu = CreateDefaultSubobject<UWidgetComponent>(TEXT("Settings"));
    Menu->SetupAttachment(RootComponent);
    Menu->SetDrawSize(FVector2D(800,640));
    Menu->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Menu->SetCastShadow(false);
    Menu->SetBlendMode(EWidgetBlendMode::Transparent);
    Menu->SetBackgroundColor(FLinearColor::Transparent);
    Menu->SetTintColorAndOpacity(FLinearColor::White);
    Menu->SetTickableWhenPaused(true);
    Menu->SetVisibility(false);
    for(const auto& Part:ArcView::Parts)
    {
        auto* Plane=CreateDefaultSubobject<UWidgetComponent>(Part.Name);
        Plane->SetupAttachment(RootComponent);
        Plane->SetDrawSize(FVector2D(Part.W,Part.H)*ArcView::Density);
        Plane->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Plane->SetCastShadow(false);
        Plane->SetBlendMode(EWidgetBlendMode::Transparent);
        Plane->SetBackgroundColor(FLinearColor::Transparent);
        Plane->SetTickableWhenPaused(true);
        Plane->SetVisibility(false);
        RulePlanes.Add(Plane);
    }
}

#include "Ink.h"
#include "SpatialSigns.h"
#include "Panel.h"
#include "UnrealClient.h"
using namespace WristArt;

void AJXWristUI::BeginPlay()
{
    Super::BeginPlay();
    Game=CastChecked<AJXWallConcert>(GetOwner());
    int32 SavedQuality=1;
    if(GConfig && GConfig->GetInt(TEXT("JieXi.Display"),TEXT("Quality"),SavedQuality,GGameUserSettingsIni)
        && SavedQuality>=0 && SavedQuality<=2)
        PictureQuality=SavedQuality;
    UE_LOG(LogTemp,Display,TEXT("JX_QUALITY loaded=%d"),PictureQuality);
    bXR=bRoom=Game->UsesGloveAim();
    Left->SetVisibility(false);
    Right->SetVisibility(false);
    Projector->SetVisibility(false);
    InitDeck();
    InitImportPage();
    Menu->SetSlateWidget(SNew(SWristPanel,this));
    ReturnCard->SetSlateWidget(SNew(SWristAction,this,SWristAction::EAction::Return));
    // Keep transparent line art readable over the room, even during combat.
    TInlineComponentArray<UPrimitiveComponent*> Artwork(this);
    for(auto* Primitive:Artwork)Primitive->SetTranslucentSortPriority(201);
}

bool AJXWristUI::LightOnDark() const
{
    using State=AJXWallConcert::EState;
    if(bXR)return true;
    if(!Game||bInLobby)return false;
    switch(Game->State)
    {
    case State::Songs: case State::CityRewards: case State::Custom: return false;
    // A retry opens the same rules in front of the previous outdoor scene.
    case State::Rules: case State::Loading: return Game->Stream&&Game->Stream->IsLevelVisible();
    default: return true;
    }
}

float AJXWristUI::ActionEmphasis(bool Deck,bool Start) const
{
    return Deck?BackEmphasis:FocusWeight[Start?ArcView::Start:ArcView::Back];
}

bool AJXWristUI::CanPause() const
{
    return Game && (Game->State==AJXWallConcert::EState::Playing || Game->State==AJXWallConcert::EState::Paused);
}

bool AJXWristUI::CanTeach() const
{
    return Game && !bInLobby && Game->State==AJXWallConcert::EState::Songs;
}

bool AJXWristUI::InPractice() const
{
    return Game && Game->State==AJXWallConcert::EState::Practice;
}

APlayerController* AJXWristUI::GetController() const
{
    return GetWorld()->GetFirstPlayerController();
}

void AJXWristUI::OpenRules()
{
    Arc=LoadObject<URulesArc>(nullptr,TEXT("/Game/WristLab/RulesArc/DA_RulesArc.DA_RulesArc"));
    if(!ensure(Arc)) return;
    static_assert(UE_ARRAY_COUNT(FocusWeight)==ArcView::Count);
    RuleSigns.SetNum(3);
    for(int32 I=0;I<3;++I)
        if(!RuleSigns[I])BuildSign(I);
    for(int32 I=0;I<ArcView::Count;++I)
    {
        auto* Plane=RulePlanes[I].Get();
        const bool IsAction=I==ArcView::Back||I==ArcView::Start;
        Plane->SetManuallyRedraw(!IsAction);
        if(IsAction)
        {
            const auto Kind=I==ArcView::Start?SWristAction::EAction::Start:SWristAction::EAction::Back;
            Plane->SetSlateWidget(SNew(SWristAction,this,Kind));
        }
        else
        {
            Plane->SetSlateWidget(SNew(SRulePoster,this,I));
        }
        Plane->RequestRedraw();
    }
    bReadingRules=true;
    HoloFrame=0;
    ReadSeconds=CandidateAge=0;
    bRulesAnchored=false;
    FMemory::Memzero(bRulesArmed);
    WithoutGaze=1;
    GazeSource=Candidate=Choice=MouseDownRow=-1;
    for(auto& Weight:FocusWeight)Weight=0;
    UE_LOG(LogTemp,Display,TEXT("WristRules arc loaded at %.1f cm, angles +/-%.1f scale=%.2f selected=%.2f"),Arc->DistanceCm,Arc->StepDegrees*Arc->InterfaceScale,Arc->InterfaceScale,Arc->SelectedScale);
}

void AJXWristUI::TrackHeight(double Height,float Dt)
{
    if(!Arc->FollowHeight||!FMath::IsFinite(Height))return;
    if(FMath::Abs(Height-TargetHeight)>5)TargetHeight=Height;
    Anchor.Z=FMath::Lerp(Anchor.Z,TargetHeight,1.-FMath::Exp(-5.*Dt));
}

void AJXWristUI::PositionRules(bool FloorSpace)
{
    const V Up=FloorSpace?V::UpVector:Eye->GetUpVector();
    const V Forward=Heading,Across=Up^Forward;
    const double EyeHeight=Anchor.Z-GetActorLocation().Z;
    const double Stand=(FloorSpace&&Arc->FollowHeight&&EyeHeight>65)?
        FMath::SmoothStep(120.,158.,EyeHeight):1.;
    const double Posture=FMath::Lerp(double(Arc->SeatedScale),1.,Stand);
    const double Radius=Arc->DistanceCm;
    const V Origin=Anchor+Up*(Arc->HeightOffset-(FloorSpace?Radius*.085*Posture:0.));
    double Fit=Arc->InterfaceScale*(FloorSpace?JXXRInteraction::TextScale:1.f);
    if(!FloorSpace)
    {
        int W=0,H=0;
        if(auto* PC=GetController()) PC->GetViewportSize(W,H);
        const double Aspect=(W>0&&H>0)?double(W)/H:16./9.;
        const double Fov=FMath::DegreesToRadians(ViewFov*.5);
        // Include the outer controls in the fit. Leave headroom for focus growth.
        Fit=FMath::Min(Fit,FMath::Min(Fov/FMath::DegreesToRadians(Arc->StepDegrees+19.6),
            FMath::Tan(Fov)/(Aspect*.395)));
    }
    const double Unit=Radius/1500.*Fit*Posture;
    const double Step=Arc->StepDegrees*Fit*Posture;
    auto Put=[&](int I,double Angle,double Y,double K,V Offset)
    {
        const V Normal=Forward.RotateAngleAxis(Angle,Up);
        auto* P=RulePlanes[I].Get();
        double Range=Radius;
        if(I==ArcView::Header||I==ArcView::Controls)
        {
            const double Radians=ArcView::Parts[I].W*K*Unit/Radius;
            const float Degrees=FMath::RadiansToDegrees(Radians);
            if(P->GetGeometryMode()!=EWidgetGeometryMode::Cylinder)P->SetGeometryMode(EWidgetGeometryMode::Cylinder);
            if(!FMath::IsNearlyEqual(P->GetCylinderArcAngle(),double(Degrees),.045)){
                P->SetCylinderArcAngle(Degrees);
                P->MarkRenderStateDirty();
            }
            // UWidgetComponent's origin is on the chord; its centre bows away from us.
            Range*=FMath::Cos(.5*Radians);
        }
        P->SetWorldLocationAndRotation(Origin+Normal*Range+Up*(Y*Unit)
            +Forward*Offset.X+Across*Offset.Y+Up*Offset.Z,FRotationMatrix::MakeFromXZ(-Normal,Up).ToQuat());
        P->SetWorldScale3D(V(K*Unit/ArcView::Density));
        // Fade in the three columns in reading order. Moving and fading a
        // plane changes no text, so static headlines do not need repainting.
        const float Delay=I<3?.075f*I:0.f;
        const float Alpha=FMath::SmoothStep(0.f,.86f,ReadSeconds-Delay);
        P->SetTintColorAndOpacity(C(1.f,1.f,1.f,Alpha));
        P->SetVisibility(true);
    };
    auto Scale=[&](int I){return Arc->CardScale*(1+(Arc->SelectedScale-1)*FocusWeight[I]);};
    Put(0,-Step,60,Scale(0),Arc->LeftOffset);
    Put(1,0,60,Scale(1),Arc->CenterOffset);
    Put(2,Step,60,Scale(2),Arc->RightOffset);
    Put(ArcView::Header,0,442,1+.04*FocusWeight[ArcView::Header],V::ZeroVector);
    Put(ArcView::Controls,0,-296,1+.055*FocusWeight[ArcView::Controls],V::ZeroVector);
    Put(ArcView::Practice,0,-445,1+.055*FocusWeight[ArcView::Practice],V::ZeroVector);
    const double Flank=(Arc->StepDegrees+14.9)*Fit*Posture;
    const double MaxK=FloorSpace?1.18:TanHalfHeight*.93*FMath::Cos(FMath::DegreesToRadians(Flank))*Radius/(400.*Unit);
    auto ActionScale=[&](int I,double Base)
    {
        return FMath::Min(MaxK,Base*(1.+.055*FocusWeight[I]));
    };
    Put(ArcView::Back,-Flank,0,ActionScale(ArcView::Back,1.),V::ZeroVector);
    Put(ArcView::Start,Flank,0,ActionScale(ArcView::Start,Arc->StartScale),Arc->StartOffset);
}

void AJXWristUI::HideRules()
{
    bReadingRules=false;
    for(auto& Sign:RuleSigns)if(Sign)Sign->SetVisibility(false);
    for(const auto& Component:RulePlanes)
    {
        Component->SetVisibility(false);
        Component->SetSlateWidget(nullptr);
    }
    Cooldown=.45f;
    Gesture=FWristGesture{};
    PreviousStyle=-1;
}

void AJXWristUI::StartShow()
{
    if(bReadingRules) Game->InputKey(EKeys::Enter);
}

void AJXWristUI::BackToSongs()
{
    if(bReadingRules) Game->InputKey(EKeys::R);
}

static int32 MenuStep(APlayerController* PC)
{
    if(PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)||PC->WasInputKeyJustPressed(EKeys::Up))return -1;
    if(PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)||PC->WasInputKeyJustPressed(EKeys::Down))return 1;
    return 0;
}

bool AJXWristUI::CursorMoved(APlayerController* PC)
{
    float X=0,Y=0;
    if(!PC->GetMousePosition(X,Y))return false;
    const FVector2D Point(X,Y);
    const bool Moved=(Point-PrevCursor).SizeSquared()>1;
    if(Moved)PrevCursor=Point;
    return Moved;
}

void AJXWristUI::AnimateRules()
{
    // The lettering stays on its own plane while the relief turns about a
    // vertical axis. Stagger the icons so they never go edge-on together.
    for(int I:{ArcView::Single,ArcView::Double,ArcView::Shield,ArcView::Practice})
    {
        auto* Plane=RulePlanes[I].Get();
        const auto Face=StaticCastSharedPtr<SRulePoster>(Plane->GetSlateWidget());
        if(Face&&Face->SetFocusWeight(FocusWeight[I]))Plane->RequestRedraw();
        if(I==ArcView::Practice)continue;
        auto* Sign=RuleSigns[I].Get();
        if(!Sign)continue;
        const double T=FMath::Max(0.,ReadSeconds-.145*I);
        const double Period=FMath::Max(2.,double(Arc->TurnPeriod));
        const double Cycle=FMath::Frac((T+.47*I)/Period);
        const double Turn=FMath::SmoothStep(.40,1.,Cycle);
        const double Bounce=Arc->BobHeight*FMath::Sin(T*3.05+.9*I);
        const double Grow=FMath::SmoothStep(.04,.64,T);
        const double Unit=Plane->GetComponentScale().X*ArcView::Density;
        const V Local(3.,RuleLayout::Width*.5-ArcView::SignX,RuleLayout::Height*.5-ArcView::SignY+Bounce);
        const V Center=Plane->GetComponentTransform().TransformPosition(Local*ArcView::Density);
        const auto* Brush=Cast<UWidgetComponent>(Sign);
        const double Span=Brush?Brush->GetDrawSize().GetMax():1.;
        const FQuat Rotation=Plane->GetComponentQuat()*FQuat(V::UpVector,2.*PI*Turn);
        Sign->SetWorldTransform(FTransform(Rotation,Center,V(ArcView::SignSize*Unit*FMath::Max(Grow,.001)/Span)));
        Sign->SetVisibility(Grow>.01);
    }
}

// Read a world-space gaze ray only when the runtime has an active tracked pose.
// Keep brief blinks from switching the highlight to the head direction.
bool AJXWristUI::ReadGaze(float Dt,V& Origin,V& Direction)
{
    FEyeTrackerGazeData Data;
    const bool Valid=Arc->UseEyeGaze&&UEyeTrackerFunctionLibrary::GetGazeData(Data)
        &&Data.ConfidenceValue>.5f&&!Data.GazeDirection.ContainsNaN()&&!Data.GazeOrigin.ContainsNaN()
        &&Data.GazeDirection.SizeSquared()>.5&&V::DistSquared(Data.GazeOrigin,Origin)<25*25
        &&(Data.GazeDirection|Direction)>.25;
    if(Valid){
        const double Blend=WithoutGaze>.15f?1.:1.-FMath::Exp(-32.*Dt);
        LastGaze=FMath::Lerp(LastGaze,Data.GazeDirection,Blend).GetSafeNormal();
        LastEyeOffset=Data.GazeOrigin-Origin;
        WithoutGaze=0;
    }else WithoutGaze+=Dt;
    const bool Tracked=WithoutGaze<.15f&&!LastGaze.IsNearlyZero();
    if(Tracked){
        Origin+=LastEyeOffset;
        Direction=LastGaze;
    }
    if(GazeSource!=int32(Tracked)){
        GazeSource=int32(Tracked);
        UE_LOG(LogTemp,Display,TEXT("WristRules focus source=%s"),Tracked?TEXT("eye"):TEXT("head"));
    }
    return Tracked;
}

int32 AJXWristUI::FindLookTarget(V Origin,V Direction) const
{
    for(int I=0;I<ArcView::Count;I++){
        const auto* P=RulePlanes[I].Get();
        const auto& Transform=P->GetComponentTransform();
        const V O=Transform.InverseTransformPosition(Origin);
        const V D=Transform.InverseTransformVectorNoScale(Direction);
        if(D.X>=-.01)continue;
        const FVector2D Half=P->GetDrawSize()*.5;
        double Along=-O.X/D.X;
        if(P->GetGeometryMode()==EWidgetGeometryMode::Cylinder){
            // Local X points to the user. Test the far wall of the actual
            // cylinder, including the sagitta at the middle of the long strips.
            const double ArcHalf=FMath::DegreesToRadians(P->GetCylinderArcAngle())*.5;
            const double R=Half.X/ArcHalf;
            const double X=O.X-R*FMath::Cos(ArcHalf);
            const double A=D.X*D.X+D.Y*D.Y,B=X*D.X+O.Y*D.Y;
            const double Disc=B*B-A*(X*X+O.Y*O.Y-R*R);
            if(Disc<0)continue;
            Along=(FMath::Sqrt(Disc)-B)/A;
            if(X+Along*D.X> -R*FMath::Cos(ArcHalf))continue;
        }
        if(Along<=0)continue;
        const V Local=O+D*Along;
        const double Pad=I==Choice?8.:0.;
        if(FMath::Abs(Local.Y)<=Half.X+Pad&&FMath::Abs(Local.Z)<=Half.Y+Pad)return I;
    }
    return -1;
}

void AJXWristUI::UpdateRules(float Dt,V Tip,V LeftTip)
{
    if(bXR&&!FApp::HasVRFocus())
    {
        bRulesAnchored=false;
        WithoutGaze=1; GazeSource=Choice=Candidate=-1; CandidateAge=0;
        FMemory::Memzero(bRulesArmed);
        for(auto& Plane:RulePlanes)Plane->SetVisibility(false);
        for(auto& Sign:RuleSigns)if(Sign)Sign->SetVisibility(false);
        ReadSeconds=0;
        return;
    }
    ReadSeconds+=Dt;
    if(!bXR||!bRulesAnchored)
    {
        Anchor=Eye->GetComponentLocation();
        TargetHeight=Anchor.Z;
        Heading=bXR?FRotator(0,Eye->GetComponentRotation().Yaw,0).Vector():Eye->GetForwardVector();
        bRulesAnchored=ReadSeconds>.18f;
    }
    else TrackHeight(Eye->GetComponentLocation().Z,Dt);
    if(HoloFrame==0||ReadSeconds<=Dt)PositionRules(bXR);
    auto* PC=GetController();
    V Origin=Eye->GetComponentLocation(),Direction=Eye->GetForwardVector();
    bool Mouse=!bXR&&PC&&PC->DeprojectMousePositionToWorld(Origin,Direction);
    ++HoloFrame;
    const bool Finger=bXR&&bRightValid;
    int Over=-1,Confirm=-1;
    const bool EyeActive=bXR&&ReadGaze(Dt,Origin,Direction);
    int Look=(bXR||Mouse)?FindLookTarget(Origin,Direction):-1;
    if(Finger&&!EyeActive){
        for(int I=0;I<3;I++){
            const auto* P=RulePlanes[I].Get();
            const double Depth=(Tip-P->GetComponentLocation())|P->GetForwardVector();
            if(Depth>14||Depth< -6)continue;
            const V Local=P->GetComponentTransform().InverseTransformPosition(Tip)/ArcView::Density;
            if(FMath::Abs(Local.Y)<RuleLayout::Width*.5&&FMath::Abs(Local.Z)<RuleLayout::Height*.5){Look=I;break;}
        }
    }
    // Each button is tested in its own physical plane for both input paths.
    constexpr int Targets[]={ArcView::Start,ArcView::Back,ArcView::Practice};
    static_assert(UE_ARRAY_COUNT(Targets)==UE_ARRAY_COUNT(bRulesArmed));
    for(int I=0;I<UE_ARRAY_COUNT(Targets);I++)
    {
        const auto* P=RulePlanes[Targets[I]].Get();
        const V N=P->GetForwardVector(),Center=P->GetComponentLocation();
        const auto Half=P->GetDrawSize()*.5;
        const auto& Pose=P->GetComponentTransform();
        auto Inside=[&](V Point,double Pad)
        {
            const auto Local=Pose.InverseTransformPosition(Point);
            return FMath::Abs(Local.Y)<=Half.X+Pad && FMath::Abs(Local.Z)<=Half.Y+Pad;
        };
        if(Mouse&&(Direction|N)<-.01)
        {
            const double Along=((Center-Origin)|N)/(Direction|N);
            if(Along>0&&Inside(Origin+Direction*Along,0.))Over=I;
        }
        if(!bXR)continue;
        for(int Hand=0;Hand<2;Hand++)
        {
            bool& Armed=bRulesArmed[I][Hand];
            if(!(Hand?bRightValid:bLeftValid)){Armed=false;continue;}
            const V Point=Hand?Tip:LeftTip;
            const double Depth=(Point-Center)|N;
            if(Depth>3.1)Armed=true;
            if(Depth< -4.)Armed=false;
            if(Depth>11.||Depth< -4.||!Inside(Point,1.0/Pose.GetScale3D().Y))continue;
            Over=I;
            if(Depth<1.6)
            {
                if(Armed&&ReadSeconds>.35f&&Confirm<0)Confirm=I;
                Armed=false;
            }
        }
    }
    if(PC)
    {
        if(Mouse&&PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))MouseDownRow=Over;
        if(PC->WasInputKeyJustReleased(EKeys::LeftMouseButton))
        {
            if(MouseDownRow==Over)Confirm=Over;
            MouseDownRow=-1;
        }
        if(PC->WasInputKeyJustPressed(EKeys::Enter))Confirm=0;
        if(PC->WasInputKeyJustPressed(EKeys::BackSpace))Confirm=1;
    }
    // Looking only changes emphasis. Confirmation always uses the independent
    // fingertip or mouse hit above. Ignore saccades and brief boundary crossings.
    if(Over>=0)Look=Targets[Over];
    if(Candidate!=Look){Candidate=Look;CandidateAge=0;}
    CandidateAge+=Dt;
    if(Over>=0||CandidateAge>=(Look<0?.12f:.065f))Choice=Look;
    const float Blend=1-FMath::Exp(-13*Dt);
    for(int I=0;I<ArcView::Count;I++){
        FocusWeight[I]=FMath::Lerp(FocusWeight[I],Choice==I?1.f:0.f,Blend);
        if(FocusWeight[I]<.001f)FocusWeight[I]=0;
        if(FocusWeight[I]>.999f)FocusWeight[I]=1;
    }
    PositionRules(bXR);
    AnimateRules();
    if(!bXR)
    {
        if(Confirm>=0)RequestPress(EPress::Rules,Confirm,RulePlanes[Targets[Confirm]]->GetComponentLocation());
        Confirm=Contact(EPress::Rules);
    }
    if(Confirm==0)StartShow();
    else if(Confirm==1)BackToSongs();
    else if(Confirm==2)Game->BeginPractice();
}

void AJXWristUI::ApplyVolume(bool Preview)
{
    if(auto Device=GetWorld()->GetAudioDevice()) Device->SetTransientPrimaryVolume(VolumeSteps*.1f);
    if(Preview) Game->PlayUISound(EJXUISound::Click);
}

void AJXWristUI::ToggleSettings()
{
    if(bReadingRules||bLoadingWorld) return;
    if(!bXR && !bSettingsOpen && !bDeckOpen && !(Press.Kind==EPress::Dial && Press.Sent))
    {
        RequestPress(EPress::Dial,0,Dial);
        return;
    }
    if(bDeckOpen){CloseImprints(true);return;}
    bGuide=false;
    if(bSuspended&&Game->State==AJXWallConcert::EState::Paused) Game->TogglePause();
    bPauseShortcut=false;
    bSuspended=false;
    bSettingsOpen=!bSettingsOpen||bInLobby;
    UE_LOG(LogTemp,Display,TEXT("WristMR menu open=%d"),int32(bSettingsOpen));
    Menu->SetVisibility(bSettingsOpen);
    Projector->SetVisibility(false);
    Phase=0;
    WristSelection=bInLobby||bShowingResults?4:(CanPause()||CanTeach())?2:5;
    if(bSettingsOpen)
    {
        if(bShowingResults)
        {
            ShowPage->SetVisibility(false);
            if(bXR && !Game->bWon)bScoreDismissed=true;
            // The menu owns the pointer until Continue restores free look.
            Game->bResultsPointer=false;
        }
        Menu->SetTintColorAndOpacity(C::White);
        const V Origin=Eye->GetComponentLocation();
        const V Forward=Eye->GetForwardVector(), Up=Eye->GetUpVector(), Across=Eye->GetRightVector();
        // Retain the world-space target while the player turns or lowers the left hand.
        ProjectionStart=(bLeftValid||(bXR&&FPlatformTime::Seconds()-Gesture.LastDialTime<=.32))
              ?Dial:Origin+Forward*35-Across*13-Up*15;
        ProjectionEnd=Origin+Forward*(bXR?43:46)+Up*(bXR?1:(bInLobby?2.0:4.4)*DesktopFit)
                -Across*(bInLobby?0:bXR?5:14.4*DesktopFit);
        Menu->SetWorldRotation(FRotationMatrix::MakeFromXZ(-Forward,Up).ToQuat());
        AnimateProjection(0.f);
    }
    bArmed=bPanelArmed=false;
    Cooldown=.28f;
    Hover=-1;
}

void AJXWristUI::AnimateProjection(float Dt)
{
    if(bLeftValid&&!bInLobby)ProjectionStart=Dial;
    Phase=FMath::Min(1.f,Phase+Dt/1.08f);
    const float Rise=FMath::SmoothStep(.075f,.78f,Phase);
    const V Position=FMath::Lerp(ProjectionStart,ProjectionEnd,Rise);
    Menu->SetWorldLocation(Position);
    const float Scale=bXR?.038f*JXXRInteraction::TextScale:(bInLobby?.052f:.038f)*DesktopFit;
    Menu->SetWorldScale3D(V(1.f,.1f+.9f*Rise,.025f+.975f*Rise)*Scale);
    Menu->RequestRedraw();
    Projector->SetVisibility(Phase>.10f&&Phase<1&&!bInLobby);
    if(Phase<=.10f||Phase>=1||bInLobby) return;
    // A fan of short-lived filaments ends at the moving scanline on the widget.
    Ink Beam;
    const FTransform Widget=Menu->GetComponentTransform();
    const FTransform Base=Projector->GetComponentTransform();
    const V Apex=Base.InverseTransformPosition(ProjectionStart);
    V Side=Base.InverseTransformVectorNoScale(Eye->GetRightVector());
    float Pulse=FMath::Sin(Phase*PI);
    for(int I=-2;I<=2;++I)
    {
        V B=Base.InverseTransformPosition(Widget.TransformPosition(V(.1,I*144,580*Phase-290)));
        V W=Side*(I==0?.069:.046)*Pulse;
        const C BeamColor=Hex(0x326AE8);
        Beam.Quad(Apex-W,Apex+W,B+W*.55,B-W*.55,BeamColor*(Pulse*.74f),BeamColor*(Pulse*.12f));
        float F=FMath::Frac(Phase*2.f+I*.17f+1);
        V Tip=FMath::Lerp(Apex,B,F);
        Beam.Face(Tip-W*2,Tip+W*2,Tip+W*2+(B-Apex)*.044,Tip-W*2+(B-Apex)*.044,C::White*Pulse);
    }
    Beam.Draw(Projector);
}

void AJXWristUI::Dismiss()
{
    if(bDeckOpen)CloseImprints(false);
    if(bReadingRules)HideRules();
    bSettingsOpen=bGuide=bSuspended=bPauseShortcut=bInLobby=false;
    bShowingResults=bLoadingWorld=false;
    Menu->SetVisibility(false);
    Projector->SetVisibility(false);
    HideInstruments();
    ShowPage->SetVisibility(false);
    ShowPage->SetSlateWidget(nullptr);
    StagePrint.Reset();
    PreviousStyle=-1;
    Left->SetVisibility(false);
    Right->SetVisibility(false);

    Gesture=FWristGesture{};
    Cooldown=.35f;
}

void AJXWristUI::Home()
{
    Dismiss();
    Game->PlayUISound(EJXUISound::Back);
    if(Game->State!=AJXWallConcert::EState::Songs)Game->Menu();
}

void AJXWristUI::Select(int32 Action)
{
    if(Action<0||Phase<1||bGuide)return;
    if(Action>=8 && Action<=10)
    {
        if(PictureQuality!=Action-8)
        {
            PictureQuality=Action-8;
            if(GConfig)
            {
                GConfig->SetInt(TEXT("JieXi.Display"),TEXT("Quality"),PictureQuality,GGameUserSettingsIni);
                GConfig->Flush(false,GGameUserSettingsIni);
            }
            Game->PlayUISound(EJXUISound::Click);
            UE_LOG(LogTemp,Display,TEXT("JX_QUALITY selected=%d"),PictureQuality);
        }
        WristSelection=Action;
        Menu->RequestRedraw();
        return;
    }
    bPauseShortcut=false;
    if(bInLobby)
    {
        if(Action==4)
        {
            Game->PlayUISound(EJXUISound::Accept);
            Dismiss();
        }
        return;
    }
    switch(Action)
    {
    case 7:
        if(!CanTeach())return;
        Dismiss();
        Game->OpenHistory();
        Game->PlayUISound(EJXUISound::Accept);
        return;
    case 6:
        if(InPractice())return;
        bReturnToExploration=bShowingResults;
        Dismiss();
        if(Game->State==AJXWallConcert::EState::Songs)Game->OpenChartPicker(true);
        else Game->EditCurrentChart();
        Game->PlayUISound(EJXUISound::Accept);
        return;
    case 0: case 1:
        VolumeSteps=FMath::Clamp(VolumeSteps+(Action==1?1:-1),0,10);
        ApplyVolume(true);
        break;
    case 2:
        if(CanTeach()){Game->BeginPractice();return;}
        if(Game->State==AJXWallConcert::EState::Playing)
        {
            Game->InputKey(EKeys::P);
            bSuspended=true;
            WristSelection=4;
        }
        break;
    case 3:
        if(InPractice()){Game->EndPractice();return;}
        Home();
        break;
    case 4:
        // Explicitly continuing exploration clears the score even if the
        // player chose this action during the original reading interval.
        if(bShowingResults)bScoreDismissed=true;
        Game->PlayUISound(EJXUISound::Click);
        ToggleSettings();
        break;
    case 5:
        if(bShowingResults)
        {
            Dismiss();
            Game->InputKey(EKeys::Enter);
        }
        else
        {
            Game->PlayUISound(EJXUISound::Click);
            OpenImprints();
        }
        break;
    }
    Menu->RequestRedraw();
}

static void MockHand(TArray<V>& J,int Side)
{
    const double S=Side?-1:1;
    J.SetNumZeroed(26);
    J[0]=V(5,0,0);
    J[2]=V(1,1.6*S,-.2); J[3]=V(3.8,3.9*S,-.7); J[4]=V(6,5.4*S,-1.3); J[5]=V(8.3,6.1*S,-2);
    const double Length[]={7,7.9,7.2,5.6};
    for(int I=0;I<4;++I)
    {
        int K=6+5*I;
        double Y=S*(2.84-I*1.89), X=I==3?8.1:9.;
        J[K]=V(2,Y*.45,0);
        J[K+1]=V(X,Y,0);
        J[K+2]=V(X+Length[I]*.47,Y*1.14,-.35);
        J[K+3]=V(X+Length[I]*.77,Y*1.22,-1-I*.23);
        J[K+4]=V(X+Length[I],Y*1.27,-1.7-I*.39);
    }
}

void AJXWristUI::PreviewPinch(float Dt,bool Holding)
{
    if(!Holding&&PinchBlend<=0)return;
    PinchBlend=FMath::FInterpConstantTo(PinchBlend,Holding?1.f:0.f,Dt,Holding?4.8f:3.f);
    const float T=FMath::SmoothStep(0.f,1.f,PinchBlend);
    const V F=Eye->GetForwardVector(),A=Eye->GetRightVector(),U=Eye->GetUpVector();
    const auto Turn=FRotationMatrix::MakeFromXZ(F*.47-A*.8+U*.46,-F).ToQuat();
    const auto End=HandTarget+A*3.2-U*1.7-Turn.RotateVector(V(10.15,-4.1,-5.15));
    const auto& Start=Frames[1];
    PinchFrame=FTransform(FQuat::Slerp(Start.GetRotation(),Turn,T),FMath::Lerp(Start.GetLocation(),End,T));
    if(T>0)Right->ClearMeshSection(1);
    else DrawVitals(1);
}

bool AJXWristUI::DesktopArm(int32 Side, FTransform& Frame, double& Pinch) const
{
    if(bXR || !Capture() || !(Side?bRightValid:bLeftValid)) return false;
    Frame=Side&&bDeckOpen&&PinchBlend>0 ? PinchFrame : Frames[Side];
    Pinch=Side&&bDeckOpen ? FMath::SmoothStep(0.f,1.f,PinchBlend) : 0.;
    return true;
}

double AJXWristUI::DialDepth() const {return bRoom?FMath::Clamp(2.5-DialOffsetCm.X,4.8,11.):5.1;}
double AJXWristUI::DialAngle() const {return bRoom?(DialOffsetCm.Y+.45*(DialOffsetCm.Z-2.6))/2.35:.42;}
double AJXWristUI::VitalDepth() const {return bRoom?FMath::Clamp(-VitalOffsetCm.X,2.55,4.5):2.65;}
double AJXWristUI::VitalAngle() const {return bCombatOverlay?.51:UE_DOUBLE_PI+(bRoom?(VitalOffsetCm.Y-.45*(VitalOffsetCm.Z+2.55))/2.35:0.);}

void AJXWristUI::DrawVitals(int32 Side)
{
    if(!Side)return;
    Ink Art;
    const double Pitch=FMath::Min(.665*FMath::Clamp(double(VitalSpacingCm)/1.22,.6,1.2),8.8/MaxLives);
    const double Angle=VitalAngle();
    for(int I=0;I<MaxLives;++I)
    {
        const double D=VitalDepth()+Pitch*I;
        auto P=[&](int K,double R)
        {
            const V Direction=Rad(-K*UE_DOUBLE_PI*.5);
            return JXArmSurface::Point(D+Direction.X*Pitch*.46*R,Direction.Y*.346*R,Angle);
        };
        const double Inside=I<Lives?0.:.68;
        const C Tint=I<Lives?Hex(Lives<=2?0xFF633D:0x95C7FF):Hex(0x34517D);
        for(int K=0;K<4;++K)Art.Face(P(K,1.),P(K+1,1.),P(K+1,Inside),P(K,Inside),Tint);
    }
    if(!bInLobby)
    {
        const FString Total=FString::Printf(TEXT("%06d"),LiveScore);
        const double PitchScore=FMath::Min(.695,4.3/Total.Len());
        JXArmSurface::Digits(Art,Total,VitalDepth()+.07,Angle,PitchScore,Hex(0x81CAFF));
        if(LastAwardTime>0&&!Award.IsEmpty())
            JXArmSurface::Digits(Art,Award,VitalDepth()+4.59,Angle,FMath::Min(.49,3.9/Award.Len()),Hex(0xFF9048));
    }
    Art.Draw(Right,1);
}

void AJXWristUI::HideInstruments()
{
    MusicStrip->SetVisibility(false);
    SettingsEmblem->SetVisibility(false);
    Particles->SetVisibility(false);
    Projector->SetVisibility(false);
    PetalOpening=0;
    bDorsalVisible=false;
}

void AJXWristUI::UpdateWristInstruments(float Dt)
{
    const bool Visible=!bDeckOpen&&(!bXR||FApp::HasVRFocus());
    const bool ShowDial=Visible&&bLeftValid&&Facing[0];
    SettingsEmblem->SetVisibility(ShowDial);
    PetalOpening=FMath::FInterpConstantTo(PetalOpening,bSettingsOpen&&!bInLobby&&!bDeckOpen?1.f:0.f,
        Dt,bSettingsOpen?1.12f:2.8f);
    if(ShowDial)
    {
        FTransform Skin=Game->PlayerForearmFrames[0];
        Skin.SetTranslation(Dial);
        SettingsEmblem->SetWorldTransform(Skin);
        const int Step=FMath::RoundToInt(PetalOpening*84);
        if(Step!=LastPetalStep)
        {
            LastPetalStep=Step;
            Ink Petals;
            const double Angle=DialAngle(),D=DialDepth();
            auto Map=[&](V P)
            {
                return JXArmSurface::Point(D+P.X*1.56,P.Y*1.56,Angle)-JXArmSurface::Point(D,0.,Angle);
            };
            for(int I=0;I<6;++I)
            {
                const float Open=FMath::SmoothStep(0.f,.45f,PetalOpening-I*.11f);
                const V Out=Rad(PI*.5-I*PI/3.),Side(Out.Y,-Out.X,0);
                const V Shift=Out*(.41*Open);
                // Two flat facets form each corner of the hexagon. The inner
                // edge is a pair of tangent Bezier curves around the cutout.
                const V Tip=Shift+Out;
                const C Tint=FMath::Lerp(Hex(0xD9E9FF),Hex(0x417EFC),Open);
                auto Rim=[&](double T,double Sign)
                {
                    const double S=1.-T;
                    const double X=.185*3*S*S*T+.302*3*S*T*T+.344*T*T*T;
                    const double Y=.336*S*S*S+.336*3*S*S*T+.51*3*S*T*T+.801*T*T*T;
                    return Shift+Side*X*Sign+Out*Y;
                };
                for(int K=0;K<12;++K)
                {
                    const double A=K/12.,B=(K+1)/12.;
                    for(int J=0;J<4;++J)
                    {
                        auto Edge=[&](double T,int N){return Map(FMath::Lerp(Rim(T,-1),Rim(T,1),N*.25));};
                        Petals.Face(Edge(A,J),Edge(B,J),Edge(B,J+1),Edge(A,J+1),Tint);
                        if(K==11)Petals.Face(Edge(B,J),Map(Tip),Map(Tip),Edge(B,J+1),Tint);
                    }
                }
            }
            if(SettingsEmblem->GetNumSections()==0)Petals.Draw(SettingsEmblem);
            else SettingsEmblem->UpdateMeshSection(0,Petals.Vertices,{},{},Petals.Colors,{});
        }
    }

    using State=AJXWallConcert::EState;
    const double Length=Game->Track?Game->Track->Seconds():0.;
    const bool Active=Game->State==State::Playing||Game->State==State::Paused;
    if(bXR&&bRightValid)
    {
        const auto& Wrist=Frames[1];
        const V Sight=(Eye->GetComponentLocation()-Wrist.GetLocation()).GetSafeNormal();
        bDorsalVisible=(Sight|Wrist.GetUnitAxis(EAxis::Z))>(bDorsalVisible?.05:.15);
    }
    else bDorsalVisible=false;
    // XR uses opposite faces of the same forearm for music and health.
    const bool Show=Visible&&Active&&bRightValid&&Length>0.&&(bCombatOverlay||bDorsalVisible);
    MusicStrip->SetVisibility(Show);
    if(!Show)return;
    MusicStrip->SetWorldTransform(Game->PlayerForearmFrames[1]);
    const int Step=FMath::RoundToInt(600.*FMath::Clamp(Game->Playhead/Length,0.,1.));
    if(Step==LastMusicStep)return;
    LastMusicStep=Step;
    Ink Bar;
    const double At=5.7-11.4*Step/600.;
    auto Point=[&](double X,double Y)
    {
        return JXArmSurface::Point(VitalDepth()+.54*(5.7-X),-.72+Y*.7,bXR?0.:VitalAngle());
    };
    auto Line=[&](double A,double B,double Half,C Color)
    {
        for(int I=0;I<16;++I)
        {
            const double X=FMath::Lerp(A,B,I/16.),Y=FMath::Lerp(A,B,(I+1)/16.);
            Bar.Face(Point(X,-Half),Point(X,Half),Point(Y,Half),Point(Y,-Half),Color);
        }
    };
    Line(5.7,At,.105,Hex(0x81B5FF));
    Line(At,-5.7,.055,Hex(0x263E62));
    for(double End:{-5.93,5.93})Line(End-.037,End+.037,.165,C::White);
    Bar.Face(Point(At+.215,0),Point(At,.25),Point(At-.215,0),Point(At,-.25),Hex(0xFF6744));
    if(MusicStrip->GetNumSections()==0)Bar.Draw(MusicStrip);
    else MusicStrip->UpdateMeshSection(0,Bar.Vertices,{},{},Bar.Colors,{});
}

// Called exactly once by the owning concert. A consumed pointer/key must not
// reach the song selector or become a punch in the same frame.
bool AJXWristUI::Frame(APlayerController* PC,float Dt)
{
    using State=AJXWallConcert::EState;
    const auto Current=Game->State;
    LastPageState=int32(Current);
    auto Key=[PC](FKey K){return PC->WasInputKeyJustPressed(K);};
    const bool WasOpen=Capture();
    const bool CanUse=Current==State::CityDefeated||Current==State::Playing||Current==State::Paused||Current==State::Songs||
        Current==State::Results||Current==State::Practice;
    V Location;
    FRotator Rotation;
    PC->GetPlayerViewPoint(Location,Rotation);
    Eye->SetWorldLocationAndRotation(Location,Rotation);
    ViewFov=PC->PlayerCameraManager->GetFOVAngle();
    int W=0,H=0;
    PC->GetViewportSize(W,H);
    if(!bXR&&W>0&&H>0)
    {
        // PIE can maintain the vertical FOV when resized. Use the actual frustum.
        V Origin,Edge;
        if(PC->DeprojectScreenPositionToWorld(W,H*.5f,Origin,Edge))
        {
            const double HalfWidth=FMath::Abs(Edge|Eye->GetRightVector())/FMath::Max(.01,Edge|Eye->GetForwardVector());
            ViewFov=FMath::RadiansToDegrees(2.*FMath::Atan(HalfWidth));
            TanHalfHeight=HalfWidth*H/W;
        }
    }
    DesktopFit=bXR?1.f:float(FMath::Clamp(FMath::Min(TanHalfHeight/.46,
        FMath::Tan(FMath::DegreesToRadians(.5*ViewFov))/.84),.48,1.19));
    const FQuat ViewRotation=Rotation.Quaternion()*FRotator(10,0,0).Quaternion();
    const FTransform DesktopFrame(ViewRotation,Location-ViewRotation.RotateVector(V(0,0,162)));
    if(bXR!=Game->UsesGloveAim())
    {
        Dismiss();
        bRoom=bXR=Game->UsesGloveAim();
        PreviousStyle=LastPetalStep=LastMusicStep=-1;
    }

    if((bReadingRules&&Current!=State::Rules)||(bLoadingWorld&&Current!=State::Loading)||
       (bShowingResults&&Current!=State::Results)||(bFromGate&&Current!=State::CityRewards)||
       (Capture()&&!CanUse&&Current!=State::CityRewards)||(bSuspended&&Current!=State::Paused))
        Dismiss();

    if(Current==State::Custom)
    {
        HideInstruments();
        Left->SetVisibility(false);Right->SetVisibility(false);
        if(bGuide){bGuide=false;Menu->SetVisibility(false);}
        bPageCommand=false;
        UpdateImportPage(PC,Dt);
        return bPageCommand || Game->State!=Current || Press.Kind==EPress::Page;
    }
    if(ImportPage&&ImportPage->IsVisible())ImportPage->SetVisibility(false);

    MaxLives=FMath::Clamp(Game->GetPlayerMaxHP(),1,30);
    Lives=FMath::Clamp(Game->PlayerHP,0,MaxLives);
    if(Current==State::Songs || Current==State::CityRewards || Current==State::Practice)Lives=MaxLives;
    if(Game->Score!=LiveScore)
    {
        LastAwardTime=Game->Score>LiveScore&&Current==State::Playing?1.05f:0.f;
        Award=FString::Printf(TEXT("+%d"),Game->Score-LiveScore);
        LiveScore=Game->Score;
        PreviousStyle=-1;
    }

    if(Current==State::Loading)
    {
        HideInstruments();
        if(!bLoadingWorld)bLoadingWorld=ShowTextPage(true);
        if(bLoadingWorld)TickShowPage(Dt);
        return false;
    }
    if(Current==State::Results)
    {
        if(!bShowingResults)
            PresentResults(Game->Blocks,Game->Misses,Game->CityDualHandInterruptCues.Num());
        if(!bShowingResults)return false;
        if(bReturnToExploration)
        {
            bReturnToExploration=false;
            bScoreDismissed=true;
        }
        if(Key(EKeys::P))
        {
            if(bSettingsOpen)ToggleSettings();
            ScanTime=0;
            bScoreDismissed=false;
            bPageAnchored=false;
        }
        if(!bSettingsOpen&&!bXR&&Game->bResultsPointer&&Key(EKeys::BackSpace))
        {
            Home();
            return true;
        }
        TickShowPage(Dt);
        // Offer a way home with only the right hand if the left wrist is lost.
        // Using the watch first, or choosing exploration, cancels this offer.
        if(bXR && !Game->bWon && !bScoreDismissed && ScanTime>=6.f && FApp::HasVRFocus())
        {
            bScoreDismissed=true;
            if(!bSettingsOpen) ToggleSettings();
        }
        // Continue through hand tracking even after the score has faded away.
    }
    if(Current==State::Rules&&!bReadingRules)OpenRules();
    if(Current==State::CityRewards&&!bDeckOpen)
    {
        bFromGate=true;
        bSettingsOpen=true;
        Phase=1;
        OpenImprints();
        if(!bDeckOpen){bSettingsOpen=bFromGate=false;return false;}
    }
    if(!CanUse&&!bReadingRules&&!bDeckOpen)
    {
        HideInstruments();
        Left->SetVisibility(false);Right->SetVisibility(false);
        if(bGuide){bGuide=false;Menu->SetVisibility(false);}
        return false;
    }

    if(bRoom&&!bSettingsOpen&&!bReadingRules)
    {
        // Slide along or around the skin without changing the tracking origin.
        V& Offset=PC->IsInputKeyDown(EKeys::LeftShift)?DialOffsetCm:VitalOffsetCm;
        FVector Step(Key(EKeys::Up)-Key(EKeys::Down),Key(EKeys::Right)-Key(EKeys::Left),
            Key(EKeys::PageUp)-Key(EKeys::PageDown));
        if(!Step.IsZero())
        {
            Offset+=Step*.25;
            Offset.X=FMath::Clamp(Offset.X,-9.,0.);
            Offset.Y=FMath::Clamp(Offset.Y,-4.,4.);
            Offset.Z=FMath::Clamp(Offset.Z,-6.,6.);
            PreviousStyle=LastPetalStep=LastMusicStep=-1;
            UE_LOG(LogTemp,Display,TEXT("WristMR offset cm L %s R %s"),*DialOffsetCm.ToString(),*VitalOffsetCm.ToString());
        }
    }

    if(!bXR && Contact(EPress::Dial)>=0)
    {
        ToggleSettings();
        if(Current==State::Paused)
        {
            bSuspended=bPauseShortcut=true;
            WristSelection=4;
        }
        return true;
    }
    if(CanUse&&Current==State::Paused&&!bSettingsOpen && !DialBusy())
    {
        ToggleSettings();
        if(bSettingsOpen){bSuspended=bPauseShortcut=true;WristSelection=4;}
    }
    if(Capture()&&(Key(EKeys::R)||Key(EKeys::Escape)))
    {
        if(!bXR && bDeckOpen)RequestPress(EPress::DeckBack,0,ReturnCard->GetComponentLocation());
        else if(!bXR && !bInLobby)RequestPanel(3);
        else if(bFromGate)CloseImprints(true);
        else if(Current==State::Songs){Dismiss();}
        else {Dismiss();Game->InputKey(EKeys::R);}
        return true;
    }
    if(CanPause()&&Key(EKeys::P)&&Capture())
    {
        if(bDeckOpen) CloseImprints(true);
        RequestPanel(Current==State::Paused?4:2);
        return true;
    }
    if(bPauseShortcut&&Key(EKeys::Enter)&&!bDeckOpen)
    {
        Dismiss();
        Game->InputKey(EKeys::Enter);
        return true;
    }
    if(!bXR && bDeckOpen && Key(EKeys::M))
    {
        RequestPress(EPress::DeckBack,0,ReturnCard->GetComponentLocation());
        return true;
    }
    if((CanUse||bDeckOpen)&&Key(EKeys::M))
    {
        if(bInLobby)Dismiss();
        else if(bSettingsOpen && !bDeckOpen)RequestPanel(4);
        else ToggleSettings();
        return true;
    }
    if(bSettingsOpen&&!bDeckOpen&&Key(EKeys::BackSpace))
    {
        if(bInLobby)Dismiss();
        else RequestPanel(4);
        return true;
    }

    const bool IdleSongs=Current==State::Songs&&!Capture();
    bCombatOverlay=!bXR&&((!Capture()&&(Current==State::Playing||Current==State::Practice))||Current==State::Results);
    // Keep the actual forearm emblem accessible from the desktop selector.
    Dt=FMath::Min(.05f,(float)FApp::GetDeltaTime());
    Cooldown=FMath::Max(0.f,Cooldown-Dt);
    const double Now=FPlatformTime::Seconds();
    V Tip=V::ZeroVector;
    DeckTurn=FMath::FInterpConstantTo(DeckTurn,bDeckOpen?1.:0.,double(Dt),3.6);
    TArray<V> Joints[2];
    for(int Side=0;Side<2;++Side)
    {
        bool& Valid=Side?bRightValid:bLeftValid;
        auto* Mesh=Side?Right.Get():Left.Get();
        auto& J=Joints[Side];
        FTransform& T=Frames[Side];
        if(bXR)
        {
            // UpdatePlayerPresentation has already sampled both hands this frame.
            // Reuse the same world-space joints for the watch and the fingertip.
            bool Ok=false;
            if(Game->GloveTracking && Game->GloveTracking->HasHand(Side))
            {
                J=Game->GloveTracking->LiveJoints[Side];
                Ok=J.Num()>=EHandKeypointCount;
            }
            else
            {
                FXRHandTrackingState S;
                UHeadMountedDisplayFunctionLibrary::GetHandTrackingState(this,EXRSpaceType::UnrealWorldSpace,
                    Side?EControllerHand::Right:EControllerHand::Left,S);
                J=MoveTemp(S.HandKeyLocations);
                Ok=S.bValid&&S.TrackingStatus==ETrackingStatus::Tracked&&J.Num()>=EHandKeypointCount;
            }
            if(Ok)
            {
                for(const V& Point:J) if(Point.ContainsNaN()) Ok=false;
                const V Wrist=J[(int)EHandKeypoint::Wrist];
                const V F=J[(int)EHandKeypoint::MiddleProximal]-Wrist;
                const V Across=(J[(int)EHandKeypoint::IndexProximal]-J[(int)EHandKeypoint::LittleProximal])*(Side?-1:1);
                Ok=Ok&&F.Size()>2&&F.Size()<20&&(F^Across).Size()>5;
                if(Ok)
                {
                    FTransform Raw(FRotationMatrix::MakeFromXY(F,Across).ToQuat(),Wrist);
                    // Keep the fingertip measurement raw while damping rotational jitter on the UI.
                    const float Blend=1.f-FMath::Exp(-55.f*Dt);
                    if(Valid&&V::Dist(T.GetLocation(),Wrist)<12) T.Blend(T,Raw,Blend);
                    else T=Raw;
                    for(auto& P:J) P=T.InverseTransformPosition(P);
                }
            }
            if(Valid!=Ok) UE_LOG(LogTemp,Display,TEXT("OpenXR %s: %s"),Side?TEXT("right"):TEXT("left"),Ok?TEXT("tracked"):TEXT("lost"));
            if(Valid!=Ok) PreviousStyle=-1;
            Valid=Ok;
        }
        else
        {
            Valid=true;
            const int Sign=Side?1:-1;
            const double Turn=FMath::SmoothStep(0.,1.,DeckTurn);
            const FRotator Rot(4.+3.*Turn,-Sign*(42.-2.*Turn),Side?134.:12.-146.*Turn);
            T=FTransform(Rot,V(45.-3.*Turn,Sign*(17.+2.*Turn),FMath::Lerp(bInLobby?138.:142.,137.,Turn)))*DesktopFrame;
            MockHand(J,Side);
        }
        if(!Valid)
        {
            Facing[Side]=false;
            Mesh->SetVisibility(bXR&&!Side&&Now-Gesture.LastDialTime<=.32);
            continue;
        }
        // Retain the facing test for touch interaction as well as visibility.
        const V TowardEye=(Eye->GetComponentLocation()-T.GetLocation()).GetSafeNormal();
        const double SideDot=(T.GetUnitAxis(EAxis::Z)|TowardEye)*(Side?-1:1);
        Facing[Side]=!bRoom||SideDot>(Facing[Side]?.05:.15);
        Mesh->SetVisibility(!bShowingResults&&Facing[Side]);
        Mesh->SetWorldTransform(Game->PlayerForearmFrames[Side]);
        if(Side) Tip=T.TransformPosition(J[(int)EHandKeypoint::IndexTip]);
        else Dial=Game->PlayerForearmFrames[0].TransformPosition(JXArmSurface::Point(DialDepth(),0.,DialAngle()));
    }

    if(bReadingRules)
    {
        Left->SetVisibility(false); Right->SetVisibility(false);
        HideInstruments();
        UpdateRules(Dt,Tip,bLeftValid?Frames[0].TransformPosition(Joints[0][int(EHandKeypoint::IndexTip)]):V::ZeroVector);
        return !(Key(EKeys::R)||Key(EKeys::Escape));
    }
    if(bSettingsOpen&&!bDeckOpen&&Phase<1) AnimateProjection(Dt);
    UpdateWristInstruments(Dt);
    if(bShowingResults)
    {
        // Only the wrist settings emblem remains during free exploration.
        Particles->SetVisibility(false);
    }
    else
    {
        if(!bXR && IdleSongs)
        {
            MusicStrip->SetVisibility(false);
            Particles->SetVisibility(false);
            Right->SetVisibility(false);
        }
        else
        {
            if(!bDeckOpen){LocateSocket();DrawSocket(Dt);}
            UpdateScore(Dt);
        }
    }
    if(bDeckOpen){
        if(PreviousStyle==-1){DrawVitals(1);PreviousStyle=-2;}
        if(bXR)Left->SetVisibility(false);
        TickImprints(Dt,Tip,bRightValid?Frames[1].TransformPosition(Joints[1][(int)EHandKeypoint::ThumbTip]):V::ZeroVector);
        return true;
    }
    if(bXR&&!bInLobby&&!bSettingsOpen&&!bShowingResults)
    {
        if(FApp::HasVRFocus())
        {
            if (Current==State::Practice) FocusTime+=Dt;
            if(bLeftValid&&bRightValid) SeenHands+=Dt;
        }
        const float GuideFade=FMath::SmoothStep(0.f,.85f,FocusTime)*
            (1.f-FMath::SmoothStep(1.25f,2.07f,SeenHands))*(1.f-FMath::SmoothStep(3.f,4.f,FocusTime));
        const bool Show=Current==State::Practice && GuideFade>0.f && FApp::HasVRFocus();
        if(Show)
        {
            bGuide=true;
            Phase=1.f;
            Menu->SetTintColorAndOpacity(C(1.f,1.f,1.f,GuideFade));
            Menu->SetWorldLocationAndRotation(Eye->GetComponentLocation()+Eye->GetForwardVector()*95+
                Eye->GetUpVector()*16,FRotationMatrix::MakeFromXZ(-Eye->GetForwardVector(),Eye->GetUpVector()).ToQuat());
            Menu->SetWorldScale3D(V(.054*JXXRInteraction::TextScale));
            Menu->SetVisibility(true);
            Menu->RequestRedraw();
        }
        else if(bGuide) { bGuide=false; Menu->SetVisibility(false); }
    }
    V RayOrigin,Ray;
    bool Mouse=!bXR&&PC->DeprojectMousePositionToWorld(RayOrigin,Ray);
    bool Click=Mouse&&Key(EKeys::LeftMouseButton);
    bool OverDial=false;
    Hover=-1;
    if(Mouse)
    {
        double T=(Dial-RayOrigin)|Ray;
        OverDial=T>0&&V::Dist(RayOrigin+Ray*T,Dial)<(bCombatOverlay?1.8:3.45);
    }
    const double Dist=V::Dist(Tip,Dial);
    bool Activate=!bSettingsOpen&&Click&&OverDial;
    if(bXR)
    {
        const auto Result=Gesture.Update(Now,bLeftValid,Facing[0],bRightValid,Dist,TouchRadiusCm,
            !bSettingsOpen&&!bInLobby&&Cooldown<=0&&FApp::HasVRFocus());
        if(Gesture.Near&&!bNear)
            UE_LOG(LogTemp,Display,TEXT("WristMR dial near %.1f cm"),Dist);
        bNear=Gesture.Near;
        Activate=Result;
        if(Activate)UE_LOG(LogTemp,Display,TEXT("WristMR gesture=index tap"));
    }
    else
    {
        bNear=OverDial;
        if(bCombatOverlay&&!Game->PracticePointer()&&(!bShowingResults||!Game->bResultsPointer||Key(EKeys::Tab)))Activate=false;
    }
    if(Activate)
    {
        ToggleSettings();
        return true;
    }
    else if(bSettingsOpen&&Phase>=1)
    {
        const bool FourRows=CanPause()||CanTeach();
        const FTransform Panel=Menu->GetComponentTransform();
        V Local=Panel.InverseTransformPosition(Tip);
        double Depth=Local.X*Panel.GetScale3D().X;
        if(Mouse)
        {
            V Normal=Panel.GetUnitAxis(EAxis::X);
            if((Ray|Normal)<-.01)
            {
                V Hit=RayOrigin+Ray*(((Panel.GetLocation()-RayOrigin)|Normal)/(Ray|Normal));
                Local=Panel.InverseTransformPosition(Hit);
                Hover=SWristPanel::Hit(FVector2D(400-Local.Y,320-Local.Z),bInLobby,FourRows,CanTeach());
                if(Click) RequestPanel(Hover);
            }
        }
        else if(bXR&&bRightValid&&FApp::HasVRFocus())
        {
            if(Depth>3.0) bPanelArmed=true;
            if(Depth<10&&Depth>-2.5)
            {
                Hover=SWristPanel::Hit(FVector2D(400-Local.Y,320-Local.Z),bInLobby,FourRows,CanTeach());
                if(bPanelArmed&&Depth<=1.15&&Cooldown<=0)
                {
                    Select(Hover);
                    bPanelArmed=false;
                    Cooldown=.22f;
                }
            }
            if(Depth<-2.5) bPanelArmed=false;
        }
        else bPanelArmed=false;
    }
    if(Current!=Game->State)return true;
    if(bSettingsOpen)
    {
        if(InPractice() && Hover==6)Hover=-1;
        if(Hover>=0&&(!Mouse||Click||CursorMoved(PC))) WristSelection=(bSuspended&&Hover==2)?4:Hover;
        if(!bInLobby)
        {
            const int Step=MenuStep(PC);
            if(Step){
                bPauseShortcut=false;
                const int Order[]={8,9,10,2,5,3,4,6,7};
                int Row=0;
                for(int i=0;i<UE_ARRAY_COUNT(Order);++i)if(WristSelection==Order[i])Row=i;
                Row+=Step;
                if(Row==3 && !CanPause() && !CanTeach())Row+=Step;
                WristSelection=Order[FMath::Clamp(Row,0,InPractice()?6:CanTeach()?8:7)];
            }
        }
        if(!Click&&Key(EKeys::Enter))RequestPanel(WristSelection);
        if(!bXR && Press.Kind==EPress::Panel)
        {
            Hover=Press.Action;
            const int32 Act=Contact(EPress::Panel);
            if(Act>=0){Select(Act);return true;}
        }
        if(Current!=Game->State)return true;
        for(int I=0;I<UE_ARRAY_COUNT(WristFocus);I++)
        {
            const float Target=I==WristSelection?1.f:0.f;
            WristFocus[I]=FMath::Lerp(WristFocus[I],Target,1-FMath::Exp(-16*Dt));
        }
        Menu->RequestRedraw();
    }
    if(LastHover!=Hover) {Menu->RequestRedraw(); LastHover=Hover;}
    if(DialBusy())return true;
    if(Current==State::Results)return WasOpen||Capture();
    const int Style=Lives+MaxLives*32+8192*bCombatOverlay+16384*bInLobby;
    if(bRightValid&&PreviousStyle!=Style) DrawVitals(1);
    PreviousStyle=bLeftValid&&bRightValid?Style:-1;
    return WasOpen||Capture();
}
