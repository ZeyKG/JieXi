#include "JXWristUI.h"
#include "../JXXRInteraction.h"
#include "PosterGrid.h"
#include "JXWallConcert.h"
#include "JXWallAudio.h"
#include "JXPulseLibrary.h"
#include "Algo/BinarySearch.h"
#include "Components/WidgetComponent.h"
#include "GameFramework/PlayerController.h"
#include "HeadMountedDisplayFunctionLibrary.h"
#include "Widgets/SLeafWidget.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Misc/App.h"
#include "Misc/Paths.h"

// Shared typographic grid for the live analysis and the playable chart.
// The page has no backing quad. A control's whole cell accepts touch, not
// just the ink of its label. All distances outside the page are in cm.
class SJXImportPage final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SJXImportPage) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, AJXWristUI* InOwner){ Owner=InOwner; }
    static constexpr int Width=1440, Height=880;
    enum class EPhase : uint8 { Library, Analyze, Ready, Empty, Fixed, EditorList, History };
    enum ECell { Back, Listen, Adjust, Begin, Earlier, Reset, Later, Done, Normal, Hard, Row1, Row2, Row3, Import,
        FixedNormal, FixedHard, Edit1, Edit2, Edit3, Edit4, Edit5, Hard1, Hard2, Hard3, Hard4, Hard5, Punch, Pair, Guard, Count };
    struct FCell
    {
        int X,Y,W,H;
        bool Contains(FVector2D P) const
        {
            return FMath::Abs(P.X-X)<W*.5 && FMath::Abs(P.Y-Y)<H*.5;
        }
    };
    inline static constexpr FCell Cells[Count]={
        {222,739,308,134},{579,739,342,134},{892,739,218,134},{1211,739,340,146},
        {222,739,308,134},{563,739,299,134},{891,739,304,134},{1222,739,304,134},
        {239,569,344,132},{616,569,344,132},
        {720,260,1300,132},{720,412,1300,132},{720,564,1300,132},
        {1070,739,594,138},
        {412,437,501,166},{1028,437,501,166},
        {835,192,326,92},{835,298,326,92},{835,404,326,92},{835,510,326,92},{835,616,326,92},
        {1195,192,326,92},{1195,298,326,92},{1195,404,326,92},{1195,510,326,92},{1195,616,326,92},
        {1115,290,466,112},{1115,410,466,112},{1115,530,466,112}
    };
    EPhase Phase=EPhase::Analyze;
    TArray<FJXPlayResult> Rows;
    int32 PageNumber=0, Pages=1, Plays=0;
    FString TrackName,Number,Error,Credit;
    bool bHard=false,bPlayerCharts=false;
    int32 Totals[3]={};
    int32 OffsetMs=0, Progress=0;
    bool bAdjusting=false,bPreview=false,bHasTempo=false;
    float Age=0.f,StageAge=0.f,Flash=0.f;
    int Hover=-1,Pressed=-1,Armed[2]={-1,-1};
    bool Touched[2]={};
    float Emphasis[Count]={};
    double LastOffset=DBL_MAX;
    TWeakObjectPtr<AJXWristUI> Owner;

    void ClearInput()
    {
        Pressed=Hover=Armed[0]=Armed[1]=-1;
        Touched[0]=Touched[1]=false;
        FMemory::Memzero(Emphasis);
    }
    int CellAt(FVector2D Pixel) const
    {
        if(Phase==EPhase::History)
        {
            if(PageNumber>0 && Cells[Listen].Contains(Pixel))return Listen;
            if(PageNumber+1<Pages && Cells[Begin].Contains(Pixel))return Begin;
        }
        if(Phase==EPhase::Library)
        {
            for(int I=Row1;I<=Import;++I)if(Cells[I].Contains(Pixel))return I;
        }
        if(Phase==EPhase::EditorList)
            for(int I=Edit1;I<=Hard5;++I)if(Cells[I].Contains(Pixel))return I;
        if(Phase==EPhase::Fixed)
            for(ECell Id:{Begin,FixedNormal,FixedHard})if(Cells[Id].Contains(Pixel))return Id;
        if(Phase!=EPhase::Ready)return Cells[Back].Contains(Pixel)?Back:-1;
        for(int I=bAdjusting?Earlier:Back;I<=(bAdjusting?Done:Begin);++I)
            if(Cells[I].Contains(Pixel))return I;
        if(!bAdjusting)for(ECell Id : {Normal,Hard,Punch,Pair,Guard})
            if(Cells[Id].Contains(Pixel))return Id;
        // No hit in the spaces between cells.
        return -1;
    }

    FVector2D ComputeDesiredSize(float) const override {return FVector2D(Width,Height);}
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,
        FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool) const override
    {
        const auto* UI=Owner.Get();
        if(!UI)return Layer;
        using C=FLinearColor;
        const JXPoster::FPrint Print(*UI,Geo,Out,Layer,UI->bXR);
        const auto& Ink=Print.Ink;
        const auto& Blue=Print.Blue;
        const auto& Hot=Print.Hot;
        const auto& Soft=Print.Soft;
        auto Type=[&](const FString& Text,double X,double Y,int32 Size,C Tint,double Align,double MaxW)
        {
            Print.Type(Text,X,Y,Size,Tint,Align,MaxW);
        };
        // Identical left margin and baseline on both pages prevent the song
        // from moving as asynchronous analysis finishes.
        if(Phase!=EPhase::Library && Phase!=EPhase::EditorList && Phase!=EPhase::History)
        {
            Type(TrackName,78,103,64,Ink,0.,Credit.IsEmpty()?1284.:710.);
            Type(Credit,1340,108,34,Soft,1.,540.);
        }
        const float Fade=FMath::SmoothStep(.0f,.40f,StageAge);
        auto Reveal=[Fade](C Color){ Color.A*=Fade; return Color; };
        auto Action=[&](ECell Id,const FString& Text,bool Primary=false)
        {
            const auto Cell=Cells[Id];
            const float K=Emphasis[Id];
            const C Color=FMath::Lerp(Primary?Blue:Ink,Hot,K);
            Type(Text,Cell.X,Cell.Y-6*K,FMath::RoundToInt((Primary?53.f:39.f)*(1+.07f*K)),
                Id==Back?Color:Reveal(Color),.5,Cell.W-22.);
        };
        if(Phase==EPhase::Library)
        {
            Type(TEXT("自由选曲"),78,101,59,Ink,0.,313.);
            Type(TEXT("预置曲目"),434,109,31,Blue,0.,170.);
            Type(TEXT("艺人"),644,109,30,Soft,0.,230.);
            Type(TEXT("BPM"),1102,109,30,Soft,1.,151.);
            Type(TEXT("时长"),1340,109,30,Soft,1.,164.);
            for(int I=0;I<UE_ARRAY_COUNT(JXPulseLibrary::Songs);++I)
            {
                const auto& Song=JXPulseLibrary::Songs[I];
                const float K=Emphasis[Row1+I];
                const double Y=Cells[Row1+I].Y-5*K;
                const C Accent=Reveal(FMath::Lerp(Blue,Hot,K));
                const C Label=Reveal(FMath::Lerp(Ink,Hot,K));
                Type(FString::Printf(TEXT("%02d"),I+1),83,Y,35,Accent,0.,91.);
                Type(Song.Title,195,Y,FMath::RoundToInt(52+4*K),Label,0.,373.);
                Type(Song.Artist,644,Y,33,Reveal(Soft),0.,305.);
                Type(Song.Tempo,1102,Y,38,Accent,1.,144.);
                Type(Song.Duration,1340,Y,38,Label,1.,173.);
            }
            Action(Back,TEXT("返回选关"));
            Action(Import,TEXT("+  导入本地 WAV"),true);
            if(!Error.IsEmpty())Type(Error,718,829,29,Hot,.5,1100.);
        }
        else if(Phase==EPhase::History)
        {
            Type(TEXT("游玩记录"),78,83,54,Ink,0.,410.);
            Type(Error,720,89,27,Hot,.5,524.);
            Type(FString::Printf(TEXT("共 %d 局"),Plays),1354,89,31,Blue,1.,284.);
            if(!Plays && Error.IsEmpty())
                Type(TEXT("完成一局游戏后，成绩会保存在这里"),720,390,38,Reveal(Soft),.5,1160.);
            if(Plays)
            {
                Type(TEXT("游玩时间"),80,170,26,Soft,0.,248.);
                Type(TEXT("关卡 / 曲目"),355,170,26,Soft,0.,331.);
                Type(TEXT("难度"),755,170,26,Soft,.5,150.);
                Type(TEXT("结果"),904,170,26,Soft,.5,115.);
                Type(TEXT("得分"),1100,170,26,Soft,1.,139.);
                Type(TEXT("完美"),1183,170,26,Soft,.5,96.);
                Type(TEXT("最高连击"),1362,170,23,Soft,1.,120.);
            }
            for(int32 I=0;I<Rows.Num();++I)
            {
                const FJXPlayResult& Row=Rows[I];
                const double Y=249.+I*93.;
                Type(Row.PlayedAt,80,Y,24,Reveal(Ink),0.,242.);
                const TCHAR* Stage=Row.Stage==0?TEXT("倒悬之城"):Row.Stage==1?TEXT("天体回廊"):TEXT("自由选曲");
                Type(Stage,355,Y-17,29,Reveal(Ink),0.,305.);
                const FString Name=Row.Title.Len()>27?Row.Title.Left(12)+TEXT("…")+Row.Title.Right(7):Row.Title;
                Type(Name,355,Y+21,21,Reveal(Soft),0.,303.);
                Type(Row.bHard?TEXT("困难模式"):TEXT("普通模式"),755,Y,26,Reveal(Row.bHard?Hot:Ink),.5,153.);
                Type(Row.bVictory?TEXT("通关"):TEXT("未通关"),904,Y,26,Reveal(Row.bVictory?Blue:Soft),.5,115.);
                Type(FString::FromInt(Row.Points),1100,Y,34,Reveal(Blue),1.,139.);
                Type(FString::FromInt(Row.Perfects),1183,Y,29,Reveal(Ink),.5,112.);
                Type(FString::Printf(TEXT("×%d"),Row.BestStreak),1358,Y,30,Reveal(Blue),1.,120.);
            }
            Action(Back,TEXT("返回现实"));
            if(PageNumber>0)Action(Listen,TEXT("上一页"));
            if(Pages>1)Type(FString::Printf(TEXT("%d  /  %d"),PageNumber+1,Pages),890,739,32,Soft,.5,239.);
            if(PageNumber+1<Pages)Action(Begin,TEXT("下一页"));
        }
        else if(Phase==EPhase::EditorList)
        {
            Type(TEXT("调试音谱"),78,86,56,Ink,0.,440.);
            Type(bPlayerCharts?TEXT("个人谱    /    选择曲目与难度"):TEXT("制作谱    /    选择曲目与难度"),1340,93,30,Soft,1.,610.);
            for(int I=0;I<5;++I)
            {
                const double Y=Cells[Edit1+I].Y;
                const TCHAR* Name=I==0?TEXT("天体回廊"):I==1?TEXT("倒悬之城"):JXPulseLibrary::Songs[I-2].Title;
                Type(FString::Printf(TEXT("%02d"),I+1),83,Y,33,Blue,0.,91.);
                Type(Name,195,Y,43,Reveal(Ink),0.,446.);
                Action(ECell(Edit1+I),TEXT("普通模式"));
                Action(ECell(Hard1+I),TEXT("困难模式"));
            }
            Action(Back,TEXT("返回现实"));
            Type(Error.IsEmpty()?TEXT("各档独立保存    /    K 保存    R 返回"):Error,1340,739,30,Error.IsEmpty()?Soft:Hot,1.,912.);
        }
        else if(Phase==EPhase::Fixed)
        {
            Type(TEXT("选择难度"),720,267,32,Reveal(Soft),.5,500.);
            Action(FixedNormal,TEXT("普通模式"),!bHard);
            Action(FixedHard,TEXT("困难模式"),bHard);
            Type(TEXT("•"),Cells[bHard?FixedHard:FixedNormal].X,513,38,Reveal(Blue),.5,54.);
            Action(Back,TEXT("返回选关"));
            Action(Begin,TEXT("开始游戏"),true);
            if(!Error.IsEmpty())Type(Error,720,606,29,Hot,.5,1100.);
        }
        else if(Phase==EPhase::Analyze)
        {
            Type(FString::FromInt(Progress),72,395,247,Blue,0.,551);
            Type(TEXT("%"),660,458,90,Blue,1.,130);
            Type(TEXT("生成谱面")+FString::ChrN(1+int(Age*2.4f)%3,TEXT('.')),847,412,60,Ink,0.,528);
            Action(Back,TEXT("取消导入"));
        }
        else if(Phase==EPhase::Empty)
        {
            Type(Error.IsEmpty()?FString(TEXT("未生成可用谱面")):Error,78,417,77,Reveal(Ink),0.,1284.);
            Action(Back,TEXT("返回选曲"));
        }
        else
        {
            const FString Hero=bAdjusting?FString::Printf(TEXT("%+d"),OffsetMs):Number;
            if(bAdjusting)Type(Hero,70,357,220,Reveal(Blue),0.,730.);
            else
            {
                Type(Hero,74,331,151,Reveal(Blue),0.,525.);
                const double WidthUsed=FMath::Min(525.,double(Print.Measure->Measure(Hero,UI->LabelFont(151)).X));
                Type(bHasTempo?TEXT("BPM"):TEXT("起音排谱"),108+WidthUsed,368,43,Reveal(Soft),0.,195.);
                for(ECell Id : {Normal,Hard})
                {
                    const bool Selected=(Id==Hard)==bHard;
                    const float K=Emphasis[Id];
                    const auto& Cell=Cells[Id];
                    const C Color=FMath::Lerp(Selected?Blue:Soft,Hot,K);
                    Type(Id==Normal?TEXT("普通模式"):TEXT("困难模式"),Cell.X,Cell.Y-5*K,
                        Selected?49:40,Reveal(Color),.5,Cell.W-30.);
                    if(Selected)Type(TEXT("•"),Cell.X,Cell.Y+52,35,Reveal(Blue),.5,48.);
                }
            }
            if(bAdjusting)Type(TEXT("拍点偏移  /  ms"),83,534,49,Reveal(Soft),0.,638.);
            if(bAdjusting)
            {
                Type(TEXT("拍点校准"),900,408,66,Reveal(Ink),0.,460.);
                Action(Earlier,TEXT("- 5 ms"));
                Action(Reset,TEXT("复位"));
                Action(Later,TEXT("+ 5 ms"));
                Action(Done,TEXT("完成"),true);
            }
            else
            {
                const TCHAR* Labels[]={TEXT("单拳"),TEXT("双拳"),TEXT("防守")};
                for(int i=0;i<3;++i)
                {
                    const float K=Emphasis[Punch+i];
                    const double Y=Cells[Punch+i].Y-7*K;
                    Type(Labels[i],904,Y,44,Reveal(FMath::Lerp(Soft,Blue,K)),0.,232.);
                    Type(FString::Printf(TEXT("%02d"),Totals[i]),1340,Y,64,Reveal(Ink),1.,216.);
                }
                Action(Back,TEXT("返回选曲"));
                Action(Listen,bPreview?TEXT("停止试听"):TEXT("试听 12 秒"));
                Action(Adjust,TEXT("校准"));
                Action(Begin,TEXT("开始游戏"),true);
            }
            if(bPreview && Flash>0)
                Type(TEXT("•"),bAdjusting?837:398,739,48,C(Blue.R,Blue.G,Blue.B,Flash),.5,46.);
        }
        return Layer;
    }
};

void AJXWristUI::InitImportPage()
{
    ImportPage=NewObject<UWidgetComponent>(this,TEXT("ImportPage"));
    ImportPage->SetupAttachment(GetRootComponent());
    ImportPage->SetDrawSize(FVector2D(SJXImportPage::Width,SJXImportPage::Height));
    ImportPage->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ImportPage->SetCastShadow(false);
    ImportPage->SetBlendMode(EWidgetBlendMode::Transparent);
    ImportPage->SetBackgroundColor(FLinearColor::Transparent);
    ImportPage->SetTickableWhenPaused(true);
    ImportPage->SetManuallyRedraw(true);
    ImportPage->SetVisibility(false);
    ImportPage->RegisterComponent();
    ImportView=SNew(SJXImportPage,this);
    ImportPage->SetSlateWidget(ImportView);
}

void AJXWristUI::UpdateImportPage(APlayerController* PC,float Dt)
{
    using Page=SJXImportPage;
    auto& UI=*ImportView;
    if(bXR&&!FApp::HasVRFocus())
    {
        ImportPage->SetVisibility(false);
        UI.ClearInput();
        Game->UpdateIconPointer(2,NAME_None);
        return;
    }
    const bool Entering=!ImportPage->IsVisible();
    const auto Stage=Game->bHistory?Page::EPhase::History:Game->bChartPicker?Page::EPhase::EditorList:Game->Song<2?Page::EPhase::Fixed:
        Game->bPulseLibrary?Page::EPhase::Library:Game->bAnalyzingPulse?Page::EPhase::Analyze:
        (Game->Track&&!Game->Notes.IsEmpty())?Page::EPhase::Ready:Page::EPhase::Empty;
    const bool Changed=Entering||Stage!=UI.Phase;
    if(Changed)
    {
        Game->UpdateIconPointer(2,NAME_None);
        UI.ClearInput();
        UI.Phase=Stage;
        UI.bPlayerCharts=Game->bPlayerCharts;
        UI.bAdjusting=false;
        UI.StageAge=0;
        UI.LastOffset=DBL_MAX;
        if(Entering)UI.Age=0;
        UI.TrackName=FPaths::GetBaseFilename(Game->LocalPath);
        UI.Credit.Reset();
        if(Stage==Page::EPhase::Fixed)
        {
            UI.TrackName=Game->Song==1?TEXT("天体回廊"):TEXT("倒悬之城");
            UI.Credit=Game->Songs[Game->Song].Title;
        }
        else if(Game->PulsePreset!=INDEX_NONE)
        {
            const auto& Song=JXPulseLibrary::Songs[Game->PulsePreset];
            UI.Credit=FString::Printf(TEXT("%s   /   %s"),Song.Artist,Song.Duration);
        }
        if(UI.TrackName.StartsWith(TEXT("ES_")))UI.TrackName.RightChopInline(3);
        UI.TrackName.TrimStartAndEndInline();
        if(UI.TrackName.IsEmpty())UI.TrackName=TEXT("导入音乐");
        if(UI.TrackName.Len()>38)UI.TrackName=UI.TrackName.Left(23)+TEXT("…")+UI.TrackName.Right(12);
    }
    Dt=FMath::Clamp(Dt,0.f,.08f);
    UI.Age+=Dt;
    UI.StageAge+=Dt;
    const FVector View=Eye->GetComponentLocation();
    if(Entering||!bXR)
    {
        const FVector Front=Eye->GetForwardVector();
        // A single face-locked-on-entry physical panel. Head motion afterwards
        // cannot move the targets away from an approaching fingertip.
        const FVector Up=bXR?FVector::UpVector:Eye->GetUpVector();
        const double D=bXR?49.:54.;
        const double Scale=bXR?.045*JXXRInteraction::TextScale:D*FMath::Min(1.33*DesktopFit/Page::Width,1.75*TanHalfHeight/Page::Height);
        const FVector Center=View+Front*D-Up*(bXR?3.5:0.);
        ImportPage->SetWorldTransform(FTransform(FRotationMatrix::MakeFromXZ(-Front,Up).ToQuat(),Center,FVector(Scale)));
    }
    ImportPage->SetVisibility(true);
    const float Opacity=FMath::SmoothStep(0.f,.50f,UI.Age);
    ImportPage->SetTintColorAndOpacity(FLinearColor(1.f,1.f,1.f,Opacity));
    const int32 OldProgress=UI.Progress;
    UI.Progress=FMath::FloorToInt(100.f*FMath::Clamp(Game->PulseProgress,0.f,1.f));
    bool Redraw=Changed||UI.StageAge<.6f||OldProgress!=UI.Progress||
        (Stage==Page::EPhase::Analyze&&FMath::FloorToInt(UI.Age*2.4f)!=FMath::FloorToInt((UI.Age-Dt)*2.4f));
    if(Stage==Page::EPhase::History && (Changed || UI.PageNumber!=Game->HistoryPage))
    {
        UI.PageNumber=Game->HistoryPage;
        UI.Pages=Game->HistoryPageCount();
        UI.Plays=Game->PlayHistory.Num();
        UI.Rows.Reset();
        const int32 Start=UI.PageNumber*FJXPlayResult::PageSize;
        for (int32 I=Start; I<FMath::Min(Start+FJXPlayResult::PageSize,UI.Plays); ++I)
            UI.Rows.Add(Game->PlayHistory[I]);
        Redraw=true;
    }
    if(Stage==Page::EPhase::Fixed && UI.bHard!=Game->bPulseHard){UI.bHard=Game->bPulseHard;Redraw=true;}
    const FString Error=(Stage==Page::EPhase::History || Stage==Page::EPhase::Fixed || Stage==Page::EPhase::EditorList || Stage==Page::EPhase::Library || (Stage==Page::EPhase::Empty && !Game->Track))?Game->Message:FString();
    if(UI.Error!=Error){UI.Error=Error;Redraw=true;}
    if(UI.Phase==Page::EPhase::Ready)
    {
        if(UI.LastOffset!=Game->LocalOffset || UI.bHard!=Game->bPulseHard)
        {
            UI.bHard=Game->bPulseHard;
            UI.LastOffset=Game->LocalOffset;
            const auto& Pulse=Game->Track->Pulse;
            const auto& Clock=Pulse.Beats.empty()?Pulse.Onsets:Pulse.Beats;
            UI.OffsetMs=Clock.empty()?0:FMath::RoundToInt((Game->LocalOffset-Clock.front().Time)*1000.);
            UI.bHasTempo=Game->Track->Pulse.BPM>0. && Game->LocalBPM>0.;
            UI.Number=UI.bHasTempo?FString::Printf(TEXT("%.2f"),Game->LocalBPM):TEXT("—");
            if(UI.Number.EndsWith(TEXT(".00")))UI.Number.LeftChopInline(3);
            else if(UI.Number.EndsWith(TEXT("0")))UI.Number.LeftChopInline(1);
            FMemory::Memzero(UI.Totals);
            for(const auto& Note:Game->Notes)
                ++UI.Totals[!Note.Attack||Note.bHeavyOnly?2:Note.bChairDouble||Note.HasHeavyProjectile()?1:0];
            Redraw=true;
        }
        Redraw|=UI.bPreview||Game->bPreview;
        UI.bPreview=Game->bPreview;
        UI.Flash=0;
        if(UI.bPreview)
        {
            const int Beat=Algo::UpperBound(Game->PulseBeatTimes,Game->Playhead)-1;
            if(Game->PulseBeatTimes.IsValidIndex(Beat))
                UI.Flash=1.f-FMath::SmoothStep(0.f,.20f,float(Game->Playhead-Game->PulseBeatTimes[Beat]));
        }
    }
    const auto& Pose=ImportPage->GetComponentTransform();
    auto Hit=[&](FVector WorldPoint)
    {
        const FVector Local=Pose.InverseTransformPosition(WorldPoint);
        return UI.CellAt(FVector2D(Page::Width*.5-Local.Y,Page::Height*.5-Local.Z));
    };
    int Over=-1,Action=-1;
    if(bXR)
    {
        bool bFinger=false;
        for(int i=0;i<2;++i)
        {
            FXRHandTrackingState Hand;
            UHeadMountedDisplayFunctionLibrary::GetHandTrackingState(this,EXRSpaceType::UnrealWorldSpace,
                i?EControllerHand::Right:EControllerHand::Left,Hand);
            constexpr int Key=int(EHandKeypoint::IndexTip);
            if(!Hand.bValid||Hand.TrackingStatus!=ETrackingStatus::Tracked||!Hand.HandKeyLocations.IsValidIndex(Key)||
                Hand.HandKeyLocations[Key].ContainsNaN())
            {
                UI.Armed[i]=-1;
                UI.Touched[i]=false;
                continue;
            }
            bFinger=true;
            const FVector Tip=Hand.HandKeyLocations[Key];
            const double Depth=(Tip-Pose.GetLocation())|ImportPage->GetForwardVector();
            const int Target=(Depth>=-3. && Depth<13.)?Hit(Tip):-1;
            if(Depth>3.2)UI.Touched[i]=false;
            if(Target<0){UI.Armed[i]=-1;continue;}
            Over=Target;
            if(!UI.Touched[i]&&Depth>=2.3)UI.Armed[i]=Target;
            if(!UI.Touched[i]&&Depth<=1.5&&UI.Armed[i]==Target&&Action<0)
            {
                Action=Target;
                UI.Touched[i]=true;
                UI.Armed[i]=-1;
            }
        }
        // A controller session can confirm a head-aimed cell without hand joints.
        if(!bFinger)
        {
            const FVector Ray=Eye->GetForwardVector(),N=ImportPage->GetForwardVector();
            if((Ray|N)<-.01)
            {
                const double Distance=((Pose.GetLocation()-View)|N)/(Ray|N);
                if(Distance>0.)Over=Hit(View+Ray*Distance);
            }
            static const FKey Confirm[]={EKeys::Gamepad_FaceButton_Bottom,EKeys::Enter,
                FKey(TEXT("PICO_Right_A_Click")),FKey(TEXT("JXFocus3_Right_A_Click")),FKey(TEXT("OculusTouch_Right_A_Click"))};
            for(const FKey& K:Confirm)if(K.IsValid() && PC->WasInputKeyJustPressed(K))Action=Over;
        }
    }
    else
    {
        FVector Origin,Ray;
        const FVector N=ImportPage->GetForwardVector();
        if(PC->DeprojectMousePositionToWorld(Origin,Ray)&&(Ray|N)<-.01)
        {
            const double T=((Pose.GetLocation()-Origin)|N)/(Ray|N);
            if(T>0.)Over=Hit(Origin+Ray*T);
        }
        if(PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))UI.Pressed=Over;
        if(PC->WasInputKeyJustReleased(EKeys::LeftMouseButton))
        {
            if(Over==UI.Pressed)Action=Over;
            UI.Pressed=-1;
        }
    }
    if(!bXR)
    {
        // Resolve shortcuts to the same visible cell as a pointer press.
        const FKey Numbers[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,
            EKeys::Six,EKeys::Seven,EKeys::Eight,EKeys::Nine,EKeys::Zero};
        auto Key=[&](FKey K){return PC->WasInputKeyJustPressed(K);};
        if(Key(EKeys::R)||Key(EKeys::Escape))Action=UI.bAdjusting?Page::Done:Page::Back;
        else if(Key(EKeys::Enter) && Stage!=Page::EPhase::History)Action=UI.bAdjusting?Page::Done:Page::Begin;
        else if(Key(EKeys::D))Action=Stage==Page::EPhase::Fixed?Page::FixedNormal:Page::Normal;
        else if(Key(EKeys::H))Action=Stage==Page::EPhase::Fixed?Page::FixedHard:Page::Hard;
        else if(Key(EKeys::SpaceBar) && Stage==Page::EPhase::Ready)Action=Page::Listen;
        else if(Key(EKeys::Left) && (UI.bAdjusting || Stage==Page::EPhase::History))Action=UI.bAdjusting?Page::Earlier:Page::Listen;
        else if(Key(EKeys::Right) && (UI.bAdjusting || Stage==Page::EPhase::History))Action=UI.bAdjusting?Page::Later:Page::Begin;
        else if(Key(EKeys::Home)&&UI.bAdjusting)Action=Page::Reset;
        for(int I=0;I<UE_ARRAY_COUNT(Numbers);++I)if(Key(Numbers[I]))
        {
            if(Stage==Page::EPhase::EditorList)Action=Page::Edit1+I;
            if(Stage==Page::EPhase::Library && (I<3||I==4))Action=I==4?int(Page::Import):Page::Row1+I;
        }
        const int Context=int(Stage)*2+int(UI.bAdjusting);
        if(Action>=0 && Action<Page::Punch && UI.StageAge>=.18f)
        {
            const auto& C=Page::Cells[Action];
            if(UI.CellAt(FVector2D(C.X,C.Y))==Action)
            {
                RequestPress(EPress::Page,Action,Pose.TransformPosition(FVector(0.,Page::Width*.5-C.X,Page::Height*.5-C.Y)),Context);
                bPageCommand=true;
            }
        }
        if(Press.Kind==EPress::Page)Over=Press.Action;
        Action=Contact(EPress::Page,Context);
    }
    if(UI.Hover!=Over)
    {
        UI.Hover=Over;
        static const FName Names[]={TEXT("ImportPunch"),TEXT("ImportDouble"),TEXT("ImportGuard")};
        Game->UpdateIconPointer(2,Over>=Page::Punch?Names[Over-Page::Punch]:NAME_None);
    }
    for(int i=0;i<Page::Count;++i)
    {
        float& K=UI.Emphasis[i];
        const float Old=K;
        K=FMath::FInterpConstantTo(K,i==Over?1.f:0.f,Dt,6.f);
        Redraw|=Old!=K;
    }
    if(Redraw)ImportPage->RequestRedraw();
    if(Action<0||Action>=Page::Punch||UI.StageAge<.18f)return;
    UI.ClearInput();
    Game->UpdateIconPointer(2,NAME_None);
    UE_LOG(LogTemp,Display,TEXT("JX_IMPORT action=%d input=%s"),Action,bXR?TEXT("touch"):TEXT("pointer"));
    if(Action==Page::Adjust||Action==Page::Done)
    {
        UI.bAdjusting=Action==Page::Adjust;
        Game->PlayUISound(EJXUISound::Click);
        ImportPage->RequestRedraw();
        return;
    }
    // The concert remains the only owner of preview, chart timing and navigation.
    const FKey Inputs[]={EKeys::R,EKeys::SpaceBar,EKeys::Invalid,EKeys::Enter,EKeys::Left,EKeys::Home,EKeys::Right,
        EKeys::Invalid,EKeys::D,EKeys::H,EKeys::One,EKeys::Two,EKeys::Three,EKeys::Five,
        EKeys::D,EKeys::H,EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,
        EKeys::Six,EKeys::Seven,EKeys::Eight,EKeys::Nine,EKeys::Zero};
    static_assert(UE_ARRAY_COUNT(Inputs)==Page::Punch);
    if(Stage==Page::EPhase::History)
        Game->InputKey(Action==Page::Back?EKeys::R:Action==Page::Listen?EKeys::Left:EKeys::Right);
    else Game->InputKey(Inputs[Action]);
    if(Game->State!=AJXWallConcert::EState::Custom)ImportPage->SetVisibility(false);
    else ImportPage->RequestRedraw();
}
