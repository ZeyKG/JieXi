#include "JXWristUI.h"
#include "../JXXRInteraction.h"
#include "JXWallConcert.h"
#include "JXPulseLibrary.h"
#include "../JXCityCarThrow.h"
#include "../JXPulseChairs.h"
#include "Animation/AnimSequence.h"
#include "NiagaraComponent.h"
#include "Misc/Paths.h"
#include "KitMotion.h"
#include "Components/SceneComponent.h"
#include "Components/WidgetComponent.h"
#include "Misc/App.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "ProceduralMeshComponent.h"
#include "Widgets/SLeafWidget.h"

namespace JXPageMotion
{
using namespace BWKit;
constexpr float ScoreSeconds=8.f;
constexpr float ExitAt=ScoreSeconds-.70f;

static float Strike(float Age,float Start,float Length)
{
    const float R=FMath::Clamp(1.f-(Age-Start)/Length,0.f,1.f);
    return 1.f-R*R*R;
}

static float Window(float Age,float Start,float Length,float EndDelay,float EndLength)
{
    return Strike(Age,Start,Length)*Strike(ScoreSeconds-Age,EndDelay,EndLength);
}

// Crop in Kit coordinates. Text and photography retain their original aspect
// ratios throughout a reveal, even on the narrowest strip of the image.
static void Reveal(const FPaint& D,const FSlice& Art,int32 L,int32 T,int32 R,int32 B,
                   float Amount,bool Reverse=false,bool Vertical=false)
{
    if(Amount<=0.f)return;
    const int32 N=FMath::RoundToInt(Amount*(Vertical?B-T:R-L));
    if(!N)return;
    if(Vertical){if(Reverse)T=B-N;else B=T+N;}
    else {if(Reverse)L=R-N;else R=L+N;}
    const FSlice Cut={Art.Sheet,Art.U+L-Art.X,Art.V+T-Art.Y,R-L,B-T,L,T};
    D.Quad(Cut,L,T,R-L,B-T,FLinearColor::White);
    if(Amount>=1.f)return;
    const float Weight=FMath::Min(float(N),2.f+18.f*(1.f-Amount));
    if(Vertical)D.Line(L,Reverse?T:B-Weight,R-L,Weight,V2::Lavender());
    else D.Line(Reverse?L:R-Weight,T,Weight,B-T,V2::Lavender());
}

static void LoadArtwork(const FPaint& D,int32 Level,float Age)
{
    const FSlice& A=V2::Load[Level];
    if(Age>=.69f){D.Art(A);return;}
    D.BeginRun();
    D.Line(0,0,1920,1080,Color(0x0A0A12));
    D.BeginRun();
    // The right-hand stage image cuts against two opposing title lines.
    // The left crop encloses even the longest English title, CORRIDOR.
    for(int32 J=0;J<4;++J)
        Reveal(D,A,1376+136*J,0,1512+136*J,856,Strike(Age,.032f*(3-J),.39f),J%2!=0,true);
    Reveal(D,A,0,0,1376,152,Strike(Age,.025f,.32f));
    Reveal(D,A,0,152,1376,289,Strike(Age,.09f,.33f));
    Reveal(D,A,0,289,1376,436,Strike(Age,.145f,.39f),true);
    Reveal(D,A,0,436,1376,585,Strike(Age,.206f,.39f));
    Reveal(D,A,0,585,1376,856,Strike(Age,.186f,.35f),true,true);
    Reveal(D,A,0,856,1920,1080,Strike(Age,.24f,.31f));
}

static void ResultArtwork(const FPaint& D,int32 Level,bool Victory,float Age)
{
    const FSlice& A=V2::Score[Level];
    if(Age>=1.15f && Age<ExitAt)
    {
        D.Art(A);
        if(!Victory)D.Art(V2::Defeat[Level]);
        return;
    }
    D.BeginRun();
    // The spine closes last. The four photographic shutters travel in pairs.
    Reveal(D,A,138,80,274,990,Window(Age,-.012f,.285f,0.f,.25f),false,true);
    for(int32 I=0;I<4;++I)
        Reveal(D,A,274+697*I/4,80,274+697*(I+1)/4,602,
            Window(Age,.043f+.035f*I,.38f,.075f+.032f*I,.30f),I%2!=0,true);
    Reveal(D,A,274,602,971,696,Window(Age,.18f,.29f,.24f,.26f));
    const float Verdict=Window(Age,.245f,.30f,.28f,.26f);
    if(Victory)Reveal(D,A,274,696,971,792,Verdict,true);
    else
    {
        // FAILED replaces the complete line, including the photo underneath.
        Reveal(D,A,274,696,304,792,Verdict,true);
        Reveal(D,V2::Defeat[Level],304,696,908,792,Verdict,true);
        Reveal(D,A,908,696,971,792,Verdict,true);
    }
    Reveal(D,A,274,792,971,990,Window(Age,.33f,.34f,.32f,.24f),false,true);
    // Keep a dark backing under the numbers until the last row retracts.
    D.BeginRun();
    D.Line(971,80,811*Window(Age,.085f,.26f,.08f,.22f),910,Color(0x0A0A12));
    D.BeginRun();
    Reveal(D,A,971,80,1782,270,Window(Age,.22f,.30f,.18f,.24f));
    Reveal(D,A,971,270,1782,472,Window(Age,.31f,.29f,.22f,.28f));
    for(int32 I=0;I<6;++I)
        Reveal(D,A,971,472+I*59,1782,531+I*59,Window(Age,.445f+.065f*I,.255f,.27f+.037f*I,.19f));
    Reveal(D,A,971,826,1782,990,Window(Age,.42f,.21f,.19f,.28f));
}
}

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
        using namespace BWKit;
        const FPaint Draw(*UI,Geo,Out,Layer,0,0,1600.f/1920.f);
        const int Level=LevelId(Stage);
        const FLinearColor LilacInk=Color(0xCDBDFF);
        using namespace JXPageMotion;
        if(bLoading)
        {
            LoadArtwork(Draw,Level,Age);
            const float Credit=Strike(Age,.39f,.27f);
            if(TrackIndex<5)
            {
                Draw.Art(V2::LoadCredit[TrackIndex],-44*(1-Credit),0,FLinearColor::White.CopyWithNewOpacity(Credit));
                Draw.Art(V2::Bpm[TrackIndex],36*(1-Credit),0,FLinearColor::White.CopyWithNewOpacity(Credit));
            }
            else Draw.Credit(Track,108-44*(1-Credit),646,34,FLinearColor::White.CopyWithNewOpacity(Credit),0,926);
            Draw.Art(V2::ModeText[Hard],0,23*(1-Credit),FLinearColor::White.CopyWithNewOpacity(Credit));
            const float Bar=1698*Preparation;
            const float Readout=Strike(Age,.43f,.24f);
            Draw.BeginRun();
            Draw.Line(111,823,Bar,8,V2::Lavender(Readout));
            Draw.Box(103+Bar,819,16,16,8,Color(0xD4ED93,Readout));
            Draw.Led(Pad(FMath::FloorToInt(Preparation*100)),1752,751,72,LilacInk.CopyWithNewOpacity(Readout),1);
        }
        else
        {
            ResultArtwork(Draw,Level,Victory,Age);
            const float Caption=Window(Age,.44f,.23f,.38f,.20f);
            Draw.Body(Hard?TEXT("困难模式"):TEXT("普通模式"),1698,202-15*(1-Caption),21,Gray(Caption),1,210);
            const float Number=Window(Age,.43f,.26f,.30f,.17f);
            Draw.Led(FString::FromInt(FMath::Max(0,Score)),1698,362+25*(1-Number),96,
                LilacInk.CopyWithNewOpacity(Number),1,1.42f,476);
            if(TrackIndex<5)Draw.Art(V2::ScoreTrack[TrackIndex],-34*(1-Caption),0,FLinearColor::White.CopyWithNewOpacity(Caption));
            else Draw.Credit(Track,323-34*(1-Caption),921,27,White(Caption),0,559);
            constexpr int Order[]={1,5,0,3,4,2};
            for(int32 I=0;I<6;++I)
            {
                const float RowProgress=Window(Age,.57f+.065f*I,.21f,.35f+.036f*I,.17f);
                Draw.Credit(Values[Order[I]],1696-52*(1-RowProgress),502+I*59,33,White(RowProgress),1,198);
            }
            const bool Leaving=Age>=ExitAt;
            V2::Glitch(Draw,V2::ScoreHint,Age-(Leaving?ExitAt:.82f),Leaving);
        }
        return Layer;
    }

    float Age=0,Preparation=0;
    bool Hard=false,Victory=false;
    int32 TrackIndex=5;
    FString Track;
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
    StagePrint->Hard=Game->bPulseHard;
    StagePrint->Victory=Game->bWon;
    StagePrint->TrackIndex=BWKit::TrackId(Game->Song,Game->PulsePreset);
    if(Game->Song==2)
    {
        const int32 Preset=Game->PulsePreset;
        StagePrint->Track=Preset>=0&&Preset<int32(UE_ARRAY_COUNT(JXPulseLibrary::Songs))?
            FString(JXPulseLibrary::Songs[Preset].Title):FPaths::GetBaseFilename(Game->LocalPath);
    }
    else if(Game->Songs.IsValidIndex(Game->Song))StagePrint->Track=Game->Songs[Game->Song].Title;
    if(StagePrint->Track.Len()>36)StagePrint->Track=StagePrint->Track.Left(23)+TEXT("…")+StagePrint->Track.Right(9);
    ShowPage->SetSlateWidget(StagePrint);
    ShowPage->SetTintColorAndOpacity(FLinearColor(1,1,1,0));
    ShowPage->RequestRedraw();
    UE_LOG(LogTemp,Display,TEXT("ShowPage %s"),Loading?TEXT("Loading"):TEXT("Results"));
    return true;
}

void AJXWristUI::PresentResults(int32 Blocks,int32 Misses,int32 Interrupts)
{
    if(bInLobby||bShowingResults||Game->State!=AJXWallConcert::EState::Results)return;
    // Results is also the free-exploration state. Only delay the board.
    // The concert keeps its own score, save, input and post-audio clocks.
    const auto Playing=[](const UNiagaraComponent* FX)
    {
        return FX && FX->IsVisible() && FX->IsActive() && !FX->IsComplete();
    };
    // Astral already waits for both the death pose and the authored fade.
    // Its phase enum can remain Dying even after the actor has disappeared.
    if(Game->AstralDeathStorm.IsValid() || Playing(Game->AstralDeathFX.Get()))return;
    if(const auto* Finale=Game->PulseChairs.Get(); Finale && Finale->DeathAt>=0.)
    {
        // The last wind particles switch from the song clock to auto-destroy.
        if(!Finale->bFallen || (Finale->bWindFinale && Playing(Finale->Storm.Get())))return;
    }
    using Fall=AJXWallConcert::ECityMageDefeatStage;
    if(Game->CityMageDefeatStage!=Fall::None && Game->CityMageBody.IsValid() && Game->Boss && Game->Muzzle)
    {
        // The impact is only the start of the final flare and vehicle drop.
        // DesiredAge keeps a live component parked at the end (IsActive never
        // clears). Use its actual driving clock. The 60 Hz Gallery cache ends
        // with Spark_Death at 7.2334 s, after the flare and refraction.
        constexpr double LastSpiritFrame=7.50;
        if(Game->CityMageDefeatStage!=Fall::Landed ||
           (Game->CityMageDown && Game->CityMageFallElapsed<Game->CityMageDown->GetPlayLength()) ||
           (Game->CityCars && !Game->CityCars->bCleared) ||
           (Game->CityMageDeathFX.IsValid() && Game->CityMageDefeatElapsed<LastSpiritFrame))return;
    }
    if(!ShowTextPage(false))return;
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
    using namespace JXPageMotion;
    if(bShowingResults && bScoreDismissed)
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
    const bool FirstVisibleFrame=bShowingResults && !bPageAnchored && ScanTime==0.f;
    if(!bPageAnchored)
    {
        // Leave the readout in the room, beyond the reach of the wrist menu.
        // Looking aside during the count-in or the victory sequence is free.
        const auto* Front=Game->RoundFront();
        const auto Forward=Front?Front->GetUnitAxis(EAxis::X):bXR?JXPanelTouch::Facing(Eye->GetForwardVector()):Eye->GetForwardVector();
        const FVector Up=bXR?FVector::UpVector:Eye->GetUpVector();
        // Keep the results print beyond arm's reach without enlarging it in
        // proportion to the distance. Loading still uses its original framing.
        const double Distance=bShowingResults?200.:(bXR?130.:86.);
        const double Width=bShowingResults ? (bXR?232.:FMath::Min(232.,Distance*1.50*DesktopFit)) :
            Distance*(bXR?JXPanelTouch::PanelWidthCm/JXPanelTouch::PanelDepthCm:1.75*DesktopFit);
        const double Scale=Width/1600.;
        ShowPage->SetWorldTransform(FTransform(FRotationMatrix::MakeFromXZ(-Forward,Up).ToQuat(),
            (Front?Front->GetLocation():Eye->GetComponentLocation())+Forward*Distance-Up*(bXR?4.:0.),FVector(Scale)));
        UE_LOG(LogTemp,Display,TEXT("JX_PANEL %s anchor=%s depth=%.1f width=%.1f"),bShowingResults?TEXT("results"):TEXT("loading"),
            *ShowPage->GetComponentLocation().ToString(),Distance,Scale*1600.);
        bPageAnchored=true;
    }
    const float Previous=ScanTime;
    // Dt on the first frame belongs to the preceding battle or transition.
    if(!FirstVisibleFrame)ScanTime+=Dt;
    if(bShowingResults && ScanTime>=ScoreSeconds)
    {
        bScoreDismissed=true;
        ShowPage->SetVisibility(false);
        UE_LOG(LogTemp,Display,TEXT("ShowResults hidden song=%d elapsed=%.3f settings=%d"),Game->Song,ScanTime,bSettingsOpen);
        return;
    }
    ShowPage->SetVisibility(!bSettingsOpen);
    ShowPage->SetTintColorAndOpacity(FLinearColor::White);

    // The static reading interval needs no redraw. Include the first settled
    // frame as well, even if a slow frame crossed the animation boundary.
    const bool Light=LightOnDark();
    const int32 Dots=bLoadingWorld?1+int(ScanTime*2.4f)%3:1;
    const int32 Score=bLoadingWorld?0:FMath::RoundToInt(DisplayedScore*FMath::SmoothStep(.42f,1.15f,ScanTime));
    // Progress tracks the room's readiness and the existing pre-roll clock.
    const float Last=StagePrint->Preparation;
    if(bLoadingWorld)
    {
        const bool Ready=Game->State==AJXWallConcert::EState::Preroll;
        const float Room=Ready ? 1.f : !Game->Stream ? .04f : Game->Stream->IsLevelVisible() ? .90f :
            Game->Stream->IsLevelLoaded() ? .61f : .18f;
        const float CountIn=Game->bRiftRound?FMath::Clamp(float((GetWorld()->GetTimeSeconds()-
            Game->RiftRestoredAt)/AJXWallConcert::RiftSilence),0.f,1.f):Room;
        StagePrint->Preparation=FMath::Max(Last,.35f*Room+.65f*CountIn);
    }
    StagePrint->Age=ScanTime;
    if(Previous<(bLoadingWorld?.70f:1.48f) || (bShowingResults && ScanTime>=ExitAt) ||
       Last!=StagePrint->Preparation || StagePrint->LightInk!=Light || StagePrint->Dots!=Dots || StagePrint->Score!=Score)
    {
        StagePrint->LightInk=Light;
        StagePrint->Dots=Dots;
        StagePrint->Score=Score;
        StagePrint->Invalidate(EInvalidateWidgetReason::Paint);
        ShowPage->RequestRedraw();
    }
}
