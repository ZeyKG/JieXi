#include "JXWristUI.h"
#include "ArmProjection.h"
#include "Misc/ConfigCacheIni.h"
#include "../JXXRInteraction.h"
#include "../JXWorldQuality.h"
#include "../JXGloveTracking.h"
#include "../JXHandTracking.h"
#include "ArmSurface.h"
#include "JXWallConcert.h"
#include "RulePoster.h"
#include "EyeTrackerFunctionLibrary.h"
#include "Components/SceneComponent.h"
#include "ProceduralMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "JXWallAudio.h"
#include "Misc/Paths.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/World.h"
#include "Engine/LevelStreamingDynamic.h"
#include "GameFramework/PlayerController.h"
#include "HeadMountedDisplayTypes.h"
#include "IXRTrackingSystem.h"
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
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Arm(TEXT("/Game/BetweenWorlds/UI/BetweenWorlds/M_BWKit_Arm.M_BWKit_Arm"));
    Left->SetMaterial(1,Glow.Object);
    for(auto* Symbol : {MusicStrip.Get(),SettingsEmblem.Get()})
    {
        Symbol->SetupAttachment(RootComponent);
        Symbol->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Symbol->SetCastShadow(false);
        Symbol->SetMaterial(0,Arm.Object);
        Symbol->SetVisibility(false);
    }
    Right->SetMaterial(1,Arm.Object);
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
    Menu->SetDrawSize(FVector2D(1920,1080));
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
#include "BWKitAtlas.h"
#include "Panel.h"
#include "UnrealClient.h"
using namespace WristArt;

static bool WristHasFocus()
{
    return !FApp::UseVRFocus() || FApp::HasVRFocus();
}

void AJXWristUI::BeginPlay()
{
    Super::BeginPlay();
    Game=CastChecked<AJXWallConcert>(GetOwner());
    const bool bSpacePro=JXWorldQuality::UseSpaceProSettings();
    int32 SavedQuality=INDEX_NONE;
    if(GConfig) GConfig->GetInt(TEXT("JieXi.Display"),JXWorldQuality::SettingsKey(bSpacePro),SavedQuality,GGameUserSettingsIni);
    PictureQuality=JXWorldQuality::ResolveQuality(bSpacePro,SavedQuality);
    UE_LOG(LogTemp,Display,TEXT("JX_QUALITY loaded=%d"),PictureQuality);
    bXR=bRoom=Game->UsesGloveAim();
    Left->SetVisibility(false);
    Right->SetVisibility(false);
    Projector->SetVisibility(false);
    InitDeck();
    InitImportPage();
    Menu->SetSlateWidget(SNew(SWristPanel,this));
    ReturnCard->SetSlateWidget(SNew(SWristAction,this));
    // Keep transparent line art readable over the room, even during combat.
    TInlineComponentArray<UPrimitiveComponent*> Artwork(this);
    for(auto* Primitive:Artwork)
    {
        // Only skin-mounted details belong above the mobile hand cutout.
        const bool OnArm=Primitive==Left.Get() || Primitive==Right.Get() || Primitive==MusicStrip.Get() ||
            Primitive==SettingsEmblem.Get() || Primitive==Particles.Get();
        Primitive->SetTranslucentSortPriority(OnArm ? 212 : Primitive==Menu.Get() ? 206 : 201);
        if(auto* Panel=Cast<UWidgetComponent>(Primitive))BWKit::InstallPass(Panel);
    }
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
    for(int32 I=0;I<ArcView::Count;++I)
    {
        auto* Plane=RulePlanes[I].Get();
        Plane->SetManuallyRedraw(true);
        Plane->SetTranslucentSortPriority(I==ArcView::Header?200:201);
        Plane->SetSlateWidget(SNew(SRulePoster,this,I));
        Plane->RequestRedraw();
    }
    bReadingRules=true;
    bRulesEnterArmed=false;
    HoloFrame=0;
    ReadSeconds=CandidateAge=0;
    bRulesAnchored=false;
    ResetPanelTouches();
    WithoutGaze=1;
    GazeSource=Candidate=Choice=MouseDownRow=-1;
    for(auto& Weight:FocusWeight)Weight=0;
}

void AJXWristUI::PositionRules(bool FloorSpace)
{
    const V Forward=Heading;
    const auto Axes=FRotationMatrix::MakeFromXZ(Forward,FloorSpace?V::UpVector:Eye->GetUpVector());
    const V Across=Axes.GetUnitAxis(EAxis::Y), Up=Axes.GetUnitAxis(EAxis::Z);
    const double EyeHeight=Anchor.Z-GetActorLocation().Z;
    const double Stand=(FloorSpace&&Arc->FollowHeight&&EyeHeight>65)?
        FMath::SmoothStep(120.,158.,EyeHeight):1.;
    const double Posture=FMath::Lerp(double(Arc->SeatedScale),1.,Stand);
    // Keep the guide artwork, rings, button highlights and hit rectangles on
    // the original 1920 x 1080 grid, including when viewed from either side.
    const double Radius=FloorSpace?JXPanelTouch::PanelDepthCm:Arc->DistanceCm;
    const V Origin=Anchor+Forward*Radius+Up*(Arc->HeightOffset-(FloorSpace?5.*Posture:0.));
    const double Unit=FloorSpace?
        JXPanelTouch::PanelWidthCm/1920.:
        Radius*1.92*FMath::Min(FMath::Tan(FMath::DegreesToRadians(ViewFov*.5))/1920.,TanHalfHeight/1080.);
    const FQuat Parallel=FRotationMatrix::MakeFromXZ(-Forward,Up).ToQuat();
    for(int I=0;I<ArcView::Count;++I)
    {
        const auto& Face=ArcView::Parts[I];
        auto* P=RulePlanes[I].Get();
        const V Center=Origin+(Across*(Face.X+Face.W*.5-960.)+Up*(540.-Face.Y-Face.H*.5))*Unit;
        P->SetWorldTransform(FTransform(Parallel,Center,V(Unit)));
        const float Delay=I<3?.075f*I:0.f;
        P->SetTintColorAndOpacity(C(1,1,1,FMath::SmoothStep(0.f,.86f,ReadSeconds-Delay)));
        P->SetVisibility(true);
    }
}

void AJXWristUI::HideRules()
{
    bReadingRules=false;
    ResetPanelTouches();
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

void AJXWristUI::AnimateRules(int32 ButtonContact)
{
    const auto* Attack=Game?&Game->AttackGuide():nullptr;
    const bool Pending=Game && Game->WaitingToEnter();
    for(int I=0;I<ArcView::Count;++I)
    {
        auto* Plane=RulePlanes[I].Get();
        const auto Face=StaticCastSharedPtr<SRulePoster>(Plane->GetSlateWidget());
        const float Weight=I==ArcView::Controls?
            FMath::Max(FocusWeight[I],FocusWeight[ArcView::Header]):FocusWeight[I];
        if(Face && (Face->Update(Weight,ReadSeconds,I==ButtonContact,Attack,Pending && I==ArcView::Start) ||
            (I==ArcView::Header && bPanelCursorDirty)))Plane->RequestRedraw();
    }
    bPanelCursorDirty=false;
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
    // Resolve the smaller touch planes before the full-size poster behind them.
    for(int I:{ArcView::Start,ArcView::Back,ArcView::Practice,ArcView::Single,
               ArcView::Double,ArcView::Shield,ArcView::Controls,ArcView::Header})
    {
        const auto* P=RulePlanes[I].Get();
        const FTransform& Transform=P->GetComponentTransform();
        const V O=Transform.InverseTransformPosition(Origin);
        const V D=Transform.InverseTransformVectorNoScale(Direction);
        if(D.X>=-.01 || O.X<=0)continue;
        const V Local=O-D*(O.X/D.X);
        const double Pad=I==Choice?8.:0.;
        const FVector2D Half=I==ArcView::Header?FVector2D(430.,88.):P->GetDrawSize()*.5;
        const double HeaderOffset=I==ArcView::Header?303.:0.;
        if(FMath::Abs(Local.Y)<=Half.X+Pad&&FMath::Abs(Local.Z-HeaderOffset)<=Half.Y+Pad)return I;
    }
    return -1;
}

void AJXWristUI::ResetPanelTouches()
{
    for(auto& Finger:PanelFingers)Finger=FPanelFinger{};
    bPanelCursorDirty=true;
    PanelContact=Hover=INDEX_NONE;
}

void AJXWristUI::DrawPanelTouches(const BWKit::FPaint& Draw) const
{
    if(!bXR)return;
    for(const auto& Finger:PanelFingers)
    {
        if(Finger.Radius<=0.f)continue;
        const float X=Finger.Pixel.X,Y=Finger.Pixel.Y,R=Finger.Radius;
        const C Rim=Finger.bContact?BWKit::Color(0x70FFE4):
            Finger.Aim>=0?BWKit::Color(0xC2B0FF):BWKit::White(.88f);
        Draw.Box(X-R-2,Y-R-2,2*R+4,2*R+4,R+2,BWKit::Color(0x080A18,.42f),BWKit::Color(0x080A18,.92f),5.f);
        Draw.Box(X-R,Y-R,2*R,2*R,R,BWKit::Color(0x0A1020,.14f),Rim,3.5f);
        Draw.Box(X-4,Y-4,8,8,4,C::White);
    }
}

int32 AJXWristUI::TouchPanel(const FTransform& Pose,float Dt,TFunctionRef<int32(V)> Hit,
                            int32& Over,int32& ContactId,FVector2D Extent)
{
    // Both hands advance their own release latch even if the other one wins
    // this frame. Dispatch a single action after testing the entire panel.
    int32 Confirm=INDEX_NONE;
    double Nearest=TNumericLimits<double>::Max();
    for(int32 Side=0;Side<2;++Side)
    {
        auto& Finger=PanelFingers[Side];
        auto& Touch=Finger.Touch;
        // The projecting arm must never tap its own menu.
        const bool OnArm=QuickParent.IsSet() || (bArmPanel && bSettingsOpen && !bReadingRules && !bDeckOpen);
        if((OnArm && Side==0) || !(Side?bRightValid:bLeftValid))
        {
            bPanelCursorDirty|=Finger.Radius>0.f;
            Finger=FPanelFinger{};
            continue;
        }
        const auto Project=OnArm?JXPanelTouch::Project:JXPanelTouch::ProjectPanel;
        const auto Aim=Project(Eye->GetComponentLocation(),IndexTips[Side],
            Pose.GetLocation(),Pose.GetUnitAxis(EAxis::X));
        int32 Target=Aim.Valid?Hit(Aim.Point):INDEX_NONE;
        const bool Pinching=JXPanelTouch::Pinched(V::Dist(IndexTips[Side],ThumbTips[Side]),Touch.IsPinching());
        const V Point=Pose.InverseTransformPosition(Aim.Point);
        FVector2D Pixel=Extent*.5-FVector2D(Point.Y,Point.Z);
        if(Pinching && !Touch.IsPinching() && Aim.Valid && Aim.DepthCm>4. && Finger.Aim>=0 &&
            (Pixel-Finger.Pixel).SizeSquared()<FMath::Square(62.))
        {
            Target=Finger.Aim;
            Pixel=Finger.Pixel;
        }
        // A finger already touching the song page must withdraw before
        // activating the poster behind it. Each hand rearms independently.
        const bool RuleTarget=bReadingRules && !QuickParent.IsSet();
        if(RuleTarget && Aim.Valid && !Pinching && Aim.DepthCm>=4.5)Finger.bRulesReleased=true;
        const auto Input=Touch.Update(Target,Aim.DepthCm,Pinching,Aim.Valid,Dt);
        const bool Inside=Aim.Valid && Pixel.X>=0. && Pixel.X<Extent.X && Pixel.Y>=0. && Pixel.Y<Extent.Y;
        const float Radius=Inside?FMath::Clamp(10.f+float(Aim.DepthCm)*.6f,9.f,21.f):0.f;
        if(Finger.Aim!=Target || Finger.bContact!=Input.Contact || FMath::Abs(Radius-Finger.Radius)>.5f ||
            (Inside && (Pixel-Finger.Pixel).SizeSquared()>4.))
        {
            Finger.Aim=Target; Finger.Pixel=Pixel; Finger.Radius=Radius; Finger.bContact=Input.Contact;
            bPanelCursorDirty=true;
        }
        if(Target<0 || Confirm>=0 || (RuleTarget && !Finger.bRulesReleased))continue;
        const double Range=FMath::Abs(Aim.DepthCm);
        if(Input.Pressed || (Input.Hover && Range<Nearest))
        {
            Over=Target;
            Nearest=Range;
            ContactId=(Input.Contact||Input.Pressed)?Target:INDEX_NONE;
        }
        if(Input.Pressed)
        {
            Confirm=Target;
            const TCHAR* Page=QuickParent.IsSet()?TEXT("quick"):bDeckOpen?TEXT("deck"):bReadingRules?TEXT("rules"):
                (InPractice()&&!bSettingsOpen)?TEXT("practice"):bShowingResults?TEXT("results"):
                bSuspended?TEXT("pause"):TEXT("settings");
            UE_LOG(LogTemp,Display,TEXT("WristMR action=%d page=%s hand=%d pinch=%d"),Target,Page,Side,int32(Pinching));
        }
    }
    return Confirm;
}

void AJXWristUI::UpdateRules(float Dt)
{
    if(bXR&&!FApp::HasVRFocus())
    {
        bRulesAnchored=false;
        WithoutGaze=1; GazeSource=Choice=Candidate=-1; CandidateAge=0;
        ResetPanelTouches();
        for(auto& Plane:RulePlanes)Plane->SetVisibility(false);
        for(auto& Sign:RuleSigns)if(Sign)Sign->SetVisibility(false);
        ReadSeconds=0;
        bRulesEnterArmed=false;
        MouseDownRow=INDEX_NONE;
        return;
    }
    ReadSeconds+=Dt;
    if(!bXR||!bRulesAnchored)
    {
        const auto* Front=Game->RoundFront();
        Anchor=Front?Front->GetLocation():Eye->GetComponentLocation();
        Heading=Front?Front->GetUnitAxis(EAxis::X):bXR?JXPanelTouch::Facing(Eye->GetForwardVector()):Eye->GetForwardVector();
        bRulesAnchored=true;
        if(bXR)UE_LOG(LogTemp,Display,TEXT("JX_PANEL rules anchored eye=%s heading=%s"),*Anchor.ToString(),*Heading.ToString());
    }
    PositionRules(bXR);
    auto* PC=GetController();
    V Origin=Eye->GetComponentLocation(),Direction=Eye->GetForwardVector();
    bool Mouse=!bXR&&PC&&PC->DeprojectMousePositionToWorld(Origin,Direction);
    ++HoloFrame;
    const bool Finger=bXR&&bRightValid;
    const V Tip=IndexTips[1];
    int Over=-1,Confirm=-1,VisualContact=INDEX_NONE;
    const bool EyeActive=bXR&&ReadGaze(Dt,Origin,Direction);
    int Look=(bXR||Mouse)?FindLookTarget(Origin,Direction):-1;
    if(Finger&&!EyeActive){
        for(int I=0;I<3;I++){
            const auto* P=RulePlanes[I].Get();
            const double Depth=(Tip-P->GetComponentLocation())|P->GetForwardVector();
            if(Depth>14||Depth< -6)continue;
            const V Local=P->GetComponentTransform().InverseTransformPosition(Tip)/ArcView::Density;
            if(FMath::Abs(Local.Y)<ArcView::Parts[I].W*.5&&FMath::Abs(Local.Z)<ArcView::Parts[I].H*.5){Look=I;break;}
        }
    }
    // Resolve the authored button bounds in the same plane as the poster.
    constexpr int Targets[]={ArcView::Start,ArcView::Back,ArcView::Practice};
    auto HitRule=[&](V Point)
    {
        for(int I=0;I<UE_ARRAY_COUNT(Targets);I++)
        {
            const auto* P=RulePlanes[Targets[I]].Get();
            const auto Half=P->GetDrawSize()*.5;
            const auto& Pose=P->GetComponentTransform();
            const auto Local=Pose.InverseTransformPosition(Point);
            const double Pad=bXR?1.0/Pose.GetScale3D().Y:0.;
            if(FMath::Abs(Local.Y)<=Half.X+Pad && FMath::Abs(Local.Z)<=Half.Y+Pad)return I;
        }
        return int32(INDEX_NONE);
    };
    const FTransform& Poster=RulePlanes[ArcView::Header]->GetComponentTransform();
    const bool ButtonsVisible=ReadSeconds>.56f;
    if(bXR && ButtonsVisible)
        Confirm=TouchPanel(Poster,Dt,HitRule,Over,VisualContact);
    if(Mouse)
    {
        const V N=Poster.GetUnitAxis(EAxis::X);
        if((Direction|N)<-.01)
        {
            const double Along=((Poster.GetLocation()-Origin)|N)/(Direction|N);
            if(Along>0.)Over=HitRule(Origin+Direction*Along);
        }
    }
    if(PC)
    {
        if(ButtonsVisible && Mouse && PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))MouseDownRow=Over;
        if(PC->WasInputKeyJustReleased(EKeys::LeftMouseButton))
        {
            if(MouseDownRow==Over)Confirm=Over;
            MouseDownRow=-1;
        }
        // Android can report one confirmation edge across several frames.
        // Never replay the previous page's Enter on the new rules poster.
        const bool EnterPressed=PC->WasInputKeyJustPressed(EKeys::Enter);
        if(ButtonsVisible && bRulesEnterArmed && EnterPressed)Confirm=0;
        bRulesEnterArmed=!EnterPressed && !PC->IsInputKeyDown(EKeys::Enter);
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
    if(MouseDownRow==Over && Over>=0)VisualContact=Over;
    if(Press.Kind==EPress::Rules && !Press.Sent && Press.Time>=Press.Contact-.045)
        VisualContact=Press.Action;
    AnimateRules(VisualContact>=0&&VisualContact<UE_ARRAY_COUNT(Targets)?Targets[VisualContact]:INDEX_NONE);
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
    if(QuickParent.IsSet()){ToggleQuickSettings();return;}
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
    ArmPanelNormal=V::ZeroVector;
    bArmPanel=bSettingsOpen && !bInLobby;
    BeamStep=-1;
    UE_LOG(LogTemp,Display,TEXT("WristMR menu open=%d"),int32(bSettingsOpen));
    Menu->SetVisibility(bSettingsOpen);
    Projector->SetVisibility(false);
    Phase=0;
    bKitOptions=CanTeach()||bInLobby;
    bKitKeyboard=false;
    for(float& Value:WristFocus)Value=0;
    WristSelection=bInLobby||bShowingResults?4:(CanPause()||CanTeach())?2:5;
    if(bSettingsOpen)
    {
        if(bShowingResults)
        {
            ShowPage->SetVisibility(false);
            // The menu owns the pointer until Continue restores free look.
            Game->bResultsPointer=false;
        }
        Menu->SetTintColorAndOpacity(C::White);
        const V Origin=Eye->GetComponentLocation();
        const V Forward=Eye->GetForwardVector(), Up=Eye->GetUpVector(), Across=Eye->GetRightVector();
        ProjectionStart=(bLeftValid||(bXR&&FPlatformTime::Seconds()-Gesture.LastDialTime<=.32))
              ?Dial:Origin+Forward*35-Across*13-Up*15;
        AnchorMenu();
        AnimateProjection(0.f);
    }
    bReanchorPanel=false;
    ResetPanelTouches();
    Cooldown=.28f;
}

void AJXWristUI::AnchorMenu()
{
    if(bArmPanel)
    {
        ArmPanelNormal=V::ZeroVector;
        return;
    }
    const auto* Front=Game->RoundFront();
    const V Forward=Front?Front->GetUnitAxis(EAxis::X):bXR?JXPanelTouch::Facing(Eye->GetForwardVector()):Eye->GetForwardVector();
    const auto MenuBasis=FRotationMatrix::MakeFromXZ(-Forward,bXR?V::UpVector:Eye->GetUpVector());
    ProjectionEnd=(Front?Front->GetLocation():Eye->GetComponentLocation())+Forward*(bXR?JXPanelTouch::PanelDepthCm:46.);
    if(bXR)ProjectionEnd-=MenuBasis.GetUnitAxis(EAxis::Z)*5.;
    Menu->SetWorldRotation(MenuBasis.ToQuat());
    if(bXR)UE_LOG(LogTemp,Display,TEXT("JX_PANEL menu anchor=%s normal=%s width=%.1f depth=%.1f"),
        *ProjectionEnd.ToString(),*Menu->GetForwardVector().ToString(),JXPanelTouch::PanelWidthCm,JXPanelTouch::PanelDepthCm);
}

void AJXWristUI::AnimateProjection(float Dt)
{
    const bool Wide=!QuickParent.IsSet() && (bShowingResults||bSuspended||Game->State==AJXWallConcert::EState::Paused);
    if(bArmPanel)
    {
        if(!bLeftValid)
        {
            Menu->SetVisibility(false);
            Projector->SetVisibility(false);
            ResetPanelTouches();
            ArmPanelNormal=V::ZeroVector;
            return;
        }
        const bool NewPose=ArmPanelNormal.IsNearlyZero();
        // Freeze the offset basis on open. Looking around must not pull
        // the menu sideways when the supporting wrist is stationary.
        if(NewPose)ArmPanelForward=Eye->GetForwardVector();
        const double Width=bXR?60.:FMath::Clamp(86.*TanHalfHeight,36.,60.);
        const FTransform Panel=JXArmProjection::Solve(Dial,Eye->GetComponentTransform(),ArmPanelForward,ArmPanelNormal,ProjectionEnd,Dt,Width,bXR);
        ProjectionStart=Dial;
        ProjectionEnd=Panel.GetLocation();
        ArmPanelNormal=Panel.GetUnitAxis(EAxis::X);
        Menu->SetWorldTransform(Panel);
        Menu->SetVisibility(true);
        if(NewPose)
        {
            ResetPanelTouches();
            Cooldown=FMath::Max(.20f,Cooldown);
            UE_LOG(LogTemp,Display,TEXT("JX_PANEL arm dial=%s center=%s width=%.1f lift=%.1f facing=%.4f"),
                *Dial.ToString(),*ProjectionEnd.ToString(),Width,ProjectionEnd.Z-Dial.Z,
                ArmPanelNormal|(Eye->GetComponentLocation()-ProjectionEnd).GetSafeNormal());
        }
    }
    else
    {
        const float BaseScale=bXR?float(JXPanelTouch::PanelWidthCm/1920.):
            1.944f*46.f*FMath::Min(FMath::Tan(FMath::DegreesToRadians(.5*ViewFov))/1920.,TanHalfHeight/1080.);
        Menu->SetWorldLocation(ProjectionEnd+Menu->GetUpVector()*(Wide&&!bXR?46.*TanHalfHeight*.28:0.));
        Menu->SetWorldScale3D(V(BaseScale*(Wide&&!bXR?.785f:1.f)));
    }
    const bool Opening=Phase<1.f;
    Phase=FMath::Min(1.f,Phase+Dt/.58f);
    if(Opening||Dt==0)Menu->RequestRedraw();
    Projector->SetVisibility(bArmPanel && Phase>.08f);
    if(!bArmPanel || Phase<=.08f)return;

    // Project from the live emblem to the lower edge. Animate once, then
    // move the small beam mesh rigidly without rebuilding it every frame.
    const auto& Panel=Menu->GetComponentTransform();
    const V End=Panel.TransformPosition(V(.1,Wide?370.:280.,Wide?-502.:-387.));
    const V Length=End-ProjectionStart;
    const FQuat Rotation=FRotationMatrix::MakeFromXY(Length,Panel.GetUnitAxis(EAxis::Y)).ToQuat();
    Projector->SetWorldTransform(FTransform(Rotation,ProjectionStart,V(Length.Size(),1.,1.)));
    const int32 Step=FMath::Min(16,FMath::FloorToInt(Phase*16.f));
    if(Step==BeamStep && bBeamWide==Wide)return;
    BeamStep=Step;
    bBeamWide=Wide;
    const float Pulse=FMath::Sin(UE_PI*Step/16.f);
    Ink Beam;
    // A faint fan of light inside the two outer rays, in the same draw.
    const C Tint=Hex(0xA487F4);
    Beam.Quad(V(0.,-.08,0.),V(0.,.08,0.),V(1.,3.6,0.),V(1.,-3.6,0.),
        Tint*(.10f+.04f*Pulse),C::Transparent);
    for(int I=-1;I<=1;++I)
    {
        const V A(0.,.08*I,0.),B(1.,3.6*I,0.);
        const V W(0.,I==0?.065:.044,0.);
        Beam.Quad(A-W,A+W,B+W*.55,B-W*.55,Tint*(.52f+Pulse*.3f),Tint*.16f);
        if(Step<16)
        {
            const V Tip=FMath::Lerp(A,B,double(Step)/16.);
            Beam.Face(Tip-W*2,Tip+W*2,Tip+W*2+(B-A)*.04,Tip-W*2+(B-A)*.04,C::White*Pulse);
        }
    }
    Beam.Draw(Projector);
}

void AJXWristUI::Dismiss()
{
    if(QuickParent.IsSet())ToggleQuickSettings();
    ResetPanelTouches();
    bReanchorPanel=false;
    if(bDeckOpen)CloseImprints(false);
    bFromStagePage=false;
    if(bReadingRules)HideRules();
    bSettingsOpen=bGuide=bSuspended=bPauseShortcut=bInLobby=false;
    bArmPanel=false;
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
    if(QuickParent.IsSet())
    {
        if(!SWristPanel::Active(Action,*this))return;
        if(Action==4){Game->PlayUISound(EJXUISound::Back);ToggleQuickSettings();return;}
    }
    if(Action==13)Action=4;
    if(Action==12)
    {
        bKitOptions=!bKitOptions;
        Game->PlayUISound(EJXUISound::Click);
        Menu->RequestRedraw();
        return;
    }
    if(Action==11 && bShowingResults)
    {
        Game->PlayUISound(EJXUISound::Click);
        ToggleSettings();
        ScanTime=0;
        bScoreDismissed=bPageAnchored=false;
        return;
    }
    if(Action>=8 && Action<=10)
    {
        if(PictureQuality!=Action-8)
        {
            PictureQuality=Action-8;
            if(GConfig)
            {
                GConfig->SetInt(TEXT("JieXi.Display"),JXWorldQuality::SettingsKey(JXWorldQuality::UseSpaceProSettings()),
                    PictureQuality,GGameUserSettingsIni);
                GConfig->Flush(false,GGameUserSettingsIni);
            }
            Game->PlayUISound(EJXUISound::Click);
            UE_LOG(LogTemp,Display,TEXT("JX_QUALITY selected=%d"),PictureQuality);
        }
        if(!QuickParent.IsSet())WristSelection=Action;
        Menu->RequestRedraw();
        return;
    }
    if(!QuickParent.IsSet())bPauseShortcut=false;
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
            bKitOptions=false;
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
    // Account for parallax between the desktop pad and its simulated wrist
    // across the rack. Live XR always uses the measured fingertip pair.
    const V Ray=HandTarget-Eye->GetComponentLocation();
    const double Lateral=FMath::Clamp((Ray|A)/FMath::Max(10.,Ray|F),-.85,.85);
    const auto End=HandTarget+A*(1.4-4.3*Lateral)-U*1.7-Turn.RotateVector(V(10.15,-4.1,-5.15));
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
    // Expand the ink on the tracked forearm profile, not the arm mesh or
    // its touch coordinates. The mapped section ends 14 cm from the wrist.
    const double InkScale=bXR?1.15:1.;
    const double Pitch=FMath::Min(.665*InkScale*FMath::Clamp(double(VitalSpacingCm)/1.22,.6,1.2),8.8/MaxLives);
    const double Angle=VitalAngle();
    for(int I=0;I<MaxLives;++I)
    {
        const double D=VitalDepth()+Pitch*I;
        auto P=[&](int K,double R)
        {
            const V Direction=Rad(-K*UE_DOUBLE_PI*.5);
            return JXArmSurface::Point(D+Direction.X*Pitch*.46*R,Direction.Y*.346*InkScale*R,Angle);
        };
        const double Inside=I<Lives?0.:.68;
        const C Tint=I<Lives?Hex(Lives<=2?0xFF633D:0xF6F8FC):Hex(0x50465D);
        for(int K=0;K<4;++K)Art.Face(P(K,1.),P(K+1,1.),P(K+1,Inside),P(K,Inside),Tint);
    }
    if(!bInLobby)
    {
        const FString Total=FString::Printf(TEXT("%06d"),LiveScore);
        const double PitchScore=InkScale*FMath::Min(.695,4.3/Total.Len());
        JXArmSurface::Digits(Art,Total,VitalDepth()+.07,Angle,PitchScore,Hex(0xC8B9DC));
        if(LastAwardTime>0&&!Award.IsEmpty())
            JXArmSurface::Digits(Art,Award,VitalDepth()+4.59*InkScale,Angle,InkScale*FMath::Min(.49,3.9/Award.Len()),Hex(0xE7CA85));
    }
    Art.Draw(Right,1);
}

void AJXWristUI::HideInstruments(bool bKeepDial)
{
    MusicStrip->SetVisibility(false);
    if(!bKeepDial)
    {
        SettingsEmblem->SetVisibility(false);
        PetalOpening=0;
    }
    Particles->SetVisibility(false);
    Projector->SetVisibility(false);
    bDorsalVisible=false;
}

void AJXWristUI::UpdateDial(float Dt)
{
    const bool ShowDial=bLeftValid && (bXR?WristHasFocus():!bDeckOpen&&Facing[0]);
#if PLATFORM_WINDOWS
    // The red city film curve is the only distinct desktop response.
    // Updating primitive data leaves the original hit surfaces untouched.
    const bool bCity=Game->Song==0&&!CanTeach();
    if (bCity!=bCityResponse)
    {
        bCityResponse=bCity;
        for(auto* Part:{SettingsEmblem.Get(),Right.Get(),MusicStrip.Get(),Particles.Get()})
            Part->SetCustomPrimitiveDataFloat(0,bCity?1.f:0.f);
    }
#endif
    SettingsEmblem->SetVisibility(ShowDial);
    const bool OpenPanel=QuickParent.IsSet() || (bSettingsOpen&&!bInLobby&&!bDeckOpen);
    PetalOpening=FMath::FInterpConstantTo(PetalOpening,OpenPanel?1.f:0.f,Dt,OpenPanel?1.12f:2.8f);
    if(ShowDial)
    {
        FTransform Skin=DialSkin;
        Skin.SetTranslation(Dial);
        SettingsEmblem->SetWorldTransform(Skin);
        const int Step=FMath::RoundToInt(PetalOpening*84);
        if(Step!=LastPetalStep)
        {
            LastPetalStep=Step;
            Ink Petals;
            const double Angle=DialAngle(),D=DialDepth(),Size=bXR?1.83:1.56;
            auto Map=[&](V P)
            {
                return JXArmSurface::Point(D+P.X*Size,P.Y*Size,Angle)-JXArmSurface::Point(D,0.,Angle);
            };
            for(int I=0;I<6;++I)
            {
                const float Open=FMath::SmoothStep(0.f,.45f,PetalOpening-I*.11f);
                const V Out=Rad(PI*.5-I*PI/3.),Side(Out.Y,-Out.X,0);
                const V Shift=Out*(.41*Open);
                // Two flat facets form each corner of the hexagon. The inner
                // edge is a pair of tangent Bezier curves around the cutout.
                const V Tip=Shift+Out;
                // UI.js six(): the source interpolates in display space.
                auto Channel=[&](float End){return uint8(FMath::RoundToInt(FMath::Lerp(255.f,End,Open)));};
                const C Tint=C::FromSRGBColor(FColor(Channel(179),Channel(151),Channel(214)));
                auto Rim=[&](double T,double Sign)
                {
                    const double S=1.-T;
                    const double X=.185*3*S*S*T+.302*3*S*T*T+.344*T*T*T;
                    const double Y=.336*S*S*S+.336*3*S*S*T+.51*3*S*T*T+.801*T*T*T;
                    return Shift+Side*X*Sign+Out*Y;
                };
                // Keep the six opaque petals sharply cut at the actual contour.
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

}

void AJXWristUI::UpdateWristInstruments(float Dt)
{
    if(!bXR)UpdateDial(Dt);
    const bool Visible=!bDeckOpen&&(!bXR||FApp::HasVRFocus());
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
        const double InkScale=bXR?1.15:1.;
        return JXArmSurface::Point(VitalDepth()+.54*InkScale*(5.7-X),-.72+Y*.7*InkScale,bXR?0.:VitalAngle());
    };
    auto Line=[&](double A,double B,double Half,C Color)
    {
        for(int I=0;I<16;++I)
        {
            const double X=FMath::Lerp(A,B,I/16.),Y=FMath::Lerp(A,B,(I+1)/16.);
            Bar.Face(Point(X,-Half),Point(X,Half),Point(Y,Half),Point(Y,-Half),Color);
        }
    };
    Line(5.7,At,.105,Hex(0xBCAADB));
    Line(At,-5.7,.055,Hex(0x3F394E));
    for(double End:{-5.93,5.93})Line(End-.037,End+.037,.165,C::White);
    Bar.Face(Point(At+.215,0),Point(At,.25),Point(At-.215,0),Point(At,-.25),Hex(0xF6F8FC));
    if(MusicStrip->GetNumSections()==0)Bar.Draw(MusicStrip);
    else MusicStrip->UpdateMeshSection(0,Bar.Vertices,{},{},Bar.Colors,{});
}

void AJXWristUI::TrackWrists(APlayerController* PC,const FTransform& DesktopFrame,float Dt,bool bShowVitals)
{
    Cooldown=FMath::Max(0.f,Cooldown-Dt);
    DeckTurn=FMath::FInterpConstantTo(DeckTurn,bDeckOpen?1.:0.,double(Dt),3.6);
    const bool UseFreshJoints=!Game->IsOpeningPlaying() && !Game->IsTitleShowing();
    for(int Side=0;Side<2;++Side)
    {
        bool& Valid=Side?bRightValid:bLeftValid;
        auto* Mesh=Side?Right.Get():Left.Get();
        TArray<V> Mock;
        FTransform& T=Frames[Side];
        if(bXR)
        {
            // When an opening layer owns the screen the game does not
            // animate arms. Sample OpenXR directly instead of reusing stale IK.
            const bool Cached=UseFreshJoints && Game->GloveTracking && Game->GloveTracking->HasHand(Side);
            JXHandTracking::FSample RawSample;
            const bool Sampled=Cached || (GEngine && GEngine->XRSystem &&
                JXHandTracking::Sample(PC,Side?EControllerHand::Right:EControllerHand::Left,
                    GEngine->XRSystem->GetTrackingToWorldTransform(),RawSample));
            const auto& J=Cached?Game->GloveTracking->LiveJoints[Side]:RawSample.JointLocations;
            bool Ok=Sampled && J.Num()>=EHandKeypointCount;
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
                    IndexTips[Side]=J[(int)EHandKeypoint::IndexTip];
                    ThumbTips[Side]=J[(int)EHandKeypoint::ThumbTip];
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
            // Desktop idle pose only. Tracked poses, reach targets and the
            // depth/distance tests of both hands are left in physical space.
            const bool Watch=bSettingsOpen && bArmPanel && !bDeckOpen;
            const V HomeSide=Watch?(Side?V(36.,30.,122.):V(28.,-1.,144.)):
                (Side?V(40.,27.,119.):V(44.-1.5*Turn,-14.,140.));
            const V Ordinary(45.-3.*Turn,Sign*(17.+2.*Turn),FMath::Lerp(bInLobby?138.:142.,137.,Turn));
            T=FTransform(Rot,Capture()&&!bInLobby?HomeSide:Ordinary)*DesktopFrame;
            MockHand(Mock,Side);
            IndexTips[Side]=T.TransformPosition(Mock[(int)EHandKeypoint::IndexTip]);
            ThumbTips[Side]=T.TransformPosition(Mock[(int)EHandKeypoint::ThumbTip]);
        }
        if(!Valid)
        {
            IndexTips[Side]=ThumbTips[Side]=V::ZeroVector;
            Facing[Side]=false;
            Mesh->SetVisibility(false);
            continue;
        }
        // Visibility follows the wrist. Activation still requires its dorsal face.
        const V TowardEye=(Eye->GetComponentLocation()-T.GetLocation()).GetSafeNormal();
        const double SideDot=(T.GetUnitAxis(EAxis::Z)|TowardEye)*(Side?-1:1);
        Facing[Side]=!bRoom||SideDot>(Facing[Side]?.05:.15);
        Mesh->SetVisibility(bShowVitals&&!bShowingResults&&Facing[Side]);
        if(bShowVitals)Mesh->SetWorldTransform(Game->PlayerForearmFrames[Side]);
        if(!Side)
        {
            DialSkin=Game->PlayerForearmFrames[0];
            if(bXR && (!UseFreshJoints || !Game->GloveTracking || !Game->GloveTracking->HasHand(0) ||
                !DialSkin.GetLocation().Equals(Game->GloveTracking->Wrist[0],.05)))
            {
                DialSkin=JXWristDial::LeftForearm(T);
            }
            Dial=DialSkin.TransformPosition(JXArmSurface::Point(DialDepth(),0.,DialAngle()));
        }
    }
}

void AJXWristUI::ToggleQuickSettings()
{
    ResetPanelTouches();
    ResetImportTouches();
    if(ImportPage && ImportPage->IsVisible())ImportPage->RequestRedraw();
    ResetDeckHands();
    Gesture.Locked=true;
    Cooldown=.28f;
    ArmPanelNormal=V::ZeroVector;
    BeamStep=-1;
    Projector->SetVisibility(false);
    if(QuickParent.IsSet())
    {
        const FQuickParent Parent=QuickParent.GetValue();
        QuickParent.Reset();
        bArmPanel=Parent.bArm;
        ProjectionEnd=Parent.End;
        Phase=Parent.Phase;
        Menu->SetWorldTransform(Parent.Pose);
        Menu->SetVisibility(Parent.bVisible);
        Menu->RequestRedraw();
    }
    else
    {
        FQuickParent& Parent=QuickParent.Emplace();
        Parent.Pose=Menu->GetComponentTransform();
        Parent.End=ProjectionEnd;
        Parent.Phase=Phase;
        Parent.bArm=bArmPanel;
        Parent.bVisible=Menu->IsVisible()&&!bGuide;
        Parent.State=int32(Game->State);
        bGuide=false;
        bArmPanel=true;
        Phase=0.f;
        Menu->SetTintColorAndOpacity(C::White);
        AnimateProjection(0.f);
    }
    UE_LOG(LogTemp,Display,TEXT("WristMR quick=%d state=%d deck=%d"),
        int32(QuickParent.IsSet()),int32(Game->State),int32(bDeckOpen));
}

bool AJXWristUI::TickTrackedDial(APlayerController* PC,float Dt,bool bUseGameMenu)
{
    const bool Focus=WristHasFocus();
    const double Dist=V::Dist(IndexTips[1],Dial);
    const bool Tap=Gesture.Update(FPlatformTime::Seconds(),bLeftValid,Facing[0],bRightValid,Dist,TouchRadiusCm,
        Focus && Cooldown<=0 && (!bDeckOpen || (Held<0 && !bDissolving)));
    if(Gesture.Near&&!bNear)UE_LOG(LogTemp,Display,TEXT("WristMR dial near %.1f cm"),Dist);
    bNear=Gesture.Near;
    if(Tap)
    {
        UE_LOG(LogTemp,Display,TEXT("WristMR gesture=index tap"));
        if(!QuickParent.IsSet() && bUseGameMenu)ToggleSettings();
        else ToggleQuickSettings();
        return true;
    }
    if(!QuickParent.IsSet())return false;
    if(!Focus)
    {
        Menu->SetVisibility(false);
        Projector->SetVisibility(false);
        ArmPanelNormal=V::ZeroVector;
        ResetPanelTouches();
        return true;
    }
    if(PC->WasInputKeyJustPressed(EKeys::Escape)||PC->WasInputKeyJustPressed(EKeys::BackSpace)||
       PC->WasInputKeyJustPressed(EKeys::M)||PC->WasInputKeyJustPressed(EKeys::R))
    {
        ToggleQuickSettings();
        return true;
    }
    AnimateProjection(Dt);
    if(Menu->IsVisible() && Phase>=1.f && Cooldown<=0)
    {
        const FTransform& Panel=Menu->GetComponentTransform();
        auto Hit=[&](V Point)
        {
            const V Local=Panel.InverseTransformPosition(Point);
            return SWristPanel::Hit(FVector2D(960-Local.Y,540-Local.Z),*this);
        };
        Hover=PanelContact=INDEX_NONE;
        const int32 Action=TouchPanel(Panel,Dt,Hit,Hover,PanelContact);
        if(bPanelCursorDirty){Menu->RequestRedraw();bPanelCursorDirty=false;}
        if(Action>=0){Cooldown=.22f;Select(Action);}
    }
    return true;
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
        Current==State::Results||Current==State::Practice||(Current==State::Custom&&bDeckOpen&&bFromStagePage);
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

    // Keep the same board through the gate's existing silent count-in.
    const bool ShowLoad=Current==State::Loading || Current==State::Preroll;
    if(QuickParent.IsSet() && QuickParent->State!=int32(Current))
        ToggleQuickSettings();
    if((bFromStagePage&&Current!=State::Custom)||(bReadingRules&&Current!=State::Rules)||(bLoadingWorld&&!ShowLoad)||
       (bShowingResults&&Current!=State::Results)||(bFromGate&&Current!=State::CityRewards)||
       ((bSettingsOpen||bDeckOpen||bInLobby)&&!CanUse&&Current!=State::CityRewards)||(bSuspended&&Current!=State::Paused))
        Dismiss();

    const float HandDt=FMath::Min(.05f,(float)FApp::GetDeltaTime());
    if(bXR)
    {
        const bool Intro=Game->IsOpeningPlaying() || Game->IsTitleShowing();
        const bool GameMenu=!Intro && CanUse && !bDeckOpen && Current!=State::Paused;
        TrackWrists(PC,DesktopFrame,HandDt,!Intro && (CanUse || bDeckOpen));
        UpdateDial(HandDt);
        if(TickTrackedDial(PC,HandDt,GameMenu))return true;
        if(Intro){HideInstruments(true);return false;}
    }

    if(Current==State::Custom&&!bFromStagePage)
    {
        HideInstruments(bXR);
        Left->SetVisibility(false);Right->SetVisibility(false);
        if(bGuide){bGuide=false;Menu->SetVisibility(false);}
        bPageCommand=false;
        UpdateImportPage(PC,Dt);
        return bPageCommand || Game->State!=Current || Press.Kind==EPress::Page;
    }
    if(ImportPage&&ImportPage->IsVisible())ImportPage->SetVisibility(false,true);

    MaxLives=FMath::Clamp(Game->GetPlayerMaxHP(),1,30);
    Lives=FMath::Clamp(Game->PlayerHP,0,MaxLives);
    if(Current==State::Songs || Current==State::CityRewards || Current==State::Practice)Lives=MaxLives;
    KitLevel=BWKit::LevelId(Game->Song);
    KitTrack=BWKit::TrackId(Game->Song,Game->PulsePreset);
    KitDuration=Game->Track?Game->Track->Seconds():0.f;
    KitTime=CanPause()||Current==State::Results?FMath::Clamp(float(Game->Playhead),0.f,KitDuration):0.f;
    bKitHard=Game->bPulseHard;
    if(KitTrack==5 && (KitFile!=Game->LocalPath || (Game->Track&&KitEnvelope.IsEmpty())))
    {
        KitFile=Game->LocalPath;
        KitName=FPaths::GetBaseFilename(KitFile);
        KitEnvelope.Reset();
        if(Game->Track)BWKit::Envelope(Game->Track->PCM,KitEnvelope);
    }
    else if(KitTrack!=5 && !KitFile.IsEmpty()){KitFile.Reset();KitEnvelope.Reset();}
    if(Game->Score!=LiveScore)
    {
        LastAwardTime=Game->Score>LiveScore&&Current==State::Playing?1.05f:0.f;
        Award=FString::Printf(TEXT("+%d"),Game->Score-LiveScore);
        LiveScore=Game->Score;
        PreviousStyle=-1;
    }

    if(ShowLoad)
    {
        HideInstruments(bXR);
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
        if(!bXR || !bSettingsOpen)TickShowPage(Dt);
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
        HideInstruments(bXR);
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
        else if(bFromGate||bFromStagePage)CloseImprints(true);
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
    Dt=HandDt;
    if(!bXR)TrackWrists(PC,DesktopFrame,Dt,true);

    if(bReadingRules)
    {
        Left->SetVisibility(false); Right->SetVisibility(false);
        HideInstruments(bXR);
        UpdateRules(Dt);
        return !(Key(EKeys::R)||Key(EKeys::Escape));
    }
    // Paused controls stay reachable with either hand after the wrist lowers.
    if(bXR && bSettingsOpen && !bDeckOpen)
    {
        if(bArmPanel && bSuspended)
        {
            bArmPanel=false;
            bReanchorPanel=true;
            Projector->SetVisibility(false);
            Menu->RequestRedraw();
        }
        if(!WristHasFocus())
        {
            bReanchorPanel=true;
            ResetPanelTouches();
            Menu->SetVisibility(false);
            HideInstruments();
            return true;
        }
        if(bReanchorPanel)
        {
            // The player's seated position may have changed during standby.
            bReanchorPanel=false;
            AnchorMenu();
            AnimateProjection(0.f);
            Menu->SetVisibility(true);
            Cooldown=.25f;
        }
    }
    if(bSettingsOpen&&!bDeckOpen&&(bArmPanel||Phase<1))AnimateProjection(Dt);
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
        TickImprints(Dt);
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
            if(!bGuide)
            {
                const auto* Front=Game->RoundFront();
                const V Forward=Front?Front->GetUnitAxis(EAxis::X):JXPanelTouch::Facing(Eye->GetForwardVector());
                Menu->SetWorldLocationAndRotation((Front?Front->GetLocation():Eye->GetComponentLocation())+Forward*128+V::UpVector*22,
                    FRotationMatrix::MakeFromXZ(-Forward,V::UpVector).ToQuat());
                Menu->SetWorldScale3D(V(128.*JXPanelTouch::PanelWidthCm/(1920.*JXPanelTouch::PanelDepthCm)));
            }
            bGuide=true;
            Phase=1.f;
            Menu->SetTintColorAndOpacity(C(1.f,1.f,1.f,GuideFade));
            Menu->SetVisibility(true);
            Menu->RequestRedraw();
        }
        else if(bGuide) { bGuide=false; Menu->SetVisibility(false); }
    }
    V RayOrigin,Ray;
    bool Mouse=!bXR&&PC->DeprojectMousePositionToWorld(RayOrigin,Ray);
    bool Click=Mouse&&Key(EKeys::LeftMouseButton);
    bool OverDial=false;
    PanelContact=INDEX_NONE;
    Hover=-1;
    if(Mouse)
    {
        double T=(Dial-RayOrigin)|Ray;
        OverDial=T>0&&V::Dist(RayOrigin+Ray*T,Dial)<(bCombatOverlay?1.8:3.45);
    }
    bool Activate=!bSettingsOpen&&Click&&OverDial;
    if(!bXR)
    {
        bNear=OverDial;
        if(bCombatOverlay&&!Game->PracticePointer()&&(!bShowingResults||!Game->bResultsPointer||Key(EKeys::Tab)))Activate=false;
    }
    if(Activate)
    {
        ToggleSettings();
        return true;
    }
    else if(bSettingsOpen&&Menu->IsVisible()&&Phase>=1)
    {
        const FTransform Panel=Menu->GetComponentTransform();
        auto HitPanel=[&](V Point)
        {
            const V Local=Panel.InverseTransformPosition(Point);
            return SWristPanel::Hit(FVector2D(960-Local.Y,540-Local.Z),*this);
        };
        if(Mouse)
        {
            V Normal=Panel.GetUnitAxis(EAxis::X);
            if((Ray|Normal)<-.01)
            {
                V Hit=RayOrigin+Ray*(((Panel.GetLocation()-RayOrigin)|Normal)/(Ray|Normal));
                Hover=HitPanel(Hit);
                if(Click) RequestPanel(Hover);
            }
        }
        else if(bXR && Cooldown<=0)
        {
            const int32 Action=TouchPanel(Panel,Dt,HitPanel,Hover,PanelContact);
            if(Action>=0)
            {
                Cooldown=.22f;
                Select(Action);
                return true;
            }
        }
    }
    if(Current!=Game->State)return true;
    if(bSettingsOpen)
    {
        if(InPractice() && Hover==6)Hover=-1;
        if(Hover>=0&&(!Mouse||Click||CursorMoved(PC)))
        {
            bKitKeyboard=false;
            WristSelection=Hover;
        }
        if(!bInLobby)
        {
            const int Step=MenuStep(PC);
            if(Step){
                bPauseShortcut=false;
                bKitKeyboard=true;
                const int Order[]={8,9,10,2,5,3,4,6,7,11};
                int Row=INDEX_NONE;
                for(int I=0;I<UE_ARRAY_COUNT(Order);++I)if(WristSelection==Order[I])Row=I;
                for(Row+=Step;Row>=0 && Row<UE_ARRAY_COUNT(Order);Row+=Step)
                {
                    const int Id=Order[Row];
                    if((Id==2&&(bSuspended||(!CanPause()&&!CanTeach())))||
                       (Id==6&&InPractice())||(Id==7&&!CanTeach())||(Id==11&&!bShowingResults))continue;
                    if((Id>=6&&Id<=10))bKitOptions=true;
                    WristSelection=Id;
                    break;
                }
            }
        }
        if(!Click&&Key(EKeys::Enter))RequestPanel(WristSelection);
        if(!bXR && Press.Kind==EPress::Panel)
        {
            Hover=Press.Action;
            if(!Press.Sent&&Press.Time>=Press.Contact-.045)PanelContact=Hover;
            const int32 Act=Contact(EPress::Panel);
            if(Act>=0){Select(Act);return true;}
        }
        if(Current!=Game->State)return true;
        for(int I=0;I<UE_ARRAY_COUNT(WristFocus);I++)
        {
            const float Target=I==(bKitKeyboard?WristSelection:Hover)?1.f:0.f;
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
