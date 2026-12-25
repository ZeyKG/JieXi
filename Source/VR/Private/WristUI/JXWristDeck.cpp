#include "JXWristUI.h"
#include "../JXXRInteraction.h"
#include "JXWallConcert.h"
#include "Ink.h"
#include "ImprintFlow.h"
#include "KitPaint.h"
#include "KitMotion.h"
#include "JXCardBody.h"
#include "Components/SceneComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "../JXGameFont.h"
#include "Engine/Engine.h"
#include "Kismet/GameplayStatics.h"
#include "AudioDevice.h"
#include "GameFramework/PlayerController.h"
#include "UnrealClient.h"
#include "Widgets/SLeafWidget.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"
#include "Widgets/SViewport.h"
#include "Engine/GameViewportClient.h"

// Mouse down and mouse up can arrive between consecutive Pawn ticks.
// Only cache the down position inside our viewport. Slate retains the input.
class FDeckPress final : public IInputProcessor {
public:
    TWeakObjectPtr<AJXWristUI> Owner;
    TOptional<FVector2D> Pending;
    void Tick(float,FSlateApplication&,TSharedRef<ICursor>)override{}
    bool HandleMouseButtonDownEvent(FSlateApplication&,const FPointerEvent& E)override{
        if(E.GetEffectingButton()!=EKeys::LeftMouseButton||!Owner.IsValid()||!Owner->bDeckOpen)return false;
        auto* Viewport=Owner->GetWorld()->GetGameViewport();
        if(!Viewport)return false;
        auto Widget=Viewport->GetGameViewportWidget();
        if(!Widget)return false;
        const auto& Geo=Widget->GetCachedGeometry();
        const FVector2D Size=Geo.GetLocalSize(),At=Geo.AbsoluteToLocal(E.GetScreenSpacePosition());
        if(At.X>=0&&At.Y>=0&&At.X<Size.X&&At.Y<Size.Y){
            FVector2D Pixels;Viewport->GetViewportSize(Pixels);
            Pending=At*Pixels/Size;
        }
        return false;
    }
};
void AJXWristUI::EndPlay(const EEndPlayReason::Type Reason){
    if(DeckPress&&FSlateApplication::IsInitialized())FSlateApplication::Get().UnregisterInputPreProcessor(DeckPress);
    DeckPress.Reset();
    if(VolumeSteps!=10)
        if(auto Device=GetWorld()->GetAudioDevice()) Device->SetTransientPrimaryVolume(1.f);
    Super::EndPlay(Reason);
}

namespace {
using V=FVector;
using C=FLinearColor;
const TCHAR* const Ids[]={TEXT("Default_"),TEXT("Thunder_"),TEXT("Fire_"),TEXT("Water_")};
// The widget texture and its grab plane share one centered 384 x 432 space.
class SJXImprintCard final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SJXImprintCard){} SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* UI,int32 Index)
    {
        Owner=UI;
        Id=Index;
    }
    FVector2D ComputeDesiredSize(float) const override{return FVector2D(384,432);}
    void Update(bool Available,const int* Current,const int* Goals)
    {
        Unlocked=Available;
        switch(Id)
        {
        case 1: Requirement=FString::Printf(TEXT("累计闪避 %d 次"),Goals[0]); break;
        case 2: Requirement=FString::Printf(TEXT("单局达成 %d 次 PERFECT"),Goals[1]); break;
        case 3: Requirement=FString::Printf(TEXT("天体回廊、倒悬之城各得 %d 分"),Goals[2]); break;
        default: Requirement=TEXT("初始解锁"); return;
        }
        auto Progress=[&](int Task)
        {
            return Goals[Task]>0?FMath::Clamp(float(Current[Task])/Goals[Task],0.f,1.f):0.f;
        };
        // Reaching the TIDE target requires both real fixed-song records.
        Fraction=Id==3?FMath::Min(Progress(2),Progress(3)):Progress(Id-1);
        Detail=Id==3?FString::Printf(TEXT("%d + %d"),Current[2],Current[3]):
            FString::Printf(TEXT("%d / %d"),Current[Id-1],Goals[Id-1]);
    }
    JXCard::FBody Body;
    bool Focused=false,Gripped=false;
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
                  int32 L,const FWidgetStyle&,bool) const override
    {
        const auto* P=Owner.Get();
        if(!P)return L;
        const int State=!Unlocked?3:P->EquippedImprint==Id?2:Focused||Gripped?1:0;
        constexpr float CX=192.f,CY=216.f;
        constexpr float K=398.f/464.f;
        BWKit::FPaint Front(*P,Geo,Out,L,206.f-CX/K,232.f-CY/K,K);
        Front.Center(BWKit::V2::Card[Id*4+State],206,232,412,464);
        // Idle, held and returning cards use the same live front artwork.
        if(!Unlocked)
        {
            Front.BeginRun();
            Front.Line(31,385,349*Fraction,3,P->MarkColor(Id));
            Front.Eng(Detail,382,272,16,BWKit::White(),1,.5,227);
        }
        Front.Body(Requirement,30,424,22,BWKit::White(),0,350);
        return L;
    }
private:
    TWeakObjectPtr<AJXWristUI> Owner;
    FString Detail,Requirement;
    float Fraction=0;
    int32 Id=0;
    bool Unlocked=false;
};

JXCard::FBody& BodyOf(UWidgetComponent* Card)
{
    return StaticCastSharedPtr<SJXImprintCard>(Card->GetSlateWidget())->Body;
}

struct FSlot { double X,Y; };
// Keep the enlarged front corners below the title while hovering.
constexpr FSlot Slots[]={{315,474},{745,464},{1175,464},{1605,474}};

class SReadout final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SReadout){} SLATE_END_ARGS()
    TWeakObjectPtr<AJXWristUI> Owner;
    int32 Count=0,Cue=0,OldCue=-1,Equipped=-1;
    float Age=0,Change=0;
    bool CloseFocus=false,Leaving=false;
    void Construct(const FArguments&,AJXWristUI* P){Owner=P;}
    FVector2D ComputeDesiredSize(float)const override{return FVector2D(1920,1080);}
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
        int32 L,const FWidgetStyle&,bool)const override
    {
        const auto* P=Owner.Get();
        if(!P)return L;
        using namespace BWKit;
        FPaint D(*P,Geo,Out,L);
        D.Art(V2::DeckTop);
        D.Art(V2::DeckCount[FMath::Clamp(Count-1,0,3)]);
        if(CloseFocus)D.Hot({1714,46,104,104},1.f,50.f);
        const C Ink=CloseFocus?Lilac():White();
        D.Path({{1745,77},{1787,119}},Ink,4);
        D.Path({{1745,119},{1787,77}},Ink,4);
        D.Center(V2::DeckLabel[FMath::Clamp(P->EquippedImprint,0,3)],1690,960,200,75);
        // Keep all prompt states centred, including the sliced exit animation.
        constexpr float Zoom=1.38f;
        FPaint Hint(*P,Geo,Out,L,960.f-960.f/Zoom,922.f-922.f/Zoom,Zoom);
        const float Elapsed=Age-Change;
        if(OldCue>=0 && (!P->bXR || OldCue>=2) && Elapsed<.46f)V2::Glitch(Hint,V2::DeckCue[OldCue],Elapsed,true);
        const float In=Elapsed-(OldCue>=0?.37f:Change==0.f?.31f:0.f);
        if(!Leaving)
        {
            if(Cue>=0 && (!P->bXR || Cue>=2))
            {
                if(In>=0)V2::Glitch(Hint,V2::DeckCue[Cue],In,false);
            }
            else Hint.Body(P->Prompt,960,922,29,Cue==-2?ErrorInk():White(),.5,652);
        }
        P->DrawPanelTouches(D);
        return L;
    }
};
}
FLinearColor AJXWristUI::MarkColor(int Index)const{
    return JXImprintFlow::Color(Index);
}
void AJXWristUI::InitDeck(){
    InterfaceFont=JXGameFont::Load();
    ensure(InterfaceFont);
    UE_LOG(LogTemp,Display,TEXT("BW_UI ready font=%s kit sheets=%d (on demand)"),*GetNameSafe(InterfaceFont.Get()),
        int32(UE_ARRAY_COUNT(BWKit::Sheets)));
    LoadMarks();
    auto Plane=[&](FName Name,int Width,int Height){
        auto* P=NewObject<UWidgetComponent>(this,Name);
        P->SetupAttachment(GetRootComponent());P->SetDrawSize({double(Width),double(Height)});
        P->SetCastShadow(false);P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        P->SetBlendMode(EWidgetBlendMode::Transparent);P->SetBackgroundColor(C::Transparent);
        P->SetTickableWhenPaused(true);P->SetVisibility(false);P->RegisterComponent();
        return P;
    };
    DeckHeader=Plane(TEXT("DeckHeader"),1920,1080);
    DeckHeader->SetManuallyRedraw(true);
    DeckHeader->SetSlateWidget(SNew(SReadout,this));
    ReturnCard=Plane(TEXT("DeckBack"),254,98);
    Particles=NewObject<UProceduralMeshComponent>(this,TEXT("ImprintSocket"));
    Particles->SetupAttachment(GetRootComponent());Particles->SetCastShadow(false);
    Particles->SetCanEverAffectNavigation(false);
    Particles->SetMaterial(0,SettingsEmblem->GetMaterial(0));Particles->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Particles->RegisterComponent();Particles->SetVisibility(false);
    for(int i=0;i<4;i++)
    {
        auto* Tile=Plane(FName(*(FString(Ids[i])+TEXT("Card"))),384,432);
        Tile->SetSlateWidget(SNew(SJXImprintCard,this,i));
        Tile->SetManuallyRedraw(true);
        BodyOf(Tile).Assemble(this,Tile,SettingsEmblem->GetMaterial(0),i);
        Cards.Add(Tile);
    }
}
void AJXWristUI::LoadMarks(){
    const auto& Profile=Game->CityRewards;
    EquippedImprint=int32(Profile.Equipped);
    Progress[0]=Profile.Dodges;
    Progress[1]=Profile.BestPerfects;
    Progress[2]=Profile.CityScore;
    Progress[3]=Profile.AstralScore;
    Goals[0]=Game->GloveDodgeGoal;
    Goals[1]=Game->GlovePerfectGoal;
    Goals[2]=Goals[3]=Game->GloveScoreGoal();
}

bool AJXWristUI::CanEquip(int i)const
{
    return i>=0 && i<=3 && Game->IsCityCosmeticUnlocked(static_cast<AJXWallConcert::ECityCosmetic>(i));
}

void AJXWristUI::UpdateScore(float Dt){
    if(LastAwardTime>0&&!bSuspended){
        LastAwardTime-=Dt;
        if(LastAwardTime<=0)PreviousStyle=-1;
    }
}
void AJXWristUI::RefreshMarks()
{
    for(int i=0;i<4;++i)
    {
        const auto View=StaticCastSharedPtr<SJXImprintCard>(Cards[i]->GetSlateWidget());
        if(!View)continue;
        View->Update(CanEquip(i),Progress,Goals);
        Cards[i]->RequestRedraw();
    }
    auto Head=StaticCastSharedPtr<SReadout>(DeckHeader->GetSlateWidget());
    Head->Count=0;
    for(int I=0;I<4;++I)Head->Count+=int(CanEquip(I));
    DeckHeader->RequestRedraw();
}

void AJXWristUI::OpenImprints(){
    LoadMarks();
    bSaveFailed=false;
    if((!bFromStagePage&&(!bSettingsOpen||Phase<1))||bInLobby||bReadingRules||bDeckOpen)return;
    if(!bXR&&!DeckPress){
        DeckPress=MakeShared<FDeckPress>();
        DeckPress->Owner=this;
        FSlateApplication::Get().RegisterInputPreProcessor(DeckPress);
    }
    if(DeckPress)DeckPress->Pending.Reset();
    bDeckOpen=true;bSettingsOpen=true;bGuide=false;
    Menu->SetVisibility(false);Projector->SetVisibility(false);
    // Preserve the parent panel's room anchor across open / back. A direct
    // gate entry has no parent and takes its own pose on first focus.
    bFocusReady=!bXR||(!bFromGate && (bFromStagePage || !bArmPanel));
    if(bXR && bFocusReady)
    {
        const FTransform Parent=(bFromStagePage?ImportPage:Menu)->GetComponentTransform();
        DeckForward=-Parent.GetUnitAxis(EAxis::X);
        DeckEye=Parent.GetLocation()-DeckForward*DeckDistance;
    }
    else {DeckEye=Eye->GetComponentLocation();DeckForward=Eye->GetForwardVector();}
    CardTime=BackEmphasis=0;InsideTime=LostTime=Dissolve=InfoTime=0;
    bDissolving=bDropReady=false;
    GripSide=1;
    ResetDeckHands();
    ResetPanelTouches();
    PinchBlend=0;Held=Highlight=-1;PreviousStyle=-1;
    SocketAge=1.f;
    bMovedCard=false;
    PullTime=RackFade=0;
    FMemory::Memzero(CardFocus);
    FMemory::Memzero(ReturnTime);
    auto Head=StaticCastSharedPtr<SReadout>(DeckHeader->GetSlateWidget());
    Head->Age=Head->Change=0;
    Head->Leaving=false;
    Head->Cue=0;Head->OldCue=-1;
    for(auto& Card:Cards)
    {
        auto View=StaticCastSharedPtr<SJXImprintCard>(Card->GetSlateWidget());
        View->Focused=View->Gripped=false;
    }
    RefreshMarks();
    UE_LOG(LogTemp,Display,TEXT("WristDeck opened"));
}
void AJXWristUI::CloseImprints(bool Back){
    ResetPanelTouches();
    if(Held>=0)Cards[Held]->SetTranslucentSortPriority(201);
    for(auto* Plane:{DeckHeader.Get(),ReturnCard.Get()})Plane->SetVisibility(false);
    for(auto& Card:Cards)Card->SetVisibility(false,true);
    Particles->SetVisibility(false);
    bDeckOpen=bDissolving=false;Held=-1;PreviousStyle=-1;
    if(bFromStagePage)
    {
        bFromStagePage=bSettingsOpen=false;
        Menu->SetVisibility(false);
        return;
    }
    if(bFromGate)
    {
        bFromGate=bSettingsOpen=false;
        Menu->SetVisibility(false);
        if(Game->State==AJXWallConcert::EState::CityRewards)Game->CloseCityRewards();
        return;
    }
    bSettingsOpen=Back||bSuspended;
    Phase=1;Cooldown=.4f;Gesture.Locked=true;
    if(bSettingsOpen){
        if(!bXR||bReanchorPanel){AnchorMenu();bReanchorPanel=false;}
        AnimateProjection(0);WristSelection=5;
    }
    Menu->SetVisibility(bSettingsOpen && (!bArmPanel || bLeftValid));
    UE_LOG(LogTemp,Display,TEXT("WristDeck closed back=%d"),int(Back));
}
bool AJXWristUI::LocateSocket()
{
    bHasSocket=false;
    if(!(SocketSide()?bRightValid:bLeftValid) || (bXR?!FApp::HasVRFocus():!bDeckOpen))return false;
    const auto& Wrist=Game->PlayerForearmFrames[SocketSide()];
    const V Target=Wrist.TransformPosition(JXArmSurface::Ring());
    // During insertion a tilted forearm is normal. Outside the deck keep
    // the original palm-up check so the socket stays hidden behind the arm.
    if(bXR && !bDeckOpen && (-Wrist.GetUnitAxis(EAxis::Z)|(Eye->GetComponentLocation()-Target).GetSafeNormal())<=.10)
        return false;
    Socket=Target;
    bHasSocket=true;
    return true;
}

void AJXWristUI::DrawSocket(float)
{
    Particles->SetVisibility(bHasSocket);
    if(!bHasSocket)return;
    // Use the same per-frame bone pose as the outer dial and HP diamonds.
    // The centre also remains the real grip target, never an eye-facing quad.
    FTransform Skin=Game->PlayerForearmFrames[SocketSide()];
    Skin.SetTranslation(Socket);
    Particles->SetWorldTransform(Skin);
    const bool Hovering=bDeckOpen&&Held>=0&&!bDissolving&&CanEquip(Held);
    JXImprintFlow::Draw(*Particles,bDissolving?Dissolve:0.f,
        Hovering?Held:EquippedImprint,Hovering&&bDropReady);
}
void AJXWristUI::TickImprints(float Dt){
    auto* PC=GetController();
    if(bXR&&!FApp::HasVRFocus()){
        if(!bDissolving&&Held>=0)
        {
            Cards[Held]->SetTranslucentSortPriority(201);
            Held=-1;
        }
        bFocusReady=bDropReady=false;InsideTime=0;
        ResetDeckHands();
        bReanchorPanel=true;
        ResetPanelTouches();
        SocketAge=1.f;
        FMemory::Memzero(ReturnTime);
        FMemory::Memzero(CardFocus);
        RackFade=0;
        for(auto& Card:Cards)Card->SetVisibility(false,true);
        DeckHeader->SetVisibility(false);Particles->SetVisibility(false);ReturnCard->SetVisibility(false);
        return;
    }
    if(!bFocusReady)
    {
        const auto* Front=Game->RoundFront();
        DeckForward=Front?Front->GetUnitAxis(EAxis::X):JXPanelTouch::Facing(Eye->GetForwardVector());
        DeckEye=(Front?Front->GetLocation():Eye->GetComponentLocation())-V::UpVector*5.;
        bFocusReady=true;
    }
    CardTime+=Dt;InfoTime-=Dt;
    const V EyePos=Eye->GetComponentLocation();
    const auto Basis=FRotationMatrix::MakeFromXZ(DeckForward,V::UpVector);
    const V U=Basis.GetUnitAxis(EAxis::Z);
    const V RightAxis=Basis.GetUnitAxis(EAxis::Y);
    const bool Hands=bXR;
    const double D=Hands?DeckDistance:54;
    // Widen the complete rack without bringing it closer to the player's face.
    const double Pixel=Hands ? JXDeckGrip::XRPageScale*JXPanelTouch::PanelWidthCm/1920.*(CardSpacing/17.) :
        D*1.944*FMath::Min(FMath::Tan(FMath::DegreesToRadians(.5*ViewFov))/1920.,TanHalfHeight/1080.);
    const FQuat FacingView=FRotationMatrix::MakeFromXZ(-DeckForward,U).ToQuat();
    const V Centre=DeckEye+DeckForward*D;
    auto Point=[&](double X,double Y){return Centre+(RightAxis*(X-960)+U*(540-Y))*Pixel;};
    auto Place=[&](UWidgetComponent* P,double X,double Y,double Scale){
        P->SetWorldTransform(FTransform(FacingView,Point(X,Y),V(Pixel*Scale)));
        P->SetVisibility(true);
    };
    Place(DeckHeader,960,540,1.);
    Place(ReturnCard,214.5,963,JXDeckGrip::BackScale);
    V O=EyePos,Ray=Eye->GetForwardVector();
    bool Mouse=!Hands&&PC->DeprojectMousePositionToWorld(O,Ray);
    V Grips[2];
    const bool Tracked[2]={bLeftValid,bRightValid};
    for(int Side=0;Side<2;++Side)
    {
        Grips[Side]=(IndexTips[Side]+ThumbTips[Side])*.5;
        DeckHands[Side].Step(Hands && Tracked[Side],V::Dist(IndexTips[Side],ThumbTips[Side]),
            Held>=0 && GripSide==Side,Dt);
    }
    bool Edge=Mouse&&PC->WasInputKeyJustPressed(EKeys::LeftMouseButton);
    const V MouseO=O,MouseRay=Ray;
    if(DeckPress&&DeckPress->Pending.IsSet()){
        auto At=DeckPress->Pending.GetValue();
        DeckPress->Pending.Reset();
        if(Mouse&&PC->DeprojectScreenPositionToWorld(At.X,At.Y,O,Ray)){
            Edge=true;
            UE_LOG(LogTemp,Display,TEXT("WristDeck press %s"),*At.ToString());
        }
    }
    auto Hit=[&](UWidgetComponent* P,V Finger,double Pad,V& Point){
        const auto& X=P->GetComponentTransform();
        const V Normal=X.GetUnitAxis(EAxis::X);
        Point=Finger;
        if(Hands)
        {
            // A physical edge pinch need not point along the eye ray. Accept
            // contacts immediately beside either edge of the rotated plane.
            const V LocalCm=X.InverseTransformPositionNoScale(Finger);
            const double Width=172.5*X.GetScale3D().X;
            if(FMath::Abs(LocalCm.X)<=2.4 && FMath::Abs(FMath::Abs(LocalCm.Y)-Width)<=Pad &&
               FMath::Abs(LocalCm.Z)<=199.*X.GetScale3D().X+Pad) return true;
            // The outer slots are farther along the sightline than the centre.
            // Give a pinch at the same arm extension access to the whole rack.
            const V Sight=(Finger-EyePos).GetSafeNormal();
            if((Sight|Normal)>=-.25)return false;
            const double Offset=((X.GetLocation()-Finger)|Normal)/(Sight|Normal);
            Point+=Sight*Offset;
            if(!JXDeckGrip::CanPinch(Offset,V::Dist(Point,DeckEye),D))return false;
        }
        if(Mouse){
            if((Ray|Normal)>=-.01)return false;
            const double Dist=((X.GetLocation()-O)|Normal)/(Ray|Normal);
            if(Dist<=0)return false;
            Point=O+Ray*Dist;
        }
        V Local=X.InverseTransformPosition(Point);
        const double Scale=X.GetScale3D().X;
        return FMath::Abs(Local.X*Scale)<8.&&FMath::Abs(Local.Y)<172.5+Pad/Scale&&FMath::Abs(Local.Z)<199.+Pad/Scale;
    };
    // Both exit buttons lie on the header plane. The four angled cards keep
    // their own physical grip tests; never arm an exit while a card is held.
    const auto& Header=DeckHeader->GetComponentTransform();
    const V HeaderNormal=Header.GetUnitAxis(EAxis::X);
    auto ExitAt=[&](V WorldPoint)->int32{
        const V Local=Header.InverseTransformPosition(WorldPoint);
        if(FMath::Abs(Local.Y+806.)<52. && FMath::Abs(Local.Z-442.)<52.)return 1;
        const V Back=ReturnCard->GetComponentTransform().InverseTransformPosition(WorldPoint);
        const FVector2D Size=ReturnCard->GetDrawSize();
        const double Pad=.65/ReturnCard->GetComponentScale().X;
        if(FMath::Abs(Back.Y)<Size.X*.5+Pad && FMath::Abs(Back.Z)<Size.Y*.5+Pad)return 0;
        return INDEX_NONE;
    };
    int32 ExitHover=INDEX_NONE,ExitContact=INDEX_NONE;
    bool ExitPressed=false;
    if(Hands && Held<0 && !bDissolving && CardTime>.33f){
        ExitPressed=TouchPanel(Header,Dt,ExitAt,ExitHover,ExitContact)!=INDEX_NONE;
    }else if(Mouse && (Ray|HeaderNormal)<-.01){
        const double T=((Header.GetLocation()-O)|HeaderNormal)/(Ray|HeaderNormal);
        ExitHover=T>0.?ExitAt(O+Ray*T):INDEX_NONE;
        ExitPressed=Edge&&ExitHover!=INDEX_NONE;
    }
    const bool CloseHit=ExitHover==1;
    BackEmphasis=FMath::FInterpTo(BackEmphasis,ExitHover==0?1.f:0.f,Dt,13.f);
    if(Held<0&&CardTime>.33&&(PC->WasInputKeyJustPressed(EKeys::BackSpace)||ExitPressed)){
        if(bXR){CloseImprints(true);return;}
        const V Goal=CloseHit?Header.TransformPosition(V(0,-806,442)):ReturnCard->GetComponentLocation();
        RequestPress(EPress::DeckBack,0,Goal);
    }
    if(!bXR && Press.Kind==EPress::DeckBack)
    {
        if(Contact(EPress::DeckBack)>=0){CloseImprints(true);return;}
        Edge=false;
    }
    Highlight=-1;
    JXDeckGrip::FChoice Candidates[2],Winner;
    constexpr float ReturnSeconds=.30f;
    auto RackPose=[&](int32 I,float Rise)
    {
        // Show more of the face at rest, keeping the edge-on entrance.
        const FSlot& Slot=Slots[I];
        const V Face=(-DeckForward*D-RightAxis*((Slot.X-960.)*Pixel)).GetSafeNormal();
        const double Cant=52.+36.*(1.-Rise)-4.*CardFocus[I];
        const V Normal=Face.RotateAngleAxis(-Cant,U);
        const FQuat Tilt(Face^U,FMath::DegreesToRadians(-7.));
        const FQuat Rot=Tilt*FRotationMatrix::MakeFromXZ(Normal,U).ToQuat();
        const V Pos=Point(Slot.X+104.*(1.-Rise),Slot.Y+78.*(1.-Rise)-6.*CardFocus[I]);
        return FTransform(Rot,Pos,V(Pixel*JXDeckGrip::CardScale));
    };
    for(int i=0;i<4;++i)
    {
        if(i==Held)continue;
        auto* P=Cards[i].Get();
        // One sharp edge-to-face reveal per card, offset by 60 ms.
        const float PhaseIn=FMath::Clamp((CardTime-.06f*i)/.29f,0.f,1.f);
        const float Remain=1.f-PhaseIn;
        FTransform Pose=RackPose(i,1.f-Remain*Remain*Remain);
        const bool Returning=ReturnTime[i]>0;
        if(Returning)
        {
            ReturnTime[i]=FMath::Max(0.f,ReturnTime[i]-Dt);
            const FTransform End=Pose;
            Pose.Blend(ReturnStart[i],End,1.f-FMath::SmoothStep(0.f,ReturnSeconds,ReturnTime[i]));
        }
        P->SetWorldTransform(Pose);
        BodyOf(P).Display(*P,EyePos,PhaseIn>0.f);
        if(Held>=0 || Returning || CardTime<=.36f || PhaseIn<=.70f)continue;
        for(int Side=Hands?0:1;Side<2;++Side)
        {
            const V Grip=Grips[Side];
            V Pick;
            if(!(Hands?Tracked[Side]:Mouse) || !Hit(P,Grip,Hands?2.6:.8,Pick))continue;
            const V Delta=Pose.GetLocation()-O;
            const V Local=Pose.InverseTransformPosition(Grip);
            const double Dist=Mouse?(Delta-Ray*(Delta|Ray)).SizeSquared():
                FMath::Square(Local.X)+FMath::Square(FMath::Max(0.,FMath::Abs(Local.Y)-172.5))+
                FMath::Square(FMath::Max(0.,FMath::Abs(Local.Z)-199.));
            Candidates[Side].Offer(Side,i,Pick,Dist,Hands?DeckHands[Side].Pressed:Edge);
        }
    }
    if(Held<0)
    {
        for(int Side=Hands?0:1;Side<2;++Side)
        {
            const auto& Pick=Candidates[Side];
            auto& Hand=DeckHands[Side];
            if(Pick.Card>=0)
            {
                Hand.Hover(Pick.Card,Pick.Point);
                Winner.Offer(Side,Pick.Card,Pick.Point,Pick.Score,Pick.Pressed);
            }
            else if(Hands && Hand.Pressed && Hand.Age<.14f && Hand.Last>=0 &&
                ReturnTime[Hand.Last]<=0.f && V::Dist(Grips[Side],Hand.Contact)<12.)
                Winner.Offer(Side,Hand.Last,Hand.Contact,1.e8,true);
        }
        Highlight=Winner.Card;
        if(Winner.Pressed)GripSide=Winner.Side;
    }
    for(int i=0;i<4;++i)
        CardFocus[i]=FMath::Lerp(CardFocus[i],Highlight==i?1.f:0.f,1.f-FMath::Exp(-15.f*Dt));
    V Grab=Grips[GripSide];
    const bool Valid=Hands?Tracked[GripSide]:Mouse;
    const bool Down=Hands?DeckHands[GripSide].Down:PC->IsInputKeyDown(EKeys::LeftMouseButton);
    if(Winner.Pressed && Held<0 && Highlight>=0)
    {
        ResetPanelTouches();
        Held=Highlight;
        SocketAge=1.f;
        bDropReady=false;
        for(auto& Hand:DeckHands)Hand.Last=INDEX_NONE;
        PickupPoint=Grab;
        bMovedCard=false;
        PullTime=LostTime=InsideTime=InfoTime=0;
        PullStart=Cards[Held]->GetComponentTransform();
        auto& Body=BodyOf(Cards[Held].Get());
        Body.Turning=false;
        Body.Yaw=Body.Pitch=0.;
        if(Hands)
        {
            // Capture the owning palm basis just once. There is no
            // look-at constraint on a held MR card, including its roll.
            const FQuat Reader=FRotationMatrix::MakeFromXZ(EyePos-Grab,U).ToQuat();
            Body.RelativeToHand=Frames[GripSide].GetRotation().Inverse()*Reader;
        }
        // Keep the *actual* grasp point instead of snapping the right edge to
        // every pinch. In local widget pixels +Y is left and +Z is up.
        const V Normal=PullStart.GetUnitAxis(EAxis::X);
        const V ContactPoint=Hands?Winner.Point:O+Ray*(((PullStart.GetLocation()-O)|Normal)/(Ray|Normal));
        const V Local=PullStart.InverseTransformPosition(ContactPoint);
        GripPixels=V(0.,FMath::Clamp(Local.Y,-172.5,172.5),FMath::Clamp(Local.Z,-199.,199.));
        Cards[Held]->SetTranslucentSortPriority(202);
        bSaveFailed=false;
        if(!CanEquip(Held))Game->PlayUISound(EJXUISound::Click);
        UE_LOG(LogTemp,Display,TEXT("WristDeck grabbed=%d input=%s unlocked=%d hand=%d width=%.2f"),Held+1,Hands?TEXT("pinch"):TEXT("mouse"),int(CanEquip(Held)),GripSide,345.*PullStart.GetScale3D().X);
    }
    bDropReady=false;
    const bool HasWrist=LocateSocket();
    SocketAge=HasWrist?0.f:SocketAge+Dt;
    const bool RecentWrist=Hands && Held>=0 && SocketAge<=.22f && bDropReady;
    if(Held>=0){
        auto* P=Cards[Held].Get();
        if(Mouse){O=MouseO;Ray=MouseRay;}
        if(Mouse)Grab=O+Ray*FMath::Max(10.,V::Dist(Socket,O));
        LostTime=Valid?0:LostTime+Dt;
        const bool Equipable=CanEquip(Held);
        const double Radius=Hands?JXXRInteraction::SocketRadius:DropRadius;
        auto& Body=BodyOf(P);
        FQuat GripFace=P->GetComponentQuat();
        if(Hands&&Valid)
            GripFace=(Frames[GripSide].GetRotation()*Body.RelativeToHand).GetNormalized();
        else if(Mouse&&!bDissolving)
        {
            // Inspect with the wheel or arrow keys, or hold Shift and turn
            // in two axes without moving the pinch over the wrist target.
            const bool Shift=PC->IsInputKeyDown(EKeys::LeftShift)||PC->IsInputKeyDown(EKeys::RightShift);
            float X=0.f,Y=0.f;
            if(Shift && PC->GetMousePosition(X,Y))
            {
                if(!Body.Turning)Body.TurnAnchor=PullTime>0?FilteredPinch:Grab;
                else
                {
                    Body.Yaw+=(X-Body.PrevMouse.X)*.72;
                    Body.Pitch+=(Body.PrevMouse.Y-Y)*.62;
                }
                Body.Turning=true;
                Body.PrevMouse=FVector2D(X,Y);
                Grab=Body.TurnAnchor;
            }
            else Body.Turning=false;
            auto Axis=[&](FKey A,FKey B){return int(PC->IsInputKeyDown(A))-int(PC->IsInputKeyDown(B));};
            const int Wheel=int(PC->WasInputKeyJustPressed(EKeys::MouseScrollUp))-
                int(PC->WasInputKeyJustPressed(EKeys::MouseScrollDown));
            Body.Yaw+=21.*Wheel+180.*Dt*Axis(EKeys::Right,EKeys::Left);
            Body.Pitch=FMath::Clamp(Body.Pitch+135.*Dt*Axis(EKeys::Up,EKeys::Down),-81.,81.);
            const FQuat Reader=FRotationMatrix::MakeFromXZ(EyePos-Grab,U).ToQuat();
            const FQuat Pan(Reader.GetAxisZ(),FMath::DegreesToRadians(-Body.Yaw));
            const FQuat Tilt(-Reader.GetAxisY(),FMath::DegreesToRadians(Body.Pitch));
            GripFace=Tilt*Pan*Reader;
        }
        // The exact slot mesh, dimensions and pinch anchor survive pickup.
        const V CardCenter=JXDeckGrip::Carry(PullStart,GripFace,Grab,GripPixels).GetLocation();
        if(Valid && V::DistSquared(Grab,PickupPoint)>=25.) bMovedCard=true;
        const double Distance=Hands?FMath::Min(V::Dist(Grab,Socket),V::Dist(CardCenter,Socket)):V::Dist(Grab,Socket);
        const bool WristInRange=Hands ? bMovedCard && (HasWrist||RecentWrist) &&
            JXXRInteraction::InSocket(Distance,InsideTime>0.f,!Down) : HasWrist && Distance<Radius;
        bDropReady=Equipable && Valid && WristInRange;
        InsideTime=bDropReady?InsideTime+Dt:0;
        auto PutBack=[&]()
        {
            ReturnStart[Held]=P->GetComponentTransform();
            ReturnTime[Held]=ReturnSeconds;
            P->SetTranslucentSortPriority(201);
            InfoTime=Equipable?0.f:1.3f;
            Held=-1;InsideTime=0;
            bDropReady=false;
        };
        if(!bDissolving){
            if(bDropReady&&(!Down||InsideTime>(Hands?.10f:.15f))){
                const auto Before=Game->VisibleHandCosmetic();
                if(!Game->EquipCityCosmetic(static_cast<AJXWallConcert::ECityCosmetic>(Held)))
                {
                    PutBack();
                    bSaveFailed=true; InfoTime=2;
                    Game->PlayUISound(EJXUISound::Click);
                    return;
                }
                if(Before!=Game->VisibleHandCosmetic())Game->RefreshWristGloves();
                InsertStart=P->GetComponentTransform();
                bDissolving=true;
                LoadMarks();
                RefreshMarks();
                Game->PlayUISound(EJXUISound::Accept);
                UE_LOG(LogTemp,Display,TEXT("WristDeck equipped=%d dissolve started hand=%d wrist=%d width=%.2f"),Held+1,GripSide,SocketSide(),P->GetComponentScale().X*345.);
            }else if((Valid&&!Down)||LostTime>(Hands?.36f:.18f)){
                UE_LOG(LogTemp,Display,TEXT("WristDeck cancelled card=%d unlocked=%d tracked=%d wrist=%d distanceCm=%.1f"),
                    Held+1,int(Equipable),int(Valid),int(HasWrist),Distance);
                PutBack();
            }
        }
        if(bDissolving)
        {
            Dissolve+=Dt;
            // Hand the same complete card to the tattoo, then lift it back
            // to its slot while the triangle finishes its independent turn.
            const V Face=(EyePos-Socket).GetSafeNormal();
            const FTransform ContactPose(FRotationMatrix::MakeFromXZ(Face,U).ToQuat(),Socket+Face*.44,PullStart.GetScale3D());
            FTransform Pose;
            if(Dissolve<.29f)
                Pose.Blend(InsertStart,ContactPose,FMath::SmoothStep(0.f,.29f,Dissolve));
            else
            {
                const float Travel=FMath::SmoothStep(.29f,.86f,Dissolve);
                const FTransform Rack=RackPose(Held,1.f);
                Pose.Blend(ContactPose,Rack,Travel);
                Pose.AddToTranslation(U*(Pixel*156.*Travel*(1.f-Travel)));
            }
            P->SetWorldTransform(Pose);
            Body.Display(*P,EyePos,true);
        }
        else if(Held>=0&&Valid)
        {
            // Filter the drawing only. Actual pinch, drop and dwell continue
            // to use the unfiltered fingertip measurement in centimetres.
            FilteredPinch=PullTime>0?FMath::Lerp(FilteredPinch,Grab,1.-FMath::Exp(-32.*Dt)):Grab;
            PullTime+=Dt;
            const float t=FMath::SmoothStep(0.f,.22f,PullTime);
            const FTransform End=JXDeckGrip::Carry(PullStart,GripFace,FilteredPinch,GripPixels);
            FTransform Pose;
            Pose.Blend(PullStart,End,t);
            P->SetWorldTransform(Pose);
            Body.Display(*P,EyePos,true);
        }
    }
    if(!bXR){
        if(Held>=0&&Valid&&!bDissolving)
        {
            // Preview only: put the simulated right thumb on the outer trim
            // while the mouse continues to rotate about the actual pick.
            const FTransform& Pose=Cards[Held]->GetComponentTransform();
            const double EdgeY=FMath::Clamp((Pose.GetUnitAxis(EAxis::Y)|RightAxis)*4.,-1.,1.)*174.;
            const V Contact=Pose.TransformPosition(V(0.,EdgeY,FMath::Clamp(GripPixels.Z,-128.,128.)));
            HandTarget=PullTime<=Dt ? Contact : FMath::Lerp(HandTarget,Contact,1.-FMath::Exp(-44.*Dt));
        }
        PreviewPinch(Dt,Held>=0&&!bDissolving);
    }
    ReturnCard->SetVisibility(Held<0);
    DrawSocket(Dt);
    for(int i=0;i<4;++i)
    {
        const auto View=StaticCastSharedPtr<SJXImprintCard>(Cards[i]->GetSlateWidget());
        const bool Focused=Highlight==i && Held<0,Gripped=Held==i;
        if(View && (View->Focused!=Focused || View->Gripped!=Gripped))
        {
            View->Focused=Focused;
            View->Gripped=Gripped;
            Cards[i]->RequestRedraw();
        }
    }
    const int32 Selected=Held>=0?Held:Highlight;
    const bool Locked=Selected>=0 && !CanEquip(Selected);
    const TCHAR* Hint=bDissolving?TEXT("印记已装备"):
        Locked?TEXT("完成卡面任务后解锁"):
        Held>=0?(SocketSide()?(!HasWrist?TEXT("请抬起右腕"):TEXT("在右臂掌侧松手")):
            (!HasWrist?TEXT("请抬起左腕"):TEXT("在左臂掌侧松手"))):
        InfoTime>0&&bSaveFailed?TEXT("保存失败，未更换印记"):InfoTime>0?TEXT("尚未解锁，请先完成任务"):
        bXR?TEXT("任一手捏住卡牌，拖到另一侧手腕"):TEXT("捏住卡边，拖到左臂掌侧");
    const int Cue=bDissolving?2:Locked?3:
        Held>=0?(HasWrist?1:-1):InfoTime>0?(bSaveFailed?-2:3):0;
    const auto View=StaticCastSharedPtr<SReadout>(DeckHeader->GetSlateWidget());
    const bool Leaving=!bXR&&Press.Kind==EPress::DeckBack;
    const float PriorAge=View->Age;
    View->Age=CardTime;
    if(bPanelCursorDirty || Prompt!=Hint || Leaving!=View->Leaving || Cue!=View->Cue ||
       CloseHit!=View->CloseFocus || EquippedImprint!=View->Equipped ||
       PriorAge-View->Change<1.f)
    {
        if(Leaving!=View->Leaving || (!Leaving&&Cue!=View->Cue))
        {
            View->OldCue=View->Leaving?-1:View->Cue;
            View->Change=CardTime;
            View->Leaving=Leaving;
        }
        Prompt=Hint;
        View->Cue=Cue;
        View->CloseFocus=CloseHit;View->Equipped=EquippedImprint;
        DeckHeader->RequestRedraw();
        bPanelCursorDirty=false;
    }
    if(bDissolving && Dissolve>=JXImprintFlow::Duration)
    {
        // Refill the same slot. Leave the deck only through its back action.
        if(Held>=0)Cards[Held]->SetTranslucentSortPriority(201);
        Held=Highlight=INDEX_NONE;
        ResetDeckHands();
        bDissolving=bDropReady=bMovedCard=false;
        InsideTime=Dissolve=LostTime=PullTime=0.f;
        if(DeckPress)DeckPress->Pending.Reset();
        UE_LOG(LogTemp,Display,TEXT("WristDeck ready after equip=%d"),EquippedImprint+1);
    }
}
