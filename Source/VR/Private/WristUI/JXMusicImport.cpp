#include "JXWristUI.h"
#include "../JXXRInteraction.h"
#include "../JXGloveTracking.h"
#include "../JXHandTracking.h"
#include "../JXPanelTouch.h"
#include "Engine/Engine.h"
#include "IXRTrackingSystem.h"
#include "KitMotion.h"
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

// Native 1920 x 1080 Kit coordinates are also the touch projection.
class SJXImportPage final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SJXImportPage) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, AJXWristUI* InOwner){ Owner=InOwner; }
    static constexpr int Width=1920,Height=1080;
    enum class EPhase : uint8 { Library, Analyze, Ready, Empty, Fixed, EditorList, History };
    enum ECell { Back, Listen, Adjust, Begin, Earlier, Reset, Later, Done, Normal, Hard, Row1, Row2, Row3, Import,
        FixedNormal, FixedHard, Edit1, Edit2, Edit3, Edit4, Edit5, Hard1, Hard2, Hard3, Hard4, Hard5,
        PrevWorld, NextWorld, StageImprint, PlayCenter, CancelImport, Punch, Pair, Guard, Count };
    EPhase Phase=EPhase::Analyze;
    TArray<FJXPlayResult> Rows;
    int32 PageNumber=0, Pages=1, Plays=0;
    FString TrackName,Number,Error,Credit,FileName;
    bool bAstral=false;
    bool bHard=false,bPlayerCharts=false;
    int32 Totals[3]={};
    int32 OffsetMs=0, Progress=0;
    bool bAdjusting=false,bPreview=false,bHasTempo=false,bKeyboardReturn=false;
    TWeakPtr<FJXWallTrack,ESPMode::ThreadSafe> SourceTrack;
    float Age=0.f,StageAge=0.f,Flash=0.f;
    int Hover=-1,Pressed=-1,Feedback=-1;
    struct FPointer
    {
        JXPanelTouch::FTouch Touch;
        FVector2D Pixel=FVector2D::ZeroVector;
        FVector LastTip=FVector::ZeroVector;
        float Radius=0.f;
        int32 Aim=INDEX_NONE;
        bool bTracked=false, bDown=false;
    } Hands[2];
    int32 FlashCell=INDEX_NONE;
    float FlashTime=0.f;
    float Emphasis[Count]={};
    double LastOffset=DBL_MAX;
    TWeakObjectPtr<AJXWristUI> Owner;
    int32 TrackIndex=2,Marks=0,Pending=INDEX_NONE,PendingPreset=INDEX_NONE;
    float Position=0,Duration=0,Seconds=0;
    TArray<float> LocalEnvelope;
    bool IsList()const {return Phase==EPhase::Library||(Phase==EPhase::Ready&&TrackIndex<5&&!bAdjusting);}
    bool HasWorldSwitch()const {return Phase==EPhase::Fixed || IsList();}
    // The region of every pointer and finger target comes from the same SVG
    // action that supplies its art. Preserve the original input ids and gates.
    BWKit::FRegion Region(int Id)const
    {
        using namespace BWKit::Zones;
        if(Phase==EPhase::History)
        {
            if(Id==Back)return {94,903,230,86};
            if(Id==Listen&&PageNumber>0)return {1245,899,265,91};
            if(Id==Begin&&PageNumber+1<Pages)return {1542,899,265,91};
            return {};
        }
        if(HasWorldSwitch())
        {
            if(Id==PrevWorld)return {1503,47,78,66};
            if(Id==NextWorld)return {1830,47,78,66};
        }
        if(Phase==EPhase::Fixed)
        {
            if(Id==Back)return {74,899,230,86};
            if(Id==StageImprint)return {336,891,338,90};
            if(Id==FixedNormal)return {740,885,214,108};
            if(Id==FixedHard)return {959,885,214,108};
            if(Id==Begin)return {1464,883,374,106};
            if(Id==Listen)return {78,626,600,144};
            return {};
        }
        if(Phase==EPhase::EditorList)
        {
            if(Id==Back)return GroveControls_hub;
            if(Id>=Edit1&&Id<=Hard5)
            {
                auto R=Id<Hard1?ChartRow0_regular:ChartRow0_hard;
                R.Y+=101.f*((Id-Edit1)%5);
                return R;
            }
            return {};
        }
        if(Phase==EPhase::Analyze || Phase==EPhase::Empty)
        {
            if(Id==Import&&Phase==EPhase::Empty)return {110,705,316,86};
            if(Id==CancelImport&&Phase==EPhase::Analyze)return {110,705,316,86};
            if(Id==Back)return {94,903,230,86};
            return {};
        }
        if(bAdjusting)
        {
            switch(Id)
            {
            case Earlier:return {657,721,86,83};
            case Later:return {1177,721,86,83};
            case Reset:return {845,817,230,73};
            case Done:return {1512,900,299,92};
            case Back:return {94,902,230,86};
            case Listen:return {812,900,325,95};
            default:return {};
            }
        }
        if(IsList())
        {
            if(Id>=Row1&&Id<=Row3)return {86.f,405.f+(Id-Row1)*103.f,974,103};
            switch(Id)
            {
            case Back:return {74,900,230,86};
            case Import:return {86,750,426,76};
            case Normal:return {326,892,217,94};
            case Hard:return {545,892,218,94};
            case Listen:return {1389,731,254,72};
            case PlayCenter:return {1457,352,120,120};
            case StageImprint:return {1134,891,300,99};
            case Adjust:return {821,891,284,99};
            case Begin:return {1464,883,374,106};
            default:break;
            }
            if(Phase==EPhase::Ready&&Id>=Punch&&Id<=Guard)return {1137.f+(Id-Punch)*107,105,107,77};
            return {};
        }
        switch(Id)
        {
        case Back:return {94,903,230,86};
        case Listen:return {1361,415,112,112};
        case StageImprint:return {1137,900,338,91};
        case Adjust:return {819,900,282,91};
        case Begin:return {1512,900,299,92};
        case Normal:return {92,704,212,86};
        case Hard:return {308,704,212,86};
        default:break;
        }
        if(Id>=Punch&&Id<=Guard)return {562.f+(Id-Punch)*106,704,106,86};
        return {};
    }
    int CellAt(FVector2D Pixel)const
    {
        for(int32 I=0;I<Count;++I)
        {
            const auto R=Region(I);
            if(R.W>0 && (I==PlayCenter || (I==Listen&&Phase==EPhase::Ready&&!IsList()&&!bAdjusting)))
            {
                if((Pixel-FVector2D(R.X+R.W*.5,R.Y+R.H*.5)).SizeSquared()<=R.W*R.W*.25)return I;
                continue;
            }
            if(R.W>0 && Pixel.X>=R.X && Pixel.X<R.X+R.W && Pixel.Y>=R.Y && Pixel.Y<R.Y+R.H)return I;
        }
        return INDEX_NONE;
    }
    int FingerCell(const FVector2D& Pixel) const
    {
        const int32 Exact=CellAt(Pixel);
        if(Exact!=INDEX_NONE)return Exact;
        // Small arrow keys need a finger-sized margin. Never let the margin
        // steal a hit from adjacent difficulty tabs or the waveform controls.
        int32 Best=INDEX_NONE;
        double Nearest=16.*16.;
        for(int32 I=0;I<Punch;++I)
        {
            const auto R=Region(I);
            if(R.W<=0.f)continue;
            const double DX=FMath::Max(0.,FMath::Abs(Pixel.X-R.X-.5*R.W)-.5*R.W);
            const double DY=FMath::Max(0.,FMath::Abs(Pixel.Y-R.Y-.5*R.H)-.5*R.H);
            const bool Disc=I==PlayCenter || (I==Listen&&Phase==EPhase::Ready&&!IsList()&&!bAdjusting);
            const double D=Disc ? FMath::Square((Pixel-FVector2D(R.X+.5*R.W,R.Y+.5*R.H)).Size()-.5*R.W) : DX*DX+DY*DY;
            if(D<Nearest){Nearest=D; Best=I;}
        }
        return Best;
    }
    // All controls live in the original, uninterrupted 1920 x 1080 design.
    // Both pointing methods and the simulated fingertip share this transform.
    FTransform Pose=FTransform::Identity;
    bool KeepAnchor=false;
    bool HasAnchor=false;
    FVector Anchor=FVector::ZeroVector,Axis=FVector::ForwardVector;
    double Fit=1.;
    bool IsSelection() const
    {
        return Phase==EPhase::Fixed || Phase==EPhase::Library || Phase==EPhase::Ready ||
            Phase==EPhase::Empty || Phase==EPhase::Analyze;
    }
    bool UseStartPose(const FTransform& Start, bool XR)
    {
        const FVector Forward=Start.GetUnitAxis(EAxis::X);
        const FVector Facing=XR ? JXPanelTouch::Facing(Forward) : Forward;
        if(HasAnchor && Anchor.Equals(Start.GetLocation(),.001) && Axis.Equals(Facing,.00001))
            return false;
        Anchor=Start.GetLocation();
        Axis=Facing;
        return true;
    }
    void Layout()
    {
        const double Unit=JXPanelTouch::PanelWidthCm*Fit/Width;
        Pose=FTransform(FRotationMatrix::MakeFromXZ(-Axis,FVector::UpVector).ToQuat(),
            Anchor+Axis*JXPanelTouch::PanelDepthCm,FVector(Unit));
        HasAnchor=true;
    }
    FVector2D PixelAt(const FVector& Point) const
    {
        const auto P=Pose.InverseTransformPosition(Point);
        return FVector2D(.5*Width-P.Y,.5*Height-P.Z);
    }
    FVector WorldAt(const FVector2D& Pixel) const
    {
        return Pose.TransformPosition(FVector(0,.5*Width-Pixel.X,.5*Height-Pixel.Y));
    }
    static bool Contains(const FVector2D& P)
    {
        return P.X>=0. && P.X<Width && P.Y>=0. && P.Y<Height;
    }
    struct FPoint
    {
        bool Valid=false;
        int32 Target=INDEX_NONE;
        FVector2D Pixel=FVector2D::ZeroVector;
        double Depth=0.;
        bool Inside=false;
    };
    FPoint FingerAt(FVector View,FVector Tip,const FPointer& H,float Dt) const
    {
        const FVector Center=Pose.GetLocation(),N=Pose.GetUnitAxis(EAxis::X);
        const double Depth=(Tip-Center)|N;
        auto Projected=JXPanelTouch::ProjectPanel(View,Tip,Center,N);
        if(H.bTracked && Dt<.12f && Depth<0.)
        {
            const double Before=(H.LastTip-Center)|N;
            if(Before>2. && FVector::DistSquared(H.LastTip,Tip)<FMath::Square(24.))
                Projected={FMath::Lerp(H.LastTip,Tip,Before/(Before-Depth)),0.,true};
        }
        if(!Projected.Valid)return {};
        const FVector2D P=PixelAt(Projected.Point);
        const bool Inside=Contains(P);
        return {true,Inside?FingerCell(P):INDEX_NONE,P,Projected.DepthCm,Inside};
    }
    int RayAt(FVector Origin,FVector Direction) const
    {
        const FVector N=Pose.GetUnitAxis(EAxis::X);
        if((Direction|N)>=-.01)return INDEX_NONE;
        const double Distance=((Pose.GetLocation()-Origin)|N)/(Direction|N);
        if(Distance<=0.)return INDEX_NONE;
        const FVector2D Pixel=PixelAt(Origin+Direction*Distance);
        return Contains(Pixel)?CellAt(Pixel):INDEX_NONE;
    }
    void CacheEnvelope(const FJXWallTrack& Audio)
    {
        LocalEnvelope.Reset();
        if(TrackIndex>=5)BWKit::Envelope(Audio.PCM,LocalEnvelope);
    }

    // A 600 ms window around the unadjusted first beat. Read only this small
    // immutable slice of PCM once per track; do not copy the song or run DSP
    // on paint. OffsetMs is owned by the existing 5 ms calibration control.
    TArray<float> BeatWindow;
    void CacheWindow(const FJXWallTrack& Audio)
    {
        BeatWindow.Reset();
        const auto& Pulse=Audio.Pulse;
        const auto& Clock=Pulse.Beats.empty()?Pulse.Onsets:Pulse.Beats;
        if(Clock.empty()||Audio.Rate<=0||Audio.Channels<=0||Audio.PCM.IsEmpty())return;
        constexpr int32 Bars=241;
        constexpr double Span=.6;
        const double Start=Clock.front().Time-Span*.5;
        const int32 Frames=Audio.PCM.Num()/Audio.Channels;
        auto Frame=[&](int32 I)
        {
            return FMath::Clamp(FMath::RoundToInt((Start+Span*I/Bars)*Audio.Rate),0,Frames);
        };
        float Peak=.001f;
        BeatWindow.Reserve(Bars);
        for(int32 I=0;I<Bars;++I)
        {
            float Amplitude=0.f;
            const int32 End=Frame(I+1)*Audio.Channels;
            for(int32 J=Frame(I)*Audio.Channels;J<End;++J)
                Amplitude=FMath::Max(Amplitude,FMath::Abs(float(Audio.PCM[J])));
            BeatWindow.Add(Amplitude);
            Peak=FMath::Max(Peak,Amplitude);
        }
        for(float& Sample:BeatWindow)Sample/=Peak;
    }
    void ClearInput(bool bResetHands=true)
    {
        Feedback=Pressed=Hover=FlashCell=-1;
        FlashTime=0.f;
        if(bResetHands)for(auto& H:Hands)H=FPointer{};
        FMemory::Memzero(Emphasis);
    }
    FVector2D ComputeDesiredSize(float) const override {return FVector2D(Width,Height);}
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,
        FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool) const override
    {
        const auto* UI=Owner.Get();
        if(!UI)return Layer;
        using namespace BWKit;
        const FPaint D(*UI,Geo,Out,Layer);
        using C=FLinearColor;
        const C Ice=Color(0xAFCEFD);
        const auto DurationText=Clock(FMath::RoundToInt(Duration));
        const C Light=Color(0xCDBDFF);
        auto PreviewMode=[&](float X,float Y)
        {
            if(!bPreview)return;
            D.BeginRun();
            D.Line(X,Y,428,4,Gray(.41f));
            D.Line(X,Y,FMath::Clamp(Seconds/12.f,0.f,1.f)*428,4,Light);
        };
        auto Imprints=[&](float T)
        {
            const auto R=Region(StageImprint);
            const int Seal=FMath::Clamp(UI->EquippedImprint,0,3);
            const TCHAR* Names[]={TEXT("风元素"),TEXT("雷元素"),TEXT("火元素"),TEXT("水元素")};
            D.Box(R.X,R.Y,R.W*T,R.H,0,Color(0x10101D),V2::Lavender(),1.8f);
            if(T>.96f)
            {
                const float S=R.W/338.f,Mid=R.Y+.5f*R.H,End=R.X+R.W-36;
                D.Body(TEXT("元素印记"),R.X+25*S,Mid,26*S,White(),0,122*S);
                D.Line(R.X+159*S,Mid-21,1.5f,42,V2::Lavender(.7f));
                D.Body(Names[Seal],R.X+181*S,Mid,24*S,UI->MarkColor(Seal),0,104*S);
                D.Path({{End,Mid-9},{End+9,Mid},{End,Mid+9}},V2::Lavender(),2.8f);
            }
        };
        if(Phase==EPhase::Fixed)
        {
            const int I=bAstral?0:1;
            V2::Stage(D,I,StageAge);
            if(StageAge>.40f)
            {
                const float T=V2::Beat(StageAge,.40f,.21f);
                V2::Reveal(D,V2::Mode[bHard],740,885,437,108,T);
                Imprints(T);
            }
            if(StageAge<.48f)return Layer;
            D.Body(FString::Printf(TEXT("%d 音符"),Marks),454,726,20,White(),0,175);

            PreviewMode(87,785);
            if(!Error.IsEmpty())D.Body(Error,1080,803,17,ErrorInk(),.5f,794);
        }
        else if(Phase==EPhase::History)
        {
            const auto& Base=Plays?V2::History:V2::Empty;
            if(StageAge>.65f)D.Art(Base);
            else
            {
                D.Line(0,0,1920,1080,Color(0x090A12));
                V2::Reveal(D,Base,0,0,1920,256,V2::Beat(StageAge,0,.29f));
                V2::Reveal(D,Base,0,256,1920,600,V2::Beat(StageAge,.15f,.36f),V2::EEdge::Top);
                V2::Reveal(D,Base,0,856,1920,224,V2::Beat(StageAge,.31f,.30f));
                if(StageAge<.24f)return Layer;
            }
            if(Plays)
            {
                D.Print(Pad(PageNumber+1)+TEXT(" / ")+Pad(Pages),1805,151,24,Ice,1,1.f);
                for(int32 I=0;I<Rows.Num();++I)
                {
                    if(StageAge<.26f+.065f*I)continue;
                    const auto& Item=Rows[I];
                    const float Y=408+95*I;
                    if(!I&&!PageNumber)D.Box(102,Y-46,1716,91,0,Color(0x5624EF,.51f));
                    D.Credit(Item.PlayedAt.Mid(5).Replace(TEXT("."),TEXT("/")),122,Y,26,White(),0,318);
                    D.Body(Item.Stage<2?FString(Item.Stage==1?TEXT("天体回廊"):TEXT("倒悬之城")):Item.Title,470,Y,23,White(),0,295);
                    D.Body(Item.bHard?TEXT("困难"):TEXT("普通"),857,Y,21,White(),0,142);
                    D.Body(Item.bVictory?TEXT("完成"):TEXT("失败"),1054,Y,21,Item.bVictory?Ice:ErrorInk(),0,128);
                    D.Print(FString::FromInt(Item.Points),1356,Y,21,White(),1,.5f,EFamily::Linear,184);
                    D.Print(Pad(Item.Perfects),1573,Y,21,White(),1);
                    D.Print(TEXT("× ")+Pad(Item.BestStreak),1794,Y,21,White(),1);
                    D.BeginRun();D.Line(109,Y+47,1701,1,White(.19f));
                }
                if(PageNumber>0)D.Art(V2::Flip[1]);
                if(PageNumber+1<Pages)D.Art(V2::Flip[0]);
            }
            D.Body(Error,960,931,19,ErrorInk(),.5f,485);
        }
        else if(Phase==EPhase::EditorList)
        {
            V2::Reveal(D,GroveControls,139,109,1642,852,V2::Beat(StageAge,0,.32f),V2::EEdge::Top);
            if(StageAge<.18f)return Layer;
            D.Body(bPlayerCharts?TEXT("个人谱   /   选择曲目与难度"):TEXT("制作谱   /   选择曲目与难度"),1690,287,26,Gray(),1,620);
            for(const auto& Part:ChartRow)
                V2::Reveal(D,Part,Part.X,Part.Y,Part.W,Part.H,V2::Beat(StageAge,.18f+(Part.Y-374)*.00054f,.28f));
            D.Body(Error.IsEmpty()?FString(TEXT("各档独立保存    /    K 保存    R 返回")):Error,
                1660,898,21,Error.IsEmpty()?Gray():ErrorInk(),1,911);
        }
        else if(Phase==EPhase::Analyze||Phase==EPhase::Empty)
        {
            const bool Fail=Phase==EPhase::Empty;
            V2::Import(D,int(Fail),StageAge);
            if(StageAge<.32f)return Layer;
            if(!Fail)
            {
                D.Arc(1390,506,265,Progress*.01f,V2::Lavender());
                D.Led(Pad(Progress),1377,495,102,Light,.5f,0,274);
                D.Credit(FileName,111,563,37,White(),0,770);
            }
            else if(!Error.StartsWith(TEXT("无法读取 WAV"))) D.Body(Error,111,634,20,ErrorInk(),0,750);
        }
        else if(bAdjusting)
        {
            if(StageAge>.72f)D.Art(V2::Sync);
            else
            {
                D.Line(0,0,1920,1080,Color(0x090A12));
                V2::Reveal(D,V2::Sync,0,0,1920,256,V2::Beat(StageAge,0,.26f));
                V2::Reveal(D,V2::Sync,0,256,960,425,V2::Beat(StageAge,.13f,.32f),V2::EEdge::Right);
                V2::Reveal(D,V2::Sync,960,256,960,425,V2::Beat(StageAge,.13f,.32f));
                V2::Reveal(D,V2::Sync,0,681,1920,399,V2::Beat(StageAge,.26f,.35f),V2::EEdge::Top);
                if(StageAge<.22f)return Layer;
            }
            if(TrackIndex>=2&&TrackIndex<5)D.Art(V2::SyncTitle[TrackIndex-2]);
            else D.Credit(TrackName,1807,109,36,White(),1,456);
            D.Credit(Number+TEXT(" BPM"),1807,172,24,Ice,1,233);
            D.BeginRun();
            const float Cursor=960+FMath::Clamp(OffsetMs,-300,300)*2.4f;
            const int Num=BeatWindow.Num();
            for(int I=0;I<Num;++I)
            {
                const float X=240+1440.f*I/FMath::Max(1,Num-1);
                const float H=FMath::Max(4.f,BeatWindow[I]*124.f)*V2::Beat(StageAge,.17f+FMath::Abs(X-960.f)*.00030f,.21f);
                D.Line(X-1.45f,475-H,2.9f,2*H,X<=Cursor?Ice:Lilac(.64f));
            }
            D.Line(Cursor-1.5f,314,3,301,Light);
            for(float Y:{314.f,615.f})D.Box(Cursor-8,Y-8,16,16,8,Light);
            if(StageAge<.41f)return Layer;
            D.Led(OffsetMs>0?FString::Printf(TEXT("+%d"),OffsetMs):FString::FromInt(OffsetMs),934,763,60,Light,.5f,2,259);
            D.Art(V2::SyncHear[bPreview]);
            PreviewMode(746,1003);
        }
        else if(IsList())
        {
            const int Pick=FMath::Clamp(TrackIndex-2,0,2);
            D.Art(V2::List[Pick]);
            // Additional actions already available in the live game.
            D.Art(V2::Mode[bHard],-414,1);
            Imprints(1.f);
            if(!Error.IsEmpty())D.Body(Error,791,786,18,ErrorInk(),.5f,524);
            D.Art(V2::Play[bPreview]);
            V2::Vinyl(D,Pick,StageAge,Age,bPreview,Seconds);
        }
        else
        {
            V2::Import(D,2,StageAge);
            if(StageAge>.36f)D.Art(V2::AudioMode[bHard]);
            Imprints(V2::Beat(StageAge,.36f,.29f));
            V2::Vinyl(D,0,StageAge,Age,bPreview,Seconds,true);
            if(StageAge<.32f)return Layer;
            D.Credit(FileName.IsEmpty()?TrackName:FileName,111,563,39,White(),0,777);
            D.Credit((bHasTempo?Number+TEXT(" BPM     "):FString(TEXT("起音排谱     ")))+DurationText+
                FString::Printf(TEXT("     %d 音符"),Marks),111,632,28,Ice,0,753);
        }
        if(HasWorldSwitch())
        {
            for(int Id : {PrevWorld,NextWorld})
            {
                const auto R=Region(Id);
                const float X=R.X+.5f*R.W,Y=R.Y+.5f*R.H,DX=Id==PrevWorld?6.5f:-6.5f;
                const TArray<FVector2f> Chevron={{X+DX,Y-13},{X-DX,Y},{X+DX,Y+13}};
                D.Path(Chevron,Color(0x090A12,.52f),6);
                D.Path(Chevron,White(),3);
            }
        }
        if((IsList()||TrackIndex>=5)&&Phase==EPhase::Ready&&!bAdjusting)
        {
            const TCHAR* Hints[]={TEXT("单拳"),TEXT("双拳"),TEXT("格挡")};
            for(int I=0;I<3;++I)
            {
                const auto R=Region(Punch+I);
                D.Box(R.X+3,R.Y+16,R.W-6,R.H-32,0,Color(0x090A12,.85f));
                D.Body(Hints[I],R.X+.5f*R.W,R.Y+.5f*R.H,17,CueTone(I),.5f,95);
            }
        }
        // The three original hover sounds remain on the waveform. Reveal
        // the hover count only when the player deliberately points at it.
        if(Hover>=Punch&&Hover<=Guard)
        {
            const int32 Index=Hover-Punch;
            const float X=IsList()?1297:642,Y=IsList()?212:837;
            const TCHAR* Words[]={TEXT("单拳"),TEXT("双拳"),TEXT("格挡")};
            D.Box(X-122,Y-31,244,62,26,Color(0x0D0E19,.95f),CueTone(Index).CopyWithNewOpacity(.42f));
            D.Body(Words[Index],X-84,Y,22,CueTone(Index),0,99);
            D.Print(Pad(Totals[Index]),X+87,Y,18,White(),1);
        }
        for(int32 I=0;I<Punch;++I)
        {

            const auto R=Region(I);
            if(R.W<=0||Emphasis[I]<.01f)continue;
            const bool IsDisc=I==PlayCenter||(I==Listen&&!bAdjusting&&Phase==EPhase::Ready&&!IsList());
            if(IsDisc)
            {
                if(StageAge>.716f)D.Arc(R.X+R.W*.5f,R.Y+R.H*.5f,R.W*.5f+3,1.f,Lilac(Emphasis[I]));
            }
            else D.Hot(R,Emphasis[I],1.f,Feedback==I);
        }
        if(FlashTime>0.f && FlashCell>=0)
        {
            const auto R=Region(FlashCell);
            D.Box(R.X,R.Y,R.W,R.H,6.f,Color(0x71FFE3,FlashTime*1.2f),Color(0x85FFEA,.95f),4.f);
        }
        // The hand masks the centre at contact. Keep the rim visible around the fingertip.
        for(const auto& H:Hands)
        {
            if(H.Radius<=0.f || !Contains(H.Pixel))continue;
            const float X=H.Pixel.X,Y=H.Pixel.Y,R=H.Radius;
            const C Ink=H.bDown?Color(0x70FFE4):(H.Aim>=0?Color(0xC2B0FF):White(.88f));
            D.Box(X-R-2,Y-R-2,2*R+4,2*R+4,R+2,Color(0x080A18,.42f),Color(0x080A18,.92f),5.f);
            D.Box(X-R,Y-R,2*R,2*R,R,Color(0x0A1020,.14f),Ink,3.5f);
            D.Box(X-4,Y-4,8,8,4,White());
        }
        return Layer;
    }
};

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXPanelLayoutTest,"JieXi.XR.PanelLayout",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXPanelLayoutTest::RunTest(const FString&)
{
    using Page=SJXImportPage;
    using Phase=Page::EPhase;
    auto TestPage=SNew(SJXImportPage,static_cast<AJXWristUI*>(nullptr));
    const FQuat Rotation=FRotator(13.,-82.,0.).Quaternion();
    const FVector EyePosition(27.,-65.,118.);
    TestPage->Anchor=EyePosition;
    TestPage->Axis=JXPanelTouch::Facing(Rotation.GetForwardVector());
    TestTrue(TEXT("Vertical reach clamped"),FMath::Abs(TestPage->Axis.Rotation().Pitch-6.)<.01);
    int32 Checked=0;
    auto CheckPage=[&](Phase Stage,int32 TrackIndex,bool Adjusting)
    {
        TestPage->Phase=Stage;
        TestPage->TrackIndex=TrackIndex;
        TestPage->bAdjusting=Adjusting;
        TestPage->Pages=3;
        TestPage->PageNumber=1;
        TestPage->Layout();
        for(int32 Id=0;Id<Page::Punch;++Id)
        {
            const auto R=TestPage->Region(Id);
            if(R.W<=0.f)continue;
            const FVector2D Pixel(R.X+R.W*.5,R.Y+R.H*.5);
            const auto Label=FString::Printf(TEXT("phase=%d target=%d"),int32(Stage),Id);
            const FVector World=TestPage->WorldAt(Pixel);
            const FVector Facing=TestPage->Pose.GetUnitAxis(EAxis::X);
            TestTrue(Label+TEXT(" on artwork"),TestPage->Contains(Pixel));
            TestTrue(Label+TEXT(" original uncut layout"),TestPage->PixelAt(World).Equals(Pixel,.001) &&
                FMath::IsNearlyEqual((World-EyePosition)|TestPage->Axis,JXPanelTouch::PanelDepthCm,.001));
            TestEqual(Label+TEXT(" desktop"),TestPage->RayAt(EyePosition,(World-EyePosition).GetSafeNormal()),Id);
            Page::FPointer Hand;
            const auto Direct=TestPage->FingerAt(EyePosition,World+Facing,Hand,1.f/72);
            const auto Ray=TestPage->FingerAt(EyePosition,FMath::Lerp(EyePosition,World,.51),Hand,1.f/72);
            TestEqual(Label+TEXT(" touch"),Direct.Target,Id);
            TestEqual(Label+TEXT(" pinch"),Ray.Target,Id);
            Hand.Touch.Update(Ray.Target,Ray.Depth,false,true,1.f/72);
            TestTrue(Label+TEXT(" action"),Hand.Touch.Update(Direct.Target,Direct.Depth,false,true,1.f/72).Pressed);
            // A straight arm reaches the outermost corners without a pinch.
            const FVector RayDir=(World-EyePosition).GetSafeNormal();
            const auto Ready=TestPage->FingerAt(EyePosition,EyePosition+RayDir*58.,Hand,1.f/72);
            const auto Extended=TestPage->FingerAt(EyePosition,EyePosition+RayDir*(JXPanelTouch::ReachRadiusCm-1.5),Hand,1.f/72);
            TestEqual(Label+TEXT(" wide page aim"),Ready.Target,Id);
            TestEqual(Label+TEXT(" wide page reach"),Extended.Target,Id);
            TestFalse(Label+TEXT(" release"),Hand.Touch.Update(Ready.Target,Ready.Depth,false,true,1.f/72).Pressed);
            TestTrue(Label+TEXT(" easy reach"),Hand.Touch.Update(Extended.Target,Extended.Depth,false,true,1.f/72).Pressed);
            ++Checked;
        }
    };
    CheckPage(Phase::Fixed,0,false);
    CheckPage(Phase::Fixed,1,false);
    CheckPage(Phase::Library,2,false);
    CheckPage(Phase::Ready,3,false);
    CheckPage(Phase::Ready,5,false);
    CheckPage(Phase::Ready,5,true);
    CheckPage(Phase::Empty,5,false);
    CheckPage(Phase::Analyze,5,false);
    CheckPage(Phase::History,0,false);
    CheckPage(Phase::EditorList,0,false);
    TOptional<FTransform> StartPose;
    uint32 Revision=0;
    const FTransform Click(Rotation,EyePosition);
    const FVector MovedEye=EyePosition+FVector(7.,-10.,5.);
    const FTransform Glance(FRotator(-3.,44.,0.),MovedEye);
    const FTransform Dial(FRotator(0.,-82.,0.),EyePosition);
    for(Phase Select : {Phase::Fixed,Phase::Library,Phase::Ready,Phase::Analyze,Phase::Empty})
    {
        TestPage->Phase=Select;
        TestTrue(TEXT("Menu uses the original gate"),TestPage->IsSelection());
        TestPage->UseStartPose(Dial,true);
        TestPage->Layout();
        const FTransform Plate=TestPage->Pose;
        TestFalse(TEXT("Same dial does not reset touch state"),TestPage->UseStartPose(Dial,true));
        TestTrue(TEXT("Menu stays parallel to gate after head motion"),
            Plate.GetUnitAxis(EAxis::X).Equals(-Dial.GetUnitAxis(EAxis::X),.0001) &&
            TestPage->Anchor.Equals(EyePosition,.001));
    }
    TestPage->Phase=Phase::Fixed;
    TestTrue(TEXT("Start saves the clicked pose"),JXPanelTouch::CaptureStart(StartPose,Revision,Click,7));
    TestPage->Anchor=MovedEye;
    TestPage->Axis=Glance.GetUnitAxis(EAxis::X);
    TestTrue(TEXT("Queued start retains the captured pose across song loading"),
        TestPage->UseStartPose(StartPose.GetValue(),true));
    TestPage->Layout();
    const FTransform Original=TestPage->Pose;
    TestTrue(TEXT("Artwork stays in front of the click origin"),
        Original.GetLocation().Equals(EyePosition+
            JXPanelTouch::Facing(Rotation.GetForwardVector())*JXPanelTouch::PanelDepthCm,.0001));
    for(int32 I=0;I<3;++I)
    {
        TestFalse(TEXT("Retry in same tracking space keeps pose"),
            JXPanelTouch::CaptureStart(StartPose,Revision,Glance,7));
        TestPage->UseStartPose(StartPose.GetValue(),true);
        TestPage->Layout();
        TestTrue(TEXT("Wake and retry keep the selection pose fixed"),TestPage->Pose.Equals(Original,.00001));
    }
    for(int Id:{Page::Back,Page::Listen,Page::Begin,Page::StageImprint})
    {
        const auto R=TestPage->Region(Id);
        const FVector Point=TestPage->WorldAt(FVector2D(R.X+.5*R.W,R.Y+.5*R.H));
        Page::FPointer Hand;
        TestEqual(TEXT("Pinned stage buttons work after the eye moves"),
            TestPage->FingerAt(MovedEye,Point,Hand,1.f/72.f).Target,Id);
        TestEqual(TEXT("Stage pinch ray still projects onto the same surface"),
            TestPage->FingerAt(MovedEye,FMath::Lerp(MovedEye,Point,.55),Hand,1.f/72.f).Target,Id);
    }
    TestTrue(TEXT("XR origin replacement permits one new pose"),
        JXPanelTouch::CaptureStart(StartPose,Revision,Glance,8));
    TestTrue(TEXT("New reference updates the visible panel"),TestPage->UseStartPose(StartPose.GetValue(),true));
    TestFalse(TEXT("No additional change on ordinary motion"),
        JXPanelTouch::CaptureStart(StartPose,Revision,Click,8));
    StartPose.Reset();
    TestTrue(TEXT("Return and start afresh capture another direction"),
        JXPanelTouch::CaptureStart(StartPose,Revision,Click,8));
    TestTrue(TEXT("Actionable controls across pages"),Checked>=60);
    AddInfo(FString::Printf(TEXT("JX_PANEL_LAYOUT checked=%d pages=10"),Checked));
    return true;
}
#endif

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

void AJXWristUI::ResetImportTouches()
{
    if(ImportView)ImportView->ClearInput();
}

void AJXWristUI::UpdateImportPage(APlayerController* PC,float Dt)
{
    using Page=SJXImportPage;
    auto& UI=*ImportView;
    if(bXR&&!FApp::HasVRFocus())
    {
        ImportPage->SetVisibility(false,true);
        UI.ClearInput();
        Game->UpdateIconPointer(2,NAME_None);
        return;
    }
    const bool Entering=!ImportPage->IsVisible();
    const auto Stage=Game->bHistory?Page::EPhase::History:Game->bChartPicker?Page::EPhase::EditorList:Game->Song<2?Page::EPhase::Fixed:
        Game->bPulseLibrary?Page::EPhase::Library:Game->bAnalyzingPulse?Page::EPhase::Analyze:
        (Game->Track&&!Game->Notes.IsEmpty())?Page::EPhase::Ready:Page::EPhase::Empty;
    // A cached preset can finish between two frames without ever showing
    // Analyze. Bind the title, envelope and timing to the actual new track.
    const bool Changed=Entering||Stage!=UI.Phase||
        (Stage==Page::EPhase::Ready && UI.SourceTrack.Pin()!=Game->Track);
    if(Changed)
    {
        Game->UpdateIconPointer(2,NAME_None);
        UI.ClearInput();
        UI.Phase=Stage;
        UI.SourceTrack=Game->Track;
        UI.bKeyboardReturn=false;
        UI.bPlayerCharts=Game->bPlayerCharts;
        UI.bAdjusting=false;
        UI.StageAge=0;
        UI.LastOffset=DBL_MAX;
        if(Entering)UI.Age=0;
        UI.TrackName=FPaths::GetBaseFilename(Game->LocalPath);
        UI.FileName=FPaths::GetCleanFilename(Game->LocalPath);
        UI.TrackIndex=Stage==Page::EPhase::Library?2:BWKit::TrackId(Game->Song,Game->PulsePreset);
        UI.Duration=Game->Track?Game->Track->Seconds():0.f;
        UI.bHard=Game->bPulseHard;
        UI.bPreview=false;
        UI.Seconds=UI.Position=0.f;
        // A momentary loss of focus can hide the page while the selected
        // song loads. Keep only the Start for that exact pending selection.
        const bool ResumeStart=UI.Pending==Page::Begin && Game->StartPanelPose.IsSet() &&
            UI.PendingPreset==Game->PulsePreset && (Stage==Page::EPhase::Analyze || Stage==Page::EPhase::Ready);
        if((Entering&&!ResumeStart)||Stage==Page::EPhase::Library||Stage==Page::EPhase::Empty)
            UI.Pending=UI.PendingPreset=INDEX_NONE;
        UI.Credit.Reset();
        if(UI.Region(Page::StageImprint).W>0)LoadMarks();
        if(Stage==Page::EPhase::Fixed)
        {
            UI.bAstral=Game->Song==1;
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
        if(Stage==Page::EPhase::Ready && UI.Pending!=INDEX_NONE)
        {
            const int32 Pending=UI.Pending;
            const bool Same=UI.PendingPreset==Game->PulsePreset && Game->Track && !Game->Notes.IsEmpty();
            UI.Pending=UI.PendingPreset=INDEX_NONE;
            if(Same)
            {
                if(Pending==Page::Adjust)UI.bAdjusting=true;
                else Game->InputKey(Pending==Page::Begin?EKeys::Enter:Pending==Page::Listen?EKeys::SpaceBar:
                    Pending==Page::Hard?EKeys::H:EKeys::D);
                if(Game->State!=AJXWallConcert::EState::Custom)
                {
                    ImportPage->SetVisibility(false,true);bPageCommand=true;return;
                }
            }
        }
    }
    Dt=FMath::Clamp(Dt,0.f,.08f);
    UI.Age+=Dt;
    UI.StageAge+=Dt;
    const FVector View=Eye->GetComponentLocation();
    // The gate and selection page share one fixed world frame.
    const double HalfWidth=JXPanelTouch::PanelWidthCm*.5/JXPanelTouch::PanelDepthCm;
    const double Fit=bXR?1.:FMath::Clamp(.94*FMath::Min(TanHalfHeight*Page::Width/Page::Height,
        FMath::Tan(FMath::DegreesToRadians(.5*ViewFov)))/HalfWidth,.10,1.12);
    // Song analysis can span multiple frames. Keep the selected start pose
    // while tracking both hands from the current eye.
    const bool PinStart=UI.Pending==Page::Begin;
    bool AnchorChanged=false;
    const auto GatePose=Game->SelectorFront();
    if(PinStart && Game->StartPanelPose.IsSet())
        AnchorChanged=UI.UseStartPose(Game->StartPanelPose.GetValue(),bXR);
    else if(!PinStart && UI.IsSelection() && GatePose.IsSet())
        AnchorChanged=UI.UseStartPose(*GatePose,bXR);
    else if((Entering && !UI.KeepAnchor && !PinStart)||!UI.HasAnchor)
    {
        const FVector Front=Eye->GetForwardVector();
        UI.Axis=bXR?JXPanelTouch::Facing(Front):Front;
        UI.Anchor=View;
    }
    UI.KeepAnchor=false;
    if(AnchorChanged)UI.ClearInput();
    const bool Relayout=Changed || AnchorChanged || !UI.HasAnchor || !FMath::IsNearlyEqual(Fit,UI.Fit,.0001);
    if(Relayout)
    {
        UI.Fit=Fit;
        UI.Layout();
        ImportPage->SetWorldTransform(UI.Pose);
    }
    if(Relayout)
    {
        ImportPage->SetTranslucentSortPriority(201);
        ImportPage->SetVisibility(true);
        UE_LOG(LogTemp,Display,TEXT("JX_PANEL stage=%d surfaces=1 anchor=%s axis=%s width=%.1f depth=%.1f fit=%.3f"),
            int(Stage),*UI.Anchor.ToString(),*UI.Axis.ToString(),JXPanelTouch::PanelWidthCm*UI.Fit,
            JXPanelTouch::PanelDepthCm,UI.Fit);
    }
    const float Opacity=FMath::Clamp(UI.Age*38.f,0.f,1.f);
    if(Entering||UI.Age<.16f)
        ImportPage->SetTintColorAndOpacity(FLinearColor(1.f,1.f,1.f,Opacity));
    const int32 OldProgress=UI.Progress;
    UI.Progress=FMath::FloorToInt(100.f*FMath::Clamp(Game->PulseProgress,0.f,1.f));
    bool Redraw=Changed||AnchorChanged||UI.StageAge<.88f||((Stage==Page::EPhase::Library||Stage==Page::EPhase::Ready)&&!UI.bAdjusting&&int(UI.Age*40)!=int((UI.Age-Dt)*40))||OldProgress!=UI.Progress||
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
    if(Stage==Page::EPhase::Fixed||Stage==Page::EPhase::Ready)
    {
        const int32 Amount=Game->Notes.Num();
        Redraw|=UI.bPreview||Game->bPreview||Amount!=UI.Marks;
        UI.Marks=Amount;
        UI.bPreview=Game->bPreview;
        UI.Seconds=Game->bPreview?FMath::Max(0.f,float(Game->Playhead)):0.f;
        UI.Position=UI.Duration>0.f?FMath::Clamp(UI.Seconds/UI.Duration,0.f,1.f):0.f;
    }
    if(Stage==Page::EPhase::Fixed && UI.bHard!=Game->bPulseHard){UI.bHard=Game->bPulseHard;Redraw=true;}
    const FString Error=(Stage==Page::EPhase::History || Stage==Page::EPhase::Fixed || Stage==Page::EPhase::EditorList || Stage==Page::EPhase::Library || (Stage==Page::EPhase::Empty && !Game->Track))?Game->Message:FString();
    if(UI.Error!=Error){UI.Error=Error;Redraw=true;}
    if(UI.Phase==Page::EPhase::Ready)
    {
        if(Changed){UI.CacheWindow(*Game->Track);UI.CacheEnvelope(*Game->Track);}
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
        UI.Flash=0;
        if(UI.bPreview)
        {
            const int Beat=Algo::UpperBound(Game->PulseBeatTimes,Game->Playhead)-1;
            if(Game->PulseBeatTimes.IsValidIndex(Beat))
                UI.Flash=1.f-FMath::SmoothStep(0.f,.20f,float(Game->Playhead-Game->PulseBeatTimes[Beat]));
        }
    }
    int Over=-1,Action=-1,VisualContact=INDEX_NONE;
    const TCHAR* Method=bXR?TEXT("controller"):TEXT("pointer");
    if(UI.FlashTime>0.f){UI.FlashTime=FMath::Max(UI.FlashTime-Dt,0.f);Redraw=true;}
    if(bXR)
    {
        bool bFinger=false;
        int BestPriority=0;
        for(int i=0;i<2;++i)
        {
            auto& H=UI.Hands[i];
            JXHandTracking::FSample Fallback;
            const TArray<FVector>* Bones=nullptr;
            if(Game->GloveTracking&&Game->GloveTracking->HasHand(i))
                Bones=&Game->GloveTracking->LiveJoints[i];
            else if(GEngine&&GEngine->XRSystem&&JXHandTracking::Sample(PC,
                i?EControllerHand::Right:EControllerHand::Left,GEngine->XRSystem->GetTrackingToWorldTransform(),Fallback))
                Bones=&Fallback.JointLocations;
            constexpr int Key=int(EHandKeypoint::IndexTip);
            constexpr int Thumb=int(EHandKeypoint::ThumbTip);
            if(!Bones||!Bones->IsValidIndex(Key)||!Bones->IsValidIndex(Thumb)||
                (*Bones)[Key].ContainsNaN()||(*Bones)[Thumb].ContainsNaN())
            {
                Redraw|=H.Radius>0.f;
                H=Page::FPointer{};
                continue;
            }
            bFinger=true;
            const FVector Tip=(*Bones)[Key];
            const double Separation=FVector::Dist(Tip,(*Bones)[Thumb]);
            const bool bPinch=JXPanelTouch::Pinched(Separation,H.Touch.IsPinching());
            const auto Point=UI.FingerAt(View,Tip,H,Dt);
            H.LastTip=Tip;
            H.bTracked=true;
            FVector2D Pixel=Point.Pixel;
            const double Depth=Point.Depth;
            int Target=Point.Target;
            // Closing the pinch curls the index finger. Keep the last aimed
            // cell at the instant of closure, within a small drift allowance.
            if(bPinch && !H.Touch.IsPinching() && Depth>4. && H.Aim>=0 && Point.Inside &&
                (H.Pixel-Pixel).SizeSquared()<FMath::Square(62.))
            {
                Target=H.Aim;
                Pixel=H.Pixel;
            }
            const auto Touch=H.Touch.Update(Target,Depth,bPinch,Point.Valid,Dt);
            const float Radius=Point.Inside?(Touch.Contact?35.f:FMath::Clamp(20.f+float(Depth)*.48f,19.f,29.f)):0.f;
            if(H.Aim!=Target || H.bDown!=Touch.Contact || (H.Radius>0.f)!=(Radius>0.f) ||
                (Radius>0.f && ((H.Pixel-Pixel).SizeSquared()>4. || FMath::Abs(Radius-H.Radius)>.6f)))
            {
                if(H.Aim!=Target && Target>=0)
                    UE_LOG(LogTemp,Display,TEXT("JX_IMPORT hover=%d side=%d depth_cm=%.1f"),Target,i,Depth);
                H.Pixel=Pixel; H.Radius=Radius; H.Aim=Target; H.bDown=Touch.Contact; Redraw=true;
            }
            if(!Touch.Hover)continue;
            const int Priority=Touch.Pressed?3:Touch.Contact?2:1;
            if(Priority>BestPriority)
            {
                BestPriority=Priority;
                Over=Target;
                VisualContact=Touch.Contact?Target:INDEX_NONE;
                if(Touch.Pressed)
                {
                    Action=Target;
                    Method=bPinch?TEXT("pinch"):TEXT("touch");
                }
            }
        }
        // A controller session can confirm a head-aimed cell without hand joints.
        if(!bFinger)
        {
            Over=UI.RayAt(View,Eye->GetForwardVector());
            static const FKey Confirm[]={EKeys::Gamepad_FaceButton_Bottom,EKeys::Enter,
                FKey(TEXT("PICO_Right_A_Click")),FKey(TEXT("JXFocus3_Right_A_Click")),FKey(TEXT("OculusTouch_Right_A_Click"))};
            for(const FKey& K:Confirm)if(K.IsValid() && PC->WasInputKeyJustPressed(K))Action=Over;
        }
    }
    else
    {
        FVector Origin,Ray;
        if(PC->DeprojectMousePositionToWorld(Origin,Ray))Over=UI.RayAt(Origin,Ray);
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
        else if(Key(EKeys::M)&&UI.Region(Page::StageImprint).W>0)Action=Page::StageImprint;
        else if(Key(EKeys::D))Action=Stage==Page::EPhase::Fixed?Page::FixedNormal:Page::Normal;
        else if(Key(EKeys::H))Action=Stage==Page::EPhase::Fixed?Page::FixedHard:Page::Hard;
        else if(Key(EKeys::SpaceBar) && (Stage==Page::EPhase::Ready||Stage==Page::EPhase::Fixed))Action=Page::Listen;
        else if(Key(EKeys::Left) && (UI.bAdjusting || Stage==Page::EPhase::History))Action=UI.bAdjusting?Page::Earlier:Page::Listen;
        else if(Key(EKeys::Right) && (UI.bAdjusting || Stage==Page::EPhase::History))Action=UI.bAdjusting?Page::Later:Page::Begin;
        else if(UI.HasWorldSwitch() && (Key(EKeys::Left)||Key(EKeys::Right)))
        {
            // Consume the edge even during entrance so the concert cannot adjust the beat offset.
            bPageCommand=true;
            Action=Key(EKeys::Left)?Page::PrevWorld:Page::NextWorld;
        }
        else if(Key(EKeys::Home)&&UI.bAdjusting)Action=Page::Reset;
        for(int I=0;I<UE_ARRAY_COUNT(Numbers);++I)if(Key(Numbers[I]))
        {
            if(Stage==Page::EPhase::EditorList)Action=Page::Edit1+I;
            if(Stage==Page::EPhase::Library && (I<3||I==4))Action=I==4?int(Page::Import):Page::Row1+I;
        }
        const int Context=int(Stage)*2+int(UI.bAdjusting);
        if(Action>=0 && Action<Page::Punch && UI.StageAge>=.18f)
        {
            const auto Cell=UI.Region(Action);
            const FVector2D Mid(Cell.X+.5*Cell.W,Cell.Y+.5*Cell.H);
            if(Cell.W>0.f&&UI.CellAt(Mid)==Action)
            {
                UI.bKeyboardReturn=Action==Page::Back&&(Key(EKeys::R)||Key(EKeys::Escape));
                RequestPress(EPress::Page,Action,UI.WorldAt(Mid),Context);
                bPageCommand=true;
            }
        }
        if(Press.Kind==EPress::Page)Over=Press.Action;
        if(UI.Pressed==Over)VisualContact=Over;
        if(Press.Kind==EPress::Page && !Press.Sent && Press.Page==Context && Press.Time>=Press.Contact-.045)
            VisualContact=Press.Action;
        Action=Contact(EPress::Page,Context);
    }
    if(UI.Feedback!=VisualContact){UI.Feedback=VisualContact;Redraw=true;}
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
    UI.ClearInput(!bXR);
    if(bXR){UI.FlashCell=Action;UI.FlashTime=.15f;ImportPage->RequestRedraw();}
    Game->UpdateIconPointer(2,NAME_None);
    UE_LOG(LogTemp,Display,TEXT("JX_IMPORT action=%d input=%s"),Action,Method);
    if(Action==Page::Begin && (Stage==Page::EPhase::Fixed || Stage==Page::EPhase::Ready || Stage==Page::EPhase::Library))
        Game->CaptureStartPanel(true);
    else Game->ResetStartPanel();
    if(Action==Page::PlayCenter)Action=Page::Listen;
    if(Action==Page::CancelImport)Action=Page::Back;
    if(Action==Page::StageImprint&&UI.Region(Page::StageImprint).W>0)
    {
        if(Game->bPreview)Game->StopAudio();
        Game->PlayUISound(EJXUISound::Click);
        bFromStagePage=true;
        Phase=1.f;
        OpenImprints();
        if(!bDeckOpen){bFromStagePage=false;return;}
        UI.KeepAnchor=true;
        ImportPage->SetVisibility(false,true);
        bPageCommand=true;
        return;
    }
    if(Action==Page::Adjust && Stage==Page::EPhase::Ready)
    {
        UI.bAdjusting=true;UI.StageAge=0;
        Game->PlayUISound(EJXUISound::Click);
        ImportPage->RequestRedraw();
        return;
    }
    if(Action==Page::Done)
    {
        UI.bAdjusting=false;UI.StageAge=0;
        Game->PlayUISound(EJXUISound::Click);
        ImportPage->RequestRedraw();
        return;
    }
    UI.Pending=UI.PendingPreset=INDEX_NONE;
    // All controls terminate in the existing concert, WAV importer, preview
    // clock or chart editor. Never calculate a new score or clock here.
    const FKey Inputs[]={EKeys::R,EKeys::SpaceBar,EKeys::Invalid,EKeys::Enter,EKeys::Left,EKeys::Home,EKeys::Right,
        EKeys::Invalid,EKeys::D,EKeys::H,EKeys::One,EKeys::Two,EKeys::Three,EKeys::Five,
        EKeys::D,EKeys::H,EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,
        EKeys::Six,EKeys::Seven,EKeys::Eight,EKeys::Nine,EKeys::Zero};
    static_assert(UE_ARRAY_COUNT(Inputs)==Page::PrevWorld);
    if(Stage==Page::EPhase::History)
        Game->InputKey(Action==Page::Back?EKeys::R:Action==Page::Listen?EKeys::Left:EKeys::Right);
    else if(UI.HasWorldSwitch()&&(Action==Page::PrevWorld||Action==Page::NextWorld))
    {
        const int32 Entries[]={1,0,2};
        const int32 Next=(BWKit::LevelId(Game->Song)+(Action==Page::PrevWorld?2:1))%3;
        Game->PlayUISound(EJXUISound::Click);
        Game->Menu();
        Game->ActivateRiftEntry(Entries[Next],true);
        UI.KeepAnchor=true;
        ImportPage->SetVisibility(false,true);
        return;
    }
    else if(Stage==Page::EPhase::Fixed&&Action==Page::Listen)
    {
        if(Game->bPreview)Game->StopAudio();else Game->PlayAudio(true);
        Game->PlayUISound(EJXUISound::Click);
    }
    else if(Stage==Page::EPhase::Library && (Action==Page::Begin||Action==Page::Listen||
             Action==Page::Normal||Action==Page::Hard||Action==Page::Adjust))
    {
        // The first highlighted row has not loaded a PCM yet. Complete the
        // requested control only if this exact selection finishes loading.
        UI.Pending=Action;
        UI.PendingPreset=FMath::Clamp(UI.TrackIndex-2,0,2);
        Game->InputKey(Inputs[Page::Row1+UI.PendingPreset]);
    }
    else if(Action==Page::Back && Stage==Page::EPhase::Ready && UI.IsList() && !UI.bKeyboardReturn)
    {
        // This label is 返回选关 on the unified Kit library. A song is
        // already highlighted here. R/Esc still unwind the original stack.
        Game->PlayUISound(EJXUISound::Back);
        Game->Menu();
    }
    else if(Stage==Page::EPhase::Ready && Action>=Page::Row1 && Action<=Page::Row3)
    {
        if(Game->PulsePreset!=Action-Page::Row1)
        {
            Game->OpenPulseLibrary();
            Game->InputKey(Inputs[Action]);
        }
        else Game->PlayUISound(EJXUISound::Click);
    }
    else if(Action==Page::Import && Stage!=Page::EPhase::Library)
    {
        Game->PlayUISound(EJXUISound::Click);
        Game->OpenCustom();
    }
    else if(Action<UE_ARRAY_COUNT(Inputs))
    {
        if(Stage==Page::EPhase::Ready&&UI.bAdjusting&&Action==Page::Back && Game->PulsePreset==INDEX_NONE)
            UI.bAdjusting=false;
        Game->InputKey(Inputs[Action]);
    }
    if(Game->State!=AJXWallConcert::EState::Custom)ImportPage->SetVisibility(false,true);
    else ImportPage->RequestRedraw();
}
