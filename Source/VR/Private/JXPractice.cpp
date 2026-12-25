#include "JXWallConcert.h"
#include "JXXRInteraction.h"
#include "JXFractureRoom.h"
#include "WristUI/JXWristUI.h"
#include "WristUI/AttackGuide.h"
#include "WristUI/PosterGrid.h"
#include "Components/WidgetComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Widgets/SLeafWidget.h"

// One transient lesson, no track, score, progress writes or encounter actors.
struct FJXPractice
{
    enum class EStep : uint8 { Loading, Wall, Single, Double, Guard, Wrist, Vitals, Done, Failed };
    EStep Step=EStep::Loading;
    const FJXAttackGuide* Guide=nullptr;
    int32 ReturnSong=INDEX_NONE;
    TFunction<void()> RestoreSelection;
    int32 Hands=0, Hover=-1, Pressed=-1;
    float Age=0, Brace=0, Feedback=0;
    bool Prepared=false, Anchored=false, SawDeck=false;
    FVector Front=FVector::ForwardVector;

    void ResetInput()
    {
        Hover=Pressed=-1;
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

    int32 ReadMouseAction(APlayerController& PC,const UWidgetComponent& Board)
    {
        const auto& Pose=Board.GetComponentTransform();
        const FVector Normal=Board.GetForwardVector();
        int32 Action=-1;
        Hover=-1;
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
        if(!State||!UI||!State->Guide)return Layer;
        using E=FJXPractice::EStep;
        using C=FLinearColor;
        const auto& P=*State;
        const auto& Guide=*P.Guide;
        JXPoster::FPrint Text(*UI,Geo,Out,Layer);
        const C White=Text.Ink, Accent=Text.Accent;
        const TCHAR* Return=P.ReturnSong==INDEX_NONE?TEXT("返回选曲"):TEXT("返回规则");
        auto Action=[&](int Id,float X,const TCHAR* Label)
        {
            const bool Focus=P.Hover==Id;
            const float W=P.Step==E::Done?404.f:470.f;
            const auto Tint=Text.Button(X-W*.5f,P.RowY()-62,W,124,Id==0||P.Step==E::Vitals,
                Focus,P.Pressed==Id);
            Text.Type(Label,X-W*.5f+42,P.RowY(),39,Tint,0,W-121);
        };
        auto Center=[&](const TCHAR* Title,const FString& Sub)
        {
            Text.Panel(133,51,1174,P.Step==E::Loading?500:735,52);
            Text.Center(BWKit::Brand,386,126,378,46,C::White);
            Text.Eng(TEXT("PRACTICE"),1242,126,14,Text.Soft,1.f,1.8f);
            Text.Type(Title,720,251,66,White,.5,1030);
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
            Center(TEXT("练习完成"),FString::Printf(TEXT("白圈%s     黄圈%s     蓝圈防御"),Guide.Single,Guide.Pair));
            Action(0,430,TEXT("再练一次"));
            Action(1,1010,Return);
        }
        else
        {
            const bool Success=P.Feedback>0;
            const bool Ring=P.Step>=E::Single&&P.Step<=E::Guard;
            const C Color=P.Step==E::Double?C::FromSRGBColor(FColor(255,253,141)):
                P.Step==E::Guard?C::FromSRGBColor(FColor(121,172,214)):White;
            FString Title,Hint;
            switch(P.Step)
            {
            case E::Wall:
                Title=TEXT("打破墙体");
                Hint=Guide.bFists?TEXT("面向正前方，原地向前出拳"):Guide.BreakWall;
                break;
            case E::Single:
                Title=FString(TEXT("白圈   "))+Guide.Single;
                Hint=FString(TEXT("看向白圈，"))+(Guide.bFists?TEXT("任意一手向前出拳"):Guide.SingleHint);
                break;
            case E::Double:
                Title=FString(TEXT("黄圈   "))+Guide.Pair;
                if(Guide.bFists)
                    Hint=P.Hands==1?TEXT("左拳已命中，再出右拳"):P.Hands==2?TEXT("右拳已命中，再出左拳"):
                        TEXT("左右手各向前出一拳，顺序不限");
                else if(P.Hands==1||P.Hands==2)
                    Hint=FString(P.Hands==1?TEXT("左手已命中，"):TEXT("右手已命中，"))+Guide.FollowUp;
                else Hint=FString(Guide.PairHint)+TEXT("，顺序不限");
                break;
            case E::Guard:
                Title=TEXT("蓝圈   防御");
                Hint=PLATFORM_ANDROID?TEXT("双手握拳举到面前，手背向外，拳心朝自己"):TEXT("双拳竖起并靠拢，举到面前保持片刻");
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
            // A shallow header leaves the live action rings and targets clear.
            Text.Panel(66,13,1308,244,47);
            Text.Led(BWKit::Pad(int(P.Step)),202,135,86,Accent,.5f,.2f,189);
            Text.Box(340,61,2,146,1,Text.Muted);
            Text.Type(Title,391,93,54,Color,0,930);
            Text.Type(Hint,391,185,37,White,0,953);
            if(Ring)
            {
                const float Pulse=FMath::Frac(P.Age*.58f);
                Text.Center(BWKit::PulseShadow,720,440,535,535,C::White.CopyWithNewOpacity(.7f));
                Text.Circle(720,440,102,0,Color);
                if(!Success)Text.Circle(720,440,160.f-Pulse*58.f,1,
                    Color.CopyWithNewOpacity(FMath::Sin(UE_PI*Pulse)*.9f));
            }
            if(Success)Text.Panel(484,627,472,108,42,.45f);
            if(Success)
                Text.Type(P.Step==E::Wall?TEXT("墙体已击破"):P.Step==E::Guard?TEXT("防御成功"):TEXT("命中"),
                    720,681,49,White,.5,740);
            else if(P.Step==E::Wrist)
            {
                Text.Panel(114,288,1212,379,50);
                Text.Type(TEXT("打开「拳套印记」"),720,377,57,White,.5,1100);
                Text.Type(TEXT("抽出已解锁的卡，放入左腕内侧光圈后松手"),720,476,36,Text.Soft,.5,1280);
                Text.Type(TEXT("也可以只查看卡牌，返回后点「继续」"),720,569,33,Accent,.5,1210);
            }
            else if(P.Step==E::Vitals)
            {
                Text.Panel(114,284,1212,274,46);
                Text.Type(TEXT("右臂背面显示乐曲进度"),720,363,42,White,.5,1210);
                Text.Type(TEXT("左腕设置可随时退出教学"),720,469,35,Text.Soft,.5,1130);
                Action(1,720,TEXT("已了解"));
            }
        }
        if(P.Interactive())UI->DrawPanelTouches(Text);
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
    // Keep the already analysed track, exact difficulty and timing edits.
    // Reloading from a song number alone loses a custom WAV or hard chart.
    if(QueueRoomEntry(true))return;
    const auto StartFront=LockedFront;
    auto Lesson=MakeShared<FJXPractice>();
    if(Previous!=INDEX_NONE)
        Lesson->RestoreSelection=[this,Previous,StartFront,AudioData=Track,Chart=MoveTemp(Notes),
            Beats=MoveTemp(ManualBeats),Preset=PulsePreset,Hard=bPulseHard,
            Gate=bRiftRound,Personal=bPlayerCharts]() mutable
        {
            Song=Previous;
            Track=MoveTemp(AudioData);
            Notes=MoveTemp(Chart);
            ManualBeats=MoveTemp(Beats);
            PulsePreset=Preset;
            bPulseHard=Hard;
            bPlayerCharts=Personal;
            bRiftRound=Gate;
            LockedFront=StartFront;
            State=EState::Rules;
            MouseEdges.Reset();
            UE_LOG(LogTemp,Display,TEXT("JX_FIXED rules song=%d previousRun=%u restore=1"),Song,PlaybackRun);
        };
    WristUI->Dismiss();
    Menu();
    LockedFront=StartFront;
    Practice=MoveTemp(Lesson);
    Practice->ReturnSong=Previous;
    State=EState::Practice;
    Song=0;
    Practice->Guide=&AttackGuide();
    bResultsPointer=false;
    RoomFrame=StageFrame();
    if(RoundFront())Room->SetAstralFractureEnabled(true);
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
        BWKit::InstallPass(PracticeBoard);
    }
    PracticeBoard->SetSlateWidget(SNew(SJXPractice,WristUI.Get(),Practice));
    PlayUISound(EJXUISound::Accept);

    // The grove's authored view looks down +Y. Only change the runtime instance.
    const FTransform Grove(RoomFrame.GetRotation()*FRotator(0,-90,0).Quaternion(),
        RoomFrame.TransformPosition(FVector(0,0,RoundFront()?-16.:80.)));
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
    auto Restore=MoveTemp(Practice->RestoreSelection);
    WristUI->Dismiss();
    Menu();
    if(Restore)Restore();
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
    // The player can change imprints from the wrist during a lesson.
    const auto* Guide=&AttackGuide();
    if(P.Guide!=Guide)
    {
        P.Guide=Guide;
        PracticeBoard->RequestRedraw();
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
                // Leave the instance loaded but completely hidden up to the first wall hit.
                UE_LOG(LogTemp,Display,TEXT("JX_COACH grove=%s previewHidden=%d"),*Level->GetPathName(),Hidden);
            }
            UE_LOG(LogTemp,Display,TEXT("JX_COACH waitingWall visible=%d passthrough=%d z=%.1f"),
                int32(Stream->IsLevelVisible()),int32(bMobileCamera),Stream->LevelTransform.GetLocation().Z);
            P.Enter(E::Wall);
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
        // The tracked lesson already opened the same connected rip as a
        // song at the actual point of contact. No second rectangular cut.
        if(!RoundFront())Room->OpenFrontView(Front,Roof);
        if(Stream)Stream->SetShouldBeVisible(true);
        if(RoundFront())
        {
            UE_LOG(LogTemp,Display,TEXT("JX_COACH broken=%d spatial=1"),Room->GetStruckShardCount());
        }
        else
        {
            UE_LOG(LogTemp,Display,TEXT("JX_COACH broken=%d front=%d roof=%d"),Room->GetStruckShardCount(),Front,Roof);
        }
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
        // A newly anchored lesson must not inherit a touch from the wrist
        // menu or a pinch that dismissed the previous step.
        if(XR)WristUI->ResetPanelTouches();
        const auto* Frame=RoundFront();
        if(Frame)Eye=Frame->GetLocation();
        P.Front=Frame?Frame->GetUnitAxis(EAxis::X):XR&&P.Interactive()?JXPanelTouch::Facing(View.Vector()):View.Vector();
        const FVector Up=XR?FVector::UpVector:View.Quaternion().GetUpVector();
        const double D=XR?(P.Interactive()?JXPanelTouch::PanelDepthCm:122.):54.;
        // Keep the original 1440 x 880 action grid also used by Cell().
        const double Scale=XR?D*JXPanelTouch::PanelWidthCm/(1440.*JXPanelTouch::PanelDepthCm):
            D*FMath::Min(1.33*WristUI->DesktopFit/1440.,1.75*WristUI->TanHalfHeight/880.);
        PracticeBoard->SetWorldTransform(FTransform(FRotationMatrix::MakeFromXZ(-P.Front,Up).ToQuat(),
            Eye+P.Front*D-Up*(XR&&P.Interactive()?5.:0.),FVector(Scale)));
        P.Anchored=true;
    }
    PracticeBoard->SetVisibility(true);
    PracticeBoard->SetTintColorAndOpacity(FLinearColor(1,1,1,FMath::SmoothStep(0.f,.39f,P.Age)));

    // UpdatePlayerPresentation routes the same gestures here and in scored rounds.
    // Static instructions need no continuous render-target updates.
    if(P.Age<.5f || P.Feedback>0 || (P.Step>=E::Single&&P.Step<=E::Guard))
        PracticeBoard->RequestRedraw();
    if(!P.Interactive()||P.Age<.32f)return;
    const int32 LastHover=P.Hover,LastPressed=P.Pressed;
    int32 Action=INDEX_NONE;
    if(XR)
    {
        // The wrist has already sampled the visible hands in this frame.
        // No touch targets are active in punch, guard or imprint drills.
        const FTransform& Pose=PracticeBoard->GetComponentTransform();
        P.Hover=P.Pressed=INDEX_NONE;
        Action=WristUI->TouchPanel(Pose,Dt,[&](FVector WorldPoint){
            return P.Cell(Pose.InverseTransformPosition(WorldPoint));
        },P.Hover,P.Pressed,PracticeBoard->GetDrawSize());
        if(WristUI->bPanelCursorDirty)
        {
            PracticeBoard->RequestRedraw();
            WristUI->bPanelCursorDirty=false;
        }
    }
    else
    {
        Action=P.ReadMouseAction(PC,*PracticeBoard);
        using Route=AJXWristUI::EPress;
        if(Action>=0)
        {
            const FVector Local(0.,P.Step==E::Done?(Action?-290.:290.):0.,440.-P.RowY());
            WristUI->RequestPress(Route::Tutorial,Action,PracticeBoard->GetComponentTransform().TransformPosition(Local),int32(P.Step));
        }
        Action=WristUI->Contact(Route::Tutorial,int32(P.Step));
    }
    if(P.Hover!=LastHover||P.Pressed!=LastPressed)PracticeBoard->RequestRedraw();
    if(Action<0)return;
    if(P.Step==E::Vitals)
    {
        P.Enter(E::Done);
        PlayUISound(EJXUISound::Accept);
    }
    else if(P.Step==E::Done&&Action==0)
    {
        ClearOutgoingShots();
        if(Stream)Stream->SetShouldBeVisible(false);
        Room->ResetWalls();
        P.Enter(E::Wall);
        PlayUISound(EJXUISound::Click);
    }
    else EndPractice();
}

