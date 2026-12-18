#include "JXWristUI.h"
#include "../JXXRInteraction.h"
#include "JXWallConcert.h"
#include "PosterGrid.h"
#include "Components/SceneComponent.h"
#include "Components/WidgetComponent.h"
#include "Misc/App.h"
#include "ProceduralMeshComponent.h"
#include "Widgets/SLeafWidget.h"

// A presentation snapshot. The concert can start cleaning up the encounter
// without changing the numbers being read or replayed.
class SJXStagePrint final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SJXStagePrint) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* InOwner,int32 StageIndex,bool Loading)
    {
        Owner=InOwner;
        Stage=StageIndex;
        bLoading=Loading;
    }
    FVector2D ComputeDesiredSize(float)const override {return FVector2D(1600,900);}
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
                  int32 Layer,const FWidgetStyle&,bool)const override
    {
        const auto* UI=Owner.Get();
        if(!UI)return Layer;
        const JXPoster::FPrint Print(*UI,Geo,Out,Layer,LightInk);
        if(bLoading)
        {
            // These are chapter identifiers in gate order, never invented
            // percentages for the engine's asynchronous streaming work.
            const TCHAR* Number=Stage==1?TEXT("01"):Stage==0?TEXT("02"):TEXT("03");
            const TCHAR* Name=Stage==1?TEXT("天体回廊"):Stage==0?TEXT("倒悬之城"):TEXT("脉冲深庭");
            Print.Type(Name,196,190,67,Print.Ink,0.,1180);
            Print.Type(Number,181,462,270,Print.Blue,0.,536);
            Print.Type(TEXT("正在载入")+FString::ChrN(Dots,TEXT('.')),880,477,64,Print.Ink,0.,565.);
            return Layer;
        }
        Print.Type(TEXT("最终得分"),158,155,63,Print.Ink,0.,680.);
        Print.Type(FString::FromInt(Score),144,368,204,Print.Blue,0.,672.);
        static constexpr const TCHAR* Labels[]={TEXT("格挡"),TEXT("命中"),TEXT("失误"),
            TEXT("精准闪避"),TEXT("重击打断"),TEXT("Perfect")};
        for(int I=0;I<UE_ARRAY_COUNT(Labels);++I)
        {
            const double Y=132.+78.*I;
            Print.Type(Labels[I],937,Y,44,Print.Ink,0.,304.);
            Print.Type(Values[I],1448,Y,49,Print.Ink,1.,189.);
        }
        return Layer;
    }

    FString Values[6];
    int32 Score=-1, Dots=1;
    bool LightInk=false;
private:
    TWeakObjectPtr<AJXWristUI> Owner;
    bool bLoading=false;
    int32 Stage=0;
};

bool AJXWristUI::ShowTextPage(bool Loading)
{
    if(bDeckOpen)CloseImprints(false);
    if(bReadingRules)HideRules();
    bSettingsOpen=bGuide=false;
    for(auto* Mesh:{Left.Get(),Right.Get(),Projector.Get()})Mesh->SetVisibility(false);
    Menu->SetVisibility(false);
    ScanTime=0;
    bPageAnchored=false;
    ShowPage->SetVisibility(false);
    ShowPage->SetManuallyRedraw(true);
    StagePrint=SNew(SJXStagePrint,this,Game->Song,Loading);
    ShowPage->SetSlateWidget(StagePrint);
    ShowPage->SetTintColorAndOpacity(FLinearColor(1,1,1,0));
    ShowPage->RequestRedraw();
    UE_LOG(LogTemp,Display,TEXT("ShowPage %s"),Loading?TEXT("Loading"):TEXT("Results"));
    return true;
}

void AJXWristUI::PresentResults(int32 Blocks,int32 Misses,int32 Interrupts)
{
    if(bInLobby||bShowingResults||!ShowTextPage(false))return;
    bShowingResults=true;
    bScoreDismissed=false;
    bLoadingWorld=false;
    bSuspended=false;
    DisplayedScore=GetWristScore();
    const int32 Stats[]={Blocks,Game->Attacks,Misses,Game->CityPreciseDodgeCues.Num(),Interrupts,Game->RunPerfects};
    for(int32 I=0;I<UE_ARRAY_COUNT(Stats);++I)StagePrint->Values[I]=FString::FromInt(Stats[I]);
    UE_LOG(LogTemp,Display,TEXT("ShowResults score=%d blocks=%d hits=%d misses=%d dodge=%d interrupts=%d perfect=%d"),
        DisplayedScore,Blocks,Game->Attacks,Misses,Game->CityPreciseDodgeCues.Num(),Interrupts,Game->RunPerfects);
}

void AJXWristUI::TickShowPage(float Dt)
{
    constexpr float FadeInSeconds=1.8f,ReadingSeconds=10.f,FadeOutSeconds=2.f;
    constexpr float FadeOutStart=FadeInSeconds+ReadingSeconds;
    if(bShowingResults && (bScoreDismissed||ScanTime>=FadeOutStart+FadeOutSeconds))
    {
        ShowPage->SetVisibility(false);
        return;
    }
    if(bXR&&!FApp::HasVRFocus())
    {
        bPageAnchored=false;
        ShowPage->SetVisibility(false);
        return;
    }
    if(!bPageAnchored || bShowingResults || bXR)
    {
        const auto Forward=Eye->GetForwardVector();
        // XR loading and scores follow the live eye pose, including head tilt.
        const FVector Up=(bShowingResults || bXR)?Eye->GetUpVector():FVector::UpVector;
        const double Distance=bXR?46.:bShowingResults?16.:66.;
        const double Scale=Distance*(bXR?1.39*JXXRInteraction::TextScale:1.60*DesktopFit)/1600.;
        ShowPage->SetWorldTransform(FTransform(FRotationMatrix::MakeFromXZ(-Forward,Up).ToQuat(),
            Eye->GetComponentLocation()+Forward*Distance,FVector(Scale)));
        bPageAnchored=true;
    }
    ShowPage->SetVisibility(!bSettingsOpen);
    const bool Restarting=bShowingResults && ScanTime==0.f;
    ScanTime+=Restarting?FMath::Min(Dt,.05f):Dt;
    const float In=Restarting?0.f:FMath::SmoothStep(0.f,bLoadingWorld?.4f:FadeInSeconds,ScanTime);
    const float Out=bLoadingWorld?0.f:FMath::SmoothStep(FadeOutStart,FadeOutStart+FadeOutSeconds,ScanTime);
    ShowPage->SetTintColorAndOpacity(FLinearColor(1,1,1,In*(1.f-Out)));

    // Component tint controls opacity. Repaint the render target only when
    // the content changes, even during the ten-second reading interval.
    const bool Light=LightOnDark();
    const int32 Dots=bLoadingWorld?1+int(ScanTime*2.4f)%3:1;
    const int32 Score=bLoadingWorld?0:FMath::RoundToInt(DisplayedScore*FMath::SmoothStep(.42f,1.15f,ScanTime));
    if(StagePrint->LightInk!=Light||StagePrint->Dots!=Dots||StagePrint->Score!=Score)
    {
        StagePrint->LightInk=Light;
        StagePrint->Dots=Dots;
        StagePrint->Score=Score;
        StagePrint->Invalidate(EInvalidateWidgetReason::Paint);
        ShowPage->RequestRedraw();
    }
}

