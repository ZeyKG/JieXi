#include "JXWallConcert.h"
#include "JXXRInteraction.h"
#include "JXFractureRoom.h"
#include "JXGloveTracking.h"
#include "WristUI/JXWristUI.h"
#include "WristUI/PosterGrid.h"
#include "Components/WidgetComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HeadMountedDisplayFunctionLibrary.h"
#include "Misc/App.h"
#include "Widgets/SLeafWidget.h"

// One transient lesson, no track, score, progress writes or encounter actors.
struct FJXPractice
{
    enum class EStep : uint8 { Loading, Wall, Single, Double, Guard, Wrist, Vitals, Done, Failed };
    EStep Step=EStep::Loading;
    int32 ReturnSong=INDEX_NONE;
    int32 Hands=0, Hover=-1, Pressed=-1, Armed[2]={-1,-1};
    float Age=0, Brace=0, Feedback=0;
    bool Prepared=false, Anchored=false, SawDeck=false, Touched[2]={};
    FVector Front=FVector::ForwardVector;
    using FReach=FJXGloveTracking::FReach;
    FReach Reach[2];

    void ResetInput()
    {
        Hover=Pressed=Armed[0]=Armed[1]=-1;
        Touched[0]=Touched[1]=false;
        Reach[0]=Reach[1]=FReach();
        Brace=0;
        Anchored=false;
    }

    void Enter(EStep Next)
    {
        static const TCHAR* Names[]={TEXT("Loading"),TEXT("Wall"),TEXT("Single"),TEXT("Double"),TEXT("Guard"),
            TEXT("Wrist"),TEXT("Vitals"),TEXT("Done"),TEXT("Failed")};
        Step=Next;
        Age=Feedback=0;
        Hands=0;
        SawDeck=false;
        ResetInput();
        UE_LOG(LogTemp,Display,TEXT("JX_COACH step=%s"),Names[uint8(Next)]);
    }
    bool Interactive() const {return Step==EStep::Vitals||Step==EStep::Done||Step==EStep::Failed;}
    float RowY() const {return Step==EStep::Done?575.f:650.f;}
    int32 Cell(const FVector& Local) const
    {
        if(!Interactive() || FMath::Abs(Local.Z+RowY()-440.)>68.)return -1;
        if(Step!=EStep::Done)return FMath::Abs(Local.Y)<240.?1:-1;
        if(FMath::Abs(FMath::Abs(Local.Y)-290.)>207.)return -1;
        return Local.Y<0?1:0;
    }

    int32 ReadAction(APlayerController& PC,const UWidgetComponent& Board,bool XR)
    {
        const auto& Pose=Board.GetComponentTransform();
        const FVector Normal=Board.GetForwardVector();
        int32 Action=-1;
        Hover=-1;
        if(!XR)
        {
            FVector Origin,Ray;
            if(PC.DeprojectMousePositionToWorld(Origin,Ray)&&(Ray|Normal)<-.01)
            {
                const double T=((Pose.GetLocation()-Origin)|Normal)/(Ray|Normal);
                if(T>0.)Hover=Cell(Pose.InverseTransformPosition(Origin+Ray*T));
            }
            if(PC.WasInputKeyJustPressed(EKeys::LeftMouseButton))Pressed=Hover;
            if(PC.WasInputKeyJustReleased(EKeys::LeftMouseButton))
            {
                if(Pressed==Hover)Action=Hover;
                Pressed=-1;
            }
            return Action;
        }
        for(int i=0;i<2;++i)
        {
            FXRHandTrackingState Hand;
            UHeadMountedDisplayFunctionLibrary::GetHandTrackingState(&PC,EXRSpaceType::UnrealWorldSpace,
                i?EControllerHand::Right:EControllerHand::Left,Hand);
            constexpr int Key=int(EHandKeypoint::IndexTip);
            if(!Hand.bValid||Hand.TrackingStatus!=ETrackingStatus::Tracked||!Hand.HandKeyLocations.IsValidIndex(Key)||
                Hand.HandKeyLocations[Key].ContainsNaN())
            {
                Touched[i]=false;
                Armed[i]=-1;
                continue;
            }
            const FVector Tip=Hand.HandKeyLocations[Key];
            const double Depth=(Tip-Pose.GetLocation())|Normal;
            const int Target=Depth>=-3. && Depth<13.?Cell(Pose.InverseTransformPosition(Tip)):-1;
            if(Depth>3.2)Touched[i]=false;
            if(Target<0){Armed[i]=-1;continue;}
            Hover=Target;
            if(!Touched[i]&&Depth>=2.3)Armed[i]=Target;
            if(!Touched[i]&&Depth<=1.5&&Armed[i]==Target&&Action<0)
            {
                Action=Target;
                Touched[i]=true;
                Armed[i]=-1;
            }
        }
        return Action;
    }
};

class SJXPractice final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SJXPractice) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* UI,const TSharedPtr<FJXPractice>& Data)
    {
        Owner=UI;
        Lesson=Data;
    }
    FVector2D ComputeDesiredSize(float) const override {return FVector2D(1440,880);}
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,
        FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool) const override
    {
        const auto* UI=Owner.Get();
        const auto State=Lesson.Pin();
        if(!State||!UI)return Layer;
        using E=FJXPractice::EStep;
        using C=FLinearColor;
        const auto& P=*State;
        JXPoster::FPrint Text(*UI,Geo,Out,Layer,true);
        const C White=C::White, Blue=Text.Blue;
        const TCHAR* Return=P.ReturnSong==INDEX_NONE?TEXT("返回选曲"):TEXT("返回规则");
        auto Action=[&](int Id,float X,const TCHAR* Label)
        {
            const bool Focus=P.Hover==Id;
            Text.Type(Label,X,P.RowY(),Focus?53:47,Focus?White:Id?Blue:Text.Hot,.5,385);
        };
        auto Center=[&](const TCHAR* Title,const TCHAR* Sub)
        {
            Text.Type(Title,720,232,82,White,.5,1240);
            Text.Type(Sub,720,379,43,Text.Soft,.5,1300);
        };
        if(P.Step==E::Failed)
        {
            Center(TEXT("林地未能载入"),TEXT("请返回后重新进入教学"));
            Action(1,720,Return);
        }
        else if(P.Step==E::Loading)
            Center(TEXT("动作教学"),TEXT("正在载入林地"));
        else if(P.Step==E::Done)
        {
            Center(TEXT("练习完成"),TEXT("白圈单拳     黄圈双拳     蓝圈防御"));
            Action(0,430,TEXT("再练一次"));
            Action(1,1010,Return);
        }
        else
        {
            const bool Success=P.Feedback>0;
            const bool Ring=P.Step>=E::Single&&P.Step<=E::Guard;
            const C Color=P.Step==E::Double?C::FromSRGBColor(FColor(255,253,141)):
                P.Step==E::Guard?C::FromSRGBColor(FColor(121,172,214)):White;
            const TCHAR* Title=TEXT("");
            const TCHAR* Hint=TEXT("");
            switch(P.Step)
            {
            case E::Wall:
                Title=TEXT("打破墙体");
                Hint=TEXT("面向任意虚拟墙，向前出一拳");
                break;
            case E::Single:
                Title=TEXT("白圈   单拳");
                Hint=TEXT("看向白圈，任意一手向前出拳");
                break;
            case E::Double:
                Title=TEXT("黄圈   双拳");
                Hint=P.Hands==1?TEXT("左拳已命中，再出右拳"):P.Hands==2?TEXT("右拳已命中，再出左拳"):
                    TEXT("左右手各向前出一拳，顺序不限");
                break;
            case E::Guard:
                Title=TEXT("蓝圈   防御");
                Hint=TEXT("双拳竖起并靠拢，举到面前保持片刻");
                break;
            case E::Wrist:
                Title=TEXT("左腕   设置与印记");
                Hint=TEXT("用右手食指点左手背的六瓣图标");
                break;
            case E::Vitals:
                Title=TEXT("右腕   血量与得分");
                Hint=TEXT("翻看右前臂内侧，菱形是血量，下方是得分");
                break;
            default:break;
            }
            Text.Type(FString::Printf(TEXT("%02d"),int(P.Step)),123,139,108,Blue,0,210);
            Text.Type(Title,391,93,54,Color,0,930);
            Text.Type(Hint,391,185,37,White,0,953);
            if(Ring)
            {
                auto Circle=[&](float R,float Weight,float Alpha)
                {
                    TArray<FVector2f> Points;
                    Points.Reserve(97);
                    for(int i=0;i<=96;++i)
                    {
                        const float Angle=UE_TWO_PI*i/96.f;
                        Points.Emplace(720+R*FMath::Cos(Angle),440+R*FMath::Sin(Angle));
                    }
                    FSlateDrawElement::MakeLines(Out,++Layer,Geo.ToPaintGeometry(),Points,ESlateDrawEffect::None,
                        Color.CopyWithNewOpacity(Alpha),true,Weight);
                };
                const float Pulse=FMath::Frac(P.Age*.58f);
                Circle(102.f,8.f,1.f);
                if(!Success)Circle(160.f-Pulse*58.f,3.f,FMath::Sin(UE_PI*Pulse)*.9f);
            }
            if(Success)
                Text.Type(P.Step==E::Wall?TEXT("墙体已击破"):P.Step==E::Guard?TEXT("防御成功"):TEXT("命中"),
                    720,681,49,White,.5,740);
            else if(P.Step==E::Wrist)
            {
                Text.Type(TEXT("打开「拳套印记」"),720,377,57,White,.5,1100);
                Text.Type(TEXT("抽出已解锁的卡，放入左腕内侧光圈后松手"),720,476,36,Text.Soft,.5,1280);
                Text.Type(TEXT("也可以只查看卡牌，返回后点「继续」"),720,569,33,Blue,.5,1210);
            }
            else if(P.Step==E::Vitals)
            {
                Text.Type(TEXT("右臂背面显示乐曲进度"),720,363,42,White,.5,1210);
                Text.Type(TEXT("左腕设置可随时退出教学"),720,469,35,Text.Soft,.5,1130);
                Action(1,720,TEXT("已了解"));
            }
        }
        return Layer;
    }
private:
    TWeakObjectPtr<AJXWristUI> Owner;
    TWeakPtr<FJXPractice> Lesson;
};

void AJXWallConcert::BeginPractice()
{
    if(!WristUI||!Room||(State!=EState::Rules&&State!=EState::Songs))return;
    const int32 Previous=State==EState::Rules?Song:INDEX_NONE;
    WristUI->Dismiss();
    Menu();
    Practice=MakeShared<FJXPractice>();
    Practice->ReturnSong=Previous;
    State=EState::Practice;
    Song=0;
    bResultsPointer=false;
    RoomFrame=Room->GetComponentTransform();
    if(!PracticeBoard)
    {
        PracticeBoard=NewObject<UWidgetComponent>(this,TEXT("PracticeBoard"));
        PracticeBoard->SetupAttachment(GetRootComponent());
        PracticeBoard->SetDrawSize(FVector2D(1440,880));
        PracticeBoard->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        PracticeBoard->SetCastShadow(false);
        PracticeBoard->SetBlendMode(EWidgetBlendMode::Transparent);
        PracticeBoard->SetBackgroundColor(FLinearColor::Transparent);
        PracticeBoard->SetTranslucentSortPriority(201);
        PracticeBoard->SetManuallyRedraw(true);
        PracticeBoard->SetVisibility(false);
        PracticeBoard->RegisterComponent();
    }
    PracticeBoard->SetSlateWidget(SNew(SJXPractice,WristUI.Get(),Practice));
    PlayUISound(EJXUISound::Accept);

    // The grove's authored view looks down +Y. Only change the runtime instance.
    const FTransform Grove(RoomFrame.GetRotation()*FRotator(0,-90,0).Quaternion(),
        RoomFrame.TransformPosition(FVector(0,0,80)));
    ULevelStreamingDynamic::FLoadLevelInstanceParams Params(GetWorld(),
        TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorGrove"),Grove);
    Params.bInitiallyVisible=false;
    Params.bLoadAsTempPackage=true;
    bool Loaded=false;
    Stream=ULevelStreamingDynamic::LoadLevelInstance(Params,Loaded);
    Practice->Enter(Loaded&&Stream?FJXPractice::EStep::Loading:FJXPractice::EStep::Failed);
}

void AJXWallConcert::EndPractice()
{
    if(State!=EState::Practice||!Practice)return;
    const int32 Previous=Practice->ReturnSong;
    WristUI->Dismiss();
    Menu();
    if(Previous!=INDEX_NONE&&SelectTrack(Previous))RequestRound();
    PlayUISound(EJXUISound::Back);
    UE_LOG(LogTemp,Display,TEXT("JX_COACH leave song=%d rules=%d"),Previous,State==EState::Rules);
}

bool AJXWallConcert::PracticePointer() const
{
    return Practice&&(Practice->Interactive()||Practice->Step==FJXPractice::EStep::Wrist);
}

bool AJXWallConcert::PracticeAllowsPunch() const
{
    using E=FJXPractice::EStep;
    return Practice&&Practice->Step>=E::Wall&&Practice->Step<=E::Double&&Practice->Feedback<=0&&
        Practice->Anchored&&Practice->Age>.2f;
}

void AJXWallConcert::PracticePunch(int32 Hand,const FVector& Direction)
{
    using E=FJXPractice::EStep;
    auto& P=*Practice;
    // The wall step is advanced only by the subsequent room-surface collision.
    if(P.Step==E::Wall||(Direction|P.Front)<.72)return;
    P.Hands|=1<<Hand;
    if(P.Step==E::Single || P.Hands==3)P.Feedback=.82f;
    else PlayUISound(EJXUISound::Click);
    UE_LOG(LogTemp,Display,TEXT("JX_COACH punch hand=%d mask=%d"),Hand,P.Hands);
}

void AJXWallConcert::TickPractice(APlayerController& PC,float Dt)
{
    if(!Practice||!PracticeBoard||!WristUI)return;
    using E=FJXPractice::EStep;
    auto& P=*Practice;
    const bool XR=WristUI->bXR;
    if(P.Step==E::Wrist&&WristUI->bDeckOpen)P.SawDeck=true;
    if(WristCapturesInput()||(XR&&!FApp::HasVRFocus()))
    {
        PracticeBoard->SetVisibility(false);
        P.ResetInput();
        return;
    }
    P.Age+=Dt;
    if(P.Step==E::Loading)
    {
        if(!Stream||Stream->GetLevelStreamingState()==ELevelStreamingState::FailedToLoad||P.Age>35.f)
            P.Enter(E::Failed);
        else if(ULevel* Level=Stream->GetLoadedLevel())
        {
            if(!P.Prepared)
            {
                int32 Hidden=0;
                for(AActor* A:Level->Actors)
                {
                    if(!IsValid(A))continue;
                    A->SetActorEnableCollision(false);
                    if(A->ActorHasTag(TEXT("JX_PreviewReality"))||A->ActorHasTag(TEXT("JX_PortalReferenceFrame")))
                    {
                        A->SetActorHiddenInGame(true);
                        ++Hidden;
                        continue;
                    }
                    // Only tone down the streamed amber sky and its local lights, never the
                    // headset image, world-space lettering, or the original level assets.
                    if(auto* Light=A->FindComponentByClass<ULightComponent>())
                        Light->SetIntensity(Light->Intensity*.42f);
                    if(auto* Mesh=A->FindComponentByClass<UStaticMeshComponent>())
                    {
                        auto* Source=Mesh->GetMaterial(0);
                        float Brightness=1.f;
                        if(Source&&Source->GetFName()==TEXT("M_Flowmap_Inst_06")&&
                            Source->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Brightness")),Brightness))
                        {
                            if(auto* Sky=Mesh->CreateDynamicMaterialInstance(0,Source))
                                Sky->SetScalarParameterValue(TEXT("Brightness"),Brightness*.27f);
                        }
                    }
                }
                P.Prepared=true;
                Stream->SetShouldBeVisible(true);
                UE_LOG(LogTemp,Display,TEXT("JX_COACH grove=%s previewHidden=%d"),*Level->GetPathName(),Hidden);
            }
            if(Stream->IsLevelVisible())P.Enter(E::Wall);
        }
    }
    else if(P.Feedback>0)
    {
        P.Feedback-=FMath::Min(Dt,.1f);
        if(P.Feedback<=0)
        {
            PlayUISound(EJXUISound::Accept);
            P.Enter(P.Step==E::Wall?E::Single:P.Step==E::Single?E::Double:P.Step==E::Double?E::Guard:E::Wrist);
        }
    }
    else if(P.Step==E::Wall&&Room->GetStruckShardCount()>0)
    {
        int32 Front=0,Roof=0;
        Room->OpenFrontView(Front,Roof);
        UE_LOG(LogTemp,Display,TEXT("JX_COACH broken=%d front=%d roof=%d"),Room->GetStruckShardCount(),Front,Roof);
        P.Feedback=1.15f;
    }
    else if(P.Step==E::Guard)
    {
        const bool Held=bGuardPoseRaised||(!XR&&bDesktopSpaceGuardHeld);
        P.Brace=Held?P.Brace+FMath::Min(Dt,.08f):0;
        if(P.Brace>=.22f)P.Feedback=.88f;
    }
    else if(P.Step==E::Wrist&&P.SawDeck)
        P.Enter(E::Vitals);

    FVector Eye;
    FRotator View;
    PC.GetPlayerViewPoint(Eye,View);
    if(!P.Anchored||!XR)
    {
        P.Front=View.Vector();
        const FVector Up=XR?FVector::UpVector:View.Quaternion().GetUpVector();
        const double D=XR?(P.Interactive()?49.:105.):54.;
        const double Scale=XR?D*.00093*JXXRInteraction::TextScale:D*FMath::Min(1.33*WristUI->DesktopFit/1440.,1.75*WristUI->TanHalfHeight/880.);
        PracticeBoard->SetWorldTransform(FTransform(FRotationMatrix::MakeFromXZ(-P.Front,Up).ToQuat(),
            Eye+P.Front*D,FVector(Scale)));
        P.Anchored=true;
    }
    PracticeBoard->SetVisibility(true);
    PracticeBoard->SetTintColorAndOpacity(FLinearColor(1,1,1,FMath::SmoothStep(0.f,.39f,P.Age)));

    // This local detector is confined to the untimed lesson. It feeds the same hand-indexed
    // projectile path as an external XR input adapter without awarding hits or unlocks.
    if(UsesGloveAim()&&GloveTracking&&PracticeAllowsPunch())
    {
        for(int Side=0;Side<2;++Side)
        {
            if(bGuardPoseRaised||!GloveTracking->IsFresh(Side))
            {
                P.Reach[Side]={};
                continue;
            }
            const double Cm=((GloveTracking->Wrist[Side]-Eye)|View.Vector())/GloveTracking->UnitsPerCm;
            if(P.Reach[Side].Strike(Cm,Dt))FireShotAt(Playhead,View.Vector(),-1.,Side);
        }
    }
    // Static instructions need no continuous render-target updates.
    if(P.Age<.5f || P.Feedback>0 || (P.Step>=E::Single&&P.Step<=E::Guard))
        PracticeBoard->RequestRedraw();
    if(!P.Interactive()||P.Age<.32f)return;
    const int32 LastHover=P.Hover;
    int32 Action=P.ReadAction(PC,*PracticeBoard,XR);
    if(!XR && WristUI)
    {
        using Route=AJXWristUI::EPress;
        if(Action>=0)
        {
            const FVector Local(0.,P.Step==E::Done?(Action?-290.:290.):0.,440.-P.RowY());
            WristUI->RequestPress(Route::Tutorial,Action,PracticeBoard->GetComponentTransform().TransformPosition(Local),int32(P.Step));
        }
        Action=WristUI->Contact(Route::Tutorial,int32(P.Step));
    }
    if(P.Hover!=LastHover)PracticeBoard->RequestRedraw();
    if(Action<0)return;
    if(P.Step==E::Vitals)
    {
        P.Enter(E::Done);
        PlayUISound(EJXUISound::Accept);
    }
    else if(P.Step==E::Done&&Action==0)
    {
        ClearOutgoingShots();
        Room->ResetWalls();
        P.Enter(E::Wall);
        PlayUISound(EJXUISound::Click);
    }
    else EndPractice();
}

