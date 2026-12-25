#include "JXWallConcert.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Components/SkeletalMeshComponent.h"
#include "HissBurst.h"
#include "JXCityCarThrow.h"
#include "JXCityHandPhase.h"
#include "JXFractureRoom.h"
#include "JXWallAudio.h"
#include "JXWallCueLayout.h"
#include "JXWallPlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "UnrealClient.h"
#include "Components/PostProcessComponent.h"
#include "JXThunderGlove.h"
#include "JXFireGlove.h"
#include "JXElementImpact.h"
#include "JXPulseChairs.h"
#include "JXWaterBolt.h"
#include "NatureWater.h"
#include "NiagaraComponent.h"
#include "JXWaterShield.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "VoidShieldComponent.h"

namespace
{
// The same room queries are used by the live attack and defense paths. The experiment
// changes only the PIE copy's material durability and restores it before selecting a song.
struct FBattleTestOutput
{
    FString Directory;
    FString Report;
    bool bPassed=true;
    TSet<FString> Screens;
    void Line(const FString& Detail)
    {
        Report+=Detail+LINE_TERMINATOR;
        UE_LOG(LogTemp,Display,TEXT("JX_V64_PIE %s"),*Detail);
        FFileHelper::SaveStringToFile(Report,*FPaths::Combine(Directory,TEXT("report.txt")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }
    void Check(bool Pass,const FString& Name,const FString& Detail=FString())
    {
        bPassed &= Pass;
        Line(FString::Printf(TEXT("%s %s %s"),Pass?TEXT("PASS"):TEXT("FAIL"),*Name,*Detail));
    }
    bool Frame(const FString& Name,double Seconds)
    {
        if(Screens.Contains(Name) || FScreenshotRequest::IsScreenshotRequested())return false;
        FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory,Name+TEXT(".png")),false,false);
        Screens.Add(Name);
        Line(FString::Printf(TEXT("FRAME %s pcmSong=%.5f"),*Name,Seconds));
        return true;
    }
    void VerifyFrames()
    {
        for(const FString& Name:Screens)
        {
            FImage Img;
            const bool Loaded=FImageUtils::LoadImage(*FPaths::Combine(Directory,Name+TEXT(".png")),Img);
            double Low=1.e9,High=-1.;
            if(Loaded)for(int Y=Img.SizeY/8;Y<Img.SizeY*7/8;Y+=12)for(int X=Img.SizeX/8;X<Img.SizeX*7/8;X+=12)
            {
                const auto P=Img.GetOnePixelLinear(X,Y);
                const double L=.2126*P.R+.7152*P.G+.0722*P.B;
                Low=FMath::Min(Low,L);High=FMath::Max(High,L);
            }
            Check(Loaded && Img.SizeX>32 && Img.SizeY>32 && High-Low>.002,Name,
                FString::Printf(TEXT("size=%dx%d sampledLinearRange=%.5f"),Img.SizeX,Img.SizeY,High-Low));
            if(Loaded && Name==TEXT("01-sealed"))
            {
                // A valid-looking editor viewport can contain buildings and gizmos. The two
                // gameplay health meters distinguish the presented PIE frame from that stale image.
                int32 LifePixels=0,BossPixels=0;
                for(int Y=4;Y<Img.SizeY/4;Y+=2)for(int X=4;X<Img.SizeX-4;X+=2)
                {
                    if(X>Img.SizeX/4 && X<Img.SizeX*3/4)continue;
                    const FColor P=Img.GetOnePixelLinear(X,Y).ToFColorSRGB();
                    if(X<Img.SizeX/4 && P.G>150 && P.B>140 && P.R<.75*P.G && FMath::Abs(int(P.G)-int(P.B))<50)++LifePixels;
                    if(X>Img.SizeX*3/4 && P.R>175 && P.G>100 && P.G>.65*P.R && P.B<.8*P.G)++BossPixels;
                }
                Check(LifePixels>=8 && BossPixels>=8,TEXT("frame.sealedHasGameplayHUD"),
                    FString::Printf(TEXT("lifePixels=%d bossPixels=%d"),LifePixels,BossPixels));
            }
        }
    }
};

bool Query(const UJXFractureRoom& Room,FVector From,FVector To,float Radius,int32 Expected)
{
    int32 Face=INDEX_NONE; FVector Hit; float Fraction=1.f;
    const bool Block=Room.SweepStructure(From,To,Radius,Face,Hit,Fraction);
    return Expected==INDEX_NONE ? (!Block && Face==INDEX_NONE) :
        (Block && Face==Expected && Fraction>=0.f && Fraction<1.f);
}

void CheckRoom(UJXFractureRoom& Room,FBattleTestOutput& Out)
{
    const int OriginalDurability=Room.ShardDurability,OriginalPieces=Room.ShardsPerBlock;
    Room.ShardDurability=2;Room.ShardsPerBlock=1;
    const FVector Normals[]={FVector::ForwardVector,FVector::RightVector,-FVector::ForwardVector,-FVector::RightVector,FVector::UpVector};
    const FTransform Frame=Room.GetComponentTransform();
    for(int Face=0;Face<5;++Face)
    {
        Room.ResetWalls();
        const float Lateral[]={-.22958f,.54815f,.06482f,-.59237f,.29413f};
        const float Height[]={.40882f,.89090f,.89167f,.89374f,-.81662f};
        const FVector Middle=Room.GetWallImpact(Face,Lateral[Face],Height[Face]);
        const FVector Axis=Frame.TransformVectorNoScale(Normals[Face])*75.;
        const FVector In=Middle-Axis, Outside=Middle+Axis;
        const bool Closed=Query(Room,In,Outside,2.f,Face) && Query(Room,Outside,In,2.f,Face);
        int32 HitFace=INDEX_NONE;FVector Hit;
        const bool First=!Room.StrikeSegment(In,Outside,.5f,HitFace,Hit) && HitFace==Face &&
            Room.GetStruckShardCount()==0 && Query(Room,Outside,In,.5f,Face);
        const bool Broken=Room.StrikeSegment(Outside,In,.5f,HitFace,Hit) && HitFace==Face && Room.GetStruckShardCount()==1;
        const bool Hole=Query(Room,In,Outside,.5f,INDEX_NONE) && Query(Room,Outside,In,.5f,INDEX_NONE);
        Out.Check(Closed && First && Broken && Hole,FString::Printf(TEXT("material.face.%d"),Face),
            FString::Printf(TEXT("sealedBoth=%d firstAbsorbed=%d secondBroke=%d holeBoth=%d"),Closed,First,Broken,Hole));
        if(Face!=0)continue;
        bool Narrow=false;
        for(int Z=-24;Z<=24 && !Narrow;Z+=3)for(int Y=-30;Y<=30 && !Narrow;Y+=3)
        {
            const FVector Step=Frame.TransformVectorNoScale(FVector(0.,Y,Z));
            Narrow=Query(Room,In+Step,Outside+Step,.5f,INDEX_NONE) && Query(Room,Outside+Step,In+Step,.5f,INDEX_NONE) &&
                Query(Room,In+Step,Outside+Step,8.5f,Face) && Query(Room,Outside+Step,In+Step,8.5f,Face);
        }
        Out.Check(Narrow && Room.GetStruckShardCount()==1,TEXT("material.narrow"),TEXT("thin centreline passes in both directions; full-radius ball meets an edge; queries consume no pieces"));
    }
    Room.ResetWalls();
    const FVector Floor=Frame.TransformPosition(FVector(19.,-31.,0.)), Up=Frame.GetUnitAxis(EAxis::Z)*65.;
    int32 Side=INDEX_NONE;FVector Point;
    const bool A=!Room.StrikeSegment(Floor+Up,Floor-Up,8.f,Side,Point) && Side==5;
    const bool B=!Room.StrikeSegment(Floor-Up,Floor+Up,8.f,Side,Point) && Side==5;
    Out.Check(A&&B&&Room.GetStruckShardCount()==0 && Room.GetFloor()->GetCollisionProfileName()==TEXT("BlockAll"),
        TEXT("material.floor"),TEXT("both directions blocked; retained player collision"));
    Room.ShardDurability=OriginalDurability;Room.ShardsPerBlock=OriginalPieces;Room.ResetWalls();
}
}

struct FJXWallEditorRegression
{
    enum class EStep { Init, City, Grove, Local, LocalResult, SetupDefense, Defense, DeathResult, SetupShots, Victory, VictoryResult, Return, Verify, Done };
    enum class EResultExploreStep { Off, Select, Load, Preserve, Walk, Aim, Impact, Pointer, PointerClick, Route };
    EStep Step=EStep::Done;
    EResultExploreStep ResultStep=EResultExploreStep::Off;
    TWeakObjectPtr<AJXWallConcert> Owner;
    FBattleTestOutput Output;
    FString LocalFile;
    FString ResultLocalFile;
    FVector ResultPawnBefore=FVector::ZeroVector;
    int32 ResultCase=0, ResultShot=0, ResultShards=0;
    float ResultFaceOpen=0.f;
    double ResultPhaseAt=0., ResultSongTime=0.;
    bool bArmed=false;
    double Began=0.,StepStarted=0.;
    double LocalSeconds=0.,RepeatedShotStamp=-1.;
    int32 SeenHP=5,PriorIndex=0,ActualLosses=0;
    bool bChangedOpening=false,bBlockedAtLaunch=false,bSafeAtBeat=false,bGuardDuringPunch=false;
    bool bSawDefense=false,bSawLiveShot=false,bPausedOnce=false,bResumePending=false,bCheckedNoExtraShot=false;
    bool bCityCover=false,bCityFired=false,bCityOpening=false,bCityGuardDown=false,bCityCounter=false,bCityAimChecked=false;
    bool bTurned=false,bTurnArrival=false;
    FRotator BeforeTurn=FRotator::ZeroRotator;
    double CityContact=0.,CityOpenedAt=0.,CityFireTime=0.;
    FVector CityAim=FVector::ZeroVector;
    int32 ActiveGuard=INDEX_NONE;
    double PauseCursor=0.,PauseTime=0.;
    FVector FixedEmitter=FVector::ZeroVector;
    FDelegateHandle StartHandle,EndHandle,TickHandle;
    FJXWallEditorRegression()
    {
        StartHandle=FEditorDelegates::PostPIEStarted.AddRaw(this,&FJXWallEditorRegression::Started);
        EndHandle=FEditorDelegates::EndPIE.AddRaw(this,&FJXWallEditorRegression::Ended);
        TickHandle=FWorldDelegates::OnWorldPostActorTick.AddRaw(this,&FJXWallEditorRegression::Tick);
    }
    ~FJXWallEditorRegression()
    {
        FEditorDelegates::PostPIEStarted.Remove(StartHandle);FEditorDelegates::EndPIE.Remove(EndHandle);
        FWorldDelegates::OnWorldPostActorTick.Remove(TickHandle);
    }
    void Arm(const TArray<FString>& Args)
    {
        if(!GEditor || GEditor->PlayWorld || Args.Num()>1 || Owner.IsValid())
        {UE_LOG(LogTemp,Warning,TEXT("JX_V64_PIE Arm once in the editor before Play; optional quoted local WAV path."));return;}
        LocalFile=Args.IsEmpty()?FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("V6QA/Local input 122.wav")):Args[0];
        bArmed=true;
        UE_LOG(LogTemp,Display,TEXT("JX_V64_PIE armed. Use the ordinary WallRoom Play toolbar."));
    }
    void Next(EStep To){Step=To;StepStarted=FPlatformTime::Seconds();}
    void Started(bool Simulating)
    {
        if(!bArmed)return;
        bArmed=false;
        if(Simulating || !GEngine || !GEditor)return;
        UWorld* World=nullptr;int Worlds=0;
        for(const FWorldContext& C:GEngine->GetWorldContexts())if(C.WorldType==EWorldType::PIE && C.World()){World=C.World();++Worlds;}
        if(Worlds!=1 || World->GetNetMode()!=NM_Standalone || !World->GetMapName().EndsWith(TEXT("L_JX_WallRoom")))
        {UE_LOG(LogTemp,Warning,TEXT("JX_V64_PIE requires one WallRoom PIE viewport."));return;}
        for(TActorIterator<AJXWallConcert> It(World);It;++It){if(Owner.IsValid()){Owner.Reset();return;}Owner=*It;}
        if(!Owner.IsValid())return;
        Output={};
        Output.Directory=FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("V64PIE"),
            FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S-"))+FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(6)));
        IFileManager::Get().MakeDirectory(*Output.Directory,true);
        Output.Line(FString::Printf(TEXT("BEGIN actual GUI PIE map=%s input=synthetic fixture-and-normal-phases output=%s"),*World->GetMapName(),*Output.Directory));
        Began=FPlatformTime::Seconds();
        SeenHP=5;PriorIndex=0;ActualLosses=0;bChangedOpening=false;bBlockedAtLaunch=false;bSafeAtBeat=false;
        bGuardDuringPunch=false;bSawDefense=false;bSawLiveShot=false;bPausedOnce=false;bResumePending=false;
        bCityCover=bCityFired=bCityOpening=bCityGuardDown=bCityCounter=bCityAimChecked=false;
        bTurned=bTurnArrival=false;
        CityAim=FVector::ZeroVector;
        ActiveGuard=INDEX_NONE;LocalSeconds=0.;RepeatedShotStamp=-1.;bCheckedNoExtraShot=false;
        Next(EStep::Init);
    }
    void Ended(bool)
    {
        if(Owner.IsValid() && Step!=EStep::Done)Output.Line(TEXT("INTERRUPTED before suite completion"));
        Owner.Reset();Step=EStep::Done;
    }
    void Tick(UWorld* World,ELevelTick,float);
    void ClickResult(AJXWallConcert& C,int32 Button);
    void ShotMatrix(AJXWallConcert& C);
    void CheckCityCombat(const TArray<FString>& Args);
    void DefenseRound(AJXWallConcert& C);
    bool ClickEdge(AJXWallConcert& C,FKey Key,bool Down,double Stamp);
    void Done(AJXWallConcert& C);
    void ArmResultExplore();
    void TickResultExplore(UWorld* World);
    void FinishResultExplore();
};

namespace
{
// Material-only fixture. This opens the exact finite sweep through every overlapping
// prism. No HP, collision result, score, or attack clock is injected.
bool OpenLane(UJXFractureRoom& Room,const FVector& From,const FVector& To,float Radius)
{
    for(int32 I=0;I<100;++I)
    {
        FVector Hit;int32 Side=INDEX_NONE;float T=1.;
        if(!Room.SweepStructure(From,To,Radius,Side,Hit,T))return true;
        if(Side==5)return false;
        Room.StrikeSegment(From,To,Radius,Side,Hit);
    }
    return false;
}

// Prefer live bones with a clear physical route. This only directs the test camera;
// the normal sight, projectile and real visible triangle test still decide the impact.
bool ThroughHoleAim(AActor& Boss,const UJXFractureRoom& Room,FVector Eye,float Radius,FVector& Aim)
{
    double Best=TNumericLimits<double>::Max();
    const TInlineComponentArray<UStaticMeshComponent*> StaticParts(&Boss);
    for(const USkinnedMeshComponent* Skin:TInlineComponentArray<USkinnedMeshComponent*>(&Boss))
    {
        if(!Skin->IsRegistered() || !Skin->IsVisible() || Skin->bHiddenInGame || !Skin->GetSkinnedAsset())continue;
        for(int32 Bone=0;Bone<Skin->GetNumBones();++Bone)
        {
            const FVector P=Skin->GetSocketLocation(Skin->GetBoneName(Bone));
            const FVector Delta=P-Eye;
            double Rank=FVector::DistSquared(P,Skin->Bounds.Origin);
            for(const UStaticMeshComponent* Static:StaticParts)
                if(Static->IsRegistered() && Static->IsVisible() && !Static->bHiddenInGame &&
                    FMath::LineBoxIntersection(Static->Bounds.GetBox().ExpandBy(Radius),Eye,P,Delta)){Rank+=1.e7;break;}
            if(Rank>=Best || !Query(Room,Eye,P,Radius,INDEX_NONE))continue;
            Best=Rank;Aim=P;
        }
    }
    return Best<TNumericLimits<double>::Max();
}
}

bool FJXWallEditorRegression::ClickEdge(AJXWallConcert& C,FKey Key,bool Down,double Stamp)
{
    auto* PC=Cast<AJXWallPlayerController>(C.GetWorld()->GetFirstPlayerController());
    if(!PC)return false;
    FInputKeyEventArgs Event=FInputKeyEventArgs::CreateSimulated(Key,Down?IE_Pressed:IE_Released,Down?1.f:0.f);
    const double Platform=C.PlatformTimeForSongStamp(Stamp);
#if PLATFORM_WINDOWS
    Event.EventTimestamp=uint64(FMath::RoundToInt64((Platform-FPlatformTime::GetSecondsTimeOffset())/FPlatformTime::GetSecondsPerCycle64()));
#else
    const uint64 Cycles=FPlatformTime::Cycles64();
    const uint64 Age=FPlatformTime::SecondsToCycles64(FMath::Max(0.,FPlatformTime::Seconds()-Platform));
    Event.EventTimestamp=Cycles>Age?Cycles-Age:Cycles;
#endif
    PC->InputKey(Event);
    C.DrainMouseEdges();
    return true;
}

void FJXWallEditorRegression::ClickResult(AJXWallConcert& C,int32 Button)
{
    int32 W,H;C.GetWorld()->GetFirstPlayerController()->GetViewportSize(W,H);
    const FVector2D Size(W,H);
    FBox2D Box(ForceInit);
    // Use the exact hit regions used to draw and hit test the two on-screen result targets.
    for(int Y=4;Y<H;Y+=8)for(int X=4;X<W;X+=8)
        if(C.ResultButtonAt(FVector2D(X,Y),Size)==Button) Box+=FVector2D(X,Y);
    const bool Found=Box.bIsValid && C.ResultButtonAt(Box.GetCenter(),Size)==Button;
    Output.Check(Found,FString::Printf(TEXT("result.pointer.%d"),Button),FString::Printf(TEXT("size=%dx%d"),W,H));
    if(!Found)return;
    C.OnResultClick(FVector2D(-5.,-5.),Size);
    Output.Check(C.State==AJXWallConcert::EState::Results,TEXT("result.outsideIgnored"));
    C.OnResultClick(Box.GetCenter(),Size);
}

void FJXWallEditorRegression::Done(AJXWallConcert& C)
{
    Output.VerifyFrames();
    Output.Check(Output.Screens.Contains(TEXT("01-sealed")) && Output.Screens.Contains(TEXT("02-first-wall")) &&
        Output.Screens.Contains(TEXT("03-local-play")) && Output.Screens.Contains(TEXT("04-defeat")) &&
        Output.Screens.Contains(TEXT("06-victory")),TEXT("evidence.requiredStages"));
    if(C.State!=AJXWallConcert::EState::Songs)C.Menu();
    Output.Line(FString::Printf(TEXT("SUITE %s returned to song selection, PIE stays open"),Output.bPassed?TEXT("PASS"):TEXT("FAIL")));
    Step=EStep::Done;Owner.Reset();
}

void FJXWallEditorRegression::ArmResultExplore()
{
    Output={};
    if(!FParse::Value(FCommandLine::Get(),TEXT("JXResultExploreOutput="),Output.Directory))
        Output.Directory=FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("ResultExploreQA"));
    Output.Directory=FPaths::ConvertRelativePathToFull(Output.Directory);
    IFileManager::Get().MakeDirectory(*Output.Directory,true);
    ResultLocalFile=FPaths::Combine(FPaths::ProjectDir(),TEXT("Saved/JXV7Music/Playback/ES_FAITHLESS - STRLGHT.wav"));
    FParse::Value(FCommandLine::Get(),TEXT("JXResultExploreWav="),ResultLocalFile);
    ResultCase=0;
    ResultPhaseAt=FPlatformTime::Seconds();
    ResultStep=EResultExploreStep::Select;
    Output.Line(TEXT("RESULT_EXPLORATION BEGIN live WallRoom loads, staged battle outcomes and real wall shots"));
}

void FJXWallEditorRegression::FinishResultExplore()
{
    Output.VerifyFrames();
    Output.Check(ResultCase==6 && Output.Screens.Num()==4,TEXT("results.allThreeWinsAndLosses"));
    Output.Line(Output.bPassed?TEXT("RESULT_EXPLORATION PASS"):TEXT("RESULT_EXPLORATION FAIL"));
    ResultStep=EResultExploreStep::Off;
    FPlatformMisc::RequestExitWithStatus(false,Output.bPassed?0:1);
}

void FJXWallEditorRegression::TickResultExplore(UWorld* World)
{
    if(!World || World->WorldType!=EWorldType::Game || !World->HasBegunPlay())return;
    using E=EResultExploreStep;
    using S=AJXWallConcert::EState;
    const double Now=FPlatformTime::Seconds(), Age=Now-ResultPhaseAt;
    if(Age>(ResultStep==E::Load?38.:9.))
    {
        Output.Check(false,TEXT("results.timeout"),FString::Printf(TEXT("case=%d step=%d"),ResultCase,int(ResultStep)));
        FinishResultExplore();
        return;
    }
    auto* Mode=World->GetAuthGameMode<AJXWallMode>();
    auto* PC=Cast<AJXWallPlayerController>(World->GetFirstPlayerController());
    if(!Mode || !Mode->Concert || !PC || !PC->GetPawn())return;
    AJXWallConcert& C=*Mode->Concert;
    const int32 Song=ResultCase/2;
    const bool bVictory=ResultCase%2==0;
    const int32 ResultScore=2600+17*ResultCase;
    const TCHAR* SongNames[]={TEXT("City"),TEXT("Astral"),TEXT("Grove")};
    const FString CaseName=FString(SongNames[Song])+(bVictory?TEXT(".win"):TEXT(".loss"));
    const auto NextResult=[&](E To)
    {
        ResultStep=To;
        ResultPhaseAt=Now;
    };
    const auto Tap=[&](const FKey& Key)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Pressed,1.f));
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Released,0.f));
    };
    const auto StatsPreserved=[&]
    {
        return C.State==S::Results && C.Song==Song && C.bWon==bVictory && C.Score==ResultScore &&
            C.PlayerHP==(bVictory?4:0) && C.BossHP==(bVictory?0:6) &&
            C.Blocks==9 && C.Attacks==7 && C.Misses==3 && FMath::IsNearlyEqual(C.Playhead,ResultSongTime,1.e-5);
    };

    switch(ResultStep)
    {
    case E::Select:
        if(C.State!=S::Songs)C.Menu();
        if(Song==2)C.LocalPath=ResultLocalFile;
        if(!C.SelectTrack(Song))
        {
            Output.Check(false,CaseName+TEXT(".loadTrack"),C.Message);
            FinishResultExplore();
            return;
        }
        C.RequestRound();
        if(C.State==S::Rules)C.InputKey(EKeys::Enter);
        NextResult(E::Load);
        return;
    case E::Load:
        if(C.State!=S::Playing || !C.Room->GetFloor())return;
        {
            const FVector Back=-C.Room->GetComponentTransform().GetUnitAxis(EAxis::X);
            const FVector Point=C.Room->GetWallImpact(2,.22f,.66f);
            int32 Face=INDEX_NONE;
            FVector Contact;
            C.Room->StrikeSegment(Point-Back*76.,Point+Back*76.,C.BallRadiusCm,Face,Contact,true);
            ResultShards=C.Room->GetStruckShardCount();
            Output.Check(ResultShards>0 && Face==2,CaseName+TEXT(".existingPhysicalOpening"));
            C.PlayerHP=bVictory?4:0;
            C.BossHP=bVictory?0:6;
            C.Score=ResultScore;
            C.Blocks=9; C.Attacks=7; C.Misses=3;
            C.Playhead=ResultSongTime=C.Track->Seconds();
            C.FinishBattle(bVictory);
            Output.Check(StatsPreserved() && C.Room->GetStruckShardCount()==ResultShards &&
                !C.Room->HasVictoryRevealStarted(),CaseName+TEXT(".entryImmediatelyKeepsWallAndStats"));
            NextResult(E::Preserve);
        }
        return;
    case E::Preserve:
        if(Age<1.95)return;
        if(ResultCase==0 && !Output.Screens.Contains(TEXT("City.win.free")))
        {
            if(Output.Frame(TEXT("City.win.free"),C.Playhead))return;
            if(FScreenshotRequest::IsScreenshotRequested())return;
        }
        if(FScreenshotRequest::IsScreenshotRequested())return;
        Output.Check(StatsPreserved() && !C.Room->HasVictoryRevealStarted() &&
            C.Room->GetStruckShardCount()==ResultShards && !C.bResultsPointer,CaseName+TEXT(".wallsRemainUntilPlayerFires"));
        PC->SetControlRotation(C.Room->GetComponentTransform().GetUnitAxis(EAxis::X).Rotation());
        ResultPawnBefore=PC->GetPawn()->GetActorLocation();
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W,IE_Pressed,1.f));
        NextResult(E::Walk);
        return;
    case E::Walk:
        if(Age<.31)return;
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W,IE_Released,0.f));
        {
            const double WalkCm=FVector::Dist2D(PC->GetPawn()->GetActorLocation(),ResultPawnBefore);
            Output.Check(StatsPreserved() && WalkCm>4.,CaseName+TEXT(".wasdWhileResultsStayFrozen"),
                FString::Printf(TEXT("walkCm=%.2f"),WalkCm));
        }
        ResultShot=0;
        NextResult(E::Aim);
        return;
    case E::Aim:
        {
            static constexpr int32 Faces[]={0,1,3};
            const int32 Face=Faces[ResultShot];
            FVector Eye;
            FRotator View;
            PC->GetPlayerViewPoint(Eye,View);
            const FRotator Desired=(C.Room->GetWallImpact(Face,.03f,.61f)-Eye).Rotation();
            PC->SetControlRotation(Desired);
            if(FVector::DotProduct(View.Vector(),Desired.Vector())<.9998)return;
            ResultFaceOpen=C.Room->GetOpenFraction(Face);
            ResultShards=C.Room->GetStruckShardCount();
            if(ResultShot==0)
                Output.Check(C.FireFromHandInDirection(Desired.Vector(),false),CaseName+TEXT(".sharedHandFireAcceptsResult"));
            else Tap(ResultShot==1?EKeys::LeftMouseButton:EKeys::RightMouseButton);
            NextResult(E::Impact);
            return;
        }
    case E::Impact:
        {
            static constexpr int32 Faces[]={0,1,3};
            const bool bBroke=C.Room->GetStruckShardCount()>ResultShards && C.Room->GetOpenFraction(Faces[ResultShot])>ResultFaceOpen;
            if(!bBroke && Age<1.1)return;
            Output.Check(bBroke && StatsPreserved() && !C.Room->HasVictoryRevealStarted(),
                FString::Printf(TEXT("%s.physicalShot%d"),*CaseName,ResultShot),
                FString::Printf(TEXT("shards=%d->%d score=%d"),ResultShards,C.Room->GetStruckShardCount(),C.Score));
            if(++ResultShot<3){NextResult(E::Aim);return;}
            Tap(EKeys::Tab);
            NextResult(E::Pointer);
        }
        return;
    case E::Pointer:
        if(!C.bResultsPointer)return;
        {
            if(bVictory && !Output.Screens.Contains(CaseName))
            {
                if(Output.Frame(CaseName,C.Playhead))return;
                if(FScreenshotRequest::IsScreenshotRequested())return;
            }
            if(FScreenshotRequest::IsScreenshotRequested())return;
            bool bTwoRegions=true;
            for(const FVector2D Size:{FVector2D(1280,720),FVector2D(800,600),FVector2D(720,960)})
            {
                int32 Buttons[2]={};
                for(int32 Y=4;Y<Size.Y;Y+=8)for(int32 X=4;X<Size.X;X+=8)
                {
                    const int32 Button=C.ResultButtonAt(FVector2D(X,Y),Size);
                    if(Button==0 || Button==1)++Buttons[Button];
                    else bTwoRegions&=Button==INDEX_NONE;
                }
                bTwoRegions&=Buttons[0]>=12 && Buttons[1]>=12;
            }
            Output.Check(bTwoRegions,CaseName+TEXT(".tabShowsExactlyTwoResponsiveHitRegions"));
            FVector Eye;
            FRotator View;
            PC->GetPlayerViewPoint(Eye,View);
            PC->SetControlRotation((C.Room->GetWallImpact(4,.12f,.35f)-Eye).Rotation());
            ResultShards=C.Room->GetStruckShardCount();
            NextResult(E::PointerClick);
        }
        return;
    case E::PointerClick:
        if(Age<.15)return;
        Tap(EKeys::RightMouseButton);
        NextResult(E::Route);
        return;
    case E::Route:
        if(Age<.50)return;
        Output.Check(StatsPreserved() && C.Room->GetStruckShardCount()==ResultShards,
            CaseName+TEXT(".pointerModeSuppressesRightPunch"));
        ClickResult(C,bVictory?0:1);
        Output.Check(bVictory?(C.State==S::Rules || C.State==S::Loading):C.State==S::Songs,
            CaseName+TEXT(".resultButtonRoutes"));
        if(++ResultCase==6){FinishResultExplore();return;}
        NextResult(E::Select);
        return;
    default:
        return;
    }
}

void FJXWallEditorRegression::Tick(UWorld* World,ELevelTick,float)
{
    if(ResultStep!=EResultExploreStep::Off)
    {
        TickResultExplore(World);
        return;
    }
    auto* C=Owner.Get();
    if(!C || World!=C->GetWorld() || Step==EStep::Done)return;
    using S=AJXWallConcert::EState;
    const double Now=FPlatformTime::Seconds(), Age=Now-StepStarted;
    const double StepLimit=Step==EStep::Local?FMath::Max(70.,LocalSeconds+10.):70.;
    if(Age>StepLimit || Now-Began>200.+LocalSeconds){Output.Check(false,TEXT("timeout"),FString::Printf(TEXT("phase=%d state=%d song=%.4f"),int(Step),int(C->State),C->Playhead));Done(*C);return;}
    switch(Step)
    {
    case EStep::Init:
        if(!C->Room || !C->Room->GetFloor() || !World->GetFirstPlayerController() || !World->GetFirstPlayerController()->PlayerCameraManager)return;
        CheckRoom(*C->Room,Output);
        C->LocalPath=FPaths::Combine(FPaths::ProjectConfigDir(),TEXT("DefaultGame.ini"));
        Output.Check(!C->SelectTrack(2) && !C->Track && !C->Message.IsEmpty(),TEXT("local.invalidFormat"),C->Message);
        C->Menu();C->InputKey(EKeys::Two);Next(EStep::City);return;
    case EStep::City:
        if(C->State!=S::Playing)return;
        if(C->Playhead>1.45 && C->Playhead<3. && C->Room->GetStruckShardCount()==0)Output.Frame(TEXT("01-sealed"),C->Playhead);
        if(!bCityCover && (C->bInboundStruck || C->Playhead>=16.))
        {
            Output.Check(C->Song==0 && C->Notes.Num()>20 && C->Track && C->Boss && C->PlayerHP==C->MaxPlayerHP && C->Score==0 && C->bInboundStruck && !C->bIncomingThreat,
                TEXT("fixed.ballin.firstPhysicalCover"),FString::Printf(TEXT("notes=%d seconds=%.4f HP=%d boss=%d shards=%d"),C->Notes.Num(),C->Playhead,C->PlayerHP,C->BossHP,C->Room->GetStruckShardCount()));
            Output.Frame(TEXT("02-first-wall"),C->Playhead);
            bCityCover=true;CityContact=C->Playhead;
        }
        if(bCityCover && !bCityFired && C->Playhead>CityContact+.28)
        {
            auto* PC=World->GetFirstPlayerController();FVector Eye;FRotator Look;
            PC->GetPlayerViewPoint(Eye,Look);
            const FVector Aim=C->TutorialWallPoint.IsNearlyZero()?C->Impact:C->TutorialWallPoint;
            const FRotator Desired=(Aim-Eye).Rotation();
            PC->SetControlRotation(Desired);
            if(FVector::DotProduct(Desired.Vector(),Look.Vector())>.9995)
            {
                ClickEdge(*C,EKeys::RightMouseButton,true,C->Playhead);ClickEdge(*C,EKeys::RightMouseButton,false,C->Playhead);
                bCityFired=true;
            }
        }
        if(bCityFired && !bCityOpening && C->Room->GetStruckShardCount()>0)
        {
            bCityOpening=true;CityOpenedAt=C->Playhead;
        }
        if(bCityOpening && C->Playhead>=CityOpenedAt+.90 && C->Room->GetOpenFraction(0)>0.)
            Output.Frame(TEXT("02b-player-made-opening"),C->Playhead);
        if(bCityOpening && !bCityGuardDown && C->Index>0 && C->Notes.IsValidIndex(C->Index) && C->bIncomingThreat &&
            !C->Notes[C->Index].Attack && C->Notes[C->Index].Time-C->Playhead<=.065)
        {ClickEdge(*C,EKeys::LeftMouseButton,true,C->Playhead);bCityGuardDown=true;}
        if(C->Blocks>0 || C->Playhead>24.)
        {
            if(C->bGuard)ClickEdge(*C,EKeys::LeftMouseButton,false,C->Playhead);
            if(C->Blocks>0)Output.Frame(TEXT("02c-guarded"),C->Playhead);
            if(C->Blocks>0 && !bCityCounter && C->Notes.IsValidIndex(C->Index) && C->Notes[C->Index].Attack)
            {
                const double Remaining=C->Notes[C->Index].Time-C->Playhead;
                auto* PC=World->GetFirstPlayerController();
                FVector Eye;FRotator Look;PC->GetPlayerViewPoint(Eye,Look);
                if(!bCityAimChecked && Remaining<=.17)
                {
                    bCityAimChecked=true;
                    const bool Clear=ThroughHoleAim(*C->Boss,*C->Room,Eye,C->BallRadiusCm,CityAim);
                    if(Clear)PC->SetControlRotation((CityAim-Eye).Rotation());
                    Output.Line(FString::Printf(TEXT("CITY real first counter clearSkinnedBone=%d target=%s eye=%s"),Clear,*CityAim.ToString(),*Eye.ToString()));
                }
                if(Remaining>.04)return;
                CityFireTime=C->Playhead;
                ClickEdge(*C,EKeys::RightMouseButton,true,C->Playhead);ClickEdge(*C,EKeys::RightMouseButton,false,C->Playhead);
                bCityCounter=true;
            }
            if(C->Blocks>0 && !bCityCounter && C->Playhead<24.)return;
            if(bCityCounter && C->Playhead<CityFireTime+.30)return;
            Output.Line(FString::Printf(TEXT("CITY real counter sent=%d bossHits=%d score=%d hp=%d stoppedByStructure=%d"),
                bCityCounter,C->Attacks,C->Score,C->BossHP,C->bOutboundStruck));
            if(bCityCounter)Output.Frame(TEXT("02d-first-counter"),C->Playhead);
            Output.Check(bCityFired && bCityOpening && C->Blocks>0 && C->PlayerHP==C->MaxPlayerHP,TEXT("fixed.ballin.playerOpenedThenGuarded"),
                FString::Printf(TEXT("rmb=%d open=%d lmb=%d guards=%d hp=%d"),bCityFired,bCityOpening,bCityGuardDown,C->Blocks,C->PlayerHP));
            Next(EStep::Grove);
        }
        return;
    case EStep::Grove:
        if(C->Song==0){if(Age>.22){C->InputKey(EKeys::R);C->InputKey(EKeys::One);}return;}
        if(C->State!=S::Playing || C->Playhead<.35)return;
        Output.Check(C->Song==1 && C->Notes.Num()>20 && C->Boss && C->Track && C->LastPCMTime>0.,TEXT("fixed.eagle.loadAndPlay"),
            FString::Printf(TEXT("notes=%d pcm=%.4f duration=%.4f boss=%s"),C->Notes.Num(),C->LastPCMTime,C->Track?C->Track->Seconds():0.,*GetNameSafe(C->Boss)));
        C->InputKey(EKeys::R);
        C->LocalPath=FPaths::ConvertRelativePathToFull(LocalFile);C->Songs[2].BPM=122.f;
        if(!C->SelectTrack(2)){Output.Check(false,TEXT("local.import"),C->Message);Done(*C);return;}
        LocalSeconds=C->Track->Seconds();
        Output.Check(C->State==S::Custom && C->Notes.Num()>5 && C->Track->Seconds()>15.,TEXT("local.generated"),
            FString::Printf(TEXT("file=%s bpm=%.2f offset=%.5f notes=%d duration=%.5f"),*C->LocalPath,C->Songs[2].BPM,C->LocalOffset,C->Notes.Num(),C->Track->Seconds()));
        C->InputKey(EKeys::SpaceBar);Output.Check(C->bPreview,TEXT("local.preview"));C->InputKey(EKeys::SpaceBar);
        C->InputKey(EKeys::Enter);
        Output.Check(C->State==S::Rules && !C->Wave,TEXT("local.guide"));
        C->InputKey(EKeys::Enter);Next(EStep::Local);return;
    case EStep::Local:
        if(C->State==S::Paused && bResumePending && Now-PauseTime>.25)
        {Output.Check(FMath::IsNearlyEqual(C->Playhead,PauseCursor),TEXT("pcm.pause"));C->InputKey(EKeys::P);bResumePending=false;return;}
        if(C->State==S::Results){Next(EStep::LocalResult);return;}
        if(C->State!=S::Playing)return;
        if(C->Playhead>.30)Output.Frame(TEXT("03-local-play"),C->Playhead);
        if(!bPausedOnce && C->Playhead>1.6)
        {PauseCursor=C->Playhead;PauseTime=Now;bPausedOnce=bResumePending=true;C->InputKey(EKeys::P);return;}
        // A real PCA/PCM playback pass using the unedited generated WAV chart and
        // the production controller edge callback. No test clock or damage shortcut.
        if(C->Notes.IsValidIndex(C->Index) && C->LastCue==C->Index && !C->Notes[C->Index].Attack && C->bIncomingThreat)
        {
            const double Rem=C->Notes[C->Index].Time-C->Playhead;
            if(ActiveGuard!=C->Index && Rem<=.07 && Rem>-.08)
            {ClickEdge(*C,EKeys::LeftMouseButton,true,C->Playhead);ActiveGuard=C->Index;}
        }
        if(C->bGuard && C->Index!=ActiveGuard)ClickEdge(*C,EKeys::LeftMouseButton,false,C->Playhead);
        return;
    case EStep::LocalResult:
        if(Age<.15)return;
        Output.Check(!C->bWon && C->PlayerHP>0 && C->Track && C->Playhead>=C->Track->Seconds()-.10 && C->Score==0 && C->BossHP==C->MaxBossHP,
            TEXT("local.completePCM.timeoutLoss"),FString::Printf(TEXT("end=%.6f HP=%d boss=%d blocks=%d"),C->Playhead,C->PlayerHP,C->BossHP,C->Blocks));
        ClickResult(*C,0);Next(EStep::SetupDefense);return;
    case EStep::SetupDefense:
        if(C->State!=S::Playing)return;
        Output.Check(C->PlayerHP==5 && C->BossHP==C->MaxBossHP && !C->Score && !C->Room->GetStruckShardCount(),TEXT("retry.reset"));
        C->Patrol.Reset();FixedEmitter=C->Muzzle->GetComponentLocation();
        C->Notes.Reset();
        for(int I=0;I<7;++I)C->Notes.Add({2.0+1.8*I,false,INDEX_NONE,0.f,.5f});
        Output.Line(TEXT("FIXTURE local PCM continues; 7 defense beats, fixed current muzzle, authored walls opened only with physical StrikeSegment."));
        Next(EStep::Defense);return;
    case EStep::Defense:
        DefenseRound(*C);return;
    case EStep::DeathResult:
        if(Age<.18)return;
        Output.Frame(TEXT("04-defeat"),C->Playhead);
        if(Age<.42)return;
        ClickResult(*C,0);Next(EStep::SetupShots);return;
    case EStep::SetupShots:
        if(C->State!=S::Playing)return;
        ShotMatrix(*C);Next(EStep::Victory);return;
    case EStep::Victory:
        if(C->State==S::Results){Next(EStep::VictoryResult);return;}
        return;
    case EStep::VictoryResult:
        if(Age<.12)return;
        Output.Check(C->bWon && !C->Room->HasVictoryRevealStarted() && C->BossHP<=0,TEXT("victory.completed"));
        Output.Frame(TEXT("06-victory"),C->Playhead);Next(EStep::Return);return;
    case EStep::Return:
        if(Age<.25)return;
        ClickResult(*C,1);
        Output.Check(C->State==S::Songs && !C->Track && !C->Room->GetStruckShardCount(),TEXT("home.resultButton"));
        C->InputKey(EKeys::One);Next(EStep::Verify);return;
    case EStep::Verify:
        if(C->State!=S::Playing || C->Playhead<.17)return;
        Output.Check(C->Song==1 && C->PlayerHP==5 && C->BossHP==C->MaxBossHP && C->Score==0 && C->Index==0 &&
            !C->Room->GetStruckShardCount(),TEXT("home.selectAgainFresh"));
        Done(*C);return;
    default:return;
    }
}
void FJXWallEditorRegression::DefenseRound(AJXWallConcert& C)
{
    using S=AJXWallConcert::EState;
    if(C.PlayerHP!=SeenHP)
    {
        const bool One=C.PlayerHP==SeenHP-1;
        const int32 MissIndex=2+ActualLosses;
        const bool PastWindow=C.Notes.IsValidIndex(MissIndex) && C.Playhead>C.Notes[MissIndex].Time+C.GoodSeconds-.002;
        if(ActualLosses==0)
        {
            Output.Check(bTurnArrival && SeenHP==5 && C.PlayerHP==4,TEXT("defense.turnSingleLossFiveToFour"));
            if(bTurned)C.GetWorld()->GetFirstPlayerController()->SetControlRotation(BeforeTurn);
        }
        Output.Check(One && PastWindow,TEXT("defense.openMissAfterLateWindow"),
            FString::Printf(TEXT("note=%d hp=%d->%d stamp=%.5f"),MissIndex,SeenHP,C.PlayerHP,C.Playhead));
        ++ActualLosses;SeenHP=C.PlayerHP;
        if(C.PlayerHP==3 || C.PlayerHP==1)Output.Frame(FString::Printf(TEXT("hp-%d"),C.PlayerHP),C.Playhead);
    }
    if(C.State==S::Results)
    {
        Output.Check(!C.bWon && C.PlayerHP==0 && C.Misses==5 && ActualLosses==5 && C.Blocks>=1 &&
            bChangedOpening && bSafeAtBeat && bGuardDuringPunch && bCheckedNoExtraShot && bSawDefense,TEXT("defense.fiveActualMisses"),
            FString::Printf(TEXT("hp=%d misses=%d guards=%d midflightSafe=%d guardDuringPunch=%d"),C.PlayerHP,C.Misses,C.Blocks,bSafeAtBeat,bGuardDuringPunch));
        Next(EStep::DeathResult);return;
    }
    if(C.State!=S::Playing || !C.Notes.IsValidIndex(C.Index))return;
    const int32 I=C.Index;
    const double Rem=C.Notes[I].Time-C.Playhead;
    if(I==2 && C.LastCue==I && C.bIncomingThreat && Rem>0. && Rem<C.CueLead(I)*.44 && !bTurned)
    {
        auto* PC=C.GetWorld()->GetFirstPlayerController();
        BeforeTurn=PC->GetControlRotation();
        PC->SetControlRotation(FRotator(BeforeTurn.Pitch+4.,BeforeTurn.Yaw+16.,0.));
        bTurned=true;
    }
    if(I==2 && bTurned && !bTurnArrival && C.bIncomingThreat && C.bReached && Rem<=0. && Rem>-C.GoodSeconds)
    {
        auto* PC=C.GetWorld()->GetFirstPlayerController();
        FVector Eye,Forward;
        const FVector Guard=C.ViewGuard(Eye,Forward);
        const FVector Ball=C.InBall->GetComponentLocation();
        int32 Width,Height;PC->GetViewportSize(Width,Height);FVector2D P;
        const double Pixels=PC->ProjectWorldLocationToScreen(Ball,P,true)?FVector2D::Distance(P,FVector2D(Width*.5,Height*.5)):1.e6;
        const double Cm=FVector::Dist(Guard,Ball);
        const double Yaw=FMath::Abs(FMath::FindDeltaAngleDegrees(BeforeTurn.Yaw,Forward.Rotation().Yaw));
        bTurnArrival=Yaw>=13. && Cm<.6 && Pixels<1. && C.PlayerHP==5;
        Output.Check(bTurnArrival,TEXT("defense.turnCenterWithinLateWindow"),
            FString::Printf(TEXT("note=%d yawDelta=%.3f pitch=%.3f offsetMs=%.3f expectedGuardErrorCm=%.5f centreErrorPx=%.5f hp=%d"),
                I,Yaw,Forward.Rotation().Pitch,-Rem*1000.,Cm,Pixels,C.PlayerHP));
        Output.Frame(TEXT("turn-at-impact"),C.Playhead);
    }
    if(I==0 && C.LastCue==0 && C.bIncomingBlockedAtCue && !bChangedOpening)
    {
        bBlockedAtLaunch=true;
        bChangedOpening=OpenLane(*C.Room,C.Origin,C.Guard,C.BallRadiusCm+2.f);
        Output.Check(bChangedOpening && !C.bIncomingThreat,TEXT("defense.changedAfterLaunch"),
            FString::Printf(TEXT("solidAtCue=%d openedAt=%.5f beat=%.5f"),bBlockedAtLaunch,C.Playhead,C.Notes[I].Time));
    }
    if(I>=1 && !bSafeAtBeat)
    {
        bSafeAtBeat=bChangedOpening && bBlockedAtLaunch && C.PlayerHP==C.MaxPlayerHP && C.Blocks==0 && C.Misses==0;
        Output.Check(bSafeAtBeat,TEXT("defense.coverStayedHarmless"));
    }
    if(I==1 && C.LastCue==I && C.bIncomingThreat)
    {
        if(Rem<.39 && Rem>.08 && !bSawLiveShot)
        {
            const double Stamp=C.Playhead;
            ClickEdge(C,EKeys::RightMouseButton,true,Stamp);ClickEdge(C,EKeys::RightMouseButton,false,Stamp);
            bSawLiveShot=C.bShotActive && C.OutgoingShots.ContainsByPredicate([Stamp](const auto& Shot)
                {return Shot.bActive && FMath::IsNearlyEqual(Shot.Raw,Stamp,.01);});
            Output.Check(bSawLiveShot,TEXT("input.rmbFires"),FString::Printf(TEXT("stamp=%.5f"),Stamp));
        }
        if(Rem<.06 && Rem>-.08 && !bGuardDuringPunch)
        {
            const double Stamp=C.Playhead;
            ClickEdge(C,EKeys::RightMouseButton,true,Stamp);ClickEdge(C,EKeys::RightMouseButton,false,Stamp);
            ClickEdge(C,EKeys::LeftMouseButton,true,Stamp);
            const auto* Shot=C.OutgoingShots.FindByPredicate([Stamp](const auto& Candidate)
                {return Candidate.bActive && FMath::IsNearlyEqual(Candidate.Raw,Stamp,.01);});
            bGuardDuringPunch=C.bGuard && Shot;
            if(Shot) RepeatedShotStamp=Shot->Raw;
            Output.Check(bGuardDuringPunch,TEXT("input.guardAndRapidRmbBothAccepted"));
        }
    }
    if(I>=2 && C.bGuard)ClickEdge(C,EKeys::LeftMouseButton,false,C.Playhead);
    if(RepeatedShotStamp>=0. && !bCheckedNoExtraShot && C.Playhead>RepeatedShotStamp+1.1)
    {
        bCheckedNoExtraShot=true;
        Output.Check(!C.OutgoingShots.ContainsByPredicate([this](const auto& Shot){return Shot.Raw>RepeatedShotStamp;}),
            TEXT("input.noExtraShotAfterRelease"));
    }
    if(I>=2 && C.LastCue==I && C.bReached && C.bIncomingThreat && Rem<=0. && Rem>-.13)
    {
        if(!bSawDefense)Output.Frame(TEXT("guard-late-window"),C.Playhead);
        bSawDefense=true;
    }
}

namespace
{
// Choose a point on an actual visible source triangle, rather than a proxy sphere
// or an invented target. The projectile still has to reach that triangle itself.
bool BossSurfacePoint(AActor& Boss,FVector& BestPoint)
{
    double BestArea=0.;
    for(UStaticMeshComponent* Part:TInlineComponentArray<UStaticMeshComponent*>(&Boss))
    {
        UStaticMesh* Mesh=Part->GetStaticMesh();
        if(!Mesh || !Part->IsRegistered() || !Part->IsVisible() || Part->bHiddenInGame || !Mesh->GetRenderData()) continue;
        const FStaticMeshLODResources* LOD=Mesh->GetRenderData()->GetCurrentFirstLOD(0);
        if(!LOD || !LOD->VertexBuffers.PositionVertexBuffer.GetVertexData())continue;
        const auto Indices=LOD->IndexBuffer.GetArrayView();
        const auto& V=LOD->VertexBuffers.PositionVertexBuffer;
        const auto& Transform=Part->GetComponentTransform();
        for(int32 J=0;J+2<Indices.Num();J+=3)
        {
            const FVector A=Transform.TransformPosition(FVector(V.VertexPosition(Indices[J])));
            const FVector B=Transform.TransformPosition(FVector(V.VertexPosition(Indices[J+1])));
            const FVector D=Transform.TransformPosition(FVector(V.VertexPosition(Indices[J+2])));
            const double Area=FVector::CrossProduct(B-A,D-A).SizeSquared();
            if(Area>BestArea){BestArea=Area;BestPoint=(A+B+D)/3.;}
        }
    }
    return BestArea>.01;
}
}

void FJXWallEditorRegression::ShotMatrix(AJXWallConcert& C)
{
    C.Patrol.Reset();
    Output.Line(TEXT("FIXTURE explicit cursor advancement for projectile/timing matrix; production FireShotAt and swept TickOutgoing perform every impact. Victory peeling renders at real frame time."));
    FVector Eye,View;const FVector From=C.ViewGuard(Eye,View);
    FVector Target;
    if(!BossSurfacePoint(*C.Boss,Target))
    {Output.Check(false,TEXT("fixture.drawableBossTriangle"));return;}
    const FVector AtBoss=(Target-From).GetSafeNormal();
    const FVector Away=-C.RoomFrame.GetUnitAxis(EAxis::X);
    const double Start=C.Playhead;
    C.Notes.Reset();
    for(int I=0;I<16;++I)C.Notes.Add({Start+2.+2.*I,true,INDEX_NONE,0.f,.5f});
    C.Index=0;C.LastCue=INDEX_NONE;
    const auto Shot=[&](int I,double Offset,FVector Direction)
    {
        C.Index=I;
        const double Stamp=C.Notes[I].Time+Offset;
        TGuardValue<double> TestClock(C.Playhead,Stamp);
        const bool Fired=C.FireShotAt(Stamp,Direction);
        // Resolve at normal-size segments. Sampling twice after impact verifies it cannot score twice.
        for(int K=1;K<=70 && C.bShotActive;++K)C.TickOutgoing(Stamp+K/60.);
        const int32 HP=C.BossHP,Points=C.Score;
        C.TickOutgoing(Stamp+1.19);
        Output.Check(Fired && !C.bShotActive && HP==C.BossHP && Points==C.Score,
            FString::Printf(TEXT("shot.singleImpact.%d"),I),FString::Printf(TEXT("offset=%.5f hp=%d points=%d"),Offset,C.BossHP,C.Score));
        return Fired;
    };
    const int32 InitialHP=C.BossHP;
    Shot(0,0.,AtBoss);
    Output.Check(C.BossHP==InitialHP && !C.Score && C.Room->GetStruckShardCount()>0,TEXT("shot.wallOccludesBoss"));
    const double Repeat=C.Notes[0].Time+.012;
    {
        TGuardValue<double> TestClock(C.Playhead,Repeat);
        const bool bFirst=C.FireShotAt(Repeat,-FVector::UpVector);
        const bool bSecond=C.FireShotAt(Repeat+.005,-FVector::UpVector);
        C.TickOutgoing(Repeat+1.2);
        Output.Check(bFirst && bSecond && !C.bShotActive && C.BossHP==InitialHP && C.Score==0,
            TEXT("punch.rapidFloorShotsBothStop"));
    }
    const bool ForwardClear=OpenLane(*C.Room,From,Target,C.BallRadiusCm+1.);
    const bool BackClear=OpenLane(*C.Room,From,From+Away*1200.,C.BallRadiusCm+1.);
    Output.Check(ForwardClear && BackClear,TEXT("fixture.twoOpenings"));
    Shot(1,0.,Away);
    Output.Check(C.BossHP==InitialHP && !C.Score,TEXT("shot.freeAimMiss"));
    const double Offsets[]={-.28,-double(C.GoodSeconds),double(C.GoodSeconds),-double(C.PerfectSeconds),double(C.PerfectSeconds)};
    for(int K=0;K<UE_ARRAY_COUNT(Offsets);++K)
    {
        const int Before=C.Score,HP=C.BossHP;
        Shot(2+K,Offsets[K],AtBoss);
        const int Award=K==0?0:K<3?C.GoodBossScore:C.PerfectBossScore;
        Output.Check(C.BossHP<HP && C.Score-Before==Award,FString::Printf(TEXT("shot.aimedWindow.%d"),K),
            FString::Printf(TEXT("errorMs=%.3f added=%d wanted=%d"),1000.*Offsets[K],C.Score-Before,Award));
        if(C.State!=AJXWallConcert::EState::Playing)return;
    }
    const int Before=C.Score;
    Shot(7,-.05,AtBoss);
    Output.Check(C.Score-Before==C.PerfectBossScore,TEXT("beat.firstAward"));
    if(C.State!=AJXWallConcert::EState::Playing)return;
    const int Once=C.Score;
    Shot(7,.05,AtBoss);
    Output.Check(C.Score==Once,TEXT("beat.duplicateCannotAward"));
    for(int I=8;I<C.Notes.Num() && C.State==AJXWallConcert::EState::Playing;++I)Shot(I,0.,AtBoss);
}

void FJXWallEditorRegression::CheckCityCombat(const TArray<FString>& Args)
{
    UWorld* World=GEditor?GEditor->PlayWorld.Get():nullptr;
    APlayerController* Player=World?World->GetFirstPlayerController():nullptr;
    if(!World || World->WorldType!=EWorldType::PIE || World->GetNetMode()!=NM_Standalone ||
        !World->GetMapName().EndsWith(TEXT("L_JX_WallRoom")) || !Player || !Player->GetPawn() || Owner.IsValid())
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_CITY_TEST requires idle ordinary WallRoom Play with a local player."));
        return;
    }
    for(TActorIterator<AJXWallConcert> It(World);It;++It)
    {
        if(It->State==AJXWallConcert::EState::Songs) continue;
        UE_LOG(LogTemp,Warning,TEXT("JX_CITY_TEST select the song menu before running the fixture."));
        return;
    }

    int32 Passed=0,Failed=0;
    const auto Check=[&](bool bPass,const TCHAR* Name)
    {
        if(bPass) ++Passed;
        else ++Failed;
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST %s %s"),bPass?TEXT("PASS"):TEXT("FAIL"),Name);
    };
    UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST BEGIN transient PIE fixture, synthetic song times, production mesh sweeps, no reward writes"));
    for(const FVector2D View:{FVector2D(1920.,1080.),FVector2D(1024.,768.),FVector2D(720.,960.)})
    {
        using namespace JXWallCueLayout;
        const double Scale=FMath::Min(View.X/1120.,View.Y/630.);
        const FBox2D ScorePanel(FVector2D(View.X-182.*Scale,5.*Scale),FVector2D(View.X-5.*Scale,55.*Scale));
        const FVector2D Head=View*FVector2D(.43,.74);
        const FVector2D HeadMotion=View*FVector2D(.09,-.05);
        const FVector2D Chest=View*.5;
        const auto FixedBody=PlaceOnBody(View,Chest,Scale,ScorePanel);
        const auto MovedBody=PlaceOnBody(View,Chest+HeadMotion,Scale,ScorePanel);
        bool bOnBody=true;
        for (const ELane Lane : {ELane::Defense,ELane::Attack,ELane::Heavy})
        {
            bOnBody &= FixedBody.Center(Lane).Equals(Chest,.001) &&
                MovedBody.Center(Lane).Equals(Chest+HeadMotion,.001);
            const auto Docked=PlaceOnBody(View,FVector2D(View.X*2.,-20.),Scale,ScorePanel);
            const FVector2D NearTop(View.X*.5,42.*Scale);
            bOnBody &= PlaceOnBody(View,NearTop,Scale,ScorePanel).Center(Lane).Equals(NearTop,.001);
            const FVector2D Half((GlyphMargin-1.)*Scale,(GlyphMargin-1.)*Scale);
            const FBox2D Visible(Docked.Center(Lane)-Half,Docked.Center(Lane)+Half);
            bOnBody &= Visible.Min.Y>=0. && Visible.Max.X<=View.X && !Visible.Intersect(ScorePanel);
        }
        Check(bOnBody && StartRadius(View,Scale,212.f)>BodyRadius && RingSeconds<AJXWallConcert::ReactionPreviewSeconds,
            *FString::Printf(TEXT("hud.torso.%dx%d.threeActionsTrackTogether"),int32(View.X),int32(View.Y)));
        const auto A=Place(View,Head,Scale,ScorePanel);
        const auto B=Place(View,Head+HeadMotion,Scale,ScorePanel);
        bool bReadable=true;
        for(const FVector2D Pixel:{Head,FVector2D(-1200.,-300.),FVector2D(View.X+300.,-750.),View*2.})
        {
            const auto Layout=Place(View,Pixel,Scale,ScorePanel);
            const FVector2D Half(RingExtent*Layout.Scale,RingExtent*Layout.Scale);
            FBox2D Previous(ForceInit);
            for(const ELane Lane:{ELane::Defense,ELane::Attack,ELane::Heavy})
            {
                const FVector2D CenterPoint=Layout.Center(Lane);
                const FBox2D Bounds(CenterPoint-Half,CenterPoint+Half);
                bReadable&=Bounds.Min.X>=0. && Bounds.Min.Y>=0. && Bounds.Max.X<=View.X && Bounds.Max.Y<=View.Y &&
                    !Bounds.Intersect(ScorePanel) && (!Previous.bIsValid || Previous.Max.X<Bounds.Min.X);
                Previous=Bounds;
            }
        }
        const bool bTracked=(B.Center(ELane::Attack)-A.Center(ELane::Attack)).Equals(HeadMotion,.001) &&
            A.Center(ELane::Attack).Y+RingExtent*A.Scale<Head.Y;
        Check(bReadable && bTracked,*FString::Printf(TEXT("hud.legacy.%dx%d.tracksHeadThreeSeparateVisibleLanes"),
            int32(View.X),int32(View.Y)));
    }
    {
        using namespace JXWallCueLayout;
        const FVector2D View(2082.,880.);
        const double Scale=View.Y/630.;
        const FBox2D Status(FVector2D(View.X-222.*Scale,18.*Scale),FVector2D(View.X-23.*Scale,73.*Scale));
        // Both head positions occurred in ordinary City Play, with the status panel in the upper right.
        const auto EdgeDouble=Place(View,FVector2D(1772.37,216.50),Scale,Status);
        const auto EdgeSingle=Place(View,FVector2D(1936.59,64.29),Scale,Status);
        Check(EdgeDouble.Center(ELane::Heavy).X>1772.37 && EdgeDouble.Center(ELane::Defense).X<1772.37 &&
            FMath::Abs(EdgeSingle.Center(ELane::Attack).X-1936.59)<LaneSpacing*EdgeSingle.Scale &&
            EdgeSingle.Center(ELane::Heavy).X>1936.59,TEXT("hud.lanes.cityRecordedRightEdgeStaysOnCorrectSideOfBoss"));

        bool bIndependentOfStatus=true,bOrdered=true;
        double LastCenter=-1.;
        const FBox2D CustomStatus(FVector2D(23.*Scale,18.*Scale),FVector2D(336.*Scale,102.*Scale));
        for(int32 X=-120;X<=View.X+120;X+=12)
        {
            const FVector2D Head(X,80.);
            const auto Clear=Place(View,Head,Scale,FBox2D(ForceInit));
            const auto Fixed=Place(View,Head,Scale,Status);
            const auto Custom=Place(View,Head,Scale,CustomStatus);
            const double Mid=Clear.Center(ELane::Attack).X;
            for(const auto* Layout:{&Fixed,&Custom})
            {
                const auto Left=Layout->Center(ELane::Defense),Right=Layout->Center(ELane::Heavy);
                const auto CenterSlot=Layout->Center(ELane::Attack);
                bIndependentOfStatus&=FMath::IsNearlyEqual(CenterSlot.X,Mid,.001) &&
                    FMath::IsNearlyEqual(Layout->Scale,Clear.Scale,.001);
                bOrdered&=FMath::IsNearlyEqual(Mid-Left.X,Right.X-Mid,.001) &&
                    Mid-Left.X>2.*RingExtent*Layout->Scale && CenterSlot.Y==Left.Y && CenterSlot.Y==Right.Y;
                const double ClearSide=(LaneSpacing+RingExtent+4.)*Layout->Scale;
                if(Head.X>=ClearSide && Head.X<=View.X-ClearSide)
                    bOrdered&=FMath::IsNearlyEqual(Mid,Head.X,.001);
            }
            if(LastCenter>=0.)bOrdered&=Mid>=LastCenter-.001 && Mid-LastCenter<=12.001;
            LastCenter=Mid;
        }
        Check(bIndependentOfStatus,TEXT("hud.lanes.fixedAndCustomStatusPanelsPreserveHorizontalSlots"));
        Check(bOrdered,TEXT("hud.lanes.offscreenToOffscreenSweepHoldsOrderSeparationAndHeadAnchor"));
        Check(LaneFor(EPromptKind::Guard)==ELane::Defense && LaneFor(EPromptKind::HeavyIncoming)==ELane::Heavy &&
            LaneFor(EPromptKind::Punch)==ELane::Attack && LaneFor(EPromptKind::DoublePunch)==ELane::Heavy,
            TEXT("hud.lanes.normalGuardLeftSinglePunchMiddleAndBothHeavyPhasesRight"));
    }
    FVector Eye;
    FRotator Look;
    Player->GetPlayerViewPoint(Eye,Look);
    const FVector Center=Eye-FVector::UpVector*154.;
    const FRotator Yaw(0.,Look.Yaw,0.);
    FActorSpawnParameters Params;
    Params.ObjectFlags|=RF_Transient;
    Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AJXWallConcert* Fixture=World->SpawnActor<AJXWallConcert>(Center,Yaw,Params);
    AActor* VisibleBoss=World->SpawnActor<AActor>(Center,Yaw,Params);
    ON_SCOPE_EXIT
    {
        if(Fixture) Fixture->Destroy();
        if(VisibleBoss) VisibleBoss->Destroy();
    };
    if(!Fixture || !VisibleBoss || !Fixture->ChargeCore || !Fixture->ChargeCore->GetStaticMesh())
    {
        Check(false,TEXT("fixture.visibleCore"));
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST END passed=%d failed=%d"),Passed,Failed);
        return;
    }

    AJXWallConcert& C=*Fixture;
    C.SetActorTickEnabled(false);
    C.Room->SetComponentTickEnabled(false);
    C.Song=0;
    C.State=AJXWallConcert::EState::Playing;
    C.bCityRewardsLoaded=false;
    C.PlaybackRun=MAX_uint32;
    C.RoomFrame=C.Room->GetComponentTransform();
    C.Boss=VisibleBoss;
    const FVector Target=Eye+Yaw.Vector()*160.;
    FVector ViewEye,ViewDirection;
    const FVector Guard=C.ViewGuard(ViewEye,ViewDirection);
    const FVector Side=FVector::CrossProduct(FVector::UpVector,ViewDirection).GetSafeNormal();
    FVector ShotOrigins[2];
    FVector Aim[2];
    for(int32 Hand=0;Hand<2;++Hand)
    {
        const FVector From=ShotOrigins[Hand]=Guard+Side*(Hand==0?-8.:8.)-FVector::UpVector*7.;
        if(!Query(*C.Room,From,Target,C.BallRadiusCm,INDEX_NONE))
        {
            Check(false,TEXT("fixture.openProjectilePath"));
            UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST END passed=%d failed=%d"),Passed,Failed);
            return;
        }
        Aim[Hand]=(Target-From).GetSafeNormal();
    }

    constexpr double Beat=2.;
    if (Args.Contains(TEXT("GuardInput")))
    {
        AJXCityHandPhase* Opening=World->SpawnActor<AJXCityHandPhase>(Center,Yaw,Params);
        Check(IsValid(Opening),TEXT("guardInput.openingFixture"));
        if (Opening)
        {
            ON_SCOPE_EXIT { Opening->Destroy(); };
            for (const int32 Stage : {0,1,2})
            {
                C.Song=Stage;
                C.CityHandPhase=Stage==0?Opening:nullptr;
                C.Playhead=C.FrameSongTime=C.PlatformNow=2.;
                C.SongBefore=C.PlatformBefore=1.;
                C.ResetProjectiles();
                C.SetGuardPose(false);

                // Arrive out of order. The first shot must survive, then Space blocks both mouse edges.
                C.QueueMouseEdge(EKeys::RightMouseButton,true,1.95);
                C.QueueMouseEdge(EKeys::LeftMouseButton,true,1.96);
                C.QueueMouseEdge(EKeys::SpaceBar,true,1.94);
                C.QueueMouseEdge(EKeys::LeftMouseButton,false,1.93);
                C.QueueMouseEdge(EKeys::LeftMouseButton,true,1.92);
                C.DrainMouseEdges();
                Check(C.UsesSpaceGuard() && C.bDesktopSpaceGuardHeld && C.NextShotOrder==1 &&
                    C.OutgoingShots.ContainsByPredicate([](const auto& Shot)
                        { return Shot.bActive && Shot.Hand==0 && FMath::IsNearlyEqual(Shot.Raw,1.92); }) &&
                    (Stage!=0 || !C.bGuard),*FString::Printf(TEXT("guardInput.stage%d.timestampedDesktopGuard"),Stage));

                C.QueueMouseEdge(EKeys::SpaceBar,false,1.97);
                C.DrainMouseEdges();
                Check(!C.bDesktopSpaceGuardHeld && C.NextShotOrder==1,
                    *FString::Printf(TEXT("guardInput.stage%d.noHeldPunchAfterRelease"),Stage));
                C.QueueMouseEdge(EKeys::LeftMouseButton,false,1.975);
                C.QueueMouseEdge(EKeys::RightMouseButton,false,1.976);
                C.QueueMouseEdge(EKeys::LeftMouseButton,true,1.98);
                C.QueueMouseEdge(EKeys::RightMouseButton,true,1.99);
                C.DrainMouseEdges();
                if(Stage==2)
                {
                    // A short tap on Pulse Grove protects for 180 ms, including
                    // after key-up. Verify suppression, then press both hands
                    // again after the real protection window has elapsed.
                    Check(C.bGuard && C.NextShotOrder==1 && FMath::IsNearlyEqual(C.AstralGuardTapEnd,2.12,.0001),
                        TEXT("guardInput.pulseTapSuppressesEarlyRepress"));
                    C.SongBefore=C.PlatformBefore=2.;
                    C.Playhead=C.FrameSongTime=C.PlatformNow=2.16;
                    C.ExpireAstralGuardTap(C.Playhead);
                    C.QueueMouseEdge(EKeys::LeftMouseButton,false,2.125);
                    C.QueueMouseEdge(EKeys::RightMouseButton,false,2.130);
                    C.QueueMouseEdge(EKeys::LeftMouseButton,true,2.14);
                    C.QueueMouseEdge(EKeys::RightMouseButton,true,2.15);
                    C.DrainMouseEdges();
                }
                Check(C.NextShotOrder==3,*FString::Printf(TEXT("guardInput.stage%d.freshLeftAndRightAfterRelease"),Stage));

                C.ClearOutgoingShots();
                C.SetGuardPose(true);
                C.Punch();
                const bool bLeftBlocked=!C.FireFromHandInDirection(Aim[0],true);
                const bool bRightBlocked=!C.FireFromHandInDirection(Aim[1],false);
                Check(bLeftBlocked && bRightBlocked && C.NextShotOrder==0,
                    *FString::Printf(TEXT("guardInput.stage%d.trackedPoseSuppressesBothHands"),Stage));
                C.SetGuardPose(false);
                const bool bLeftFires=C.FireFromHandInDirection(Aim[0],true);
                const bool bRightFires=C.FireFromHandInDirection(Aim[1],false);
                Check(bLeftFires && bRightFires && C.NextShotOrder==2,
                    *FString::Printf(TEXT("guardInput.stage%d.trackedPoseReleaseResumesBothHands"),Stage));
            }
            C.Song=1;
            C.ClearOutgoingShots();
            C.SetAstralSpaceGuard(true,1.70);
            C.SetAstralSpaceGuard(false,1.73);
            const double TapEnd=C.AstralGuardTapEnd;
            const bool bDuringTap=C.FireShotAt(1.96,Aim[0],TapEnd-.01,0);
            const bool bAfterTap=C.FireShotAt(1.78,Aim[1],TapEnd,1);
            Check(!bDuringTap && bAfterTap && C.NextShotOrder==1,TEXT("guardInput.astralTapTailUsesUncalibratedTime"));
        }
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST END passed=%d failed=%d"),Passed,Failed);
        return;
    }
    if (Args.Contains(TEXT("Shield")) || Args.Contains(TEXT("SmallHit")))
    {
        // Pulse uses the shared timing without needing a live intro phase.
        // Exercise the actual presentation on this transient concert only.
        C.Song=2;
        using ESkin=AJXWallConcert::ECityCosmetic;
        C.CityRewards.Dodges=C.GloveDodgeGoal;
        C.CityRewards.BestPerfects=C.GlovePerfectGoal;
        C.CityRewards.CityScore=C.CityRewards.AstralScore=C.GloveScoreGoal();
        const auto Present=[&](float Dt=.02f)
        {
            C.UpdatePlayerPresentation(*Player,Dt);
            if (C.ThunderGlove) C.ThunderGlove->Render(Dt);
            if (C.PlayerShieldFX && C.PlayerShieldFX->IsComponentTickEnabled())
                C.PlayerShieldFX->TickComponent(Dt,LEVELTICK_All,&C.PlayerShieldFX->PrimaryComponentTick);
        };
        if (Args.Contains(TEXT("SmallHit")))
        {
            C.CityRewards.Equipped=ESkin::Fire;
            Present();
            for (int32 Stage=0; Stage<3; ++Stage)
            {
                C.Song=Stage;
                C.PlayPlayerSmallEnemyImpact(Target,Aim[0],0,true);
                C.PlayPlayerSmallEnemyImpact(Target,Aim[1],1,false);
                auto* Fire=C.FireGlove.Get();
                const bool bPair=Fire && Fire->Bursts.Num()==2;
                Check(bPair && Fire->Bursts[0].Sparks.IsValid() && Fire->Bursts[1].Sparks.IsValid() &&
                    FMath::IsNearlyEqual(Fire->Bursts[0].ParticleScale,.092f/.19f) &&
                    FMath::IsNearlyEqual(Fire->Bursts[1].ParticleScale,.8f) &&
                    FMath::IsNearlyEqual(Fire->Bursts[0].InitialScale,.092f) &&
                    FMath::IsNearlyEqual(Fire->Bursts[1].InitialScale,.152f),
                    *FString::Printf(TEXT("smallHit.fire%d.bothScales"),Stage));
                if (!bPair) break;
                Fire->ImpactFlight(Target,200.f,false,false);
                Fire->ImpactFlight(Target,1000.f,true,true);
                Check(Fire->Bursts.Num()==4 && FMath::IsNearlyEqual(Fire->Bursts[2].InitialScale,.6f) &&
                    Fire->Bursts[2].HeatRadius==0.f && Fire->Bursts[3].HeatRadius==0.f &&
                    FMath::IsNearlyEqual(Fire->Bursts[3].InitialScale,1.2f) &&
                    Fire->HeatVolume.IsValid() && !Fire->HeatVolume->bEnabled,
                    *FString::Printf(TEXT("smallHit.fire%d.wallAndShieldUnchanged"),Stage));
                Fire->ImpactFlight(Target,1000.f,true,false);
                const auto BossBurst=Fire->Bursts.Last().Sparks;
                Check(BossBurst.IsValid() && Fire->Bursts[0].Sparks.IsValid() && Fire->Bursts[1].Sparks.IsValid() &&
                    FMath::IsNearlyEqual(BossBurst->GetCustomTimeDilation(),1.f) &&
                    BossBurst->GetAsset()==Fire->Bursts[0].Sparks->GetAsset() &&
                    BossBurst->GetAsset()==Fire->Bursts[1].Sparks->GetAsset() &&
                    BossBurst->GetAsset()==Fire->EnemySystem.Get() && Fire->EnemySystem.Get()!=Fire->HitSystem.Get() &&
                    Fire->Bursts.Last().Contact.Equals(Target,.01) &&
                    FVector::Dist(BossBurst->GetComponentLocation(),Target)<=.28*170.+.01,
                    *FString::Printf(TEXT("smallHit.fire%d.sameStaffBurst"),Stage));
                auto* Heat=Fire->HeatMaterial.Get();
                Check(Fire->Bursts.Num()==5 && FMath::IsNearlyEqual(Fire->Bursts.Last().InitialScale,1.74f,.001f) &&
                    Fire->HeatVolume.IsValid() && Fire->HeatVolume->bEnabled && Heat &&
                    FMath::IsNearlyEqual(Heat->K2_GetScalarParameterValue(TEXT("Warp")),.841f,.001f) &&
                    FMath::IsNearlyEqual(Heat->K2_GetScalarParameterValue(TEXT("Extent")),170.f,.01f) &&
                    Heat->K2_GetVectorParameterValue(TEXT("BeamSettings")).B==0.f,
                    *FString::Printf(TEXT("smallHit.fire%d.enlargedBossHeatNoFlash"),Stage));
                Fire->Tick(.5f,false);
                Check(Fire->Bursts.Num()==5 && Fire->Bursts[0].Age==0.f,
                    *FString::Printf(TEXT("smallHit.fire%d.hitchKeepsFirstFrame"),Stage));
                for (auto& B:Fire->Bursts) --B.SpawnFrame;
                Fire->Tick(.06f,false);
                Check(Fire->Bursts.Num()==5 && !Fire->Bursts[0].Trace.IsValid() &&
                    !Fire->Bursts[1].Trace.IsValid(),*FString::Printf(TEXT("smallHit.fire%d.noLateTrace"),Stage));
                Fire->Tick(.11f,false);
                Fire->Tick(.55f,true);
                Check(Fire->Bursts.Num()==5 && Fire->HeatVolume.IsValid() && !Fire->HeatVolume->bEnabled,
                    *FString::Printf(TEXT("smallHit.fire%d.pausesWithRound"),Stage));
                Fire->Tick(JXElementImpact::Duration-.17f-.01f,false);
                Check(Fire->Bursts.Num()==5 && Fire->HeatVolume.IsValid() && Fire->HeatVolume->bEnabled,
                    *FString::Printf(TEXT("smallHit.fire%d.allAliveThroughTail"),Stage));
                Fire->Tick(.011f,false);
                Check(Fire->Bursts.IsEmpty() && !BossBurst.IsValid() && Fire->HeatVolume.IsValid() && !Fire->HeatVolume->bEnabled,
                    *FString::Printf(TEXT("smallHit.fire%d.releasedTogether"),Stage));
            }
            C.Song=2;
            C.CityRewards.Equipped=ESkin::Wind;
            Present();
            const auto* LeftOrb=C.WaterGloves[0].Get();
            const auto* RightOrb=C.WaterGloves[1].Get();
            Check(LeftOrb && RightOrb && LeftOrb!=RightOrb && LeftOrb->bHolding && RightOrb->bHolding &&
                !RightOrb->bShowLanding && !RightOrb->IsActorTickEnabled() && !RightOrb->GetActorEnableCollision() &&
                C.GloveOrigin(1,Eye).Equals(RightOrb->WaterCenter,.01),TEXT("cast.tide.twoIndependentHeldOrbs"));
            C.PlayerPunchAge[1]=0.f;
            Present();
            Check(LeftOrb && LeftOrb->bHolding && RightOrb && !RightOrb->bHolding && RightOrb->IsHidden(),
                TEXT("cast.tide.onlyThrowingHandEmpties"));
            C.PlayerPunchAge[1]=.5f;
            Present();
            Check(RightOrb && RightOrb->bHolding && !RightOrb->IsHidden() && !RightOrb->bTravelling &&
                !RightOrb->bSplashing,TEXT("cast.tide.refillDoesNotFire"));
            auto* Release=C.LaunchWaterCast(C.GloveOrigin(1,Eye),Aim[1],1);
            if(Release) Release->EndDrivenFlight();
            C.PresentWaterCasts(.02f);
            Check(Release && Release->bTail && !Release->bTravelling && !Release->bSplashing &&
                !Release->bBossWave && !Release->GetActorEnableCollision(),TEXT("cast.tide.releaseWithoutSecondImpact"));
            C.PresentWaterCasts(.42f);
            Check(Release && Release->IsWaterIdle(),TEXT("cast.tide.releaseRingRecycled"));
            for (int32 Stage=0; Stage<3; ++Stage)
            {
                C.Song=Stage;
                C.PlayPlayerSmallEnemyImpact(Target,Aim[1],1,false);
                AJXWaterBolt* Water=C.WaterCasts.IsEmpty()?nullptr:C.WaterCasts[0].Get();
                Check(Water && C.WaterCasts.Num()==1 && Water->bSplashing &&
                    FMath::IsNearlyEqual(Water->SplashRadius,12.f*Water->SplashScale,.01f),
                    *FString::Printf(TEXT("smallHit.water%d.radiusAndReuse"),Stage));
                if (!Water) break;
                C.PresentWaterCasts(.24f);
                Check(Water->ImpactAge==0.f && !Water->IsWaterIdle(),
                    *FString::Printf(TEXT("smallHit.water%d.hitchKeepsFirstFrame"),Stage));
                C.PresentWaterCasts(.17f);
                Check(Water->SplashWeight()==1.f && !Water->IsWaterIdle(),
                    *FString::Printf(TEXT("smallHit.water%d.longerHold"),Stage));
                C.PresentWaterCasts(.20f);
                Check(Water->SplashWeight()>0.f && Water->SplashWeight()<.5f,
                    *FString::Printf(TEXT("smallHit.water%d.fading"),Stage));
                C.PresentWaterCasts(JXElementImpact::Duration-.37f+.001f);
                Check(Water->IsWaterIdle() && Water->IsHidden(),
                    *FString::Printf(TEXT("smallHit.water%d.released"),Stage));
                for (const bool bBoss : {false,true})
                {
                    auto* Cast=C.LaunchWaterCast(ShotOrigins[1],Aim[1],1);
                    if (!Cast) { Check(false,TEXT("smallHit.water.launch")); break; }
                    const float Radius=bBoss ? 85.f : 48.2f;
                    Cast->SplashAt(Target,-Aim[1],Radius,bBoss);
                    C.PresentWaterCasts(.01f);
                    C.PresentWaterCasts(JXElementImpact::Duration-.01f);
                    const bool bLive=Cast==Water && Cast->bSplashing && !Cast->IsWaterIdle() &&
                        FMath::IsNearlyEqual(Cast->SplashRadius,Radius*Cast->SplashScale,.01f);
                    C.PresentWaterCasts(.011f);
                    Check(bLive && Cast->IsWaterIdle() && Cast->IsHidden(),
                        *FString::Printf(TEXT("smallHit.water%d.%sSameDuration"),Stage,bBoss?TEXT("boss"):TEXT("wall")));
                }
            }
            UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST END passed=%d failed=%d"),Passed,Failed);
            return;
        }
        const auto Contacts=[&](ESkin Skin)->int32
        {
            if (C.CityCosmeticForStage()!=Skin) return INDEX_NONE;
            if (Skin==ESkin::Thunder)
            {
                bool bDome=false;
                for (auto* Mesh:TInlineComponentArray<UStaticMeshComponent*>(&C))
                    bDome|=Mesh->GetFName()==TEXT("ThunderDome") && Mesh->IsVisible();
                if (!C.UsingThunder() || !bDome) return INDEX_NONE;
                int32 Waves=0;
                for (auto* Mesh:TInlineComponentArray<UProceduralMeshComponent*>(&C))
                    if (Mesh->IsVisible() && Mesh->GetMaterial(0) &&
                        Mesh->GetMaterial(0)->GetMaterial()->GetFName()==TEXT("M_B1_BodyGuardFilm")) ++Waves;
                return Waves;
            }
            if (!C.HasRaisedPlayerShield()) return INDEX_NONE;
            if (Skin==ESkin::Wind) return C.WaterShield.IsValid()?C.WaterShield->RippleCount:INDEX_NONE;
            if (C.FireGlove.IsValid()!=(Skin==ESkin::Fire) || !C.PlayerShieldFX) return INDEX_NONE;
            // The desktop post-process and the PICO view both read these material contacts.
            for (USceneComponent* Child:C.PlayerShieldFX->GetAttachChildren())
            {
                const auto* Lens=Cast<UPostProcessComponent>(Child);
                if (!Lens || !Lens->bEnabled) continue;
                for (const auto& Entry:Lens->Settings.WeightedBlendables.Array)
                    if (auto* MID=Cast<UMaterialInstanceDynamic>(Entry.Object.Get()))
                        return int32(MID->K2_GetVectorParameterValue(TEXT("Contact")).B<.5f)+
                            int32(MID->K2_GetVectorParameterValue(TEXT("PreviousContact")).B<.5f);
            }
            return INDEX_NONE;
        };
        const auto Arrive=[&](double Blue)
        {
            const double Arrival=Blue+C.GuardPerfectLead();
            C.Notes={{Arrival,false,INDEX_NONE,0.f,0.f,FName(TEXT("QA_Shield"))}};
            auto& Incoming=C.BreachVolleys.AddDefaulted_GetRef();
            Incoming.Cue=0;
            Incoming.bLaunched=Incoming.bGuardAimLocked=true;
            Incoming.Target=Incoming.Previous=C.BreachBodyAnchor();
            Incoming.Origin=Incoming.Target+Yaw.Vector()*140.;
            Incoming.Fire=Arrival-.4;
            Incoming.Arrival=Incoming.LastSweep=Arrival;
            C.Playhead=C.FrameSongTime=Arrival;
            C.TickBreachCues();
            Present();
        };
        for (const ESkin Skin:{ESkin::Default,ESkin::Thunder,ESkin::Fire,ESkin::Wind})
        {
            C.CityRewards.Equipped=Skin;
            C.Score=C.Blocks=C.Misses=0;
            C.Playhead=C.FrameSongTime=Beat-1.;
            C.SetGuardPose(true);
            Present();
            const bool bQuietRaise=Contacts(Skin)==0;
            Arrive(Beat);
            Check(bQuietRaise && C.Blocks==1 && C.Score==0 && Contacts(Skin)==0,
                *FString::Printf(TEXT("shield.skin%d.raiseAndEarlyHoldQuiet"),int32(Skin)));
            C.SetGuardPose(false);
            Present(.25f);
            C.Playhead=C.FrameSongTime=Beat+1.;
            C.SetGuardPose(true);
            Present();
            const bool bQuietRegrip=Contacts(Skin)==0;
            Arrive(Beat+1.);
            Check(bQuietRegrip && C.Blocks==2 && C.bBreachFlashPerfect && Contacts(Skin)==1,
                *FString::Printf(TEXT("shield.skin%d.oneWaveAtContact"),int32(Skin)));
            Arrive(Beat+1.3);
            Check(C.Blocks==3 && C.Score==C.PerfectGuardScore && !C.bBreachFlashPerfect && Contacts(Skin)==1,
                *FString::Printf(TEXT("shield.skin%d.heldFollowupNoExtraWave"),int32(Skin)));
            C.SetGuardPose(false);
            for (int32 Frame=0;Frame<4;++Frame) Present(.25f);
            C.Playhead=C.FrameSongTime=Beat+2.5;
            C.SetGuardPose(true);
            Present();
            const bool bOldWaveExpired=Contacts(Skin)==0;
            Arrive(Beat+2.8);
            Check(bOldWaveExpired && C.Blocks==4 && C.Score==C.PerfectGuardScore && !C.bBreachFlashPerfect && Contacts(Skin)==1,
                *FString::Printf(TEXT("shield.skin%d.goodBlockOneWave"),int32(Skin)));
            C.SetGuardPose(false);
            Present(.25f);
        }
        if(auto* Film=C.WaterShield.Get())
        {
            Check(FMath::IsNearlyEqual(Film->SphereRadius,140.f),TEXT("shield.water.smallerShell"));
            const FVector Centre=Film->GetActorLocation();
            const FVector At=C.BreachBodyAnchor()-FVector::UpVector*12.;
            const FVector Start=At+Yaw.Vector()*167.-Side*66.+FVector::UpVector*40.;
            FVector Stop,Point;
            const double R=C.BallRadiusCm;
            Check(Film->Intercept(ViewEye,Start,At,R,Stop,Point) &&
                FMath::PointDistToSegment(Stop,Start,At)<.01 &&
                FMath::IsNearlyEqual(FVector::Dist(Centre,Stop),140.+R,.01) &&
                FMath::IsNearlyEqual(FVector::Dist(Centre,Point),140.,.01) &&
                FMath::IsNearlyEqual(FVector::Dist(Stop,Point),R,.01),TEXT("shield.water.offAxisTangent"));
            for(int32 Sample=0;Sample<2;++Sample)
            {
                const double Blue=7.+2.*Sample;
                const double Arrival=Blue+C.GuardPerfectLead();
                const int32 Before=C.Blocks;
                for(int32 Frame=0;Frame<4;++Frame) Present(.25f);
                C.BreachVolleys.Reset();
                C.Notes={{Arrival,false,INDEX_NONE,0.f,0.f,FName(TEXT("QA_WaterSurface"))}};
                auto& V=C.BreachVolleys.AddDefaulted_GetRef();
                V.Cue=0;
                V.bLaunched=V.bGuardAimLocked=true;
                V.Target=At;
                V.Origin=V.Previous=Start;
                V.Fire=V.LastSweep=Blue-.6;
                V.Arrival=Arrival;
                V.Ball=NewObject<UStaticMeshComponent>(&C,NAME_None,RF_Transient);
                V.Ball->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                C.AddInstanceComponent(V.Ball.Get());
                V.Ball->RegisterComponent();
                const auto Ball=V.Ball;
                for(int32 Frame=0;Frame<4;++Frame)
                {
                    C.Playhead=C.FrameSongTime=Blue-.32+Frame*.1;
                    C.TickBreachCues();
                    Check(Ball.IsValid() && FVector::Dist(Ball->GetComponentLocation(),Centre)>140.+R &&
                        C.Blocks==Before && Film->RippleCount==0,TEXT("shield.water.approachOutside"));
                }
                if(Sample)
                {
                    C.Playhead=C.FrameSongTime=Blue+.028;
                    C.TickBreachCues();
                    Check(Ball.IsValid() && Ball->GetComponentLocation().Equals(Stop,.01) && C.Blocks==Before,
                        TEXT("shield.water.noPenetrationBeforeLatePress"));
                }
                C.Playhead=C.FrameSongTime=Blue+(Sample?.035:0.);
                C.SetGuardPose(true);
                C.TickBreachCues();
                Check(!Ball.IsValid() && C.Blocks==Before+1 && C.bBreachFlashPerfect &&
                    Film->RippleCount==1 && Film->LastContact.Equals(Point,.01) && Film->Lift==1.f &&
                    FMath::IsNearlyEqual(C.BreachFlashTime,C.Playhead,.00001),TEXT("shield.water.sameFrameSurfacePerfect"));
                C.Playhead=C.FrameSongTime=Arrival+.02;
                C.TickBreachCues();
                Check(C.Blocks==Before+1 && Film->RippleCount==1,TEXT("shield.water.noSecondBodyContact"));
                C.SetGuardPose(false);
            }
        }
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST END passed=%d failed=%d"),Passed,Failed);
        return;
    }
    if (Args.Contains(TEXT("VolleyAudio")))
    {
        AJXCityHandPhase* RoundPhase=World->SpawnActor<AJXCityHandPhase>(Center,Yaw,Params);
        if (!RoundPhase) Check(false,TEXT("volleyAudio.fixture"));
        else
        {
            TGuardValue<TWeakObjectPtr<AJXCityHandPhase>> Phase(C.CityHandPhase,RoundPhase);
            TGuardValue<bool> Opened(C.bAstralPlayerOpened,true);
            TGuardValue<bool> Ready(C.bAstralBossReady,true);
            TGuardValue<int32> Song(C.Song,0);
            const auto TickAt=[&](double Time)
            {
                C.Playhead=C.FrameSongTime=Time;
                C.TickBreachCues();
                C.TickBossVolleyAudio();
            };
            enum class EOutcome { Guard, Damage, Dodge };
            constexpr double Arrival=4.;
            constexpr double Fire=Arrival-1.2;
            for (int32 Stage : {0,1,2})
            {
                C.Song=Stage;
                C.CityHandPhase=Stage==2?nullptr:RoundPhase;
                for (EOutcome Outcome : {EOutcome::Guard,EOutcome::Damage,EOutcome::Dodge})
                {
                    C.ResetBreach();
                    C.ResetCityEffects();
                    C.ResetCityPose();
                    C.BreachPlanOrder.Reset();
                    C.bOpeningBreachShotScheduled=true;
                    C.bGuard=C.bGuardConsumed=false;
                    C.GuardOn=C.GuardOff=-100.;
                    C.Score=C.Blocks=C.Misses=0;
                    const int32 StartingHP=C.PlayerHP=C.GetPlayerMaxHP();
                    const bool bGuard=Outcome==EOutcome::Guard;
                    const bool bDamage=Outcome==EOutcome::Damage;
                    const bool bDodge=Outcome==EOutcome::Dodge;
                    const TCHAR* Label=bGuard?TEXT("guard"):bDamage?TEXT("damage"):TEXT("dodge");
                    const FString Cue=FString::Printf(TEXT("QA_VolleyAudio_%d_%s"),Stage,Label);
                    C.Notes={{Arrival,false,INDEX_NONE,0.f,0.f,FName(*Cue)}};
                    auto& Volley=C.BreachVolleys.AddDefaulted_GetRef();
                    Volley.Cue=0;
                    Volley.bLaunched=Volley.bGuardAimLocked=true;
                    Volley.bHeadTarget=Stage!=2;
                    Volley.Target=C.BreachBodyAnchor()-FVector::UpVector*(Stage==2?26.:0.);
                    Volley.Origin=Volley.Previous=Volley.Target+Yaw.Vector()*140.;
                    Volley.Fire=Volley.LastSweep=Fire;
                    Volley.Arrival=Arrival;
                    C.CaptureBossVolleyDodgePose(Volley);

                    TickAt(Fire+.04);
                    const auto* InFlight=C.BreachVolleys.Num()==1?&C.BreachVolleys[0]:nullptr;
                    const UAudioComponent* Voice=InFlight?InFlight->BossApproachAudio.Get():nullptr;
                    const FVector Start=Voice?Voice->GetComponentLocation():FVector::ZeroVector;
                    const bool bStarted=Voice && Voice->IsPlaying() && Start.Equals(InFlight->Previous,.01);
                    TickAt(Fire+.6);
                    InFlight=C.BreachVolleys.Num()==1?&C.BreachVolleys[0]:nullptr;
                    const bool bFollowed=bStarted && InFlight && InFlight->BossApproachAudio.Get()==Voice && Voice->IsPlaying() &&
                        Voice->GetComponentLocation().Equals(InFlight->Previous,.01) && !Start.Equals(InFlight->Previous,1.);

                    if (bGuard) C.GuardAt(true,C.GuardPerfectCueTime(Arrival));
                    if (bDodge)
                    {
                        C.SetCityDodgeInput(AJXWallConcert::ECityDesktopInput::LeanLeft,true,Arrival-.18);
                        C.SetCityDodgeInput(AJXWallConcert::ECityDesktopInput::ShiftLeft,true,Arrival-.18);
                    }
                    const bool bHasLateWindow=C.UsesSharedDefenseTiming();
                    const double Deadline=C.GuardInputDeadline(Arrival);
                    TickAt(Arrival);
                    const auto* Contact=C.BreachVolleys.FindByPredicate([](const auto& Entry){return !Entry.bGuardCounterCore;});
                    const bool bStoppedAtContact=bDamage && bHasLateWindow ? Contact && Contact->bAwaitingLateGuard &&
                        !Contact->BossApproachAudio.IsValid() && C.PlayerHP==StartingHP : !Contact;
                    const bool bPassStarted=bDodge && C.BossPassSounds.Num()==1 && C.BossPassSounds[0].Audio.IsValid() &&
                        C.BossPassSounds[0].Audio->IsPlaying();
                    TickAt(Arrival+.04);
                    const bool bPassCorrect=bDodge ? bPassStarted && C.BossPassSounds.Num()==1 &&
                        C.BossPassSounds[0].Audio.IsValid() && !C.BossPassSounds[0].Audio->GetComponentLocation().Equals(C.BossPassSounds[0].Origin,1.) :
                        C.BossPassSounds.IsEmpty();
                    TickAt(FMath::Max(Arrival,Deadline)+.05);
                    const bool bOutcome=C.PlayerHP==StartingHP-int32(bDamage) && C.Blocks==int32(bGuard) && C.Misses==int32(bDamage);
                    Check(bFollowed && bStoppedAtContact && bPassCorrect && bOutcome,
                        *FString::Printf(TEXT("volleyAudio.song%d.%s"),Stage,Label));
                    if (!bFollowed || !bStoppedAtContact || !bPassCorrect || !bOutcome)
                        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST volleyAudio trace cue=%s started=%d followed=%d stopped=%d pass=%d hp=%d guards=%d misses=%d"),
                            *Cue,bStarted,bFollowed,bStoppedAtContact,bPassCorrect,C.PlayerHP,C.Blocks,C.Misses);
                    C.ResetBreach();
                }
            }
            C.ResetCityPose();
            RoundPhase->Destroy();
        }
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST END passed=%d failed=%d"),Passed,Failed);
        return;
    }
    constexpr double SinglePunchPreview=1.65;
    constexpr double ActionSwitchGap=.50;
    constexpr double MinimumBluePreview=.40;
    constexpr double OpenThrough=Beat+1.25;
    constexpr uint8 Left=1u,Right=2u;
    const auto SetupAttack=[&](const TCHAR* Name,double Launch)
    {
        C.ResetProjectiles();
        C.ResetCityEffects();
        C.ClearBreachVolleys();
        C.Notes.Reset();
        C.CityDualHandInterruptCues.Reset();
        C.Score=C.Attacks=0;
        C.BossHP=C.MaxBossHP;
        C.Notes.Add({Beat,true,0,0.f,.5f,FName(Name)});
        auto& Volley=C.BreachVolleys.AddDefaulted_GetRef();
        Volley.Cue=0;
        Volley.Fire=Launch;
        Volley.Arrival=Launch+.4;
        C.BreachCoreCue=0;
        C.BreachShield->SetVisibility(false);
        C.ChargeCore->SetWorldLocation(Target);
        C.ChargeCore->SetWorldScale3D(FVector(.38));
        C.ChargeCore->SetVisibility(true);
    };
    const auto Shot=[&](int32 Hand,double Stamp)
    {
        C.Playhead=Stamp;
        return C.FireShotAt(Stamp,Aim[Hand],Stamp,Hand);
    };
    const auto ActiveShots=[&]()
    {
        TSet<uint64> Orders;
        for(const auto& ShotInFlight:C.OutgoingShots)
            if(ShotInFlight.bActive) Orders.Add(ShotInFlight.Order);
        return Orders.Num();
    };
    const auto HasShot=[&](int32 Hand,double Stamp,int32 Cue)
    {
        return C.OutgoingShots.ContainsByPredicate([=](const auto& Candidate)
        {return Candidate.bActive && Candidate.Hand==Hand && Candidate.Raw==Stamp && Candidate.Cue==Cue;});
    };
    const auto OffsetShot=[&](int32 Hand,double Stamp,double Offset)
    {
        C.Playhead=Stamp;
        return C.FireShotAt(Stamp,(Target+Side*Offset-ShotOrigins[Hand]).GetSafeNormal(),Stamp,Hand);
    };
    const auto Travel=[&](double Stamp)
    {
        for(int32 Step=1;Step<=6;++Step)
        {
            C.Playhead=Stamp+Step/120.;
            C.TickOutgoing(C.Playhead);
        }
    };
    const auto IsCoreOpen=[&](uint8 Mask)
    {
        const auto& Volley=C.BreachVolleys[0];
        return Volley.CityCoreHands==Mask && !Volley.bInterrupted && C.ChargeCore->IsVisible() &&
            C.CityCoreHitCount==1 && C.CityDualHandInterruptCues.IsEmpty();
    };
    const auto IsCombo=[&]()
    {
        const auto& Volley=C.BreachVolleys[0];
        return Volley.CityCoreHands==(Left|Right) && Volley.bInterrupted && !Volley.bLaunched &&
            !C.ChargeCore->IsVisible() && C.CityCoreHitCount==2 && C.CityDualHandInterruptCues.Contains(0) &&
            C.CityDualHandInterruptCues.Num()==1 && C.Attacks==2 && C.BossHP==C.MaxBossHP;
    };

    if (Args.Contains(TEXT("MageHit")))
    {
        AJXCityHandPhase* Phase=World->SpawnActor<AJXCityHandPhase>(Center,Yaw,Params);
        ON_SCOPE_EXIT { if(Phase) Phase->Destroy(); };
        SetupAttack(TEXT("QA_CityMage_Single"),OpenThrough);
        C.CityHandPhase=Phase;
        C.bAstralPlayerOpened=C.bAstralBossReady=true;
        C.Muzzle=C.ChargeCore.Get();
        C.PrepareCityMagePresentation();
        auto* Body=C.CityMageBody.Get();
        auto* Anim=Body?Cast<UJXCityMageAnimInstance>(Body->GetAnimInstance()):nullptr;
        Check(Anim && C.PlayerImpactClass && C.CityMageHitClips.Num()==5,TEXT("mageHit.loadedPresentation"));
        if (Anim)
        {
            // Two reserved slots run the real lift/draw clock, without level props.
            C.CityCars=MakeShared<FJXCityCarFleet>();
            constexpr double FireAt=Beat+1.35;
            for (int32 Hand=0;Hand<2;++Hand)
            {
                auto& Cast=C.CityCars->Casts.AddDefaulted_GetRef();
                Cast.Slot=C.CityCars->Slots.AddDefaulted();
                Cast.Fire=FireAt;
                Cast.bLeft=Hand==1;
                Cast.Hover=FTransform(Target+Side*(Hand?520.:-520.));
                Cast.Target=Eye;
            }
            const auto ImpactCount=[&]()
            {
                int32 Count=0;
                for(const auto& Effect:C.PlayerEffectActors)
                    if(Effect.IsValid() && Effect->IsA<AHissBurst>()) ++Count;
                return Count;
            };
            const auto FullRecoil=[&]()
            {
                return C.CityMageHitPose.IsValid() && Anim->BlendedPoses.Num()==1 &&
                    Anim->BlendedPoses[0].Clip==C.CityMageHitPose.Get() && Anim->BlendedPoses[0].Motion==C.CityMageHitSerial &&
                    Anim->BlendedPoses[0].Weight==1.f && Anim->ThrowPoses[0].Weight==0.f && Anim->ThrowPoses[1].Weight==0.f;
            };
            C.Playhead=Beat;
            C.TickCityMagePresentation();
            Check(Anim->ThrowPoses[0].Weight==1.f && Anim->ThrowPoses[1].Weight==1.f,TEXT("mageHit.bothArmsCasting"));

            // Both fists bind the same single before the next yellow opens.
            C.Notes[0].ManualBeat=0;
            C.ManualBeats={{C.Notes[0].Id,0,1,0,Beat}};
            C.BreachVolleys[0].bStopped=true;
            const bool bPair=OffsetShot(0,Beat,-55.) && OffsetShot(1,Beat+.012,55.);
            C.Notes.Add({Beat+.25,true,INDEX_NONE,0.f,0.f,TEXT("QA_CityMage_Next")});
            C.Notes[1].ManualBeat=1;
            C.ManualBeats.Add({C.Notes[1].Id,0,1,1,Beat+.25});
            auto& Next=C.BreachVolleys.AddDefaulted_GetRef();
            Next.Cue=1;
            Next.Fire=OpenThrough;
            Next.bStopped=true;
            C.Playhead=Beat+.62; // One hitch longer than the entire recoil.
            C.TickOutgoing(C.Playhead);
            C.TickCityMagePresentation();
            Check(bPair && C.Attacks==1 && C.Score==C.PerfectBossScore && C.BreachCoreCue==1 &&
                C.Feedback.Contains(TEXT("PERFECT")) && ImpactCount()==2 && C.CityMageHitSerial==2,
                TEXT("mageHit.twoBodyContactsOneScoreTwoBursts"));
            Check(C.CityMageHitAt==C.Playhead && FullRecoil(),TEXT("mageHit.hitchClearsBothCachedArmsImmediately"));
            C.Playhead+=.5;
            C.TickCityMagePresentation();
            const double Expected=JXCarThrow::Phase(nullptr,C.Playhead-FireAt+JXCarThrow::Release);
            Check(Anim->ThrowPoses[0].Weight==1.f && Anim->ThrowPoses[1].Weight==1.f &&
                FMath::IsNearlyEqual(Anim->ThrowPoses[0].Phase,Expected,1.e-6) && C.CityCars->Casts[0].Fire==FireAt,
                TEXT("mageHit.resumesCurrentCarPhaseWithoutDelayingRelease"));

            C.ManualBeats.Reset();
            SetupAttack(TEXT("QA_CityMage_Double"),OpenThrough);
            const bool bDouble=Shot(0,Beat) && Shot(1,Beat);
            Travel(Beat);
            C.TickCityMagePresentation();
            Check(bDouble && IsCombo() && FullRecoil() && ImpactCount()==2 && C.CityMageHitSerial==4,
                TEXT("mageHit.comboInterruptKeepsLatestRecoilAndBothCoreBursts"));
            SetupAttack(TEXT("QA_CityMage_Shield"),OpenThrough);
            C.ChargeCore->SetVisibility(false);
            C.BreachShield->SetWorldLocationAndRotation(Target,Yaw);
            C.BreachShield->SetWorldScale3D(FVector(.10,1.16,.95));
            C.BreachShield->SetVisibility(true);
            const bool bShield=Shot(0,Beat);
            Travel(Beat);
            Check(bShield && !C.bShotActive && !C.Attacks && !ImpactCount() && C.CityMageHitSerial==4,
                TEXT("mageHit.shieldDoesNotTriggerRecoilOrBurst"));
            SetupAttack(TEXT("QA_CityMage_OffBeat"),OpenThrough);
            const bool bMiss=Shot(0,Beat-.90);
            Travel(Beat-.90);
            Check(bMiss && !C.Attacks && !ImpactCount() && C.CityMageHitSerial==4,
                TEXT("mageHit.offBeatDoesNotTriggerRecoilOrBurst"));
            SetupAttack(TEXT("QA_CityMage_RenderedSurface"),OpenThrough);
            C.Notes[0].ManualBeat=0;
            C.ManualBeats={{C.Notes[0].Id,0,1,0,Beat}};
            C.BreachVolleys[0].bStopped=true;
            C.Notes.Add({Beat+2.,true,INDEX_NONE,0.f,0.f,TEXT("QA_CityMage_StillPlaying")});
            C.ChargeCore->SetWorldLocation(Target+Side*340.);
            C.PlayerShotRangeCm=float(FVector::Distance(ShotOrigins[0],Target)+36.);
            Body->SetWorldScale3D(FVector(1.));
            Body->AddWorldOffset(Target-Body->GetSocketLocation(TEXT("Chest")));
            const bool bArtShot=Shot(0,Beat);
            C.Playhead=Beat+.15;
            C.TickOutgoing(C.Playhead);
            Check(bArtShot && !C.bShotActive && !C.Attacks && !C.Score && ImpactCount()==1 &&
                C.CityMageHitSerial==5 && C.BreachCoreCue==0 && !C.BreachVolleys[0].CityCoreHands &&
                C.CityMageDefeatStage==AJXWallConcert::ECityMageDefeatStage::None && !C.CityMageDeathFX.IsValid(),
                TEXT("mageHit.visibleMeshOutsideScoreProxyGivesOnlyFeedback"));
            C.Notes.SetNum(1);
            Body->AddWorldOffset(Side*800.);
            const bool bClear=Shot(0,Beat+.16);
            C.Playhead=Beat+.32;
            C.TickOutgoing(C.Playhead);
            Check(bClear && !C.bShotActive && !C.Attacks && !C.Score && ImpactCount()==1 && C.CityMageHitSerial==5 &&
                C.CityMageDefeatStage==AJXWallConcert::ECityMageDefeatStage::None && !C.CityMageDeathFX.IsValid(),
                TEXT("mageHit.trueMissGivesNoFeedback"));

            SetupAttack(TEXT("QA_CityMage_BothInFlight"),OpenThrough);
            C.Notes[0].ManualBeat=0;
            C.ManualBeats={{C.Notes[0].Id,0,1,0,Beat}};
            C.BreachVolleys[0].bStopped=true;
            C.Notes.Add({Beat+2.,true,INDEX_NONE,0.f,0.f,TEXT("QA_CityMage_Later")});
            const bool bBoth=OffsetShot(0,Beat,-48.) && OffsetShot(1,Beat+.012,48.);
            C.Playhead=Beat+.3;
            C.TickOutgoing(C.Playhead);
            Check(bBoth && C.Attacks==1 && ImpactCount()==2 && C.CityMageHitSerial==7 && C.BreachCoreCue==INDEX_NONE,
                TEXT("mageHit.noNextChargeStillShowsBothFists"));
            SetupAttack(TEXT("QA_CityMage_Expired"),OpenThrough);
            C.Notes[0].ManualBeat=0;
            C.ManualBeats={{C.Notes[0].Id,0,1,0,Beat}};
            C.BreachVolleys[0].bStopped=true;
            const bool bLate=Shot(0,Beat);
            C.BreachVolleys[0].bResolved=true;
            C.Notes.Add({Beat+.25,true,INDEX_NONE,0.f,0.f,TEXT("QA_CityMage_Different")});
            auto& Later=C.BreachVolleys.AddDefaulted_GetRef();
            Later.Cue=1;
            Later.Fire=OpenThrough;
            C.BreachCoreCue=1;
            C.Playhead=Beat+.3;
            const auto Serial=C.CityMageHitSerial;
            C.TickOutgoing(C.Playhead);
            Check(bLate && !C.bShotActive && !C.Attacks && !ImpactCount() && C.CityMageHitSerial==Serial,
                TEXT("mageHit.expiredShotCannotBorrowNextWindow"));

            // Run the closing single through the production sweep twice. The robe
            // outside the proxy and a scoring core hit must share one visual onset.
            const auto FinalPunch=[&](bool bMeshOnly)
            {
                SetupAttack(bMeshOnly?TEXT("QA_CityMage_FinalMesh"):TEXT("QA_CityMage_FinalCore"),OpenThrough);
                C.Notes[0].ManualBeat=0;
                C.ManualBeats={{C.Notes[0].Id,0,1,0,Beat}};
                C.BreachVolleys[0].bStopped=true;
                C.Playhead=Beat;
                C.TickCityMagePresentation();
                auto* FinalBody=C.CityMageBody.Get();
                auto* FinalAnim=FinalBody?Cast<UJXCityMageAnimInstance>(FinalBody->GetAnimInstance()):nullptr;
                if (!FinalAnim) { Check(false,TEXT("mageHit.finalPresentation")); return; }
                if (bMeshOnly)
                {
                    C.ChargeCore->SetWorldLocation(Target+Side*340.);
                    FinalBody->SetWorldScale3D(FVector(1.));
                    FinalBody->AddWorldOffset(Target-FinalBody->GetSocketLocation(TEXT("Chest")));
                }
                const bool bSent=Shot(0,Beat);
                C.Notes.Add({Beat-1.,false,INDEX_NONE,0.f,0.f,AJXWallConcert::CityEntranceCueName()});
                C.Playhead=Beat+.15;
                C.TickOutgoing(C.Playhead);
                const auto* Death=C.CityMageDeathFX.Get();
                const bool bGrade=bMeshOnly ? !C.Attacks && !C.Score && !C.ScoredShotNotes.Contains(0) :
                    C.Attacks==1 && C.Score==C.PerfectBossScore+C.BossCoreBonusScore && C.ScoredShotNotes.Contains(0);
                Check(bSent && bGrade && !C.bShotActive && ImpactCount()==1 && C.State==AJXWallConcert::EState::Playing &&
                    C.Playhead==Beat+.15 && C.CityMageDefeatStage==AJXWallConcert::ECityMageDefeatStage::Falling &&
                    Death && Death->GetAsset()==C.CityMageDeathSystem.Get() && Death->GetAttachParent()==FinalBody &&
                    Death->GetAttachSocketName()==TEXT("Chest") && Death->IsVisible(),
                    bMeshOnly?TEXT("mageHit.lastMeshStartsSpiritsWithoutScore"):TEXT("mageHit.lastCoreStartsSpiritsWithScore"));
                C.TickCityMagePresentation();
                const double Age=C.CityMageDefeatElapsed;
                Check(FinalAnim->BlendedPoses.Num()==1 && FinalAnim->BlendedPoses[0].Clip==C.CityMageDown.Get() &&
                    FinalAnim->BlendedPoses[0].Weight==1.f && FinalAnim->BlendedPoses[0].Seconds==C.CityMageFallElapsed &&
                    C.CityMageFallElapsed>0. && FinalAnim->ThrowPoses[0].Weight==0.f && FinalAnim->ThrowPoses[1].Weight==0.f &&
                    Death && FMath::IsNearlyEqual(Death->GetDesiredAge(),float(Age)),
                    bMeshOnly?TEXT("mageHit.lastMeshDownFirstFrame"):TEXT("mageHit.lastCoreDownFirstFrame"));
                if (bMeshOnly)
                {
                    C.bQA=true; // Keep the transient fixture out of the player's history.
                    C.FinishChart();
                    Check(C.State==AJXWallConcert::EState::Results && C.CityMageDeathFX.Get()==Death &&
                        C.CityMageDefeatElapsed==Age && Age>0.,TEXT("mageHit.songEndDoesNotRestartDefeat"));
                }
            };
            FinalPunch(true);
            C.ResetCityMagePresentation();
            C.State=AJXWallConcert::EState::Playing;
            C.PrepareCityMagePresentation();
            FinalPunch(false);
        }
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST END passed=%d failed=%d"),Passed,Failed);
        return;
    }

    {
        TGuardValue<TArray<AJXWallConcert::FManualBeat>> SavedManualBeats(C.ManualBeats, {});
        const struct FPunchEdge
        {
            double Offset;
            bool bOnBeat;
            bool bPerfect;
            const TCHAR* Name;
        } Edges[] = {
            {-.751, false, false, TEXT("punchWindow.beforeEarlyGoodRejected")},
            {-.750, true,  false, TEXT("punchWindow.earlyGoodInclusive")},
            {-.151, true,  false, TEXT("punchWindow.beforeEarlyPerfectGood")},
            {-.150, true,  true,  TEXT("punchWindow.earlyPerfectInclusive")},
            { .150, true,  true,  TEXT("punchWindow.latePerfectInclusive")},
            { .151, true,  false, TEXT("punchWindow.afterLatePerfectGood")},
            { .400, true,  false, TEXT("punchWindow.lateGoodInclusive")},
            { .401, false, false, TEXT("punchWindow.afterLateGoodRejected")},
        };
        for (const FPunchEdge& Edge : Edges)
        {
            SetupAttack(TEXT("QA_PunchWindow_ManualSingle"), OpenThrough);
            C.Notes[0].ManualBeat=0;
            C.ManualBeats={ {C.Notes[0].Id, 0, 1, 0, Beat} };
            auto& Volley=C.BreachVolleys[0];
            Volley.Warning=Beat-SinglePunchPreview;
            Volley.bStopped=true;
            Volley.AttackEnd=C.BreachAttackDeadline(C.Notes[0]);
            Volley.Fire=Volley.AttackEnd;
            const double Stamp=Beat+Edge.Offset;
            const bool bFired=Shot(0,Stamp);
            const auto* Pending=C.OutgoingShots.FindByPredicate([](const auto& Punch){return Punch.bActive;});
            Check(bFired && Pending && Pending->Cue==(Edge.bOnBeat?0:INDEX_NONE) &&
                Pending->bOnBeat==Edge.bOnBeat && Pending->bPerfect==Edge.bPerfect,Edge.Name);
            if (Edge.Offset==.400)
            {
                Travel(Stamp);
                Check(C.Attacks==1 && C.Score==C.GoodBossScore+C.BossCoreBonusScore && C.Feedback.Contains(TEXT("GOOD")),
                    TEXT("punchWindow.lateGoodPhysicalCoreHit"));
            }
        }

        SetupAttack(TEXT("QA_PunchWindow_DeferredSingle"), OpenThrough);
        C.ClearBreachVolleys();
        C.Notes[0].ManualBeat=0;
        C.Notes.Add({Beat-1.,true,0,0.f,.5f,FName(TEXT("QA_PunchWindow_ExpiredSingle"))});
        C.Notes[1].ManualBeat=1;
        C.ManualBeats={{C.Notes[0].Id,0,1,0,Beat},{C.Notes[1].Id,0,1,1,Beat-1.}};
        TGuardValue<TSet<int32>> SavedApproachSkipped(C.AstralApproachSkippedPunches,{0,1});
        TGuardValue<TArray<int32>> SavedPlan(C.BreachPlanOrder,{});
        C.AstralDeferredPunches={0,1};
        TGuardValue<double> SavedPlayhead(C.Playhead,Beat+.2);
        TGuardValue<double> SavedFrameTime(C.FrameSongTime,Beat+.2);
        C.TickBreachCues();
        Check(C.BreachVolleys.Num()==1 && C.BreachVolleys[0].Cue==0 &&
            !C.AstralApproachSkippedPunches.Contains(0) && C.AstralApproachSkippedPunches.Contains(1) &&
            C.AstralDeferredPunches.IsEmpty(),TEXT("punchWindow.delayedCueResumesOnlyIfStillPlayable"));
    }

    if (AJXCityHandPhase* DefensePhase=World->SpawnActor<AJXCityHandPhase>(Center,Yaw,Params))
    {
        TGuardValue<TWeakObjectPtr<AJXCityHandPhase>> RoundPhase(C.CityHandPhase, DefensePhase);
        TGuardValue<bool> Opened(C.bAstralPlayerOpened,true);
        TGuardValue<bool> Ready(C.bAstralBossReady,true);
        TGuardValue<int32> SavedSong(C.Song,0);
        // These cases also count the fallback sparks, so use that presentation in this fixture.
        TGuardValue<TObjectPtr<UVoidShieldComponent>> FallbackPresentation(C.PlayerShieldFX,nullptr);
        const struct FDefenseEdge
        {
            const TCHAR* Label;
            double Offset;
            bool bHit, bPerfect, bGood;
            bool bConsumed=false;
        } Edges[]={{TEXT("earlyOutsideHeld"),-.751,true,false,false},
            {TEXT("alreadyConsumedHeld"),-.100,true,false,false,true},
            {TEXT("earlyGoodInclusive"),-.750,true,false,true},
            {TEXT("earlyPerfectInclusive"),-.150,true,true,false},
            {TEXT("latePerfectInclusive"),.150,true,true,false},
            {TEXT("lateGoodInclusive"),.400,true,false,true},
            {TEXT("afterLateRejected"),.401,false,false,false}};
        const double Arrival=Beat+C.GuardPerfectLead();
        for (int32 DefenseSong : {0,1})
        {
            C.Song=DefenseSong;
            for (const FDefenseEdge& Edge : Edges)
            {
                const FString CueName=FString::Printf(TEXT("QA_DefenseWindow_%d_%s"),DefenseSong,Edge.Label);
                C.Notes={{Arrival,false,INDEX_NONE,0.f,0.f,FName(*CueName)}};
                C.ResetBreach();
                C.ResetCityEffects();
                C.BreachPlanOrder.Reset();
                C.bOpeningBreachShotScheduled=true;
                C.bGuard=C.bGuardConsumed=false;
                C.GuardOn=C.GuardOff=-100.;
                C.PlayerHP=C.GetPlayerMaxHP();
                const int32 StartingHP=C.PlayerHP;
                C.Score=C.Blocks=C.Misses=0;
                auto& Incoming=C.BreachVolleys.AddDefaulted_GetRef();
                Incoming.Cue=0;
                Incoming.bLaunched=Incoming.bGuardAimLocked=true;
                Incoming.Origin=C.BreachBodyAnchor()+Yaw.Vector()*140.;
                Incoming.Target=Incoming.Previous=C.BreachBodyAnchor();
                Incoming.Fire=Arrival-.4;
                Incoming.Arrival=Incoming.LastSweep=Arrival;
                const double Press=Beat+Edge.Offset;
                if (Press<=Arrival) C.GuardAt(true,Press);
                if (Edge.bConsumed) C.bGuardConsumed=true;
                const bool bQuietBeforeArrival=!C.CityEffectSlots.ContainsByPredicate([](const auto& Slot)
                    { return Slot.Start>=0. && Slot.Mesh.IsValid() && Slot.Mesh->IsVisible(); });
                C.Playhead=C.FrameSongTime=Arrival;
                C.TickBreachCues();
                const bool bPendingCorrect=Press<=Arrival || (C.PlayerHP==StartingHP && C.Blocks==0 &&
                    C.BreachVolleys.ContainsByPredicate([](const auto& Volley){return Volley.bAwaitingLateGuard;}));
                if (Press>Arrival)
                {
                    C.Playhead=C.FrameSongTime=Press-FJXPunchTiming::Tolerance;
                    C.TickBreachCues();
                    C.GuardAt(true,Press);
                    C.Playhead=C.FrameSongTime=Press;
                    C.TickBreachCues();
                }
                C.Playhead=C.FrameSongTime=Beat+.45;
                C.TickBreachCues();
                int32 VisibleSparks=0,GoldSparks=0;
                for (const auto& Slot : C.CityEffectSlots)
                {
                    if (Slot.Start>=0. && Slot.Mesh.IsValid() && Slot.Mesh->IsVisible())
                    {
                        ++VisibleSparks;
                        GoldSparks+=int32(Slot.Tint.R>Slot.Tint.B);
                    }
                }
                Check(bQuietBeforeArrival && bPendingCorrect && VisibleSparks==(Edge.bPerfect?8:Edge.bGood?6:0) &&
                    GoldSparks==(Edge.bPerfect?4:0) && C.Blocks==int32(Edge.bHit) && C.Misses==int32(!Edge.bHit) &&
                    C.PlayerHP==StartingHP-int32(!Edge.bHit) && C.bBreachFlashBlocked==Edge.bHit &&
                    C.bBreachFlashPerfect==Edge.bPerfect && C.Score==(Edge.bPerfect?C.PerfectGuardScore:0) &&
                    C.Feedback.Contains(TEXT("GOOD"))==Edge.bGood,
                    *FString::Printf(TEXT("defenseWindow.song%d.%s"),DefenseSong,Edge.Label));
            }
        }
        C.ResetBreach();
        C.ResetCityEffects();
        C.bGuard=C.bGuardConsumed=false;
        C.GuardOn=C.GuardOff=-100.;
        DefensePhase->Destroy();
    }
    else Check(false,TEXT("defenseWindow.fixture"));
    if (Args.Contains(TEXT("Defense")))
    {
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST END passed=%d failed=%d"),Passed,Failed);
        return;
    }

    SetupAttack(TEXT("QA_CityCombat_LeftRight"),OpenThrough);
    const bool bLeftFirst=Shot(0,Beat);
    Check(bLeftFirst && C.Attacks==0 && C.Score==0,TEXT("left.spawnDoesNotScore"));
    Travel(Beat);
    Check(bLeftFirst && IsCoreOpen(Left) && C.Attacks==1 && C.Score==C.PerfectBossScore+C.BossCoreBonusScore,
        TEXT("left.singlePhysicalHitScoresKeepsCoreOpen"));
    const bool bRightSecond=Shot(1,Beat+.06);
    Travel(Beat+.06);
    Check(bRightSecond && IsCombo() && C.Score==2*(C.PerfectBossScore+C.BossCoreBonusScore),
        TEXT("leftThenRight.physicalCombo"));

    SetupAttack(TEXT("QA_CityCombat_RightLeft"),OpenThrough);
    const bool bRightFirst=Shot(1,Beat);
    Travel(Beat);
    Check(bRightFirst && IsCoreOpen(Right),TEXT("right.singlePhysicalHitKeepsCoreOpen"));
    const bool bLeftSecond=Shot(0,Beat+.16);
    Travel(Beat+.16);
    Check(bLeftSecond && IsCombo(),TEXT("rightThenLeft.physicalCombo"));

    SetupAttack(TEXT("QA_CityCombat_Simultaneous"),OpenThrough);
    const bool bImmediateRight=Shot(1,Beat);
    const bool bImmediateLeft=Shot(0,Beat);
    Check(bImmediateRight && bImmediateLeft && ActiveShots()==2 && C.Score==0,
        TEXT("punch.sameFrameOppositeHandsHaveIndependentProjectiles"));
    Travel(Beat);
    Check(IsCombo() && C.Score==2*(C.PerfectBossScore+C.BossCoreBonusScore),
        TEXT("punch.sameFrameOppositeHandsEachRequirePhysicalHit"));

    SetupAttack(TEXT("QA_CityCombat_SameHand"),OpenThrough);
    bool bEveryPressFired=true;
    for(int32 I=0;I<4;++I) bEveryPressFired&=Shot(0,Beat+I*.005);
    Check(bEveryPressFired && ActiveShots()==4 && C.Score==0,TEXT("left.fourPressesIn15msRemainInFlight"));
    Travel(Beat+.015);
    Check(!C.bShotActive && C.ShotImpactTime>Beat+.015 && IsCoreOpen(Left) &&
        C.Attacks==1 && C.Score==C.PerfectBossScore+C.BossCoreBonusScore,TEXT("left.physicalDuplicateCannotScoreOrInterrupt"));

    SetupAttack(TEXT("QA_CityCombat_Expired"),OpenThrough);
    const bool bBeforeTimeout=Shot(0,Beat);
    Travel(Beat);
    const double AfterWindow=Beat+AJXWallConcert::CityComboWindowSeconds+.10;
    const bool bAfterTimeout=Shot(1,AfterWindow);
    Travel(AfterWindow);
    Check(bBeforeTimeout && bAfterTimeout && IsCoreOpen(Right) && C.Attacks==2 &&
        C.Score==C.PerfectBossScore+C.GoodBossScore+2*C.BossCoreBonusScore,TEXT("combo.timeoutRestartsAtOnePhysicalHit"));

    SetupAttack(TEXT("QA_CityCombat_AfterLaunch"),Beat+.19);
    const bool bBeforeLaunch=Shot(0,Beat);
    Travel(Beat);
    const bool bAfterLaunch=Shot(1,Beat+.21);
    Travel(Beat+.21);
    Check(bBeforeLaunch && bAfterLaunch && C.ShotImpactTime>Beat+.21 && IsCoreOpen(Left) && C.Attacks==1,
        TEXT("combo.launchDeadlineRejectsLatePhysicalContact"));

    // This fixture uses an unmeshed AActor. Supply only the missing weapon release at
    // the specified fire time. Keep the real sweep, wall lock, transfer and judgement.
    const auto TickFixtureVolleys=[&]()
    {
        for (auto& V:C.BreachVolleys)
        {
            if (V.bLaunched || V.bStopped || V.bInterrupted || V.bResolved || V.bGuardCounterCore ||
                C.Playhead<V.Fire || C.IsHeavyTransferCue(V)) continue;
            if (C.IsAstralBossStage()) V.bAstralReleased=true; // No B1 animation notify on this actor.
            else if (C.IsPulseGroveStage())
            {
                // The synthetic sword already has its flight origin. No skeletal sword rig is loaded.
                V.bLaunched=true;
                C.CaptureBossVolleyDodgePose(V);
            }
        }
        C.TickBreachCues();
    };
    const auto HeadRoute=[&](const TCHAR* Name,double Lead,bool bShield,bool bLinkedHeavy=false)
    {
        SetupAttack(Name,OpenThrough);
        // This route injects its volleys directly. Discard any prior fixture's planned cue.
        C.BreachPlanOrder.Reset();
        C.BreachNextPlan=0;
        C.BreachCoreCue=INDEX_NONE;
        C.ChargeCore->SetVisibility(false);
        C.CityPreciseDodgeCues.Reset();
        C.Notes[0].Attack=bLinkedHeavy;
        if(bLinkedHeavy)
        {
            C.Notes[0].Time=Beat*.5;
            C.Notes[0].Response=Beat;
            C.Notes[0].ResponseBeat=C.GuardPerfectCueTime(Beat);
            // An unanswered double empowers a distinct blue cue in Pulse.
            C.Notes.Add({Beat,false,INDEX_NONE,0.f,0.f,TEXT("QA_CustomBlueAfterDouble")});
            C.ClearBreachVolleys();
            for (int32 Cue:{0,1}) C.PlanBreachVolley(Cue,C.BreachWarningStart(C.Notes[Cue]));
        }
        const int32 InitialHP=C.PlayerHP=C.GetPlayerMaxHP();
        C.Blocks=C.Misses=0;
        C.bGuard=C.bGuardConsumed=false;
        C.GuardOn=-100.;
        C.CityPoseKeys=0;
        C.CityPoseFrom=C.CityPoseTo=FVector2D::ZeroVector;
        C.CityDodgeStartOffset=FVector::ZeroVector;
        C.CityPoseChangedAt=C.CityDodgeStartedAt=C.CityLastDodgeAwardedStart=-100.;
        auto& Volley=C.BreachVolleys.Last();
        Volley.Arrival=Beat;
        Volley.Fire=Beat-.25;
        Volley.LastSweep=Volley.Fire;
        Volley.bHeadTarget=true;
        Volley.Target=C.BreachBodyAnchor();
        Volley.Previous=Volley.Origin=Volley.Target+Yaw.Vector()*125.;
        if(!Query(*C.Room,Volley.Origin,Volley.Target,C.BallRadiusCm,INDEX_NONE)) return false;
        const double Press=Beat-Lead;
        bool bPressed=false;
        bool bNoEarlyDamage=true;
        const int32 Steps=bLinkedHeavy?270:73;
        for(int32 Step=0;Step<=Steps;++Step)
        {
            C.Playhead=C.FrameSongTime=(bLinkedHeavy?0.:Beat-.60)+Step/120.;
            if(!bPressed && C.Playhead>=Press)
            {
                if(!bLinkedHeavy || !bShield)C.SetCityDodgeInput(AJXWallConcert::ECityDesktopInput::LeanLeft,true,Press);
                if(bShield) C.GuardAt(true,Press);
                bPressed=true;
            }
            TickFixtureVolleys();
            if(C.Playhead<Beat)bNoEarlyDamage&=C.PlayerHP==InitialHP;
        }
        if(bLinkedHeavy)
            return bNoEarlyDamage && bPressed && C.BreachVolleys.IsEmpty() && C.Misses==0 &&
                C.HeavyTransferSources.Contains(0) && C.EmpoweredGuardCues.Contains(1) && C.BreachFlashCue==1 &&
                C.Blocks==1 && C.Score==C.PerfectGuardScore && C.PlayerHP==InitialHP;
        const bool bCounter=bShield && C.BreachVolleys.Num()==1 && C.BreachVolleys[0].bGuardCounterCore &&
            !C.IsHeavyCoreCharge(C.BreachVolleys[0]) && C.BreachCoreCue==0;
        return (bShield?bCounter:C.BreachVolleys.IsEmpty()) && C.PlayerHP==InitialHP;
    };
    Check(HeadRoute(TEXT("QA_CityCombat_PreciseDodge"),.18,false) && C.CityPreciseDodgeCues.Contains(0) &&
        C.Score==2*C.PerfectGuardScore,TEXT("dodge.routedHeadProjectileAwardsPreciseEvade"));
    Check(HeadRoute(TEXT("QA_CityCombat_EarlyDodge"),.50,false) && C.CityPreciseDodgeCues.IsEmpty() &&
        C.Score==0,TEXT("dodge.earlyClearanceAvoidsDamageWithoutPoints"));
    Check(HeadRoute(TEXT("QA_CityCombat_HeldShield"),.18,true) && C.CityPreciseDodgeCues.IsEmpty() &&
        C.Score==0,TEXT("dodge.heldShieldDoesNotStack"));
    {
        TGuardValue<int32> TestSong(C.Song,2);
        Check(HeadRoute(TEXT("QA_CustomShieldResponse"),C.GuardPerfectLead(),true,true),
            TEXT("heavy.customWithoutDoublePunchRetainsPerfectGuardAgainstResponse"));
    }

    enum class ETransferGuard { Miss, Early, Perfect, NoLaterGuard };
    const auto TransferredDefense=[&](ETransferGuard Action)
    {
        constexpr double GuardArrival=3., FollowingArrival=4.25;
        const bool bHasGuard=Action!=ETransferGuard::NoLaterGuard;
        C.ResetProjectiles();
        C.ResetCityEffects();
        C.ResetCityPose();
        C.Notes.Reset();
        C.Notes.Add({.1,false,INDEX_NONE,0.f,0.f,TEXT("QA_TransferAlreadyOpened")});
        for(double Time:{2.,2.08})
        {
            auto& Note=C.Notes.Add_GetRef({Time,true,INDEX_NONE,0.f,0.f,
                Time==2.?TEXT("QA_TransferFirstCharge"):TEXT("QA_TransferSecondCharge")});
            Note.bManualHeavy=true;
            Note.Response=Note.ResponseBeat=Time+1.8;
        }
        if(bHasGuard)
        {
            C.Notes.Add({GuardArrival,false,INDEX_NONE,0.f,0.f,TEXT("QA_TransferNextGuard")});
            C.Notes.Add({FollowingArrival,false,INDEX_NONE,0.f,0.f,TEXT("QA_TransferFollowingGuard")});
        }
        C.ResetBreach();
        C.BreachPlanOrder.Reset();
        C.bOpeningBreachShotScheduled=true;
        C.PlayerHP=C.GetPlayerMaxHP();
        C.Score=C.Blocks=C.Misses=0;
        C.bGuard=C.bGuardConsumed=false;
        C.GuardOn=C.GuardOff=-100.;
        // Put the later ball first in the active array; the musical order must win.
        for(int32 Cue=C.Notes.Num()-1;Cue>=1;--Cue)
        {
            C.PlanBreachVolley(Cue,C.BreachWarningStart(C.Notes[Cue]));
            if(Cue<3)continue;
            auto& V=C.BreachVolleys.Last();
            V.Target=C.BreachBodyAnchor();
            V.Origin=V.Previous=V.Target+Yaw.Vector()*125.;
            V.Fire=V.LastSweep=Cue==3?2.3:FollowingArrival-.25;
            V.bHeadTarget=false;
        }
        const int32 StartingHP=C.PlayerHP;
        const double Blue=C.GuardPerfectCueTime(GuardArrival);
        const double Press=Action==ETransferGuard::Perfect?Blue:Blue-.40;
        const bool bHold=Action==ETransferGuard::Perfect || Action==ETransferGuard::Early;
        bool bPressed=false,bSawSourceBall=false,bNormalBefore=false,bEmpoweredInFlight=false;
        bool bNoEarlyDamage=true,bAfterGuard=false;
        for(int32 Frame=0;Frame<=516;++Frame)
        {
            const double Now=Frame/120.;
            C.Playhead=C.FrameSongTime=Now;
            if(bHold && !bPressed && Now>=Press){C.GuardAt(true,Press); bPressed=true;}
            if(bPressed && C.bGuard && Now>GuardArrival+.01)C.GuardAt(false,GuardArrival+.01);
            TickFixtureVolleys();
            for(const auto& V:C.BreachVolleys)
            {
                if(V.Cue==1 || V.Cue==2) bSawSourceBall|=V.bLaunched || V.Ball.IsValid();
                if(V.Cue!=3 || V.bGuardCounterCore || !V.Ball.IsValid())continue;
                const double DisplayRadius=50.*V.Ball->GetComponentScale().X;
                if(Now<2.5) bNormalBefore|=!C.IsEmpoweredGuard(V) && !V.ChargeBand.IsValid() &&
                    FMath::IsNearlyEqual(DisplayRadius,double(C.BallRadiusCm),.001);
                if(Now>2.58 && Now<2.72 && C.IsEmpoweredGuard(V) && V.ChargeBand.IsValid())
                    bEmpoweredInFlight|=V.ChargeBand->IsVisible() && V.ChargeBand->GetComponentScale().X*50.>DisplayRadius &&
                        FMath::IsNearlyEqual(V.ChargeBand->GetComponentScale().X*50.,C.BreachBallRadius(V),.001);
            }
            if(Now<GuardArrival)bNoEarlyDamage&=C.PlayerHP==StartingHP && C.Misses==0;
            if(Frame==360)
                bAfterGuard=C.PlayerHP==StartingHP-(bHasGuard && !bHold?2:0) && C.Misses==(bHasGuard && !bHold?1:0) &&
                    C.Blocks==(bHold?1:0) && C.Score==(Action==ETransferGuard::Perfect?C.PerfectGuardScore:0);
        }
        const bool bTargetCorrect=bHasGuard?
            C.HeavyTransferSources.Contains(1) && C.HeavyTransferSources.Contains(2) &&
            C.EmpoweredGuardCues.Num()==1 && C.EmpoweredGuardCues.Contains(3) && bNormalBefore && bEmpoweredInFlight:
            C.EmpoweredGuardCues.IsEmpty();
        const bool bEnd=bHasGuard?C.PlayerHP==StartingHP-(bHold?1:3) && C.Misses==(bHold?1:2):
            C.PlayerHP==StartingHP && C.Misses==0;
        const bool bPassed=!bSawSourceBall && bNoEarlyDamage && bAfterGuard && bTargetCorrect && bEnd;
        if(!bPassed)
            UE_LOG(LogTemp,Warning,TEXT("JX_CITY_TEST transferTrace song=%d action=%d sourceBall=%d noEarlyDamage=%d after=%d normalVisual=%d chargedVisual=%d sources=%d guards=%d hp=%d misses=%d blocks=%d score=%d"),
                C.Song,int32(Action),bSawSourceBall,bNoEarlyDamage,bAfterGuard,bNormalBefore,bEmpoweredInFlight,
                C.HeavyTransferSources.Num(),C.EmpoweredGuardCues.Num(),C.PlayerHP,C.Misses,C.Blocks,C.Score);
        C.ResetBreach();
        return bPassed && C.HeavyTransferSources.IsEmpty() && C.EmpoweredGuardCues.IsEmpty();
    };
    for(int32 SongIndex:{0,1})
    {
        TGuardValue<int32> TestSong(C.Song,SongIndex);
        const auto TransferCheck=[&](ETransferGuard Action,const TCHAR* Scenario)
        {
            Check(TransferredDefense(Action),*FString::Printf(TEXT("transfer.song%d.%s"),SongIndex,Scenario));
        };
        TransferCheck(ETransferGuard::Miss,TEXT("twoMissedDoublesConvertSameInFlightGuardOnceFollowingGuardCostsOne"));
        TransferCheck(ETransferGuard::Early,TEXT("earlyShieldStopsConvertedGuardWithoutPoints"));
        TransferCheck(ETransferGuard::Perfect,TEXT("perfectShieldStopsConvertedGuardAndScoresOnce"));
        TransferCheck(ETransferGuard::NoLaterGuard,TEXT("noRemainingDefenseNoProjectileDamageOrCarryAcrossReset"));
    }
    C.Notes.Reset();
    C.ResetBreach();

    for(int32 SongIndex=0;SongIndex<2;++SongIndex)
    {
        C.Song=SongIndex;
        for(bool bAimAtCore : {false,true})
        {
            const FString Tag=FString::Printf(TEXT("%s.regularGuardCounter.%s"),
                SongIndex==0?TEXT("city"):TEXT("astral"),bAimAtCore?TEXT("coreBonus"):TEXT("bodyBaseScore"));
            const bool bOpened=HeadRoute(TEXT("QA_FixedCombat_GuardCounter"),.35,true);
            C.ChargeCore->SetVisibility(bOpened);
            const double PunchTime=bOpened?C.FixedSinglePunchTime(C.BreachVolleys[0]):Beat+.4;
            const double HalfBeat=30./C.Songs[SongIndex].BPM;
            const double GuardBeat=C.GuardPerfectCueTime(Beat);
            const double ExpectedPunchTime=GuardBeat+
                FMath::CeilToDouble((Beat+ActionSwitchGap+SinglePunchPreview-GuardBeat)/HalfBeat)*HalfBeat;
            const double PreviewStart=bOpened?C.FixedSinglePunchPreviewStart(C.BreachVolleys[0]):-1.;
            const bool bConstantPreview=FMath::IsNearlyEqual(PunchTime,ExpectedPunchTime,.00001) &&
                FMath::IsNearlyEqual(PunchTime-PreviewStart,SinglePunchPreview,.00001) &&
                PreviewStart>=Beat+ActionSwitchGap-.00001 && PreviewStart<Beat+ActionSwitchGap+HalfBeat+.00001;
            if(!bAimAtCore)
                Check(bOpened && bConstantPreview,SongIndex==0?TEXT("city.regularGuardCounter.preview1650ms"):
                    TEXT("astral.regularGuardCounter.preview1650ms"));
            const bool bFired=bOpened && (bAimAtCore?Shot(SongIndex,PunchTime):OffsetShot(SongIndex,PunchTime,55.));
            Travel(PunchTime);
            const int32 Expected=C.PerfectBossScore+(bAimAtCore?C.BossCoreBonusScore:0);
            Check(bFired && C.Attacks==1 && C.Score==Expected && C.CityDualHandInterruptCues.IsEmpty() &&
                C.BreachCoreCue==INDEX_NONE && !C.ChargeCore->IsVisible(),*Tag);
        }
    }

    for(int32 SongIndex=0;SongIndex<2;++SongIndex)
    {
        C.Song=SongIndex;
        SetupAttack(TEXT("QA_FixedCombat_AuthoredSingle"),OpenThrough);
        C.ClearBreachVolleys();
        C.BreachPlanOrder.Reset();
        C.BreachNextPlan=0;
        C.Notes.Reset();
        C.Notes.Add({Beat-.25,false,INDEX_NONE,0.f,0.f,TEXT("QA_FixedCombat_OptionalCounter")});
        auto& AuthoredSingle=C.Notes.Add_GetRef({Beat,true,INDEX_NONE,0.f,0.f,TEXT("QA_FixedCombat_AuthoredSingle")});
        AuthoredSingle.Lead=.65;
        AJXWallConcert::FNote& Heavy=C.Notes.Add_GetRef({Beat+.35,true,INDEX_NONE,0.f,0.f,TEXT("QA_FixedCombat_LaterHeavy")});
        Heavy.Response=Beat+1.80;

        C.PlanBreachVolley(2,Beat-.50);
        const double AuthoredWarning=C.BreachWarningStart(C.Notes[1]);
        C.PlanBreachVolley(1,AuthoredWarning);
        auto& Counter=C.BreachVolleys.AddDefaulted_GetRef();
        Counter.Cue=0;
        Counter.Warning=Beat-.25;
        Counter.Fire=Counter.Arrival=Beat+.60;
        Counter.bStopped=Counter.bGuardCounterCore=true;

        C.Playhead=C.FrameSongTime=Beat;
        TickFixtureVolleys();
        const auto* Single=C.BreachVolleys.FindByPredicate([](const auto& Candidate){return Candidate.Cue==1;});
        const bool bSelected=C.BreachCoreCue==1 && Single && !C.IsHeavyCoreCharge(*Single) &&
            FMath::IsNearlyEqual(C.FixedSinglePunchTime(*Single),Beat,.00001);
        Check(Single && FMath::IsNearlyEqual(AuthoredWarning,Beat-SinglePunchPreview,.00001) &&
            FMath::IsNearlyEqual(C.FixedSinglePunchPreviewStart(*Single),AuthoredWarning,.00001),
            SongIndex==0?TEXT("city.authoredSingle.preview1650ms"):TEXT("astral.authoredSingle.preview1650ms"));
        Check(bSelected,SongIndex==0?TEXT("city.authoredSingle.precedesCounterAndLaterHeavy"):
            TEXT("astral.authoredSingle.precedesCounterAndLaterHeavy"));

        // Only the visual mesh pose is supplied by the fixture. Selection, fire and physical contact use runtime code.
        const bool bSingleFired=bSelected && OffsetShot(SongIndex,Beat,55.);
        Travel(Beat);
        C.Playhead=C.FrameSongTime=Beat+.06;
        TickFixtureVolleys();
        Check(bSingleFired && C.Attacks==1 && C.Score==C.PerfectBossScore && C.BreachCoreCue==2 &&
            C.CityDualHandInterruptCues.IsEmpty(),SongIndex==0?TEXT("city.authoredSingle.onePhysicalPunchScores"):
            TEXT("astral.authoredSingle.onePhysicalPunchScores"));
    }

    SetupAttack(TEXT("QA_AstralCombat_RightLeft"),OpenThrough);
    const bool bAstralRight=Shot(1,Beat);
    Travel(Beat);
    const bool bAstralOne=IsCoreOpen(Right);
    const bool bAstralLeft=Shot(0,Beat+.16);
    Travel(Beat+.16);
    Check(bAstralRight && bAstralOne && bAstralLeft && IsCombo(),TEXT("astral.rightThenLeft.physicalCombo"));

    SetupAttack(TEXT("QA_AstralCombat_BodyThenCore"),OpenThrough);
    const bool bBody=OffsetShot(0,Beat,55.);
    Travel(Beat);
    Check(bBody && IsCoreOpen(Left) && C.Score==C.PerfectBossScore && C.Attacks==1,TEXT("heavy.bodyCountsForFirstHand"));
    const bool bCore=Shot(1,Beat+.16);
    Travel(Beat+.16);
    Check(bCore && IsCombo() && C.Score==C.PerfectBossScore+C.GoodBossScore+C.BossCoreBonusScore,
        TEXT("heavy.bodyThenCoreGivesOneBonus"));

    SetupAttack(TEXT("QA_FixedCombat_OutsideBody"),OpenThrough);
    const bool bOutside=OffsetShot(0,Beat,280.);
    Travel(Beat);
    Check(bOutside && C.Attacks==0 && C.Score==0 && C.BreachVolleys[0].CityCoreHands==0,
        TEXT("body.outsideCannotScore"));

    SetupAttack(TEXT("QA_FixedCombat_ClosedShield"),OpenThrough);
    C.ChargeCore->SetVisibility(false);
    C.BreachShield->SetWorldLocationAndRotation(Target,Yaw);
    C.BreachShield->SetWorldScale3D(FVector(.10,1.16,.95));
    C.BreachShield->SetVisibility(true);
    const bool bShielded=Shot(0,Beat);
    Travel(Beat);
    Check(bShielded && !C.bShotActive && C.Attacks==0 && C.Score==0 && C.BreachVolleys[0].CityCoreHands==0,
        TEXT("body.closedShieldCannotScore"));

    constexpr double FirstDensePunch=4.;
    constexpr double SecondDensePunch=4.28;
    const auto TickDense=[&](double Time){C.Playhead=C.FrameSongTime=Time; TickFixtureVolleys();};
    SetupAttack(TEXT("QA_DensePunchFirst"),FirstDensePunch+.40);
    C.ClearBreachVolleys();
    C.Notes[0].Time=FirstDensePunch;
    C.Notes.Add({SecondDensePunch,true,INDEX_NONE,0.f,0.f,TEXT("QA_DensePunchSecond")});
    // Plan in the opposite order so the prompt/physical sequence cannot depend on insertion order.
    C.PlanBreachVolley(1,C.BreachAttackPreview(C.Notes[1]));
    C.PlanBreachVolley(0,C.BreachAttackPreview(C.Notes[0]));
    TickDense(FirstDensePunch-.02);
    const bool bDensePunchStartsFirst=C.BreachCoreCue==0;
    const bool bFirstDensePunch=OffsetShot(0,FirstDensePunch,55.);
    Travel(FirstDensePunch);
    const bool bFirstDenseScores=C.Attacks==1 && C.Score==C.PerfectBossScore;
    TickDense(FirstDensePunch+.06);
    const bool bDensePunchPromotesSecond=C.BreachCoreCue==1;
    C.ChargeCore->SetVisibility(true);
    const bool bSecondDensePunch=OffsetShot(1,SecondDensePunch,55.);
    Travel(SecondDensePunch);
    Check(bDensePunchStartsFirst && bFirstDensePunch && bFirstDenseScores && bDensePunchPromotesSecond &&
        bSecondDensePunch && C.Attacks==2 && C.Score==2*C.PerfectBossScore && C.CityDualHandInterruptCues.IsEmpty(),
        TEXT("dense.punchSequence.alternatingHandsScoreBothPhysicalCues"));

    SetupAttack(TEXT("QA_DenseHeavyFirst"),FirstDensePunch+.40);
    C.ClearBreachVolleys();
    C.Notes[0].Time=FirstDensePunch;
    C.Notes[0].Response=FirstDensePunch+1.80;
    C.Notes.Add({SecondDensePunch,true,INDEX_NONE,0.f,0.f,TEXT("QA_DenseHeavySecond")});
    C.Notes[1].Response=SecondDensePunch+1.80;
    C.PlanBreachVolley(1,C.BreachAttackPreview(C.Notes[1]));
    C.PlanBreachVolley(0,C.BreachAttackPreview(C.Notes[0]));
    TickDense(FirstDensePunch-.02);
    const bool bDenseHeavyStartsFirst=C.BreachCoreCue==0 && C.BreachVolleys.Num()==2 &&
        C.IsHeavyCoreCharge(C.BreachVolleys[0]) && C.IsHeavyCoreCharge(C.BreachVolleys[1]);
    const bool bFirstHeavy=OffsetShot(0,FirstDensePunch,55.) && HasShot(0,FirstDensePunch,0);
    Travel(FirstDensePunch);
    TickDense(SecondDensePunch-.01);
    const bool bFirstHeavyStillFront=C.BreachCoreCue==0;
    const bool bSecondHeavy=OffsetShot(1,SecondDensePunch,55.) && HasShot(1,SecondDensePunch,1);
    Travel(SecondDensePunch);
    const auto* FirstHeavy=C.BreachVolleys.FindByPredicate([](const auto& Candidate){return Candidate.Cue==0;});
    const auto* SecondHeavy=C.BreachVolleys.FindByPredicate([](const auto& Candidate){return Candidate.Cue==1;});
    Check(bDenseHeavyStartsFirst && bFirstHeavy && bFirstHeavyStillFront && bSecondHeavy && FirstHeavy && SecondHeavy &&
        FirstHeavy->CityCoreHands==Left && SecondHeavy->CityCoreHands==Right && !FirstHeavy->bInterrupted && !SecondHeavy->bInterrupted &&
        C.Attacks==2 && C.Score==2*C.PerfectBossScore && C.CityDualHandInterruptCues.IsEmpty(),
        TEXT("dense.heavySequence.stampedHandsStayWithTheirPhysicalCues"));

    C.ResetProjectiles();
    C.ResetCityEffects();
    C.ResetCityPose();
    C.Notes.Reset();
    C.ResetBreach();
    C.Score=C.Blocks=C.Misses=0;
    C.PlayerHP=C.CityPlayerHP;
    C.bGuard=C.bGuardConsumed=false;
    C.GuardOn=C.GuardOff=-100.;
    constexpr double FirstDenseGuard=4.;
    constexpr double SecondDenseGuard=4.25;
    for(double Arrival : {FirstDenseGuard,SecondDenseGuard})
    {
        const int32 Cue=C.Notes.Add({Arrival,false,INDEX_NONE,0.f,0.f,
            FName(Arrival==FirstDenseGuard?TEXT("QA_DenseGuardFirst"):TEXT("QA_DenseGuardSecond"))});
        auto& Volley=C.BreachVolleys.AddDefaulted_GetRef();
        Volley.Cue=Cue;
        Volley.Warning=Arrival-1.;
        Volley.Fire=Volley.LastSweep=Arrival-.25;
        Volley.Arrival=Arrival;
        Volley.Target=C.BreachBodyAnchor();
        Volley.Origin=Volley.Previous=Volley.Target+C.RoomFrame.GetUnitAxis(EAxis::X)*125.;
    }
    TickDense(FirstDenseGuard-.50);
    const bool bDenseGuardStartsFirst=C.bBreachTargetVisible && C.BreachDefenseCue==0;
    const bool bQueuedBluePreviews=C.BreachVolleys.Num()==2 && C.BreachVolleys[0].BreachDefensePreview>=0. &&
        C.BreachVolleys[1].BreachDefensePreview>=0.;
    const double FirstDenseBlue=C.GuardPerfectCueTime(FirstDenseGuard);
    C.GuardAt(true,FirstDenseBlue);
    TickDense(FirstDenseBlue);
    TickDense(FirstDenseGuard);
    const bool bDenseGuardPromotesSecond=C.bBreachTargetVisible && C.BreachDefenseCue==1;
    const double SecondDenseBlue=C.GuardPerfectCueTime(SecondDenseGuard);
    C.GuardAt(false,FirstDenseGuard+.02);
    C.GuardAt(true,SecondDenseBlue);
    TickDense(SecondDenseBlue);
    TickDense(SecondDenseGuard);
    Check(bDenseGuardStartsFirst && bQueuedBluePreviews && bDenseGuardPromotesSecond && C.Blocks==2 && C.Misses==0 &&
        C.Score==2*C.PerfectGuardScore && C.PlayerHP==C.CityPlayerHP,
        TEXT("dense.guardSequence.keepsBothDefenseMarks"));

    // Overlapping ordinary-guard and attack previews must both remain readable until their own target.
    const auto CheckReactionLead=[&](int32 SongIndex,int32 FPS)
    {
        TGuardValue<int32> TestSong(C.Song,SongIndex);
        constexpr double GuardBeat=35.872729167;
        constexpr double PunchBeat=36.843812500;
        C.Notes.Reset();
        C.ResetBreach();
        C.Notes.Add({GuardBeat+C.GuardPerfectLead(),false,INDEX_NONE,0.f,0.f,TEXT("QA_CrowdedGuard")});
        auto& ChargeNote=C.Notes.Add_GetRef({PunchBeat,true,INDEX_NONE,0.f,0.f,TEXT("QA_CrowdedDouble")});
        ChargeNote.bManualHeavy=true;
        ChargeNote.ResponseBeat=38.790395833;
        ChargeNote.Response=ChargeNote.ResponseBeat+C.GuardPerfectLead();
        const double GuardPreview=GuardBeat-SinglePunchPreview;
        const double PunchPreview=PunchBeat-SinglePunchPreview;
        const double GuardPlan=C.BreachWarningStart(C.Notes[0]);
        const double PunchPlan=C.BreachWarningStart(C.Notes[1]);
        C.PlanBreachVolley(0,GuardPlan);
        C.PlanBreachVolley(1,PunchPlan);
        auto& GuardVolley=C.BreachVolleys[0];
        GuardVolley.Target=C.BreachBodyAnchor();
        GuardVolley.Origin=GuardVolley.Previous=GuardVolley.Target+C.RoomFrame.GetUnitAxis(EAxis::X)*125.;
        GuardVolley.Fire=GuardVolley.LastSweep=GuardVolley.Arrival-.25;
        C.bGuard=C.bGuardConsumed=false;
        C.PlayerHP=C.GetPlayerMaxHP();
        const double DueForPunch=C.BreachVolleys[1].Warning;
        const bool bCanFinish=C.BreachAttackEnd(C.BreachVolleys[1])>PunchBeat+.20;

        double FirstGuard=-1., FirstPunch=-1.;
        bool bContinuous=true,bSawBoth=false;
        const double Frame=1./FPS;
        for(double Time=GuardPreview-.047;Time<=PunchBeat;Time+=Frame)
        {
            TickDense(Time);
            const auto* GuardCue=C.BreachVolleys.FindByPredicate([](const auto& V){return V.Cue==0;});
            const auto* PunchCue=C.BreachVolleys.FindByPredicate([](const auto& V){return V.Cue==1;});
            const bool bGuardShown=GuardCue && GuardCue->BreachDefensePreview>=0. && Time>=GuardCue->BreachDefensePreview;
            const bool bPunchShown=PunchCue && C.CanPreviewPunch(*PunchCue) && Time>=C.ReactionPreviewStart(PunchBeat);
            if(bGuardShown && FirstGuard<0.)FirstGuard=Time;
            if(bPunchShown && FirstPunch<0.)FirstPunch=Time;
            if(Time<GuardBeat && bGuardShown!=(Time>=GuardPreview))bContinuous=false;
            if(bPunchShown!=(Time>=PunchPreview))bContinuous=false;
            if(bGuardShown && bPunchShown && Time<GuardBeat)bSawBoth=true;
        }
        const bool bFirstFrames=FirstGuard>=GuardPreview && FirstGuard<GuardPreview+Frame+.000001 &&
            FirstPunch>=PunchPreview && FirstPunch<PunchPreview+Frame+.000001;
        const bool bActionGap=PunchBeat-GuardBeat>=C.GuardPerfectLead()+ActionSwitchGap &&
            DueForPunch<PunchBeat && bCanFinish;
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST previewSamples song=%d fps=%d guard=%.6f firstGuard=%.6f punch=%.6f firstPunch=%.6f actionable=%.6f"),
            SongIndex,FPS,GuardBeat,FirstGuard,PunchBeat,FirstPunch,DueForPunch);
        return GuardPlan<=GuardPreview+.000001 && PunchPlan<=PunchPreview+.000001 && bFirstFrames &&
            bContinuous && bActionGap && bSawBoth;
    };
    for(int32 SongIndex=0;SongIndex<3;++SongIndex)
        for(int32 FPS : {30,90})
            Check(CheckReactionLead(SongIndex,FPS),*FString::Printf(TEXT("reaction.song%d.%dfps.fullGuardAndFollowingPunch"),SongIndex,FPS));

    const auto CheckLongAstralCharge=[&]()
    {
        TGuardValue<int32> TestSong(C.Song,1);
        constexpr double GoldBeat=40.424000;
        // This Astral cue used to launch before two physical punches could reach the Boss.
        constexpr double RedBeat=41.826250-.140;
        const FTransform InitialTransform=C.GetActorTransform();
        ON_SCOPE_EXIT
        {
            C.ClearBreachVolleys();
            C.SetActorTransform(InitialTransform);
            C.RoomFrame=C.Room->GetComponentTransform();
            C.Room->ResetWalls();
        };
        C.ResetProjectiles();
        C.ResetCityEffects();
        C.Notes.Reset();
        C.ResetBreach();
        C.CityDualHandInterruptCues.Reset();
        C.PlayerHP=C.CityPlayerHP;
        C.Attacks=C.Score=0;
        C.bGuard=C.bGuardConsumed=false;
        C.BreachOpeningBeat=GoldBeat; // The centred portion of the production patrol gives a deterministic bearing.
        const FVector Axis=C.RoomFrame.GetUnitAxis(EAxis::X);
        const double OriginalRange=FVector::DotProduct(C.BreachPatrolPosition(GoldBeat)-C.BreachBodyAnchor(),Axis);
        C.AddActorWorldOffset(Axis*(570.-OriginalRange));
        C.RoomFrame=C.Room->GetComponentTransform();
        auto& Note=C.Notes.Add_GetRef({GoldBeat,true,INDEX_NONE,0.f,0.f,TEXT("CDV7_Groove_01940352_P")});
        Note.ResponseBeat=RedBeat;
        Note.Response=RedBeat+C.GuardPerfectLead();
        const double RedMark=Note.Response;
        const double Warning=C.BreachWarningStart(Note);
        C.Notes.Add({RedMark+3.,false,INDEX_NONE,0.f,0.f,TEXT("QA_AstralGuardAfterInterrupt")});
        C.PlanBreachVolley(0,Warning);
        const auto& Charge=C.BreachVolleys[0];
        const double Deadline=C.BreachAttackEnd(Charge);
        const bool bTimeline=C.CanPreviewPunch(Charge) && FMath::IsNearlyEqual(C.FixedSinglePunchPreviewStart(Charge),GoldBeat-SinglePunchPreview,.00001) &&
            FMath::IsNearlyEqual(Charge.Arrival,RedMark,.00001) &&
            Deadline>=GoldBeat+C.DoubleContactReserve-.00001;
        const FVector CorePoint=C.BreachPatrolPosition(GoldBeat)-Axis*24.;
        C.ChargeCore->SetWorldLocation(CorePoint);
        C.ChargeCore->SetWorldScale3D(FVector(.38));
        C.ChargeCore->SetVisibility(true);
        C.BreachShield->SetVisibility(false);
        if(!OpenLane(*C.Room,ShotOrigins[0],CorePoint,C.BallRadiusCm) || !OpenLane(*C.Room,ShotOrigins[1],CorePoint,C.BallRadiusCm))return false;
        bool bLeftFired=false,bRightFired=false,bSawBall=false;
        double Interrupted=-1.;
        for(int32 I=-2;I<=96;++I)
        {
            const double Time=GoldBeat+I/240.;
            TickDense(Time);
            if(C.BreachVolleys.Num()>0 && C.BreachVolleys[0].Ball.IsValid())bSawBall=true;
            if(I==0)bLeftFired=C.FireShotAt(Time,(CorePoint-ShotOrigins[0]).GetSafeNormal(),Time,0);
            if(I==34)bRightFired=C.FireShotAt(Time,(CorePoint-ShotOrigins[1]).GetSafeNormal(),Time,1);
            C.TickOutgoing(Time);
            if(Interrupted<0. && C.CityDualHandInterruptCues.Contains(0))
                Interrupted=Time;
        }
        TickDense(RedMark);
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST astralLong gold=%.6f deadline=%.6f interrupted=%.6f red=%.6f"),
            GoldBeat,Deadline,Interrupted,RedMark);
        return bTimeline && bLeftFired && bRightFired && !bSawBall && Interrupted>=GoldBeat && Interrupted<=Deadline &&
            C.Attacks==2 && C.PlayerHP==C.CityPlayerHP && C.BreachVolleys.IsEmpty() && C.EmpoweredGuardCues.IsEmpty();
    };
    Check(CheckLongAstralCharge(),TEXT("transfer.astralLongRange.twoPhysicalHandsPreventTransferAndIndependentProjectile"));

    const auto CountClearViews=[&](bool bRoof)
    {
        int32 Count=0;
        for(double SideFactor : {-.40,0.,.40})
        for(double AlongFace : {.30,.50,.72})
        {
            const FVector Local(C.Room->HalfSizeCm.X*(bRoof?AlongFace:1.),C.Room->HalfSizeCm.Y*SideFactor,
                C.Room->HeightCm*(bRoof?1.:AlongFace));
            const FVector Normal=bRoof?FVector::UpVector:FVector::ForwardVector;
            const FVector From=C.RoomFrame.TransformPosition(Local-Normal*45.);
            const FVector To=C.RoomFrame.TransformPosition(Local+Normal*45.);
            int32 VisibleSide=INDEX_NONE;
            FVector VisibleContact;
            if(Query(*C.Room,From,To,C.BallRadiusCm,INDEX_NONE) &&
                !C.Room->TraceVisibleRoom(From,To,VisibleSide,VisibleContact)) ++Count;
        }
        return Count;
    };
    enum class EFlightLane { Solid, PreviouslyOpened };
    const auto WallFlight=[&](const TCHAR* Name,int32 Face,double TickSeconds,bool bKeepPriorOpening,
        EFlightLane Lane=EFlightLane::Solid,bool bHeavy=false)
    {
        C.ResetProjectiles();
        C.ResetCityEffects();
        C.ClearBreachVolleys();
        if(!bKeepPriorOpening)
        {
            C.Notes.Reset();
            C.ResetBreach();
            C.Room->ShardDurability=1;
            C.Room->ShardsPerBlock=1;
            C.Room->ResetWalls();
        }
        C.ResetCityPose();
        C.BreachCoreCue=INDEX_NONE;
        C.ChargeCore->SetVisibility(false);
        C.PlayerHP=C.CityPlayerHP;
        C.Blocks=C.Misses=0;
        C.bGuard=C.bGuardConsumed=false;
        C.GuardOn=-100.;

        const auto TickAt=[&](double Time){C.Playhead=C.FrameSongTime=Time; TickFixtureVolleys();};
        const FVector Crossing=Face==5?C.RoomFrame.TransformPosition(FVector(53.,-31.,0.)):
            C.Room->GetWallImpact(Face,.21f,Face==4 && bKeepPriorOpening?-.43f:.43f);
        auto& Volley=C.BreachVolleys.AddDefaulted_GetRef();
        Volley.Cue=C.Notes.Add({Beat,false,INDEX_NONE,0.f,0.f,FName(Name)});
        if(bHeavy) C.EmpoweredGuardCues.Add(Volley.Cue);
        Volley.Target=C.BreachBodyAnchor();
        Volley.Origin=Volley.Previous=Crossing+(Crossing-Volley.Target).GetSafeNormal()*95.;
        Volley.Arrival=Beat;
        Volley.Fire=Volley.LastSweep=Beat-FVector::Dist(Volley.Origin,Volley.Target)/500.;
        const FVector Origin=Volley.Origin;
        const FVector RouteEnd=Volley.Target;
        const double Fire=Volley.Fire;
        const float Radius=C.BreachBallRadius(Volley);
        if(bHeavy && !FMath::IsNearlyEqual(double(Radius),1.65*C.BallRadiusCm,.001))return false;
        if(Lane==EFlightLane::PreviouslyOpened && !OpenLane(*C.Room,Origin,RouteEnd,Radius)) return false;
        int32 InitialBlockedFace=INDEX_NONE;
        FVector InitialContact;
        float ImpactFraction=1.f;
        const bool bInitiallyBlocked=C.Room->SweepStructure(Origin,RouteEnd,Radius,InitialBlockedFace,InitialContact,ImpactFraction);
        if(Lane==EFlightLane::Solid ? !bInitiallyBlocked || InitialBlockedFace!=Face : bInitiallyBlocked) return false;
        const int32 ShardsBefore=C.Room->GetStruckShardCount();
        const double CrossingTime=Fire+FVector::Dist(Origin,Crossing)/500.;
        const double Sample=CrossingTime+.07;
        const FVector Expected=FMath::Lerp(Origin,RouteEnd,(Sample-Fire)/(Beat-Fire));
        TickAt(FMath::Min(Fire-.03,C.ReactionPreviewStart(C.GuardPerfectCueTime(Beat))));
        TickAt(Fire-.03);
        const bool bNotLaunched=C.BreachVolleys.Num()==1 && !C.BreachVolleys[0].bLaunched;
        TickAt(Fire);
        const auto* Ball=C.BreachVolleys.Num()==1?C.BreachVolleys[0].Ball.Get():nullptr;
        const auto* Hull=bHeavy && Ball?C.BreachVolleys[0].ChargeBand.Get():Ball;
        const bool bLaunched=Ball && Hull && C.BreachVolleys[0].bLaunched && FMath::IsNearlyEqual(Hull->GetComponentScale().X,Radius/50.,.001);
        const double ImpactTime=FMath::Lerp(Fire,Beat,double(ImpactFraction));
        const FVector ImpactCenter=FMath::Lerp(Origin,RouteEnd,double(ImpactFraction));
        const double BeforeImpact=ImpactTime-.004;
        const double LastSafeSample=bInitiallyBlocked?BeforeImpact:Sample;
        for(double Time=Fire+TickSeconds;Time<LastSafeSample;Time+=TickSeconds)TickAt(Time);
        if(bInitiallyBlocked)TickAt(BeforeImpact);
        const bool bNoEarlyStop=C.BreachVolleys.Num()==1 && C.BreachVolleys[0].Ball.IsValid() && !C.BreachVolleys[0].bStopped;
        if(bInitiallyBlocked)
            for(double Time=BeforeImpact+TickSeconds;Time<Sample;Time+=TickSeconds)TickAt(Time);
        TickAt(Sample);

        const bool bInFlight=C.BreachVolleys.Num()==1 && C.BreachVolleys[0].Ball.IsValid() &&
            !C.BreachVolleys[0].bStopped && FMath::IsNearlyEqual(C.BreachVolleys[0].LastSweep,Sample) &&
            C.BreachVolleys[0].Ball->GetComponentLocation().Equals(Expected,.01);
        int32 VisibleFace=INDEX_NONE;
        FVector VisibleHit;
        const bool bClearView=!C.Room->TraceVisibleRoom(Origin,Expected,VisibleFace,VisibleHit);
        const int32 Broken=C.Room->GetStruckShardCount()-ShardsBefore;
        const bool bConsumed=C.BreachVolleys.Num()==1 && C.BreachVolleys[0].bStopped && !C.BreachVolleys[0].Ball.IsValid() &&
            !C.BreachVolleys[0].ChargeBand.IsValid() &&
            C.BreachVolleys[0].Previous.Equals(ImpactCenter,.05) && FMath::IsNearlyEqual(C.BreachVolleys[0].LastSweep,ImpactTime,.00010);

        const int32 FrontViews=CountClearViews(false);
        const int32 RoofViews=CountClearViews(true);
        const bool bExpectedView=bKeepPriorOpening?FrontViews==9 && RoofViews==9 && C.Room->GetOpenFraction(0)>=.25f &&
            C.Room->GetOpenFraction(4)>=.15f:FrontViews<9 && RoofViews<9;
        const bool bProtected=C.Room->GetProtectedOpenCount()==0;

        TickAt(Beat-.001);
        const bool bNoEarlyDamage=C.PlayerHP==C.CityPlayerHP;
        TickAt(Beat);
        const bool bRoundTimed=bNotLaunched && bLaunched && bExpectedView && bProtected && bNoEarlyStop && bNoEarlyDamage && C.BreachVolleys.IsEmpty();
        if(!bRoundTimed) return false;
        if(!bInitiallyBlocked)
            return bInFlight && bClearView && C.Misses==1 && C.PlayerHP==C.CityPlayerHP-(bHeavy?2:1);
        const bool bUnbreakable=Face==2 || Face==5;
        const bool bExpectedFracture=bUnbreakable?Broken==0 && !bClearView && VisibleFace==Face:
            Broken>0 && Broken<=12;
        return bConsumed && !bInFlight && bExpectedFracture && C.Misses==0 && C.PlayerHP==C.CityPlayerHP;
    };

    const auto CheckMidPreviewOpening=[&]()
    {
        C.ResetProjectiles();
        C.Notes.Reset();
        C.ResetBreach();
        C.Room->ShardDurability=1;
        C.Room->ShardsPerBlock=1;
        C.Room->ResetWalls();
        C.PlayerHP=C.GetPlayerMaxHP();
        const int32 InitialHP=C.PlayerHP;
        C.Blocks=C.Misses=C.Score=0;
        C.bGuard=C.bGuardConsumed=false;
        C.GuardOn=-100.;
        const FVector TargetPoint=C.BreachBodyAnchor();
        const FVector Wall=C.Room->GetWallImpact(0,.21f,.43f);
        const FVector Start=Wall+(Wall-TargetPoint).GetSafeNormal()*95.;
        const double TravelSeconds=FVector::Dist(Start,TargetPoint)/500.;
        int32 Face=INDEX_NONE;
        FVector Contact;
        float Fraction=0.f;
        if(!C.Room->SweepStructure(Start,TargetPoint,C.BallRadiusCm,Face,Contact,Fraction) || Face!=0)return false;
        const FVector WallStop=FMath::Lerp(Start,TargetPoint,double(Fraction));
        constexpr double BreakerArrival=3.40, CoveredArrival=4., ClearArrival=6.20;
        for(const double Arrival : {BreakerArrival,CoveredArrival,ClearArrival})
        {
            const int32 Cue=C.Notes.Add({Arrival,false,INDEX_NONE,0.f,0.f,
                FName(*FString::Printf(TEXT("QA_WallDuringPreview_%d"),C.Notes.Num()))});
            auto& Volley=C.BreachVolleys.AddDefaulted_GetRef();
            Volley.Cue=Cue;
            Volley.Arrival=Arrival;
            Volley.Warning=C.ReactionPreviewStart(C.GuardPerfectCueTime(Arrival));
            Volley.Origin=Volley.Previous=Start;
            Volley.Target=TargetPoint;
            Volley.Fire=Volley.LastSweep=Arrival-TravelSeconds;
        }
        const double CoveredPreview=C.ReactionPreviewStart(C.GuardPerfectCueTime(CoveredArrival));
        const double BreakTime=BreakerArrival-(1.-Fraction)*TravelSeconds;
        const double CoveredStop=CoveredArrival-(1.-Fraction)*TravelSeconds;
        const double ClearPreview=C.ReactionPreviewStart(C.GuardPerfectCueTime(ClearArrival));
        int32 BrokenByFirst=0;
        double FirstBlue=-1.;
        bool bFractured=false,bClearedDuringPreview=false,bStoppedAtOldWall=false,bCoveredPrompt=false,bTookEarlyHit=false;
        constexpr double Frame=1./60.;
        for(int32 I=0;I<=374;++I)
        {
            const double Time=I*Frame;
            TickDense(Time);
            const auto Find=[&](int32 Cue){return C.BreachVolleys.FindByPredicate([&](const auto& V){return V.Cue==Cue;});};
            const auto* Breaker=Find(0);
            const auto* Covered=Find(1);
            const auto* Clear=Find(2);
            if(Breaker && Breaker->bStopped && !bFractured)
            {
                BrokenByFirst=C.Room->GetStruckShardCount();
                bFractured=BrokenByFirst>0 && FMath::IsNearlyEqual(Breaker->LastSweep,BreakTime,.0002);
                bClearedDuringPreview=bFractured && Time>CoveredPreview && Time<CoveredStop &&
                    Query(*C.Room,Start,TargetPoint,C.BallRadiusCm,INDEX_NONE);
            }
            if(Covered && Covered->BreachDefensePreview>=0.)bCoveredPrompt=true;
            if(Covered && Covered->bStopped && !bStoppedAtOldWall)
                bStoppedAtOldWall=!Covered->Ball.IsValid() && Covered->Previous.Equals(WallStop,.05) &&
                    FMath::IsNearlyEqual(Covered->LastSweep,CoveredStop,.0002);
            if(Clear && Clear->BreachDefensePreview>=0. && FirstBlue<0.)FirstBlue=Time;
            if(Time<ClearArrival && (C.PlayerHP!=InitialHP || C.Misses!=0 || C.BreachFlashCue!=INDEX_NONE))bTookEarlyHit=true;
        }
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST coverTiming firstWall=%.6f secondPreview=%.6f secondStop=%.6f thirdFirstBlue=%.6f thirdTarget=%.6f pieces=%d"),
            BreakTime,CoveredPreview,CoveredStop,FirstBlue,C.GuardPerfectCueTime(ClearArrival),C.Room->GetStruckShardCount());
        return bClearedDuringPreview && bStoppedAtOldWall && !bCoveredPrompt && !bTookEarlyHit &&
            C.Room->GetStruckShardCount()==BrokenByFirst && FirstBlue>=ClearPreview && FirstBlue<ClearPreview+Frame+.000001 &&
            C.BreachFlashCue==2 && C.PlayerHP==InitialHP-1 && C.Misses==1 && C.Blocks==0 && C.Score==0 && C.BreachVolleys.IsEmpty();
    };
    Check(CheckMidPreviewOpening(),TEXT("reaction.routeLockedAtPreview.anotherProjectileOpensOnlyTheNextThreat"));

    const auto LateFirstGuardFrame=[&](double FirstFrame)
    {
        constexpr double Arrival=4.;
        C.Notes.Reset();
        C.ResetBreach();
        C.ResetCityPose();
        C.PlayerHP=C.GetPlayerMaxHP();
        const int32 InitialHP=C.PlayerHP;
        C.Blocks=C.Misses=C.Score=0;
        C.bGuard=C.bGuardConsumed=false;
        auto& Volley=C.BreachVolleys.AddDefaulted_GetRef();
        Volley.Cue=C.Notes.Add({Arrival,false,INDEX_NONE,0.f,0.f,TEXT("QA_MissedGuardWarning")});
        Volley.Warning=C.ReactionPreviewStart(C.GuardPerfectCueTime(Arrival));
        Volley.Arrival=Arrival;
        Volley.Fire=Volley.LastSweep=Arrival-.25;
        Volley.Target=C.BreachBodyAnchor();
        Volley.Origin=Volley.Previous=Volley.Target+C.RoomFrame.GetUnitAxis(EAxis::X)*125.;
        TickDense(FirstFrame);
        const bool bNoSuddenRing=!C.bBreachTargetVisible &&
            (C.BreachVolleys.IsEmpty() || C.BreachVolleys[0].BreachDefensePreview<0.);
        TickDense(FMath::Max(FirstFrame,Arrival)+.001);
        return bNoSuddenRing && C.BreachVolleys.IsEmpty() && C.BreachFlashCue==INDEX_NONE &&
            C.PlayerHP==InitialHP && C.Misses==0 && C.Blocks==0 && C.Score==0;
    };
    Check(LateFirstGuardFrame(3.75) && LateFirstGuardFrame(4.05),TEXT("reaction.delayedFirstFrameCannotCreateUnannouncedDamage"));

    const auto OpeningFromChart=[&](bool bEarlierHeavy,bool bHeavyFallback,bool bWallAlreadyOpen)
    {
        C.ResetProjectiles();
        C.ResetCityEffects();
        C.ResetCityPose();
        C.Notes.Reset();
        if(bEarlierHeavy)
        {
            auto& Earlier=C.Notes.Add_GetRef({1.05,false,INDEX_NONE,0.f,0.f,TEXT("QA_Opening_EarlierHeavy")});
            Earlier.bHeavyOnly=true;
        }
        auto& Opening=C.Notes.Add_GetRef({Beat,false,INDEX_NONE,0.f,0.f,TEXT("QA_Opening_AuthoredGuard")});
        Opening.bHeavyOnly=bHeavyFallback;
        C.SpaceBreachChart(C.Notes);
        C.ResetBreach();
        C.Room->ShardDurability=1;
        C.Room->ShardsPerBlock=1;
        C.Room->ResetWalls();
        C.PlayerHP=C.CityPlayerHP;
        C.Blocks=C.Misses=0;
        C.bGuard=C.bGuardConsumed=false;
        C.GuardOn=-100.;
        const double Mark=C.GuardPerfectCueTime(Beat);
        if(!C.Notes.IsValidIndex(C.BreachOpeningCue) || C.Notes[C.BreachOpeningCue].Id!=FName(TEXT("QA_Opening_AuthoredGuard")) ||
            C.Notes[C.BreachOpeningCue].bHeavyOnly!=bHeavyFallback || !FMath::IsNearlyEqual(C.BreachOpeningBeat,Mark,.000001) ||
            C.bOpeningBreachShotScheduled) return false;
        const auto TickAt=[&](double Time){C.Playhead=C.FrameSongTime=Time; TickFixtureVolleys();};
        if(bEarlierHeavy)
        {
            // A red with no authored window for a two-hand interrupt remains a safe visible mark.
            C.BreachPlanOrder.Remove(0);
            C.PlanBreachVolley(0,.1);
            if(C.BreachVolleys.Num()!=1 || !C.BreachVolleys[0].bStopped || C.BreachVolleys[0].Ball.IsValid())return false;
            TickAt(C.BreachVolleys[0].Arrival);
            if(!C.BreachVolleys.IsEmpty() || CountClearViews(false)!=0 || CountClearViews(true)!=0 || C.bOpeningBreachShotScheduled ||
                C.Room->GetStruckShardCount()!=0 || C.Misses!=0 || C.PlayerHP!=C.CityPlayerHP) return false;
        }
        if(bWallAlreadyOpen)
        {
            const FVector Front=C.Room->GetWallImpact(0,0.f,C.DesktopEyeHeight/C.Room->HeightCm);
            const FVector Across=C.RoomFrame.GetUnitAxis(EAxis::X)*80.;
            if(!OpenLane(*C.Room,Front+Across,Front-Across,C.BallRadiusCm))return false;
        }
        // Let the real planner create the opening volley before the synthetic release.
        if (C.IsAstralBossStage()) TickAt(0.);
        TickAt(Mark-.004);
        const auto* Due=C.BreachVolleys.FindByPredicate([](const auto& Candidate){return Candidate.bOpeningShot;});
        const bool bBefore=C.bOpeningBreachShotScheduled && Due && Due->bLaunched && Due->Ball.IsValid() &&
            !Due->bStopped && FMath::IsNearlyEqual(Due->Arrival,Mark,.000001) &&
            CountClearViews(false)<9 && CountClearViews(true)<9 && C.PlayerHP==C.CityPlayerHP && C.Misses==0;
        TickAt(Mark);
        const int32 StruckAtBeat=C.Room->GetStruckShardCount();
        const bool bAt=CountClearViews(false)==9 && CountClearViews(true)==9 && C.Room->GetOpenFraction(0)>=.25f &&
            C.Room->GetOpenFraction(4)>=.15f && StruckAtBeat>0 && C.BreachVolleys.IsEmpty();
        TickAt(Beat+.10);
        return bBefore && bAt && C.PlayerHP==C.CityPlayerHP && C.Misses==0 && C.Blocks==0 &&
            C.Room->GetProtectedOpenCount()==0 && C.Room->GetStruckShardCount()==StruckAtBeat;
    };

    C.Song=0;
    Check(WallFlight(TEXT("QA_FixedCombat_Front120"),0,1./120.,false),TEXT("flight.ordinaryFront120.absorbsLocally"));
    Check(WallFlight(TEXT("QA_HeavyFront"),0,1./120.,false,EFlightLane::Solid,true),
        TEXT("transfer.empoweredGuardUsesRenderedRadiusAndWallConsumesItsOnlyHit"));
    Check(WallFlight(TEXT("QA_FixedCombat_Front30"),0,1./30.,false),TEXT("flight.ordinaryFront30.absorbsLocally"));
    Check(OpeningFromChart(false,false,false),TEXT("opening.normalGuardOpensFrontAndRoofOnMark"));
    Check(WallFlight(TEXT("QA_FixedCombat_ReusesFront"),0,1./30.,true,EFlightLane::PreviouslyOpened),
        TEXT("flight.laterFrontHole.arrivesOnOriginalTime"));
    Check(OpeningFromChart(true,false,false),TEXT("opening.earlierUnpairedHeavyIsSafeAndNormalMarkOpensWall"));
    Check(WallFlight(TEXT("QA_FixedCombat_AfterSide"),4,.19,true),TEXT("flight.laterRoof.localOnlyAndAbsorbs"));
    C.Song=1;
    Check(OpeningFromChart(false,true,false),TEXT("opening.noNormalUsesHeavyGuardMark"));
    Check(OpeningFromChart(false,false,true),TEXT("opening.partlyOpenWallStillUsesExactGuardMark"));
    Check(WallFlight(TEXT("QA_FixedCombat_Floor"),5,1./30.,false),TEXT("flight.floorRemainsSolidAndStops"));
    Check(WallFlight(TEXT("QA_FixedCombat_Side"),3,1./30.,false),TEXT("flight.ordinarySide.sealedViewAndLocalOnly"));
    Check(WallFlight(TEXT("QA_FixedCombat_Back"),2,1./30.,false),TEXT("flight.backRemainsSolidAndStops"));

    const auto SpacingCheck=[&](bool bPassed,const TCHAR* Case)
    {
        Check(bPassed,*FString::Printf(TEXT("%s.actionTiming.%s"),C.Song==0?TEXT("city"):TEXT("astral"),Case));
    };
    for(int32 SongIndex=0;SongIndex<2;++SongIndex)
    {
        C.Song=SongIndex;
        C.ClearBreachVolleys();
        C.Notes={
            {3.70,false,INDEX_NONE,0.f,0.f,TEXT("QA_GuardBeforeSafe")},
            {4.10,false,INDEX_NONE,0.f,0.f,TEXT("QA_GuardBeforeCrowded")},
            {6.00,true,INDEX_NONE,0.f,0.f,TEXT("QA_Single")},
            {6.95,false,INDEX_NONE,0.f,0.f,TEXT("QA_GuardAfterCrowded")},
            {7.70,false,INDEX_NONE,0.f,0.f,TEXT("QA_GuardAfterSafe")}
        };
        C.SpaceBreachChart(C.Notes);
        const bool bPreserved=C.Notes.Num()==3 && C.Notes[0].Id==FName(TEXT("QA_GuardBeforeSafe")) &&
            C.Notes[1].Id==FName(TEXT("QA_Single")) && C.Notes[2].Id==FName(TEXT("QA_GuardAfterSafe")) &&
            FMath::IsNearlyEqual(C.Notes[0].Time,3.70) && FMath::IsNearlyEqual(C.Notes[1].Time,6.) &&
            FMath::IsNearlyEqual(C.Notes[2].Time,7.70);
        SpacingCheck(bPreserved,TEXT("removesOnlyCrowdedGuardsWithoutRetiming"));
        if(bPreserved)
        {
            const auto& Single=C.Notes[1];
            const double BeforeArrival=C.Notes[0].Time;
            const double AfterArrival=C.Notes[2].Time;
            const double AfterBlue=C.GuardPerfectCueTime(AfterArrival);
            const double AfterPreview=C.GuardPreviewAfterActions(AfterArrival,5.);
            const double AttackStart=C.BreachAttackPreview(Single);
            const double AttackEnd=C.BreachAttackDeadline(Single);
            SpacingCheck(FMath::IsNearlyEqual(6.-AttackStart,SinglePunchPreview,.00001) &&
                FMath::IsNearlyEqual(AttackEnd,6.4,.00001) && AttackStart-BeforeArrival>=ActionSwitchGap-.00001 &&
                AfterPreview-AttackEnd>=ActionSwitchGap-.00001 && AfterBlue-AfterPreview>=MinimumBluePreview-.00001,
                TEXT("singleBothSwitchesAndFullGuardWarning"));
        }
        else SpacingCheck(false,TEXT("singleBothSwitchesAndFullGuardWarning"));

        C.Notes={{3.7,false,INDEX_NONE,0.f,0.f,TEXT("QA_PreviousNormalOpening")},
            {10.,true,INDEX_NONE,0.f,0.f,TEXT("QA_Heavy")},
            {14.,true,INDEX_NONE,0.f,0.f,TEXT("QA_HeavyTooClose")}};
        C.Notes[1].Response=11.5;
        C.Notes[2].Response=14.95;
        C.SpaceBreachChart(C.Notes);
        const bool bBothAttacks=C.Notes.Num()==3 && FMath::IsNearlyEqual(C.Notes[1].Time,10.) && FMath::IsNearlyEqual(C.Notes[2].Time,14.);
        const double HeavyEnd=bBothAttacks?C.BreachAttackDeadline(C.Notes[1]):-100.;
        const double HeavyBlue=C.GuardPerfectCueTime(11.5);
        const double HeavyGuardStart=C.GuardPreviewAfterActions(11.5,10.1);
        SpacingCheck(bBothAttacks && FMath::IsNearlyEqual(C.Notes[1].Response,11.5) &&
            FMath::IsNearlyEqual(HeavyEnd,10.5,.00001) && HeavyGuardStart-HeavyEnd>=ActionSwitchGap-.00001 &&
            HeavyBlue-HeavyGuardStart>=MinimumBluePreview-.00001 && C.Notes[2].Response==0.,
            TEXT("heavyResponseGapOrRetainedSingle"));

        C.Notes={
            {4.10,false,INDEX_NONE,0.f,0.f,TEXT("QA_CrowdedOpeningGuard")},
            {6.00,true,INDEX_NONE,0.f,0.f,TEXT("QA_SingleAfterOpening")},
            {6.95,false,INDEX_NONE,0.f,0.f,TEXT("QA_CrowdedOrdinaryGuard")}
        };
        C.SpaceBreachChart(C.Notes);
        C.ResetBreach();
        SpacingCheck(C.Notes.Num()==2 && C.Notes.IsValidIndex(C.BreachOpeningCue) &&
            C.Notes[C.BreachOpeningCue].Id==FName(TEXT("QA_CrowdedOpeningGuard")) &&
            FMath::IsNearlyEqual(C.BreachOpeningBeat,C.GuardPerfectCueTime(4.10),.000001),
            TEXT("preservesCrowdedOpeningMarkWithoutRetiming"));

        C.Notes={{8.,true,INDEX_NONE,0.f,0.f,TEXT("QA_PairedOnly")}};
        C.Notes[0].Response=9.5;
        C.Notes[0].ResponseReferenceId=TEXT("QA_PairedHeavyGuard");
        C.SpaceBreachChart(C.Notes);
        C.ResetBreach();
        SpacingCheck(C.Notes.Num()==2 && C.Notes.IsValidIndex(C.BreachOpeningCue) && C.Notes[C.BreachOpeningCue].bHeavyOnly &&
            C.Notes[C.BreachOpeningCue].ReferenceId==TEXT("QA_PairedHeavyGuard") && C.Notes[0].Response==0. &&
            FMath::IsNearlyEqual(C.BreachOpeningBeat,C.GuardPerfectCueTime(9.5),.000001),
            TEXT("pairedOnlyUsesOriginalHeavyDefenseMark"));

        C.Notes={
            {1.,false,INDEX_NONE,0.f,0.f,TEXT("QA_ManualOpening")},
            {6.,true,INDEX_NONE,0.f,0.f,TEXT("QA_ManualLinkedGold")},
            {7.40,true,INDEX_NONE,0.f,0.f,TEXT("QA_CloseGoldAfterLinked")},
            {8.90,true,INDEX_NONE,0.f,0.f,TEXT("QA_ManualSyntheticGold")},
            {10.20,true,INDEX_NONE,0.f,0.f,TEXT("QA_CloseGoldAfterSynthetic")}
        };
        C.Notes[1].bManualHeavy=C.Notes[3].bManualHeavy=true;
        C.Notes[1].Response=7.57;
        C.Notes[1].ResponseBeat=7.50;
        C.Notes[1].ResponseReferenceId=TEXT("QA_AuthoredRedLinked");
        C.Notes[3].Response=10.47;
        C.Notes[3].ResponseBeat=10.40;
        C.Notes[3].ResponseReferenceId=TEXT("QA_AuthoredRedSynthetic");
        C.SpaceBreachChart(C.Notes);
        C.ResetBreach();
        const bool bKeepsReds=C.Notes.Num()==5 && C.Notes[1].bManualHeavy && C.Notes[3].bManualHeavy &&
            C.Notes[1].ResponseReferenceId==TEXT("QA_AuthoredRedLinked") && C.Notes[3].ResponseReferenceId==TEXT("QA_AuthoredRedSynthetic") &&
            FMath::IsNearlyEqual(C.Notes[1].Response,7.57,.000001) && FMath::IsNearlyEqual(C.Notes[3].Response,10.47,.000001) &&
            FMath::IsNearlyEqual(C.Notes[1].ResponseBeat,7.50,.000001) && FMath::IsNearlyEqual(C.Notes[3].ResponseBeat,10.40,.000001);
        if(bKeepsReds)
        {
            C.PlanBreachVolley(1,C.BreachAttackPreview(C.Notes[1]));
            C.PlanBreachVolley(3,C.BreachAttackPreview(C.Notes[3]));
        }
        SpacingCheck(bKeepsReds && C.BreachVolleys.Num()==2 && C.IsHeavyCoreCharge(C.BreachVolleys[0]) &&
            C.IsHeavyCoreCharge(C.BreachVolleys[1]),TEXT("manualRedLinkedAndSyntheticSurviveAsDualCharges"));
        if(bKeepsReds)
        {
            C.PlanBreachVolley(2,C.BreachWarningStart(C.Notes[2]));
            C.PlanBreachVolley(4,C.BreachWarningStart(C.Notes[4]));
        }
        SpacingCheck(bKeepsReds && C.BreachVolleys.Num()==4 && !C.CanPreviewPunch(C.BreachVolleys[2]) &&
            !C.CanPreviewPunch(C.BreachVolleys[3]),TEXT("irreconcilableSingleCannotShowActionPrompt"));
    }

    const FVector LocalOrigin(0.,0.,9.);
    AJXWallPawn* Walker=World->SpawnActor<AJXWallPawn>(C.RoomFrame.TransformPosition(LocalOrigin),Yaw,Params);
    ON_SCOPE_EXIT { if(Walker) Walker->Destroy(); };
    FVector FrontFeet=FVector::ZeroVector, BackFeet=FVector::ZeroVector;
    FVector RightFeet=FVector::ZeroVector, LeftFeet=FVector::ZeroVector;
    bool bPausedFeet=false;
    if(Walker)
    {
        const auto WalkToEdge=[&](EAxis::Type Axis,double Direction)
        {
            const FVector Step=C.RoomFrame.GetUnitAxis(Axis)*Direction;
            for(int32 Tick=0;Tick<240;++Tick) C.StepPlayer(*Walker,Step,.08f);
            return C.RoomFrame.InverseTransformPosition(Walker->GetActorLocation());
        };
        FrontFeet=WalkToEdge(EAxis::X,1.);
        BackFeet=WalkToEdge(EAxis::X,-1.);
        RightFeet=WalkToEdge(EAxis::Y,1.);
        LeftFeet=WalkToEdge(EAxis::Y,-1.);
        const FVector PausedAt=Walker->GetActorLocation();
        C.State=AJXWallConcert::EState::Paused;
        C.StepPlayer(*Walker,C.RoomFrame.GetUnitAxis(EAxis::X),.08f);
        bPausedFeet=PausedAt.Equals(Walker->GetActorLocation(),.001);
        C.State=AJXWallConcert::EState::Playing;
    }
    const double FootprintRadius=18.;
    const double FrontLimit=C.Room->HalfSizeCm.X-FootprintRadius;
    const double SideLimit=C.Room->HalfSizeCm.Y-FootprintRadius;
    Check(Walker && FMath::IsNearlyEqual(FrontFeet.X,FrontLimit,.01) && FMath::IsNearlyEqual(BackFeet.X,-FrontLimit,.01),
        TEXT("walk.fullForwardAndBackwardRoomRange"));
    Check(Walker && FMath::IsNearlyEqual(RightFeet.Y,SideLimit,.01) && FMath::IsNearlyEqual(LeftFeet.Y,-SideLimit,.01) &&
        FMath::IsNearlyEqual(LeftFeet.Z,LocalOrigin.Z,.01) && C.Room->GetProtectedOpenCount()==0,
        TEXT("walk.fullSideRangeKeepsFloorAndSafetyBoundary"));
    Check(bPausedFeet,TEXT("walk.pausedRoundStaysStill"));
    C.Song=2;
    Check(!C.IsCityPrototype(),TEXT("grove.fixedRulesNotEnabled"));

    SetupAttack(TEXT("QA_GroveCombat_Rapid"),OpenThrough);
    // A real Grove round opens the wall and seats the boss on its route
    // before the first scoreable single. Keep this fixture out of intro mode.
    C.PulseChairs=MakeShared<FJXPulseChairs>();
    C.PulseChairs->bOnRoute=true;
    C.bPulsePlayerOpened=true;
    C.BreachVolleys[0].bStopped=true;
    C.Playhead=Beat;
    // Aim at the body so this base-score assertion excludes the core bonus.
    const FVector CustomAim=(Target+Side*48.-ShotOrigins[1]).GetSafeNormal();
    const bool bGroveMiss=C.FireShotAt(Beat,FVector::UpVector,Beat,1);
    C.Playhead=Beat+.006;
    const bool bGroveHit=C.FireShotAt(C.Playhead,CustomAim,C.Playhead,1);
    C.Playhead=Beat+.012;
    const bool bGroveRepeat=C.FireShotAt(C.Playhead,CustomAim,C.Playhead,1);
    Check(bGroveMiss && bGroveHit && bGroveRepeat && ActiveShots()==3 && C.Score==0,
        TEXT("grove.threeRapidRightPunchesStayInFlightWithoutScoringAtSpawn"));
    C.TickOutgoing(Beat+.10);
    Check(C.Attacks==1 && C.Score==C.PerfectBossScore && C.BreachCoreCue==INDEX_NONE,
        TEXT("grove.missedPunchCannotConsumeFollowingPhysicalScoreOrDuplicateCue"));
    C.ResetProjectiles();
    Check(!C.bShotActive && ActiveShots()==0,TEXT("grove.resetClearsOverlappingFlights"));
    C.PulseChairs.Reset();
    C.bPulsePlayerOpened=false;

    // The ranged combat fixture above deliberately uses a stationary unmeshed target.
    // Exercise the actual fixed-song patrol here with a tall mesh and its concert-owned accessories.
    C.Song=0;
    auto* TestBody=NewObject<UStaticMeshComponent>(VisibleBoss);
    TestBody->SetStaticMesh(C.BreachShield->GetStaticMesh());
    TestBody->SetMobility(EComponentMobility::Movable);
    TestBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    VisibleBoss->SetRootComponent(TestBody);
    VisibleBoss->AddInstanceComponent(TestBody);
    TestBody->RegisterComponent();
    TestBody->SetWorldScale3D(FVector(.72,.85,2.16));
    C.Muzzle=NewObject<USceneComponent>(VisibleBoss);
    C.Muzzle->SetupAttachment(TestBody);
    VisibleBoss->AddInstanceComponent(C.Muzzle);
    C.Muzzle->RegisterComponent();
    C.BuildPatrol();
    C.BreachOpeningBeat=4.;
    double MinShellGap=TNumericLimits<double>::Max();
    for(uint32 Seed=0;Seed<64;++Seed)
    {
        C.BreachPatrolSeed=Seed;
        for(int32 Frame=0;Frame<=1800;++Frame)
        {
            const FVector P=C.RoomFrame.InverseTransformPosition(C.BreachPatrolPosition(Frame/24.)) * C.RoomFrame.GetScale3D().GetAbs();
            MinShellGap=FMath::Min(MinShellGap,FVector::Dist(P,C.BreachRoomBounds.GetClosestPointTo(P))-C.BreachVisualRadius);
        }
    }
    Check(C.BreachRoomBounds.IsValid && MinShellGap>=11.99,TEXT("patrol.allVisiblePartsOutsideAcross64OpeningSideAndRoofRoutes"));
    C.Notes={{0.,true,0,0.f,.5f,TEXT("QA_ShieldClearance")}};
    C.ClearBreachVolleys();
    auto& TestVolley=C.BreachVolleys.AddDefaulted_GetRef();
    TestVolley.Cue=C.BreachCoreCue=0;
    double MinMeshGap=TNumericLimits<double>::Max();
    bool bWings=false;
    for(double Time : {0.,2.,4.,7.,18.,36.,55.,72.})
    {
        C.Playhead=Time;
        TestVolley.Warning=Time-1.65;
        TestVolley.Fire=Time+2.;
        C.Notes[0].Time=Time;
        C.MoveBreachBoss();
        MinMeshGap=FMath::Min(MinMeshGap,C.BreachRenderedClearance());
        bWings|=C.FixedBossShieldWings[0].IsValid() && C.FixedBossShieldWings[0]->IsVisible() &&
            C.FixedBossShieldWings[1].IsValid() && C.FixedBossShieldWings[1]->IsVisible() && C.ChargeCore->IsVisible();
    }
    UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST patrolGeometry routes=64 samples=115264 shellGapCm=%.3f raisedWingAndBodyGapCm=%.3f"),
        MinShellGap,MinMeshGap);
    Check(bWings && MinMeshGap>=11.99,TEXT("patrol.raisedWingsOpenCoreAndBodyMeshCornersOutside"));

    // Start from integer recorder rows, including collisions between rows that shared a runtime
    // cue in the old compiler. No player recording or WAV on disk is used by this fixture.
    C.Track=MakeShared<FJXWallTrack,ESPMode::ThreadSafe>();
    C.Track->Rate=48000;
    C.Track->Channels=1;
    constexpr int32 Frames=18*48000;
    constexpr int64 SelectedSample=760778;
    C.Track->PCM.SetNumZeroed(Frames);
    using FMark=AJXWallConcert::FCityRecordedMark;
    const TArray<FMark> Marks={
        {0,true,false}, {254519,false,false}, {628173,false,false},
        {SelectedSample,false,false}, {SelectedSample,true,false}, {SelectedSample,false,true},
        {SelectedSample,false,false}, {SelectedSample+1,false,false}, {822814,true,false},
        {Frames-1,true,false}
    };
    for(int32 SongIndex:{0,1})
    {
        C.Song=SongIndex;
        C.CompileManualChart(Marks,2,C.Notes);
        C.SpaceBreachChart(C.Notes);
        C.ResetBreach();
        TSet<FName> Ids;
        TArray<FMark> Missing=Marks;
        bool bPreserved=C.ManualBeats.Num()==Marks.Num();
        int32 SameSampleGuards=0,SameSamplePunches=0,SameSampleHeavyIncoming=0;
        for(int32 I=0;I<C.ManualBeats.Num();++I)
        {
            const auto& Authored=C.ManualBeats[I];
            const int32 Match=Missing.IndexOfByPredicate([&](const FMark& Expected)
                {return Expected.Sample==Authored.Sample && Expected.Lane()==Authored.Lane;});
            bPreserved&=Match!=INDEX_NONE && FMath::IsNearlyEqual(Authored.Time,double(Authored.Sample)/48000.,1.e-10) &&
                !Authored.Id.IsNone() && !Ids.Contains(Authored.Id) && C.Notes.IsValidIndex(Authored.Cue);
            if(!bPreserved) break;
            Ids.Add(Authored.Id);
            Missing.RemoveAtSwap(Match);
            const auto& Runtime=C.Notes[Authored.Cue];
            if(Runtime.ManualBeat!=I && Runtime.ManualResponseBeat!=I){bPreserved=false;break;}
            if(Authored.Lane==1) bPreserved=Runtime.Attack && Runtime.Time==Authored.Time;
            else if(Runtime.Attack)
                bPreserved=Authored.Lane==2 && Runtime.ResponseBeat==Authored.Time && Runtime.Response==Authored.Time;
            else bPreserved=Runtime.DefenseBeat==Authored.Time && Runtime.bHeavyOnly==(Authored.Lane==2) &&
                (Authored.Lane!=2 || Runtime.Time==Authored.Time);
            if(Authored.Sample==SelectedSample)
            {
                using namespace JXWallCueLayout;
                const EPromptKind Kind=RecordedPromptKind(Authored.Lane);
                const ELane Slot=LaneFor(Kind);
                if(Kind==EPromptKind::Guard && Slot==ELane::Defense)++SameSampleGuards;
                if(Kind==EPromptKind::HeavyIncoming && Slot==ELane::Heavy)++SameSampleHeavyIncoming;
                if(Kind==EPromptKind::Punch && Slot==ELane::Attack)++SameSamplePunches;
            }
        }
        Check(bPreserved && Missing.IsEmpty() && C.ManualBeats.IsValidIndex(1) && C.BreachOpeningCue==C.ManualBeats[1].Cue,
            *FString::Printf(TEXT("manual.song%d.sourceSampleLaneAndCueIncludingCrowdedAndIdenticalRows"),SongIndex));
        Check(bPreserved && SameSampleGuards==2 && SameSampleHeavyIncoming==1 && SameSamplePunches==1,
            *FString::Printf(TEXT("hud.lanes.song%d.overlappingRecordedActionsRetainThreeSlotsAndExactSample"),SongIndex));

        TSet<int32> Previewed,Centered;
        int32 NextCenter=0;
        bool bCompleteFrames=true;
        for(int32 Frame=0;Frame<=18*30;++Frame)
        {
            const double Now=Frame/30.;
            if(Now>15.30 && Now<16.25) continue; // one frame crosses the entire close group
            const auto Range=JXWallCueLayout::ManualFrameRange(C.ManualBeats,Now,SinglePunchPreview,.12,NextCenter);
            for(int32 I=Range.First;I<Range.PreviewEnd;++I)
            {
                Previewed.Add(I);
                if(I<NextCenter || I>=Range.CenterEnd) continue;
                bCompleteFrames&=C.ManualBeats[I].Time<=Now && !Centered.Contains(I);
                Centered.Add(I);
            }
            NextCenter=Range.CenterEnd;
            const auto SameFrame=JXWallCueLayout::ManualFrameRange(C.ManualBeats,Now,SinglePunchPreview,.12,NextCenter);
            bCompleteFrames&=SameFrame.CenterEnd==NextCenter;
        }
        Check(bCompleteFrames && Previewed.Num()==Marks.Num() && Centered.Num()==Marks.Num(),
            *FString::Printf(TEXT("manual.song%d.frameRangeCentersEverySourceOnceIncludingStallAndFinalSample"),SongIndex));
    }
    // Plan the screenshot's blue between the opening and the following punch. Only the flight
    // geometry is supplied. The song compiler, route lock, contact and guard grading are real.
    C.Song=0;
    C.CompileManualChart({{254519,false,false},{SelectedSample,false,false},{822814,true,false}},2,C.Notes);
    C.SpaceBreachChart(C.Notes);
    C.ResetBreach();
    C.BreachPlanOrder.Reset();
    C.bOpeningBreachShotScheduled=true;
    C.Score=C.Blocks=C.Misses=0;
    C.PlayerHP=C.CityPlayerHP;
    C.bGuard=C.bGuardConsumed=false;
    C.GuardOn=C.GuardOff=-100.;
    bool bBlueBlocked=false;
    if(C.ManualBeats.Num()==3 && C.Notes.IsValidIndex(C.ManualBeats[1].Cue))
    {
        const auto& Blue=C.ManualBeats[1];
        C.PlanBreachVolley(Blue.Cue,C.BreachWarningStart(C.Notes[Blue.Cue]));
        if(C.BreachVolleys.Num()==1)
        {
            auto& Flight=C.BreachVolleys[0];
            const double Arrival=Flight.Arrival;
            Flight.Fire=Flight.LastSweep=Arrival-.25;
            Flight.Target=C.BreachBodyAnchor();
            Flight.Origin=Flight.Previous=Flight.Target+C.RoomFrame.GetUnitAxis(EAxis::X)*125.;
            TickDense(Blue.Time-1.6);
            C.GuardAt(true,Blue.Time);
            TickDense(Blue.Time);
            TickDense(Arrival);
            bBlueBlocked=FMath::IsNearlyEqual(C.GuardPerfectCueTime(Arrival),double(SelectedSample)/48000.,1.e-10) &&
                C.Blocks==1 && C.Misses==0 && C.Score==C.PerfectGuardScore && C.PlayerHP==C.CityPlayerHP;
        }
    }
    Check(bBlueBlocked,TEXT("manual.city.selected760778ClearPathPerfectGuardScoresAtAuthoredSample"));

    // A red can use a yellow as the first hand of its optional combo. The same confirmed
    // contact must award only one body's worth of points across both authored identities.
    C.CompileManualChart({{48000,false,false},{288000,true,false},{384000,false,true}},2,C.Notes);
    C.SpaceBreachChart(C.Notes);
    C.ResetBreach();
    C.CityDualHandInterruptCues.Reset();
    C.Score=C.Attacks=0;
    bool bSharedScore=false,bInterruptedAndKept=false;
    if(C.ManualBeats.Num()==3 && C.ManualBeats[1].Cue==C.ManualBeats[2].Cue && C.Notes.IsValidIndex(C.ManualBeats[1].Cue))
    {
        const int32 Cue=C.ManualBeats[1].Cue;
        const auto& Note=C.Notes[Cue];
        C.PlanBreachVolley(Cue,C.BreachAttackPreview(Note));
        if(Note.ManualBeat==1 && Note.ManualResponseBeat==2 && Note.Time==6. && Note.ResponseBeat==8. &&
            C.BreachVolleys.Num()==1 && C.CanPreviewPunch(C.BreachVolleys[0]))
        {
            AJXWallConcert::FOutgoingShot Hit;
            Hit.Cue=Cue;
            Hit.Hand=0;
            Hit.Raw=Hit.Calibrated=6.;
            Hit.bOnBeat=Hit.bPerfect=true;
            C.OnBreachCoreHit(6.03,Hit,false);
            C.OnBreachCoreHit(6.04,Hit,false);
            bSharedScore=C.Attacks==1 && C.Score==C.PerfectBossScore && !C.BreachVolleys[0].bInterrupted;
            Hit.Hand=1;
            Hit.Raw=Hit.Calibrated=6.06;
            C.OnBreachCoreHit(6.09,Hit,false);
            const auto AfterInterrupt=JXWallCueLayout::ManualFrameRange(C.ManualBeats,8.,SinglePunchPreview,.12,2);
            bInterruptedAndKept=C.BreachVolleys[0].bInterrupted && C.CityDualHandInterruptCues.Contains(Cue) &&
                C.Attacks==2 && C.Score==2*C.PerfectBossScore && AfterInterrupt.First<=2 &&
                AfterInterrupt.CenterEnd==3 && AfterInterrupt.PreviewEnd==3;
        }
    }
    Check(bSharedScore,TEXT("manual.sharedYellowConfirmedFirstHandScoresOnce"));
    Check(bInterruptedAndKept,TEXT("manual.sharedRedSecondHandInterruptsAndLaterRedStillCenters"));

    // Use the normal authoring compiler, input matching and projectile re-sweep. The fixed
    // pose keeps the same clear physical body available for both simultaneous inputs.
    const auto SetupEqualPunches=[&](int32 Count)
    {
        C.ResetProjectiles();
        C.ResetCityEffects();
        C.Score=C.Attacks=0;
        TArray<FMark> EqualPunches;
        EqualPunches.Init({96000,true,false},Count);
        C.CompileManualChart(EqualPunches,2,C.Notes);
        C.SpaceBreachChart(C.Notes);
        C.ResetBreach();
        TickDense(Beat-.02);
        C.BreachShield->SetVisibility(false);
        C.ChargeCore->SetWorldLocation(Target);
        C.ChargeCore->SetWorldScale3D(FVector(.38));
        C.ChargeCore->SetVisibility(true);
    };
    const auto MatchedPunch=[&](int32 Hand,double Stamp)
    {
        const auto* Match=C.OutgoingShots.FindByPredicate([=](const auto& Pending)
            {return Pending.bActive && Pending.Hand==Hand && Pending.Raw==Stamp && Pending.bOnBeat && Pending.bPerfect;});
        return Match?Match->Cue:INDEX_NONE;
    };
    SetupEqualPunches(2);
    OffsetShot(0,Beat,55.);
    const int32 FirstEqual=MatchedPunch(0,Beat);
    OffsetShot(1,Beat,55.);
    const int32 SecondEqual=MatchedPunch(1,Beat);
    const bool bEqualInputs=C.Notes.IsValidIndex(FirstEqual) && C.Notes.IsValidIndex(SecondEqual) &&
        FirstEqual!=SecondEqual && C.Attacks==0 && C.Score==0;
    C.Playhead=Beat+.05;
    C.TickOutgoing(C.Playhead); // both balls make contact in this single sweep update
    Check(bEqualInputs && C.Attacks==2 && C.Score==2*C.PerfectBossScore,
        TEXT("manual.twoEqualYellowsBothPerfectThroughOnePhysicalUpdate"));

    SetupEqualPunches(2);
    OffsetShot(0,Beat,55.);
    const int32 FirstConfirmed=MatchedPunch(0,Beat);
    Travel(Beat);
    const bool bFirstConfirmed=C.Attacks==1 && C.Score==C.PerfectBossScore;
    OffsetShot(1,Beat+.06,55.);
    const int32 NextAfterHit=MatchedPunch(1,Beat+.06);
    Travel(Beat+.06);
    Check(bFirstConfirmed && C.Notes.IsValidIndex(FirstConfirmed) && C.Notes.IsValidIndex(NextAfterHit) &&
        FirstConfirmed!=NextAfterHit && C.Attacks==2 && C.Score==2*C.PerfectBossScore,
        TEXT("manual.secondEqualYellowStillSelectableAfterFirstPhysicalHit"));

    SetupEqualPunches(2);
    C.Playhead=Beat;
    C.FireShotAt(Beat,FVector::UpVector,Beat,0);
    const int32 MissedSource=MatchedPunch(0,Beat);
    OffsetShot(1,Beat,55.);
    Travel(Beat);
    const bool bMissWasHarmless=C.Attacks==1 && C.Score==C.PerfectBossScore;
    OffsetShot(0,Beat+.06,55.);
    const int32 RetrySource=MatchedPunch(0,Beat+.06);
    Travel(Beat+.06);
    Check(bMissWasHarmless && C.Notes.IsValidIndex(MissedSource) && RetrySource==MissedSource &&
        C.Attacks==2 && C.Score==2*C.PerfectBossScore,
        TEXT("manual.missedEqualYellowCanBeRetriedAfterOtherYellowScores"));

    SetupEqualPunches(1);
    C.Playhead=Beat;
    C.FireShotAt(Beat,FVector::UpVector,Beat,0);
    OffsetShot(1,Beat+.003,55.);
    OffsetShot(0,Beat+.006,55.);
    Travel(Beat+.006);
    OffsetShot(1,Beat+.06,55.);
    Travel(Beat+.06);
    Check(C.Attacks==1 && C.Score==C.PerfectBossScore,TEXT("manual.singleYellowMissRetryAndExtraPhysicalPunchScoreOnlyOnce"));
    // A red mark at sample zero has no room for a generated lead-in and still owns the opening.
    C.CompileManualChart({{0,false,true},{48000,true,false},{Frames-1,false,true}},2,C.Notes);
    C.SpaceBreachChart(C.Notes);
    C.ResetBreach();
    Check(C.ManualBeats.Num()==3 && C.Notes.IsValidIndex(C.BreachOpeningCue) &&
        C.BreachOpeningCue==C.ManualBeats[0].Cue && C.BreachOpeningBeat==0. &&
        C.Notes[C.BreachOpeningCue].bHeavyOnly && C.ManualBeats.Last().Sample==Frames-1 &&
        FMath::IsNearlyEqual(C.ManualBeats.Last().Time,double(Frames-1)/48000.,1.e-10),
        TEXT("manual.noBlueUsesFirstRedAtZeroAndRetainsLastSample"));
    C.Song=0;
    C.CompileManualChart({{48000,false,false},{96000,true,false}},1,C.Notes);
    Check(C.ManualBeats.Num()==2 && C.ManualBeats[0].Sample==48000 &&
        FMath::IsNearlyEqual(C.ManualBeats[0].Time,.860,1.e-9) && C.ManualBeats[1].Time==2.,
        TEXT("manual.v1.guardMatchesRecorderConversionAndPunchRetainsTime"));
    UE_LOG(LogTemp,Display,TEXT("JX_CITY_TEST END passed=%d failed=%d"),Passed,Failed);
}

namespace
{
FJXWallEditorRegression WallBattleRegression;
const FDelegateHandle RegisterResultExploreQA=FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([]
{
    if(FParse::Param(FCommandLine::Get(),TEXT("JXResultExploreQA")))WallBattleRegression.ArmResultExplore();
});
FAutoConsoleCommand ArmWallBattle(TEXT("JX.WallBattle.Arm"),TEXT("Arm the next normal WallRoom toolbar Play for V6.4 synthetic battle regression."),
    FConsoleCommandWithArgsDelegate::CreateRaw(&WallBattleRegression,&FJXWallEditorRegression::Arm));
FAutoConsoleCommand CheckCityCombat(TEXT("JX.CityCombat.Check"),TEXT("Run the transient combat fixture in ordinary WallRoom PIE. Use MageHit, SmallHit, Defense, Shield, VolleyAudio or GuardInput for focused cases."),
    FConsoleCommandWithArgsDelegate::CreateRaw(&WallBattleRegression,&FJXWallEditorRegression::CheckCityCombat));
}
#endif
