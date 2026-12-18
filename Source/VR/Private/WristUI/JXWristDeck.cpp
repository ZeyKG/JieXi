#include "JXWristUI.h"
#include "../JXXRInteraction.h"
#include "JXWallConcert.h"
#include "Ink.h"
#include "ImprintFlow.h"
#include "PosterGrid.h"
#include "Blueprint/UserWidget.h"
#include "Components/SceneComponent.h"
#include "Components/WidgetComponent.h"
#include "Components/Image.h"
#include "Engine/Font.h"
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
const TCHAR* const Names[]={TEXT("默认"),TEXT("雷元素"),TEXT("火元素"),TEXT("水元素")};
// Each card face is also its pinch target. ImprintSource keeps
// the editable UMG art and its resources alive for the lifetime of the deck.
class SJXImprintCard final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SJXImprintCard){} SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* UI,int32 Index,UImage* Image,UImage* Frame)
    {
        Owner=UI;
        Card=Index;
        Glyph=Image;
        Edge=Frame;
    }

    FVector2D ComputeDesiredSize(float) const override { return FVector2D(410,565); }
    // Water tracks both authored songs. The two middle cards have one
    // requirement each and the default pair is available from the start.
    int32 RowCount() const {return Card==0?0:Card==3?2:1;}
    void Update(bool Available,const int* Current,const int* Goals)
    {
        Unlocked=Available;
        for(int Row=0;Row<RowCount();++Row)
        {
            const int Task=Card-1+Row;
            Counter[Row]=FString::Printf(TEXT("%d / %d"),
                FMath::Clamp(Current[Task],0,Goals[Task]),Goals[Task]);
        }
    }
    bool Focused=false,Gripped=false;
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
        int32 L,const FWidgetStyle&,bool) const override;

private:
    TWeakObjectPtr<AJXWristUI> Owner;
    TWeakObjectPtr<UImage> Glyph,Edge;
    FString Counter[2];
    int32 Card=0;
    bool Unlocked=false;
};
int32 SJXImprintCard::OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,
    FSlateWindowElementList& Out,int32 L,const FWidgetStyle&,bool) const
{
    const auto* P=Owner.Get();
    if(!P)return L;
    JXPoster::FPrint Print(*P,Geo,Out,L,true);
    const C Color=P->MarkColor(Card);
    const bool Active=P->EquippedImprint==Card;
    const auto Image=[&](const UImage* Source,float X,float Y,float W,float H,C Tint)
    {
        if(!Source||!Source->GetBrush().GetResourceObject())return false;
        const auto At=Geo.ToPaintGeometry(FVector2f(W,H),FSlateLayoutTransform(FVector2f(X,Y)));
        FSlateDrawElement::MakeBox(Out,++L,At,&Source->GetBrush(),ESlateDrawEffect::None,Tint);
        return true;
    };
    auto Stroke=[&](TArray<FVector2f> Points,C Tint,float Width)
    {
        FSlateDrawElement::MakeLines(Out,++L,Geo.ToPaintGeometry(),MoveTemp(Points),
            ESlateDrawEffect::None,Tint,true,Width);
    };

    // Preserve the original chamfered rim and pictogram on a translucent face.
    const float Density=P->LightOnDark()?.19f:.27f;
    FSlateDrawElement::MakeGradient(Out,++L,Geo.ToPaintGeometry(FVector2f(392,547),
        FSlateLayoutTransform(FVector2f(9,9))),{
            FSlateGradientStop(FVector2f(0,0),C(.016f,.037f,.080f,Density)),
            FSlateGradientStop(FVector2f(0,547),C(.008f,.016f,.046f,Density+.12f))},
            Orient_Vertical,ESlateDrawEffect::None,FVector4f(17.f,17.f,17.f,17.f));
    if(!Image(Edge.Get(),4,4,402,557,Color))
    {
        Stroke({{6,29},{29,6},{404,6},{404,536},{381,559},{6,559},{6,29}},Color,4.f);
    }
    if(Focused||Gripped)
    {
        Stroke({{9,86},{9,30},{31,8},{90,8}},Print.Ink,6.f);
        Stroke({{401,479},{401,535},{379,557},{320,557}},Print.Ink,6.f);
    }
    Print.Type(FString::Printf(TEXT("%02d"),Card+1),34,62,56,Color,0,124);
    const TCHAR* Status=Active?TEXT("使用中"):Unlocked?TEXT("可装备"):TEXT("未解锁");
    Print.Type(Status,373,61,34,Active?Color:Print.Ink,1,181);
    Image(Glyph.Get(),116,101,178,178,Color);
    Print.Type(Names[Card],205,334,64,Print.Ink,.5,341);
    Stroke({{34,394},{376,394}},Color.CopyWithNewOpacity(.60f),2.f);
    Stroke({{34,394},{106,394}},Color,4.f);
    if(Card==0)
        Print.Type(TEXT("初始装备"),205,464,37,Print.Ink,.5,342);
    else
    {
        static const TCHAR* const Tasks[]={TEXT("累计闪避"),TEXT("单局 Perfect"),TEXT("第一关"),TEXT("第二关")};
        for(int32 Row=0;Row<RowCount();++Row)
        {
            const int32 Y=Card==3?441+Row*61:464;
            Print.Type(Tasks[Card-1+Row],31,Y,34,Print.Ink,0,Card==3?112:199);
            Print.Type(Counter[Row],379,Y,35,Print.Ink,1,Card==3?222:136);
        }
    }
    return L;
}

class SReadout final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SReadout){} SLATE_END_ARGS()
    TWeakObjectPtr<AJXWristUI> Owner;
    void Construct(const FArguments&,AJXWristUI* P){Owner=P;}
    FVector2D ComputeDesiredSize(float)const override{return FVector2D(1600,120);}
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
        int32 L,const FWidgetStyle&,bool)const override
    {
        const auto* P=Owner.Get();
        if(!P)return L;
        JXPoster::FPrint Print(*P,Geo,Out,L,P->LightOnDark());
        Print.Type(TEXT("拳套印记"),28,58,62,Print.Ink,0,445);
        Print.Type(P->Prompt,1572,60,39,Print.Soft,1,1030);
        return L;
    }
};
}
FSlateFontInfo AJXWristUI::LabelFont(int Size) const{
    if(InterfaceFont){
        FSlateFontInfo F(InterfaceFont.Get(),Size,TEXT("Regular"));
        F.OutlineSettings.OutlineSize=Size>=32?2:1;
        F.OutlineSettings.OutlineColor=C::White;
        return F;
    }
    return FCoreStyle::GetDefaultFontStyle("Regular",Size);
}
FLinearColor AJXWristUI::MarkColor(int Index)const{
    const uint32 Tints[]={0xf7fbff,0xc3a8ff,0xff805d,0x7edfff};
    return WristArt::Hex(Tints[FMath::Clamp(Index,0,3)]);
}
void AJXWristUI::InitDeck(){
    InterfaceFont=LoadObject<UFont>(nullptr,TEXT("/Game/WristLab/Fonts/F_AaGouChengZhuYi.F_AaGouChengZhuYi"));
    ensure(InterfaceFont);
    LoadMarks();
    auto Plane=[&](FName Name,int Width,int Height){
        auto* P=NewObject<UWidgetComponent>(this,Name);
        P->SetupAttachment(GetRootComponent());P->SetDrawSize({double(Width),double(Height)});
        P->SetCastShadow(false);P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        P->SetBlendMode(EWidgetBlendMode::Transparent);P->SetBackgroundColor(C::Transparent);
        P->SetTickableWhenPaused(true);P->SetVisibility(false);P->RegisterComponent();
        return P;
    };
    DeckHeader=Plane(TEXT("DeckHeader"),1600,120);
    DeckHeader->SetManuallyRedraw(true);
    DeckHeader->SetSlateWidget(SNew(SReadout,this));
    ReturnCard=Plane(TEXT("DeckBack"),324,112);
    Particles=NewObject<UProceduralMeshComponent>(this,TEXT("ImprintSocket"));
    Particles->SetupAttachment(GetRootComponent());Particles->SetCastShadow(false);
    Particles->SetCanEverAffectNavigation(false);
    Particles->SetMaterial(0,Left->GetMaterial(1));Particles->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Particles->RegisterComponent();Particles->SetVisibility(false);
    for(int i=0;i<4;i++)Cards.Add(Plane(FName(*(FString(Ids[i])+TEXT("Card"))),410,565));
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
    DeckHeader->RequestRedraw();
}

void AJXWristUI::OpenImprints(){
    LoadMarks();
    bSaveFailed=false;
    if(!bSettingsOpen||Phase<1||bInLobby||bReadingRules||bDeckOpen)return;
    if(!ImprintSource){
        auto* Type=LoadClass<UUserWidget>(nullptr,TEXT("/Game/WristLab/Imprints/WBP_GloveImprints.WBP_GloveImprints_C"));
        if(!ensure(Type))return;
        ImprintSource=CreateWidget<UUserWidget>(GetWorld(),Type);
        if(!ensure(ImprintSource))return;
        for(int i=0;i<4;i++)
        {
            const auto Image=[&](const TCHAR* Suffix)
            {
                return Cast<UImage>(ImprintSource->GetWidgetFromName(FName(*(FString(Ids[i])+Suffix))));
            };
            Cards[i]->SetSlateWidget(SNew(SJXImprintCard,this,i,Image(TEXT("Icon")),Image(TEXT("CardEdge"))));
            Cards[i]->SetManuallyRedraw(true);
        }
    }
    if(!bXR&&!DeckPress){
        DeckPress=MakeShared<FDeckPress>();
        DeckPress->Owner=this;
        FSlateApplication::Get().RegisterInputPreProcessor(DeckPress);
    }
    if(DeckPress)DeckPress->Pending.Reset();
    bDeckOpen=true;bSettingsOpen=true;bGuide=false;
    Menu->SetVisibility(false);Projector->SetVisibility(false);
    DeckEye=Eye->GetComponentLocation();DeckForward=Eye->GetForwardVector();
    bFocusReady=!bXR;CardTime=BackEmphasis=0;InsideTime=LostTime=Dissolve=InfoTime=0;
    bReleaseReady=bReturnReady=bDissolving=bDropReady=false;
    PinchBlend=0;Held=Highlight=-1;PreviousStyle=-1;
    SocketAge=LastCardAge=1.f;
    LastCard=INDEX_NONE;
    bMovedCard=false;
    PullTime=RackFade=0;
    FMemory::Memzero(CardFocus);
    FMemory::Memzero(ReturnTime);
    RefreshMarks();
    UE_LOG(LogTemp,Display,TEXT("WristDeck opened"));
}
void AJXWristUI::CloseImprints(bool Back){
    if(Held>=0)Cards[Held]->SetTranslucentSortPriority(201);
    for(auto* Plane:{DeckHeader.Get(),ReturnCard.Get()})Plane->SetVisibility(false);
    for(auto& Card:Cards)Card->SetVisibility(false);
    Particles->SetVisibility(false);
    bDeckOpen=bDissolving=false;Held=-1;PreviousStyle=-1;
    if(bFromGate)
    {
        bFromGate=bSettingsOpen=false;
        Menu->SetVisibility(false);
        if(Game->State==AJXWallConcert::EState::CityRewards)Game->CloseCityRewards();
        return;
    }
    bSettingsOpen=Back||bSuspended;
    Phase=1;Cooldown=.4f;bPanelArmed=bArmed=false;Gesture.Locked=true;
    if(bSettingsOpen){
        const auto F=Eye->GetForwardVector();
        ProjectionEnd=Eye->GetComponentLocation()+F*45+Eye->GetUpVector()*2;
        Menu->SetWorldRotation(FRotationMatrix::MakeFromXZ(-F,Eye->GetUpVector()).ToQuat());
        AnimateProjection(0);WristSelection=5;
    }
    Menu->SetVisibility(bSettingsOpen);
    UE_LOG(LogTemp,Display,TEXT("WristDeck closed back=%d"),int(Back));
}
bool AJXWristUI::LocateSocket()
{
    bHasSocket=false;
    if(!bLeftValid || (bXR?!FApp::HasVRFocus():!bDeckOpen))return false;
    const auto& Wrist=Game->PlayerForearmFrames[0];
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
    // A missing wrist must never leave a world-locked duplicate of the imprint.
    Particles->SetVisibility(bHasSocket);
    if(!bHasSocket)return;
    FTransform Skin=Game->PlayerForearmFrames[0];
    Skin.SetTranslation(Socket);
    Particles->SetWorldTransform(Skin);
    JXImprintFlow::Draw(*Particles,GetWorld()->GetRealTimeSeconds(),
        bDissolving?Dissolve:0.f,bDissolving?SocketFrom:EquippedImprint,EquippedImprint,
        bDeckOpen&&bDropReady&&!bDissolving,bDeckOpen&&bXR);
}
void AJXWristUI::TickImprints(float Dt,V Tip,V Thumb){
    auto* PC=GetController();
    if(bXR&&!FApp::HasVRFocus()){
        if(!bDissolving&&Held>=0)
        {
            Cards[Held]->SetTranslucentSortPriority(201);
            Held=-1;
        }
        bFocusReady=bReleaseReady=bReturnReady=bDropReady=false;InsideTime=0;
        SocketAge=LastCardAge=1.f; LastCard=INDEX_NONE;
        FMemory::Memzero(ReturnTime);
        FMemory::Memzero(CardFocus);
        RackFade=0;
        for(auto& Card:Cards)Card->SetVisibility(false);
        DeckHeader->SetVisibility(false);Particles->SetVisibility(false);ReturnCard->SetVisibility(false);
        return;
    }
    if(!bFocusReady){DeckEye=Eye->GetComponentLocation();DeckForward=Eye->GetForwardVector();bFocusReady=true;}
    if(bXR&&FMath::Abs(DeckEye.Z-Eye->GetComponentLocation().Z)>6&&Held<0)
        DeckEye.Z=FMath::FInterpTo(DeckEye.Z,Eye->GetComponentLocation().Z,Dt,3.);
    CardTime+=Dt;InfoTime-=Dt;
    const V EyePos=Eye->GetComponentLocation();
    const auto Basis=FRotationMatrix::MakeFromXZ(DeckForward,V::UpVector);
    const V U=Basis.GetUnitAxis(EAxis::Z);
    const V RightAxis=Basis.GetUnitAxis(EAxis::Y);
    const bool Hands=bXR;
    const double D=Hands?DeckDistance:54;
    auto Place=[&](UWidgetComponent* P,V Pos,double Scale){
        P->SetWorldTransform(FTransform(FRotationMatrix::MakeFromXZ(DeckEye-Pos,U).ToQuat(),Pos,V(Scale)));
        P->SetVisibility(true);
    };
    const double TypeScale=Hands?JXXRInteraction::TextScale:1.;
    Place(DeckHeader,DeckEye+DeckForward*D+U*(D*(Hands?.393:.349)*DesktopFit),D*.00080*DesktopFit*TypeScale);
    Place(ReturnCard,DeckEye+DeckForward*D-U*(D*(Hands?.382:.306)*DesktopFit),D*.00068*DesktopFit*TypeScale);
    const bool HasWrist=LocateSocket();
    SocketAge=HasWrist?0.f:SocketAge+Dt;
    // The two hands can occlude each other for a few frames. Only finish
    // an approach already near the last tracked wrist, never start one blind.
    const bool RecentWrist=Hands && Held>=0 && SocketAge<=.22f && bDropReady;
    V O=EyePos,Ray=Eye->GetForwardVector();
    bool Mouse=!Hands&&PC->DeprojectMousePositionToWorld(O,Ray);
    V Grab=(Tip+Thumb)*.5;
    const double Gap=V::Dist(Tip,Thumb);
    bool Valid=Hands?bRightValid:Mouse;
    bool Down=Hands?Gap<=(Held>=0?5.3:3.5):PC->IsInputKeyDown(EKeys::LeftMouseButton);
    bool Edge=Valid&&Down&&bReleaseReady;
    if(!Hands)Edge=Mouse&&PC->WasInputKeyJustPressed(EKeys::LeftMouseButton);
    const V MouseO=O,MouseRay=Ray;
    if(DeckPress&&DeckPress->Pending.IsSet()){
        auto At=DeckPress->Pending.GetValue();
        DeckPress->Pending.Reset();
        if(Mouse&&PC->DeprojectScreenPositionToWorld(At.X,At.Y,O,Ray)){
            Edge=true;
            UE_LOG(LogTemp,Display,TEXT("WristDeck press %s"),*At.ToString());
        }
    }
    if(!Valid)bReleaseReady=false;else if(!Down&&(!Hands||Gap>4.6))bReleaseReady=true;
    if(Down)bReleaseReady=false;
    auto Hit=[&](UWidgetComponent* P,V Finger,double Pad){
        const auto& X=P->GetComponentTransform();
        const V Normal=X.GetUnitAxis(EAxis::X);
        V Point=Finger;
        if(Hands && P!=ReturnCard.Get())
        {
            // Project a short reach onto the visible face. A pinch behind the
            // player or far from the card plane cannot select it.
            const V Sight=(Finger-EyePos).GetSafeNormal();
            if((Sight|Normal)>=-.25)return false;
            const double Offset=((X.GetLocation()-Finger)|Normal)/(Sight|Normal);
            if(FMath::Abs(Offset)>JXXRInteraction::CardDepth)return false;
            Point+=Sight*Offset;
        }
        if(Mouse){
            if((Ray|Normal)>=-.01)return false;
            const double Dist=((X.GetLocation()-O)|Normal)/(Ray|Normal);
            if(Dist<=0)return false;
            Point=O+Ray*Dist;
        }
        V Local=X.InverseTransformPosition(Point);
        const double Scale=X.GetScale3D().X;
        auto Size=P->GetDrawSize();
        return FMath::Abs(Local.X*Scale)<8.&&FMath::Abs(Local.Y)<Size.X*.5+Pad/Scale&&FMath::Abs(Local.Z)<Size.Y*.5+Pad/Scale;
    };
    const auto* Back=ReturnCard.Get();
    const double Depth=(Tip-Back->GetComponentLocation())|Back->GetForwardVector();
    if(bXR&&Valid&&Depth>3)bReturnReady=true;
    const bool ReturnHit=Valid&&Hit(ReturnCard,Tip,.65);
    BackEmphasis=FMath::FInterpTo(BackEmphasis,ReturnHit?1.f:0.f,Dt,13.f);
    if(Held<0&&CardTime>.33&&(PC->WasInputKeyJustPressed(EKeys::BackSpace)||
        (ReturnHit&&(Edge||(bXR&&bReturnReady&&Depth<1.3&&Depth>-3))))){
        if(bXR){CloseImprints(true);return;}
        RequestPress(EPress::DeckBack,0,ReturnCard->GetComponentLocation());
    }
    if(!bXR && Press.Kind==EPress::DeckBack)
    {
        if(Contact(EPress::DeckBack)>=0){CloseImprints(true);return;}
        Edge=false;
    }
    Highlight=-1;
    double Best=DBL_MAX;
    const double Width=(Hands?.362:.254)*D*DesktopFit*FMath::Min(1.,CardSpacing/17.);
    constexpr float ReturnSeconds=.30f;
    RackFade=FMath::Lerp(RackFade,Held<0?0.f:1.f,1.f-FMath::Exp(-13.f*Dt));
    for(int i=0;i<4;++i)
    {
        if(i==Held)continue;
        auto* P=Cards[i].Get();
        const float Rise=FMath::SmoothStep(0.f,.58f,CardTime-.047f*i);
        // Tilt around each station's own tangent. This keeps all four near
        // edges facing the same way without hiding the far element names.
        const double Slot=i-1.5;
        const double Angle=Slot*(Hands?1.25:.657)*CardSpacing*DesktopFit;
        const V Dir=DeckForward.RotateAngleAxis(Angle,U);
        const V Across=U^Dir;
        const double Tilt=Hands?-7.:-20.;
        const V Lifted=Dir.RotateAngleAxis(Tilt,Across);
        const V Top=U.RotateAngleAxis(Tilt,Across);
        const V Face=(-Lifted).RotateAngleAxis((Hands?18.:51.)-3.*CardFocus[i],Top);
        const V Position=DeckEye+Dir*D*(1.-.012*Slot-.027*CardFocus[i])+
            U*D*DesktopFit*(.005-.008*Slot+.035*CardFocus[i]-.035*(1.-Rise));
        FTransform Pose(FRotationMatrix::MakeFromXZ(Face,Top).ToQuat(),Position,V(Width/410.));
        const bool Returning=ReturnTime[i]>0;
        if(Returning)
        {
            ReturnTime[i]=FMath::Max(0.f,ReturnTime[i]-Dt);
            const FTransform End=Pose;
            Pose.Blend(ReturnStart[i],End,1.f-FMath::SmoothStep(0.f,ReturnSeconds,ReturnTime[i]));
        }
        P->SetWorldTransform(Pose);
        P->SetTintColorAndOpacity(C(1,1,1,Rise*(Returning?1.f:1.f-FMath::SmoothStep(0.f,.97f,RackFade))));
        P->SetVisibility(true);
        if(Valid&&Held<0&&!Returning&&CardTime>.36f&&Hit(P,Grab,Hands?2.6:.8))
        {
            // Prefer the closest physical card on a pinch. For mouse hits
            // near a shared edge use the distance from the projected centre.
            const V Delta=Position-O;
            const double Dist=Mouse?(Delta-Ray*(Delta|Ray)).SizeSquared():
                (Delta.GetSafeNormal()-(Grab-EyePos).GetSafeNormal()).SizeSquared();
            if(Dist<Best){Highlight=i;Best=Dist;}
        }
    }
    for(int i=0;i<4;++i)
        CardFocus[i]=FMath::Lerp(CardFocus[i],Highlight==i?1.f:0.f,1.f-FMath::Exp(-15.f*Dt));
    if(Hands && Held<0)
    {
        LastCardAge+=Dt;
        if(Highlight>=0) {LastCard=Highlight; LastCardAge=0.f;}
        // The index finger normally retracts as the thumb and index meet.
        if(Edge && Highlight<0 && LastCardAge<.14f && LastCard>=0 &&
            V::Dist(Grab,Cards[LastCard]->GetComponentLocation())<23.)
            Highlight=LastCard;
    }
    if(Edge&&Held<0&&Highlight>=0)
    {
        Held=Highlight;
        LastCard=INDEX_NONE;
        PickupPoint=Grab;
        bMovedCard=false;
        PullTime=LostTime=InsideTime=InfoTime=0;
        PullStart=Cards[Held]->GetComponentTransform();
        Cards[Held]->SetTranslucentSortPriority(202);
        bSaveFailed=false;
        if(!CanEquip(Held))Game->PlayUISound(EJXUISound::Click);
        UE_LOG(LogTemp,Display,TEXT("WristDeck grabbed=%d input=%s unlocked=%d"),Held+1,Hands?TEXT("pinch"):TEXT("mouse"),int(CanEquip(Held)));
    }
    bDropReady=false;
    if(Held>=0){
        auto* P=Cards[Held].Get();
        if(Mouse){O=MouseO;Ray=MouseRay;}
        if(Mouse)Grab=O+Ray*FMath::Max(10.,V::Dist(Socket,O));
        LostTime=Valid?0:LostTime+Dt;
        const bool Equipable=CanEquip(Held);
        const double Radius=Hands?JXXRInteraction::SocketRadius:DropRadius;
        const double DepthScale=FMath::Clamp(V::Dist(Grab,EyePos),12.,D)*DesktopFit;
        const double ReadWidth=(Hands?.405:.323)*DepthScale;
        const V CardOffset=(-RightAxis*.31+U*.20)*ReadWidth;
        // Accept the visible centre as well as the fingers, before applying the
        // magnetic pull. A card initially overlapping the wrist must be moved.
        if(Valid && V::DistSquared(Grab,PickupPoint)>=25.) bMovedCard=true;
        const double Distance=Hands?FMath::Min(V::Dist(Grab,Socket),V::Dist(Grab+CardOffset,Socket)):V::Dist(Grab,Socket);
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
                const auto Before=Game->CityCosmeticForStage();
                if(!Game->EquipCityCosmetic(static_cast<AJXWallConcert::ECityCosmetic>(Held)))
                {
                    PutBack();
                    bSaveFailed=true; InfoTime=2;
                    Game->PlayUISound(EJXUISound::Click);
                    return;
                }
                if(Before!=Game->CityCosmeticForStage())Game->RefreshWristGloves();
                SocketFrom=EquippedImprint;
                InsertStart=P->GetComponentTransform();
                bDissolving=true;
                LoadMarks();
                RefreshMarks();
                Game->PlayUISound(EJXUISound::Accept);
                UE_LOG(LogTemp,Display,TEXT("WristDeck equipped=%d dissolve started"),Held+1);
            }else if((Valid&&!Down)||LostTime>(Hands?.36f:.18f)){
                UE_LOG(LogTemp,Display,TEXT("WristDeck cancelled card=%d unlocked=%d tracked=%d wrist=%d distanceCm=%.1f"),
                    Held+1,int(Equipable),int(Valid),int(HasWrist),Distance);
                PutBack();
            }
        }
        if(bDissolving)
        {
            Dissolve+=Dt;
            const float t=FMath::SmoothStep(0.f,.49f,Dissolve);
            const V Face=(EyePos-Socket).GetSafeNormal();
            const FTransform End(FRotationMatrix::MakeFromXZ(Face,U).ToQuat(),Socket+Face*.38,V(.002));
            FTransform Pose;
            Pose.Blend(InsertStart,End,t);
            P->SetWorldTransform(Pose);
            P->SetTintColorAndOpacity(C(1,1,1,1.f-FMath::SmoothStep(.08f,.49f,Dissolve)));
            P->SetVisibility((HasWrist||SocketAge<=.22f)&&t<1.f);
        }
        else if(Held>=0&&Valid)
        {
            // Filter the drawing only. Actual pinch, drop and dwell continue
            // to use the unfiltered fingertip measurement in centimetres.
            FilteredPinch=PullTime>0?FMath::Lerp(FilteredPinch,Grab,1.-FMath::Exp(-32.*Dt)):Grab;
            PullTime+=Dt;
            const float t=FMath::SmoothStep(0.f,.34f,PullTime);
            const double Near=Equipable && (HasWrist||RecentWrist) && (!Hands||bMovedCard)?
                1.-FMath::SmoothStep(.40*Radius,(Hands?1.48:2.10)*Radius,Distance):0.;
            const V Pos=FMath::Lerp(FilteredPinch+CardOffset,Socket,.83*Near);
            const V Face=(EyePos-Pos).GetSafeNormal();
            const double Scale=ReadWidth*(1.-.57*Near)/410.;
            const FTransform End(FRotationMatrix::MakeFromXZ(Face,U).ToQuat(),Pos+Face*1.35,V(Scale));
            FTransform Pose;
            Pose.Blend(PullStart,End,t);
            P->SetWorldTransform(Pose);
            P->SetTintColorAndOpacity(C::White);
            P->SetVisibility(true);
        }
    }
    if(!bXR){
        if(Held>=0&&Valid&&!bDissolving)HandTarget=FilteredPinch;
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
        Locked&&Selected==1?TEXT("雷未解锁 · 需累计闪避 5 次"):
        Locked&&Selected==2?TEXT("火未解锁 · 单局达到 10 次 Perfect"):
        Locked?TEXT("水未解锁 · 两关得分均需达标"):
        Held>=0?(bDropReady?TEXT("已对准 · 松开或稍停即可装备"):
            !HasWrist?TEXT("请将左腕抬入视野"):Hands?TEXT("靠近左腕光圈，稍停即可装备"):TEXT("放到左腕光圈内松开")):
        InfoTime>0&&bSaveFailed?TEXT("保存失败，未更换印记"):InfoTime>0?TEXT("尚未解锁，请先完成任务"):bXR?TEXT("右手捏住卡牌，靠近左腕光圈"):TEXT("按住卡牌，拖到左腕光圈内松开");
    if(Prompt!=Hint)
    {
        Prompt=Hint;
        DeckHeader->RequestRedraw();
    }
    if(Dissolve>=JXImprintFlow::Duration)CloseImprints(false);
}
