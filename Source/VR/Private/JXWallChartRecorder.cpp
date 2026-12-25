#include "JXWallConcert.h"

#include "JXWallAudio.h"
#include "Components/AudioComponent.h"
#include "JXMusicChart.h"
#include "JXPulseLibrary.h"
#include "JXWallChartLayout.h"
#include "JXChartTouch.h"
#include "JXHandTracking.h"
#include "IXRTrackingSystem.h"
#include "Engine/Engine.h"
#include "Misc/App.h"
#include "WristUI/JXWristUI.h"
#include "JXAstralEyeSky.h"
#include "JXCityHandPhase.h"
#include "Algo/BinarySearch.h"
#include "Algo/Count.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#if WITH_EDITOR
#include "Editor.h"
#include "EngineUtils.h"
#endif

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace
{
constexpr int32 MaxMarks=16384;
// The entrance animation already reserves 350 ms after the last chair.
// Allow aligning the guard transient just before the stem detector's estimate.
constexpr int64 MaxBytes=1024*1024;
constexpr double LegacyChartGuardLead=.140;
// Phrase spacing for generated two-hand prompts. It does not limit player input.
constexpr double MinimumDoubleCueSpacing=1.04;
constexpr TCHAR Signature[]=TEXT("JXWallManualChart");
constexpr TCHAR Columns[]=TEXT("Sample\tAction");

struct FStoredMark { int64 Sample; int32 Lane; };

FString RecordingPath(int32 Song,bool Hard=false,int32 Preset=INDEX_NONE,bool Personal=false,const FJXWallTrack* Track=nullptr)
{
    FString Name;
    if(Song==2 && Preset==INDEX_NONE && Track)
        Name=FString::Printf(TEXT("Local_%08X_%s.tsv"),Track->Pulse.Signature,Hard?TEXT("Hard"):TEXT("Recommended"));
    else if(Preset!=INDEX_NONE)
        Name=FString(JXPulseLibrary::Songs[Preset].Title)+(Hard?TEXT("Hard.tsv"):TEXT("Recommended.tsv"));
    else if(Hard)Name=Song==0?TEXT("CityHard.tsv"):TEXT("AstralHard.tsv");
    else Name=Song==0?TEXT("CityManualChart.tsv"):TEXT("AstralManualChart.tsv");
    const FString Root=FPaths::ProjectSavedDir()/TEXT("JXV7Music");
    return FPaths::ConvertRelativePathToFull((Personal?Root/TEXT("Player"):Root)/Name);
}

const TCHAR* ActionName(int32 Lane)
{
    static const TCHAR* Names[]={TEXT("Block"),TEXT("Punch"),TEXT("HeavyArrival")};
    return Names[Lane];
}

int64 FrameCount(const FJXWallTrack& Track)
{
    return Track.PCM.Num()/Track.Channels;
}

enum class EChartSource { Factory, Author, Player };

// Drafts share the chart format, but are never candidates for gameplay.
FString ChartDraftPath(const FString& Path)
{
    return FPaths::GetPath(Path)/TEXT("ChartDrafts")/FPaths::GetCleanFilename(Path);
}

bool ReadRecording(const FJXWallTrack& Track,int32 Song,const FString& WaveName,
    TArray<FStoredMark>& Marks,int32& Version,FString& Error,bool Hard=false,int32 Preset=INDEX_NONE,EChartSource Source=EChartSource::Author,
    bool bDraft=false)
{
    Marks.Reset();
    Error.Reset();
    const bool Personal=Source==EChartSource::Player;
    FString Path=RecordingPath(Song,Hard,Preset,Personal,&Track);
    if(bDraft)Path=ChartDraftPath(Path);
    if((bDraft || (Song==2 && Preset==INDEX_NONE)) && !IFileManager::Get().FileExists(*Path))return false;
    if(!bDraft && Personal && !IFileManager::Get().FileExists(*Path))
        Path=RecordingPath(Song,Hard,Preset);
    int64 Size=Source==EChartSource::Factory?-1:IFileManager::Get().FileSize(*Path);
    if(bDraft && Size<0)return false;
#if PLATFORM_ANDROID
    if(Size<0 && (Song!=2 || Preset!=INDEX_NONE))
    {
        Path=FPaths::ProjectDir()/TEXT("External/JXMobile/Charts")/FPaths::GetCleanFilename(Path);
        Size=IFileManager::Get().FileSize(*Path);
    }
#endif
    if(Size<0 && (Hard || Preset!=INDEX_NONE))
    {
        Path=FPaths::ProjectDir()/TEXT("External/PulseLibrary/Charts")/FPaths::GetCleanFilename(Path);
        Size=IFileManager::Get().FileSize(*Path);
        if(Size<0)
        {
            if(Preset==INDEX_NONE)Error=TEXT("缺少困难模式谱面");
            return false;
        }
    }
    if (Size<0 && (Song==0 || Song==1))
    {
        Path=FPaths::ProjectContentDir()/TEXT("RhythmRoom/V7")/
            (Song==0?TEXT("CityOpeningManualChart.tsv"):TEXT("AstralOpeningManualChart.tsv"));
        Size=IFileManager::Get().FileSize(*Path);
    }
    if(Size<0)return false;
    FString Text;
    if(Size==0 || Size>MaxBytes || !FFileHelper::LoadFileToString(Text,*Path))
    {
        Error=TEXT("无法读取手工谱面，原文件仍在。");
        return false;
    }
    TArray<FString> Lines,Fields;
    Text.ParseIntoArrayLines(Lines);
    if(!Lines.IsEmpty())Lines[0].ParseIntoArray(Fields,TEXT("\t"),false);
    int32 Rate=0,Channels=0;
    int64 Frames=0;
    if(Lines.Num()<2 || Lines.Num()-2>MaxMarks || Fields.Num()!=6 ||
        !LexTryParseString(Version,*Fields[1]) ||
        !(Version==2 && Fields[0]==Signature || Version==1 && Song==0 && Fields[0]==TEXT("JXCityManualChart")) ||
        !LexTryParseString(Rate,*Fields[2]) || !LexTryParseString(Channels,*Fields[3]) ||
        !LexTryParseString(Frames,*Fields[4]) || Rate!=Track.Rate || Channels!=Track.Channels ||
        Frames!=FrameCount(Track) || Fields[5]!=FPaths::GetCleanFilename(WaveName) || Lines[1]!=Columns)
    {
        Error=TEXT("手工谱格式或 WAV 信息不匹配，原文件仍在。");
        return false;
    }
    for(int32 Row=2;Row<Lines.Num();++Row)
    {
        Fields.Reset();
        Lines[Row].ParseIntoArray(Fields,TEXT("\t"),false);
        int64 Sample=0;
        const int32 Lane=Fields.Num()==2?
            (Fields[1]==ActionName(0)?0:Fields[1]==ActionName(1)?1:Fields[1]==ActionName(2)?2:INDEX_NONE):INDEX_NONE;
        if(Lane==INDEX_NONE || !LexTryParseString(Sample,*Fields[0]) || Sample<0 || Sample>=Frames)
        {
            Error=FString::Printf(TEXT("第 %d 行的时刻或轨道无效，原文件仍在。"),Row+1);
            Marks.Reset();
            return false;
        }
        Marks.Add({Sample,Lane});
    }
    return true;
}

bool WriteRecording(const FString& Path,const FString& Contents,FString& Error)
{
    IFileManager& Files=IFileManager::Get();
    if(!Files.MakeDirectory(*FPaths::GetPath(Path),true))return false;
    const FString Token=FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Temp=Path+TEXT(".")+Token+TEXT(".tmp");
    if(!FFileHelper::SaveStringToFile(Contents,*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Files.Delete(*Temp,false,false,true);
        return false;
    }
    FString Check;
    if(!FFileHelper::LoadFileToString(Check,*Temp) || !Check.Equals(Contents,ESearchCase::CaseSensitive))
    {
        Files.Delete(*Temp,false,false,true);
        Error=TEXT("写入校验失败，原谱面仍在。");
        return false;
    }
    FString Backup;
    if(Files.FileExists(*Path))
    {
        const FString Folder=FPaths::GetPath(Path)/TEXT("ChartBackups");
        Backup=Folder/(FPaths::GetBaseFilename(Path)+TEXT("-")+FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))+
            TEXT("-")+Token.Left(8)+TEXT(".tsv"));
        if(!Files.MakeDirectory(*Folder,true) || Files.Copy(*Backup,*Path,false)!=COPY_OK)
        {
            Files.Delete(*Temp,false,false,true);
            Error=TEXT("无法备份上一个版本，原谱面和草稿仍在。");
            return false;
        }
    }
#if PLATFORM_WINDOWS
    const bool bMoved=::MoveFileExW(*Temp,*Path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
#else
    const bool bMoved=Files.Move(*Path,*Temp,true,true,false,true);
#endif
    if(!bMoved)Files.Delete(*Temp,false,false,true);
    else if(!Backup.IsEmpty())UE_LOG(LogTemp,Display,TEXT("JX_CHART backup path=%s"),*Backup);
    return bMoved;
}

double BoundView(double Start,double Width,double Duration)
{
    return FMath::Clamp(Start,0.,FMath::Max(0.,Duration-Width));
}
}

#if WITH_EDITOR
void AJXCityHandPhase::SyncCityHandsFromChart()
{
    if(!GetWorld() || GetWorld()->WorldType!=EWorldType::Editor ||
        GetWorld()->GetOutermost()->GetName()!=TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorCity"))return;
    const AJXWallConcert* Defaults=GetDefault<AJXWallConcert>();
    if(Defaults->Songs.IsEmpty())return;
    const FString& Wave=Defaults->Songs[0].Wav;
    const FString Path=FPaths::IsRelative(Wave)?FPaths::ProjectDir()/Wave:Wave;
    FJXWallTrack Audio;
    FString Error;
    int32 Version=0;
    TArray<FStoredMark> Marks;
    if(!JXWallAudio::Load(Path,Audio,Error,false) || !ReadRecording(Audio,0,Wave,Marks,Version,Error) ||
        FirstHandBeat<FreeBreakUntil+.25 || LastHandBeat<FirstHandBeat+3. ||
        FirstBossAttack<LastHandBeat+3. || FirstBossAttack>=Audio.Seconds())
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_CITY_HAND editor sync skipped: %s"),*Error);
        return;
    }
    int32 Count=2; // The exact first and last hand are supplied by the phase.
    for(const FStoredMark& Mark:Marks)
    {
        if(Mark.Lane==0)continue;
        const int64 Sample=Version==1 && Mark.Lane==2?
            Mark.Sample-FMath::RoundToInt64(LegacyChartGuardLead*Audio.Rate):Mark.Sample;
        const double Seconds=double(Sample)/Audio.Rate;
        if(Seconds>=FirstEditableHandBeat() && Seconds<HandBeatCutoff())++Count;
    }
    MatchHandFormation(Count);
}

bool AJXCityHandPhase::TickEditorChart(float)
{
    if(!GEditor || !GIsEditor || IsRunningCommandlet() || IsEngineExitRequested() ||
        GEditor->IsPlaySessionInProgress() || GEditor->IsTransactionActive() || IsGarbageCollecting())return true;
    UWorld* World=GEditor->GetEditorWorldContext().World();
    if(!World || World->WorldType!=EWorldType::Editor ||
        World->GetOutermost()->GetName()!=TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorCity"))return true;
    static TWeakObjectPtr<AJXCityHandPhase> LastPhase;
    static FDateTime LastStamp;
    static float First=0.f,Last=0.f;
    for(TActorIterator<AJXCityHandPhase> It(World);It;++It)
    {
        AJXCityHandPhase* Phase=*It;
        if(Phase->GetLevel()!=World->PersistentLevel)continue;
        IFileManager& Files=IFileManager::Get();
        const FString Local=RecordingPath(0);
        const FDateTime Stamp=Files.GetTimeStamp(*(Files.FileExists(*Local)?Local:
            FPaths::ProjectContentDir()/TEXT("RhythmRoom/V7/CityOpeningManualChart.tsv")));
        if(LastPhase.Get()!=Phase || LastStamp!=Stamp || First!=Phase->FirstHandBeat || Last!=Phase->LastHandBeat)
        {
            LastPhase=Phase;
            LastStamp=Stamp;
            First=Phase->FirstHandBeat;
            Last=Phase->LastHandBeat;
            Phase->SyncCityHandsFromChart();
        }
        break;
    }
    return true;
}
#endif

bool AJXWallConcert::ReadRecorderTiming()
{
    // The song is not streamed into the room in the menu. Read the placed actors' settings
    // once, without starting their scene or holding references to the source level.
    const UWorld* Map=Songs[Song].World.LoadSynchronous();
    const AJXCityHandPhase* Hands=nullptr;
    const AJXAstralEyeSky* Sky=nullptr;
    const AJXAstralOculusSwarm* Eyes=nullptr;
    if(Map && Map->PersistentLevel)
        for(const AActor* Actor:Map->PersistentLevel->Actors)
        {
            if(!IsValid(Actor))continue;
            if(const auto* Phase=Cast<AJXCityHandPhase>(Actor))Hands=Phase;
            if(const auto* Dome=Cast<AJXAstralEyeSky>(Actor))Sky=Dome;
            if(const auto* Swarm=Cast<AJXAstralOculusSwarm>(Actor))Eyes=Swarm;
        }
    if(Song==0 && Hands)return SetCityChartTiming(*Hands);
    if(Song==1 && Sky && Eyes)
    {
        SetAstralChartTiming(*Sky,*Eyes);
        return true;
    }
    Message=TEXT("未能读取本关的节拍时间设置，原谱面仍在。");
    return false;
}

void AJXWallConcert::SyncRecorderMarks()
{
    CityRecordedMarks.RemoveAll([this](const FCityRecordedMark& Mark)
    {
        return !ChartWindow.Accepts(double(Mark.Sample)/Track->Rate,Mark.Lane());
    });
    // Keep exactly one copy of each scene-owned hand even when opening an older recording.
    if(ChartWindow.FirstHand>=0)
    {
        CityRecordedMarks.Add({ChartWindow.FirstHand,true,false});
        CityRecordedMarks.Add({ChartWindow.LastHand,true,false});
    }
    CityRecordedMarks.StableSort([](const auto& A,const auto& B){return A.Sample<B.Sample;});
    ChartSelection=INDEX_NONE;
}

FString AJXWallConcert::PulsePlacementError(const FCityRecordedMark& Mark,const FCityRecordedMark* Previous) const
{
    const double T=double(Mark.Sample)/Track->Rate;
    const FJXPunchTiming Timing=GetPunchTiming();
    const double Tail=FMath::Max(.65,Timing.Late+DoubleContactReserve);
    if(Mark.Sample<0 || T>Track->Seconds()-Tail+1.e-8)
        return FString::Printf(TEXT("曲尾需留 %.2f 秒，最晚可放在 %.3f 秒"),Tail,Track->Seconds()-Tail);
    if(ChartWindow.IsMob(T) && Mark.Lane()==0)
        return FString::Printf(TEXT("小怪只接单拳或双拳，%.3f 秒起可防守"),ChartWindow.BossStart);
    if(!Previous)return {};
    const double Before=double(Previous->Sample)/Track->Rate;
    const double Gap=T-Before;
    if(ChartWindow.IsMob(Before))
    {
        if(!ChartWindow.IsMob(T) && Gap+1.e-8<PulseTransitionSeconds)
            return FString::Printf(TEXT("末只小怪和 BOSS 首拍需隔 %.2f 秒，当前 %.3f 秒"),PulseTransitionSeconds,Gap);
        if(Previous->Lane()==2 && Gap+1.e-8<.80)
            return TEXT("小怪双拳后需留 0.80 秒补拳");
    }
    if(Gap<=0. || Gap+1./Track->Rate<2.*Timing.Perfect)
        return FString::Printf(TEXT("相邻拍至少隔 %.3f 秒，当前 %.3f 秒"),2.*Timing.Perfect,Gap);
    return {};
}

bool AJXWallConcert::CheckChartPlacement(int64 Sample,int32 Lane,int32 Ignore)
{
    if(Song==2)
    {
        // Marks stay in edit order so selection and undo survive a drag past another note.
        const FCityRecordedMark* Previous=nullptr;
        const FCityRecordedMark* Next=nullptr;
        for(int32 I=0;I<CityRecordedMarks.Num();++I)
        {
            if(I==Ignore)continue;
            const auto& M=CityRecordedMarks[I];
            if(M.Sample<=Sample) { if(!Previous || M.Sample>Previous->Sample)Previous=&M; }
            else if(!Next || M.Sample<Next->Sample)Next=&M;
        }
        const FCityRecordedMark Candidate{Sample,Lane==1,Lane==2};
        FString Why=PulsePlacementError(Candidate,Previous);
        if(Why.IsEmpty() && Next)Why=PulsePlacementError(*Next,&Candidate);
        if(Why.IsEmpty())return true;
        CityRecorderMessage=FString::Printf(TEXT("%.3f 秒  %s"),double(Sample)/Track->Rate,*Why);
        return false;
    }
    const double Seconds=double(Sample)/Track->Rate;
    if(ChartWindow.Accepts(Seconds,Lane))return true;
    if(ChartWindow.IsMob(Seconds))
        CityRecorderMessage=TEXT("小怪阶段只录单拳或双拳。防守拍请放在 Boss 阶段。");
    else if(Seconds<ChartWindow.MobStart)
        CityRecorderMessage=FString::Printf(TEXT("开场预留时间，可从 %.3f 秒开始录点。"),ChartWindow.MobStart);
    else
        CityRecorderMessage=FString::Printf(TEXT("转场期间不录点，Boss 谱从 %.3f 秒开始。"),ChartWindow.BossStart);
    return false;
}

FString AJXWallConcert::ChartWaveName() const
{
    return Song==2?LocalPath:Songs[Song].Wav;
}

void AJXWallConcert::OpenChartPicker(bool bPersonal)
{
    bPlayerCharts=bPersonal;
    OpenPulseLibrary();
    bPulseLibrary=false;
    bChartPicker=true;
}

// Preset doubles are authored at the punch. In the fixed worlds the third
// lane keeps the existing heavy arrival convention and its pairing logic.
bool AJXWallConcert::ValidatePresetMarks(const TArray<FCityRecordedMark>& Sorted,FString& Error,int32* FailedIndex) const
{
    if(Sorted.IsEmpty()){Error=TEXT("谱面为空");return false;}
    const auto Fail=[&](int32 I,const FString& Why)
    {
        if(FailedIndex)*FailedIndex=I;
        Error=FString::Printf(TEXT("%.3f 秒  %s"),double(Sorted[I].Sample)/Track->Rate,*Why);
        return false;
    };
    for(int32 I=0;I<Sorted.Num();++I)
    {
        const FString Why=PulsePlacementError(Sorted[I],I?&Sorted[I-1]:nullptr);
        if(!Why.IsEmpty())return Fail(I,Why);
    }
    const int32 Last=Sorted.Num()-1;
    if(!ChartWindow.IsMob(double(Sorted[0].Sample)/Track->Rate))
        return Fail(0,TEXT("请在 BOSS 前至少保留一拍小怪"));
    if(ChartWindow.IsMob(double(Sorted[Last].Sample)/Track->Rate))
        return Fail(Last,TEXT("请在 BOSS 段添加单拳或双拳终结"));
    if(Sorted[Last].Lane()==0)
        return Fail(Last,TEXT("末拍不能防守，请改成单拳或双拳，或在后面补一拳"));
    return true;
}

bool AJXWallConcert::ApplyPresetEdits(TArray<FJXWallNote>& Generated,const FJXWallChartLimits& Limits,double Offset)
{
    TArray<FStoredMark> Stored;
    FString Error;
    int32 Version=0;
    if(!ReadRecording(*Track,Song,ChartWaveName(),Stored,Version,Error,bPulseHard,PulsePreset,EChartSource::Player))
    {
        if(Error.IsEmpty())return true;
        Message=Error;
        return false;
    }
    TArray<FCityRecordedMark> Marks;
    for(const auto& M:Stored)Marks.Add({M.Sample,M.Lane==1,M.Lane==2});
    if(!ValidatePresetMarks(Marks,Message))return false;
    const auto& Music=Track->Pulse;
    const auto& Clock=Music.Beats.empty()?Music.Onsets:Music.Beats;
    if(Clock.empty()){Message=TEXT("缺少节拍时钟");return false;}
    JXMusicChart::Limits Window;
    Window.Shift=Offset-Clock.front().Time;
    Window.PunchTail=Limits.PulseTail;
    std::vector<JXMusicChart::Cue> Cues;
    using A=JXMusicChart::Action;
    for(const auto& M:Marks)
    {
        const double T=double(M.Sample)/Track->Rate;
        const bool Chair=ChartWindow.IsMob(T);
        const A Kind=M.Lane()==0?A::Guard:Chair?(M.Lane()==1?A::Chair:A::ChairDouble):(M.Lane()==1?A::Punch:A::Double);
        Cues.push_back({T+Window.Shift,Kind,Music.Signature^uint32(M.Sample)});
    }
    if(Cues.front().Time< -1.e-8 || Cues.back().Time>Track->Seconds()-Limits.EndMargin+1.e-8)
    {
        Message=TEXT("偏移超出可演奏范围");
        return false;
    }
    JXMusicChart::ScheduleReleases(Music,Window,Cues);
    Generated.Reset();
    for(const auto& C:Cues)
        Generated.Add({C.Time,C.Kind!=A::Guard,0,C.Kind==A::Double || C.Kind==A::ChairDouble,C.Variation,C.Release,JXMusicChart::IsChair(C.Kind)});
    UE_LOG(LogTemp,Display,TEXT("JX_CHART applied preset=%d hard=%d points=%d"),PulsePreset,bPulseHard,Generated.Num());
    return true;
}

void AJXWallConcert::OpenChartRecorder(int32 Choice,bool Hard,int32 Preset)
{
    if((State!=EState::Songs && !(State==EState::Custom && bChartPicker)) ||
        Choice<0 || Choice>2 || (Choice==2 && (Preset<0 || Preset>=UE_ARRAY_COUNT(JXPulseLibrary::Songs))))return;
    bPulseHard=Hard;
    PulsePreset=Preset;
    bManualOffset=false;
    if(Preset!=INDEX_NONE)LocalPath=JXPulseLibrary::Wave(Preset);
    if(!SelectTrack(Choice,true))return;
    if(Preset!=INDEX_NONE)
    {
        LocalBPM=Track->Pulse.BPM;
        if(!MakeCustomChart(false)){Track.Reset();return;}
    }
    else if(!ReadRecorderTiming())
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_CHART timing error song=%d: %s"),Song,*Message);
        Track.Reset();
        return;
    }
    BeginChartEditor();
}

void AJXWallConcert::EditCurrentChart()
{
    if(PausedSong || !Track || (State!=EState::Paused && State!=EState::Playing && State!=EState::Results))return;
    if(State==EState::Playing)TogglePause();
    ChartReturn={State,Playhead,LastPCMTime,AudioFinishedAt,PostAudioVisualSeconds,bAudioDone,PlaybackRun,ChartWindow};
    PausedSong=Audio;
    PausedWave=Wave;
    Wave=nullptr;
    Audio=NewObject<UAudioComponent>(this);
    Audio->bAutoActivate=false;
    Audio->bAllowSpatialization=false;
    Audio->bIsUISound=true;
    Audio->RegisterComponent();
    Audio->OnAudioPlaybackPercentNative.AddUObject(this,&AJXWallConcert::OnAudioPercent);
    Audio->OnAudioFinishedNative.AddUObject(this,&AJXWallConcert::OnAudioFinish);
    bPlayerCharts=true;
    bChartPicker=false;
    bAudioDone=bAwaitingPCM=bPreview=false;
    BeginChartEditor();
    ChartSessionStart=CityRecordedMarks;
    const double At=ChartReturn.From==EState::Results?0.:ChartReturn.Time;
    if(At>0.)SeekChartRecorder(At,false);
    UE_LOG(LogTemp,Display,TEXT("JX_CHART suspended song=%d hard=%d time=%.4f results=%d"),
        Song,bPulseHard,ChartReturn.Time,ChartReturn.From==EState::Results);
}

void AJXWallConcert::ReturnFromChart()
{
    StopAudio();
    Audio->OnAudioPlaybackPercentNative.RemoveAll(this);
    Audio->OnAudioFinishedNative.RemoveAll(this);
    Audio->DestroyComponent();
    Audio=PausedSong;
    Wave=PausedWave;
    ChartSessionStart.Reset();
    PausedSong=nullptr;
    PausedWave=nullptr;
    State=ChartReturn.From;
    Playhead=FrameSongTime=SongBefore=ChartReturn.Time;
    LastPCMTime=ChartReturn.PCM;
    AudioFinishedAt=ChartReturn.FinishedAt;
    PostAudioVisualSeconds=ChartReturn.VisualTail;
    bAudioDone=ChartReturn.Done;
    PlaybackRun=ChartReturn.Run;
    ChartWindow=ChartReturn.Window;
    bPlayerCharts=false;
    MouseEdges.Reset();
    if(State==EState::Paused)TogglePause();
    UE_LOG(LogTemp,Display,TEXT("JX_CHART returned song=%d hard=%d time=%.4f results=%d"),
        Song,bPulseHard,Playhead,State==EState::Results);
}

void AJXWallConcert::BeginChartEditor()
{
    // Cache 2.5 ms stereo energy bins once per edit session. The renderer can
    // zoom into the actual decoded PCM without scanning audio each frame.
    Track->Hop=FMath::Max(1,Track->Rate/400);
    const int32 Stride=Track->Hop*Track->Channels;
    Track->Levels.Reset(FMath::DivideAndRoundUp(Track->PCM.Num(),Stride));
    for(int32 I=0;I<Track->PCM.Num();I+=Stride)
    {
        const int32 Stop=FMath::Min(I+Stride,Track->PCM.Num());
        double Sum=0.;
        for(int32 N=I;N<Stop;++N)Sum+=FMath::Square(double(Track->PCM[N])/32768.);
        Track->Levels.Add(float(FMath::Sqrt(Sum/(Stop-I))));
    }
    ChartTouch.Reset();
    State=EState::ChartAuthor;
    CityRecordedMarks.Reset();
    ChartUndo.Reset();
    ChartSelection=INDEX_NONE;
    ChartDrag=EChartDrag::None;
    bChartFollow=true;
    bCityRecorderDirty=false;
    bChartDraftOnly=false;
    CityRecorderDiscardWarningUntil=0.;
    MouseEdges.Reset();
    Playhead=LastPCMTime=FrameSongTime=0.;
    ChartViewStart=0.;
    ChartViewLength=FMath::Min(14.,Track->Seconds());

    TArray<FStoredMark> Saved;
    FString Error;
    int32 Version=0;
    const EChartSource Source=bPlayerCharts?EChartSource::Player:EChartSource::Author;
    const FString Official=RecordingPath(Song,bPulseHard,PulsePreset,bPlayerCharts,Track.Get());
    const FString Draft=ChartDraftPath(Official);
    IFileManager& Files=IFileManager::Get();
    const bool bResumeDraft=Song==2 && Files.FileExists(*Draft) &&
        (!Files.FileExists(*Official) || Files.GetTimeStamp(*Draft)>Files.GetTimeStamp(*Official));
    bChartDraftOnly=bResumeDraft &&
        ReadRecording(*Track,Song,ChartWaveName(),Saved,Version,Error,bPulseHard,PulsePreset,Source,true);
    if(bChartDraftOnly || ReadRecording(*Track,Song,ChartWaveName(),Saved,Version,Error,bPulseHard,PulsePreset,Source))
    {
        for(const FStoredMark& Mark:Saved)
        {
            const double Seconds=double(Mark.Sample)/Track->Rate;
            const int64 Sample=Version==1 && Mark.Lane!=1?
                FMath::RoundToInt64(FMath::Max(0.,Seconds-LegacyChartGuardLead)*Track->Rate):Mark.Sample;
            CityRecordedMarks.Add({Sample,Mark.Lane==1,Mark.Lane==2});
        }
        const int32 Skipped=Algo::CountIf(CityRecordedMarks,[this](const auto& Mark)
            {return !ChartWindow.IsFixed(Mark.Sample) && !ChartWindow.Accepts(double(Mark.Sample)/Track->Rate,Mark.Lane());});
        SyncRecorderMarks();
        const int32 Mobs=int32(Algo::CountIf(CityRecordedMarks,[this](const auto& Mark)
            {return double(Mark.Sample)/Track->Rate<ChartWindow.BossStart;}));
        CityRecorderMessage=FString::Printf(TEXT("已载入手工谱。小怪 %d 拍，Boss %d 拍。"),Mobs,CityRecordedMarks.Num()-Mobs);
        if(bChartDraftOnly)
            CityRecorderMessage=FString::Printf(TEXT("恢复了 %d 拍草稿。修改后请再保存，正式谱未更改。"),CityRecordedMarks.Num());
        if(Skipped>0)CityRecorderMessage+=FString::Printf(TEXT("下次保存会备份原谱并跳过 %d 个无效点。"),Skipped);
    }
    else if(Error.IsEmpty() && (PausedSong || Song==2 || ReadFixedChart(false)))
    {
        SeedChartRecorder();
        CityRecorderMessage=FString::Printf(TEXT("已载入自动谱，共 %d 点。"),CityRecordedMarks.Num());
    }
    else CityRecorderMessage=Error.IsEmpty()?Message:Error;
    if(!CityRecordedMarks.IsEmpty())
    {
        // Show actionable points immediately. Home still auditions the entire intro.
        const double First=double(CityRecordedMarks[0].Sample)/Track->Rate;
        SeekChartRecorder(FMath::Max(0.,First-1.5),false);
    }
    UE_LOG(LogTemp,Display,TEXT("JX_CHART open song=%d rate=%d frames=%lld points=%d manual=%d path=%s"),
        Song,Track->Rate,FrameCount(*Track),CityRecordedMarks.Num(),Version,*(bChartDraftOnly?Draft:Official));
}

void AJXWallConcert::SeedChartRecorder()
{
    CityRecordedMarks.Reset();
    for(const FNote& Note:Notes)
    {
        if(Song==2)
        {
            const auto& Clock=Track->Pulse.Beats.empty()?Track->Pulse.Onsets:Track->Pulse.Beats;
            const double Shift=Clock.empty()?0.:LocalOffset-Clock.front().Time;
            const bool Pair=Note.bChairDouble || Note.HasHeavyProjectile();
            CityRecordedMarks.Add({FMath::RoundToInt64(((Note.Attack?Note.Time:Note.DefenseBeat)-Shift)*Track->Rate),Note.Attack && !Pair,Pair});
            continue;
        }
        if(Note.Attack)
        {
            CityRecordedMarks.Add({FMath::RoundToInt64(Note.Time*Track->Rate),true,false});
            if(Note.Response>Note.Time)
                CityRecordedMarks.Add({FMath::RoundToInt64(GuardPerfectCueTime(Note.Response)*Track->Rate),false,true});
        }
        else CityRecordedMarks.Add({FMath::RoundToInt64(GuardPerfectCueTime(Note.Time)*Track->Rate),false,Note.bHeavyOnly});
    }
    SyncRecorderMarks();
}

void AJXWallConcert::RememberChartEdit()
{
    constexpr int32 UndoDepth=32;
    if(ChartUndo.Num()>=UndoDepth)ChartUndo.RemoveAt(0,1,EAllowShrinking::No);
    ChartUndo.Add({CityRecordedMarks,ChartSelection});
    bCityRecorderDirty=true;
    CityRecorderDiscardWarningUntil=0.;
}

void AJXWallConcert::SeekChartRecorder(double Seconds,bool bResume)
{
    const double Duration=Track->Seconds();
    const double At=FMath::Clamp(Seconds,0.,Duration);
    if(bResume && At<Duration)PlayAudio(true,At);
    else
    {
        StopAudio();
        Playhead=LastPCMTime=FrameSongTime=At;
    }
    if(At<ChartViewStart || At>ChartViewStart+ChartViewLength || (bResume && bChartFollow))
        ChartViewStart=BoundView(At-ChartViewLength*.32,ChartViewLength,Duration);
    UE_LOG(LogTemp,Display,TEXT("JX_CHART seek song=%d time=%.6f playing=%d"),Song,At,bPreview);
}

void AJXWallConcert::AddChartMark(int32 Lane,double Seconds)
{
    if(CityRecordedMarks.Num()>=MaxMarks)return;
    const int64 Sample=FMath::Clamp(FMath::RoundToInt64(Seconds*Track->Rate),int64(0),FrameCount(*Track)-1);
    if(!CheckChartPlacement(Sample,Lane))return;
    RememberChartEdit();
    ChartSelection=CityRecordedMarks.Add({Sample,Lane==1,Lane==2});
    // Manual edits get feedback. Live taps must not add a beat to the recording reference.
    if(!bPreview || bAudioDone)PlayUISound(EJXUISound::Click);
    CityRecorderMessage=FString::Printf(TEXT("新增  %.3f 秒"),double(Sample)/Track->Rate);
    UE_LOG(LogTemp,Display,TEXT("JX_CHART mark song=%d sample=%lld lane=%s"),Song,Sample,ActionName(Lane));
}

void AJXWallConcert::SaveChartRecording(bool bRecoveryOnly)
{
    if(!Track || CityRecordedMarks.IsEmpty() || CityRecordedMarks.Num()>MaxMarks)
    {
        CityRecorderMessage=TEXT("谱面为空或拍点数量超限，未覆盖原谱。");
        return;
    }
    TArray<FCityRecordedMark> Sorted=CityRecordedMarks;
    Sorted.StableSort([](const FCityRecordedMark& A,const FCityRecordedMark& B){return A.Sample<B.Sample;});
    const FString Path=RecordingPath(Song,bPulseHard,PulsePreset,bPlayerCharts,Track.Get());
    const FString Draft=ChartDraftPath(Path);
    FString Payload=FString::Printf(TEXT("%s\t2\t%d\t%d\t%lld\t%s\n%s\n"),Signature,Track->Rate,
        Track->Channels,FrameCount(*Track),*FPaths::GetCleanFilename(ChartWaveName()),Columns);
    for(const FCityRecordedMark& Mark:Sorted)
        Payload+=FString::Printf(TEXT("%lld\t%s\n"),Mark.Sample,ActionName(Mark.Lane()));

    FString Error;
    int32 FailedIndex=INDEX_NONE;
    if(!bRecoveryOnly && (Song!=2 || ValidatePresetMarks(Sorted,Error,&FailedIndex)))
    {
        TArray<FStoredMark> Previous;
        int32 Version=0;
        ReadRecording(*Track,Song,ChartWaveName(),Previous,Version,Error,bPulseHard,PulsePreset,
            bPlayerCharts?EChartSource::Player:EChartSource::Author);
        if(Error.IsEmpty() && WriteRecording(Path,Payload,Error))
        {
            bCityRecorderDirty=bChartDraftOnly=false;
            CityRecorderMessage=FString::Printf(TEXT("%s已保存 %d 点，重新选曲后生效。"),
                bPlayerCharts?TEXT("个人谱"):TEXT(""),Sorted.Num());
            PlayUISound(EJXUISound::Click);
            UE_LOG(LogTemp,Display,TEXT("JX_CHART save song=%d points=%d path=%s"),Song,Sorted.Num(),*Path);
            return;
        }
        if(Error.IsEmpty())Error=TEXT("正式谱写入失败");
    }
    if(Song!=2)
    {
        CityRecorderMessage=Error;
        return;
    }
    if(Sorted.IsValidIndex(FailedIndex))
    {
        const auto& Bad=Sorted[FailedIndex];
        ChartSelection=CityRecordedMarks.IndexOfByPredicate([&](const auto& M)
            {return M.Sample==Bad.Sample && M.Lane()==Bad.Lane();});
        ChartDrag=EChartDrag::None;
        bChartFollow=false;
        const double At=double(Bad.Sample)/Track->Rate;
        SeekChartRecorder(At,false);
        ChartViewStart=BoundView(At-ChartViewLength*.5,ChartViewLength,Track->Seconds());
        UE_LOG(LogTemp,Display,TEXT("JX_CHART conflict selection=%d sample=%lld lane=%d"),ChartSelection,Bad.Sample,Bad.Lane());
    }
    // Preserve the entire edit even if the encounter cannot start with it.
    FString DraftError;
    if(WriteRecording(Draft,Payload,DraftError))
    {
        bCityRecorderDirty=false;
        bChartDraftOnly=true;
        CityRecorderMessage=FString::Printf(TEXT("草稿 %d 拍，未应用。%s"),Sorted.Num(),*Error);
        UE_LOG(LogTemp,Display,TEXT("JX_CHART draft points=%d path=%s reason=%s"),Sorted.Num(),*Draft,*Error);
    }
    else
    {
        bCityRecorderDirty=true;
        CityRecorderMessage=TEXT("未写入草稿，请留在本页检查磁盘。")+DraftError;
        UE_LOG(LogTemp,Warning,TEXT("JX_CHART draft write failed path=%s"),*Draft);
    }
}

void AJXWallConcert::ChartRecorderKey(FKey Key)
{
    if(State!=EState::ChartAuthor || !Track)return;
    const double Duration=Track->Seconds();
    const bool bPlaying=bPreview && !bAudioDone;
    if(Key==EKeys::T || Key==EKeys::R)
    {
        const double Now=FPlatformTime::Seconds();
        if(bCityRecorderDirty && Now>=CityRecorderDiscardWarningUntil)
        {
            CityRecorderDiscardWarningUntil=Now+3.;
            CityRecorderMessage=TEXT("有未保存改动。点保存，或三秒内再点返回放弃草稿。");
            PlayUISound(EJXUISound::Click);
            return;
        }
        CityRecordedMarks.Reset();
        ChartUndo.Reset();
        if(PausedSong)
        {
            ReturnFromChart();
            PlayUISound(EJXUISound::Back);
            return;
        }
        const bool ReturnToPicker=bChartPicker, Personal=bPlayerCharts;
        Menu();
        if(ReturnToPicker)OpenChartPicker(Personal);
        PlayUISound(EJXUISound::Back);
        return;
    }
    CityRecorderDiscardWarningUntil=0.;
    if(Key==EKeys::K)
    {
        SaveChartRecording(false);
        return;
    }
    if(Key==EKeys::Z || Key==EKeys::BackSpace)
    {
        if(!ChartUndo.IsEmpty())
        {
            FChartUndo Edit=ChartUndo.Pop(EAllowShrinking::No);
            CityRecordedMarks=MoveTemp(Edit.Marks);
            ChartSelection=Edit.Selected;
            bCityRecorderDirty=true;
            CityRecorderMessage=TEXT("已撤销。");
            PlayUISound(EJXUISound::Click);
        }
    }
    else if(Key==EKeys::Delete && CityRecordedMarks.IsValidIndex(ChartSelection))
    {
        if(ChartWindow.IsFixed(CityRecordedMarks[ChartSelection].Sample))
        {
            CityRecorderMessage=TEXT("首末手怪由关卡时间设置固定，不能在录谱中删除。");
            return;
        }
        RememberChartEdit();
        CityRecordedMarks.RemoveAt(ChartSelection);
        ChartSelection=INDEX_NONE;
        CityRecorderMessage=TEXT("已删除选中点。");
        PlayUISound(EJXUISound::Click);
        UE_LOG(LogTemp,Display,TEXT("JX_CHART delete song=%d remaining=%d"),Song,CityRecordedMarks.Num());
    }
    else if(Key==EKeys::SpaceBar)
    {
        SeekChartRecorder(Playhead>=Duration?0.:Playhead,!bPlaying);
        PlayUISound(EJXUISound::Click);
    }
    else if(Key==EKeys::J && CityRecordedMarks.IsValidIndex(ChartSelection))
    {
        bChartFollow=true;
        SeekChartRecorder(double(CityRecordedMarks[ChartSelection].Sample)/Track->Rate-1.5,true);
    }
    else if(Key==EKeys::One)AddChartMark(0,Playhead);
    else if(Key==EKeys::Two)AddChartMark(1,Playhead);
    else if(Key==EKeys::Three || Key==EKeys::M)AddChartMark(2,Playhead);
    else if((Key==EKeys::LeftBracket || Key==EKeys::RightBracket) && CityRecordedMarks.IsValidIndex(ChartSelection))
    {
        auto& M=CityRecordedMarks[ChartSelection];
        if(ChartWindow.IsFixed(M.Sample))return;
        const int64 Sample=M.Sample+FMath::RoundToInt64(Track->Rate*(Key==EKeys::LeftBracket?-.005:.005));
        if(Sample<0 || Sample>=FrameCount(*Track) || !CheckChartPlacement(Sample,M.Lane(),ChartSelection))return;
        RememberChartEdit();
        M.Sample=Sample;
        CityRecorderMessage=FString::Printf(TEXT("选中  %.3f 秒"),double(Sample)/Track->Rate);
    }
    else if(Key==EKeys::Home || Key==EKeys::End)SeekChartRecorder(Key==EKeys::Home?0.:Duration,bPlaying);
    else if(Key==EKeys::Left || Key==EKeys::Right)
    {
        const APlayerController* Player=GetWorld()->GetFirstPlayerController();
        const bool bFine=Player && (Player->IsInputKeyDown(EKeys::LeftShift) || Player->IsInputKeyDown(EKeys::RightShift));
        SeekChartRecorder(Playhead+(Key==EKeys::Left?-1.:1.)*(bFine?.25:5.),bPlaying);
    }
    else if(Key==EKeys::Up || Key==EKeys::Down)
    {
        const bool bPrevious=Key==EKeys::Up;
        const int64 At=FMath::RoundToInt64(Playhead*Track->Rate);
        int64 Destination=bPrevious?-1:FrameCount(*Track);
        for(int32 MarkIndex=0;MarkIndex<CityRecordedMarks.Num();++MarkIndex)
        {
            const int64 Sample=CityRecordedMarks[MarkIndex].Sample;
            if((bPrevious && Sample<At && Sample>Destination) || (!bPrevious && Sample>At && Sample<Destination))
            {
                Destination=Sample;
                ChartSelection=MarkIndex;
            }
        }
        if(Destination>=0 && Destination<FrameCount(*Track))SeekChartRecorder(double(Destination)/Track->Rate,bPlaying);
    }
}

void AJXWallConcert::TickChartRecorder(APlayerController& Player)
{
    if(!Track)return;
    int32 W=0,H=0;
    Player.GetViewportSize(W,H);
    if(PLATFORM_ANDROID && UsesGloveAim())
    {
        MouseEdges.Reset();
        W=FJXChartTouch::Width; H=FJXChartTouch::Height;
        FTransform Board;
        auto* HUD=Cast<AJXWallHUD>(Player.GetHUD());
        auto* XR=GEngine?GEngine->XRSystem.Get():nullptr;
        if(!FApp::HasVRFocus() || !HUD || !HUD->GetChartBoard(Board) || !XR ||
            !XR->IsTracking(IXRTrackingSystem::HMDDeviceId))
        {
            ChartTouch.Reset();
            ChartDrag=EChartDrag::None;
            return;
        }
        if(!ChartTouch)ChartTouch=MakeShared<FJXChartTouch>();
        auto& Pad=*ChartTouch;
        Pad.Hover=INDEX_NONE;
        FVector Eye;
        FRotator Look;
        Player.GetPlayerViewPoint(Eye,Look);
        const FTransform TrackingSpace=XR->GetTrackingToWorldTransform();
        for(int32 Side=0;Side<2;++Side)
        {
            JXHandTracking::FSample Hand;
            const bool Valid=JXHandTracking::Sample(this,Side?EControllerHand::Right:EControllerHand::Left,TrackingSpace,Hand);
            const FVector Tip=Valid?Hand.JointLocations[int32(EHandKeypoint::IndexTip)]:FVector::ZeroVector;
            const auto Event=Pad.Step(Side,Board,Eye,Tip,Hand.PinchDistanceCm,Valid,GetWorld()->GetDeltaSeconds());
            using E=FJXChartTouch::EEvent;
            if(Event!=E::Down && Event!=E::Up)continue;
            const int32 Target=FJXChartTouch::Hit(Pad.Point);
            if(Event==E::Down)
            {
                UE_LOG(LogTemp,Display,TEXT("JX_CHART hand=%d action=%d pinch=%d"),Side,Target,int32(Pad.ByPinch));
                if(Target>=FJXChartTouch::Earlier)
                {
                    ChartRecorderKey(Target==FJXChartTouch::Listen?EKeys::J:
                        Target==FJXChartTouch::Earlier?EKeys::LeftBracket:EKeys::RightBracket);
                    continue;
                }
            }
            const bool Primary=Target!=FJXChartTouch::Record || (Side==0 && Playhead>=ChartWindow.BossStart);
            MouseEdges.Add(FMouseEdge{PlatformNow,Primary,Event==E::Down,Pad.Point});
        }
    }
    if(W<=0 || H<=0){MouseEdges.Reset();return;}
    const FJXWallChartLayout Layout(FVector2D(W,H));
    const double Duration=Track->Seconds();
    const FBox2D Timeline=Layout.Timeline();
    const auto MarkAt=[&](FVector2D Point)
    {
        int32 Best=INDEX_NONE;
        double Closest=14.*Layout.Scale;
        for(int32 MarkIndex=CityRecordedMarks.Num()-1;MarkIndex>=0;--MarkIndex)
        {
            const FCityRecordedMark& Mark=CityRecordedMarks[MarkIndex];
            const double Relative=(double(Mark.Sample)/Track->Rate-ChartViewStart)/ChartViewLength;
            if(Relative<0. || Relative>1.)continue;
            const FVector2D Marker(Timeline.Min.X+Timeline.GetSize().X*Relative,Layout.At(0,Layout.LaneY(Mark.Lane())).Y);
            const double Distance=FVector2D::Distance(Point,Marker);
            if(Distance<Closest){Closest=Distance;Best=MarkIndex;}
        }
        return Best;
    };
    const auto MoveDrag=[&](FVector2D Pointer)
    {
        if(ChartDrag==EChartDrag::None)return;
        const double DX=Pointer.X-ChartDragStartX;
        const double DY=Pointer.Y-ChartDragStartY;
        if(ChartDrag==EChartDrag::Timeline)
        {
            ChartViewStart=BoundView(ChartDragViewStart-DX*ChartViewLength/Timeline.GetSize().X,ChartViewLength,Duration);
            return;
        }
        if(!CityRecordedMarks.IsValidIndex(ChartSelection) ||
            (!bChartDragEdited && FVector2D(DX,DY).Size()<(ChartTouch?10.:3.)*Layout.Scale))return;
        if(ChartWindow.IsFixed(ChartDragSample))return;
        const int32 Lane=FMath::Clamp(FMath::RoundToInt((Pointer.Y-Layout.At(0,Layout.LaneY(0)).Y)/(55.*Layout.Scale)),0,2);
        const double Seconds=double(ChartDragSample)/Track->Rate+DX*ChartViewLength/Timeline.GetSize().X;
        const int64 Sample=FMath::Clamp(FMath::RoundToInt64(Seconds*Track->Rate),int64(0),FrameCount(*Track)-1);
        if(!CheckChartPlacement(Sample,Lane,ChartSelection))return;
        if(!bChartDragEdited){RememberChartEdit();bChartDragEdited=true;}
        FCityRecordedMark& Mark=CityRecordedMarks[ChartSelection];
        Mark.Sample=Sample;
        Mark.SetLane(Lane);
        CityRecorderMessage=FString::Printf(TEXT("选中  %.3f 秒"),double(Mark.Sample)/Track->Rate);
    };

    auto ActivateButton=[&](int32 Id)
    {
        using EButton=FJXWallChartLayout::EButton;
        const auto Button=EButton(Id);
        switch(Button)
        {
        case EButton::Play: ChartRecorderKey(EKeys::SpaceBar); break;
        case EButton::Save: ChartRecorderKey(EKeys::K); break;
        case EButton::Exit: ChartRecorderKey(EKeys::T); break;
        case EButton::Undo: ChartRecorderKey(EKeys::Z); break;
        case EButton::Delete: ChartRecorderKey(EKeys::Delete); break;
        case EButton::Restore:
            if(PausedSong)
            {
                RememberChartEdit();
                CityRecordedMarks=ChartSessionStart;
                ChartSelection=INDEX_NONE;
                CityRecorderMessage=TEXT("已恢复进入调谱前的谱面，可撤销。");
            }
            else if(PulsePreset==INDEX_NONE && bPulseHard)
            {
                TArray<FStoredMark> Initial;
                int32 Version=0;
                if(!ReadRecording(*Track,Song,ChartWaveName(),Initial,Version,CityRecorderMessage,true,INDEX_NONE,EChartSource::Factory))break;
                RememberChartEdit();
                CityRecordedMarks.Reset();
                for(const auto& M:Initial)CityRecordedMarks.Add({M.Sample,M.Lane==1,M.Lane==2});
                SyncRecorderMarks();
                CityRecorderMessage=TEXT("已恢复初始困难谱，可撤销。");
            }
            else if(PulsePreset!=INDEX_NONE?MakeCustomChart(false):ReadFixedChart(false))
            {
                RememberChartEdit();
                SeedChartRecorder();
                CityRecorderMessage=TEXT("已恢复自动谱，可撤销。");
                PlayUISound(EJXUISound::Click);
            }
            else CityRecorderMessage=Message;
            break;
        case EButton::ZoomIn:
        case EButton::ZoomOut:
        {
            const double Mid=ChartViewStart+ChartViewLength*.5;
            ChartViewLength=FMath::Clamp(ChartViewLength*(Button==EButton::ZoomIn?.66:1.5),FMath::Min(2.,Duration),Duration);
            ChartViewStart=BoundView(Mid-ChartViewLength*.5,ChartViewLength,Duration);
            bChartFollow=false;
            PlayUISound(EJXUISound::Click);
            break;
        }
        case EButton::Follow:
            bChartFollow=!bChartFollow;
            if(bChartFollow)ChartViewStart=BoundView(Playhead-ChartViewLength*.25,ChartViewLength,Duration);
            PlayUISound(EJXUISound::Click);
            break;
        case EButton::AddBlock:
        case EButton::AddAttack:
        case EButton::AddHeavy:
            AddChartMark(Id-int32(EButton::AddBlock),Playhead);
            break;
        default: break;
        }
    };
    if(WristUI)
    {
        const int32 Pressed=WristUI->Contact(AJXWristUI::EPress::Chart);
        if(Pressed>=0)ActivateButton(Pressed);
        if(State!=EState::ChartAuthor)return;
    }
    const FBox2D Overview=Layout.Overview();
    TArray<FMouseEdge> Edges=MoveTemp(MouseEdges);
    Edges.StableSort([](const FMouseEdge& A,const FMouseEdge& B){return A.Seconds<B.Seconds;});
    for(const FMouseEdge& Edge:Edges)
    {
        if(State!=EState::ChartAuthor)break;
        const FVector2D Pointer=Edge.Pointer;
        if(!Edge.Down)
        {
            if(!Edge.Left)continue;
            if(Pointer.X>=0. && Pointer.Y>=0.)MoveDrag(Pointer);
            if(ChartDrag==EChartDrag::Mark && bChartDragEdited && CityRecordedMarks.IsValidIndex(ChartSelection))
            {
                const FCityRecordedMark& Mark=CityRecordedMarks[ChartSelection];
                UE_LOG(LogTemp,Display,TEXT("JX_CHART move song=%d fromSample=%lld toSample=%lld lane=%s"),
                    Song,ChartDragSample,Mark.Sample,ActionName(Mark.Lane()));
            }
            ChartDrag=EChartDrag::None;
            continue;
        }
        if(Layout.RecordPad().IsInsideOrOn(Pointer))
        {
            if(bPreview && !bAwaitingPCM && !bAudioDone)
            {
                const double Elapsed=PlatformNow-PlatformBefore;
                const double Rate=Elapsed>.00001 && Playhead>SongBefore?(Playhead-SongBefore)/Elapsed:1.;
                AddChartMark(Edge.Left?0:1,Playhead+(FMath::Min(Edge.Seconds,PlatformNow)-PlatformNow)*Rate);
            }
            else CityRecorderMessage=TEXT("先播放，再跟拍录制");
            continue;
        }
        if(!Edge.Left)continue;
        if(Overview.IsInsideOrOn(Pointer))
        {
            bChartFollow=true;
            SeekChartRecorder(Duration*(Pointer.X-Overview.Min.X)/Overview.GetSize().X,bPreview && !bAudioDone);
            continue;
        }
        if(Layout.Box(137,164,815,23).IsInsideOrOn(Pointer))
        {
            SeekChartRecorder(ChartViewStart+ChartViewLength*(Pointer.X-Timeline.Min.X)/Timeline.GetSize().X,bPreview && !bAudioDone);
            continue;
        }
        if(Timeline.IsInsideOrOn(Pointer))
        {
            ChartSelection=MarkAt(Pointer);
            ChartDrag=CityRecordedMarks.IsValidIndex(ChartSelection)?EChartDrag::Mark:EChartDrag::Timeline;
            bChartFollow=false;
            bChartDragEdited=false;
            ChartDragStartX=Pointer.X;
            ChartDragStartY=Pointer.Y;
            ChartDragViewStart=ChartViewStart;
            if(ChartDrag==EChartDrag::Mark)
            {
                ChartDragSample=CityRecordedMarks[ChartSelection].Sample;
                const double At=double(ChartDragSample)/Track->Rate;
                CityRecorderMessage=ChartWindow.IsFixed(ChartDragSample)?
                    FString::Printf(TEXT("选中  %.3f 秒，首末手怪由关卡时间设置固定。"),At):
                    FString::Printf(TEXT("选中  %.3f 秒，拖动可调时间或换轨。"),At);
            }
            continue;
        }
        using EButton=FJXWallChartLayout::EButton;
        for(int32 Id=0;Id<int32(EButton::Count);++Id)
        {
            const EButton Button=EButton(Id);
            if(!Layout.Button(Button).IsInsideOrOn(Pointer))continue;
            if(WristUI && !WristUI->bXR)
                WristUI->RequestPress(AJXWristUI::EPress::Chart,Id,WristUI->ScreenPoint(Player,Layout.Button(Button).GetCenter()));
            else ActivateButton(Id);
            break;
        }
    }
    if(State!=EState::ChartAuthor)return;
    if(ChartTouch && ChartDrag!=EChartDrag::None)
    {
        if(ChartTouch->Owner!=INDEX_NONE)MoveDrag(ChartTouch->Point);
        else ChartDrag=EChartDrag::None;
    }
    else if(ChartDrag!=EChartDrag::None)
    {
        float X,Y;
        if(Player.GetMousePosition(X,Y))MoveDrag(FVector2D(X,Y));
        if(!Player.IsInputKeyDown(EKeys::LeftMouseButton))ChartDrag=EChartDrag::None;
    }
    else if(bChartFollow && bPreview && (Playhead>ChartViewStart+ChartViewLength*.9 || Playhead<ChartViewStart))
        ChartViewStart=BoundView(Playhead-ChartViewLength*.25,ChartViewLength,Duration);
}

bool AJXWallConcert::LoadManualChart(TArray<FNote>& OutNotes,FString& Error)
{
    Error.Reset();
    TArray<FStoredMark> Stored;
    int32 Version=0;
    if(!ReadRecording(*Track,Song,ChartWaveName(),Stored,Version,Error,bPulseHard,PulsePreset,EChartSource::Player))return false;
    TArray<FCityRecordedMark> Marks;
    Marks.Reserve(Stored.Num());
    for(const FStoredMark& Mark:Stored) Marks.Add({Mark.Sample,Mark.Lane==1,Mark.Lane==2});
    CompileManualChart(Marks,Version,OutNotes);
    return true;
}

void AJXWallConcert::CompileManualChart(const TArray<FCityRecordedMark>& Marks,int32 Version,TArray<FNote>& OutNotes)
{
    const double Lead=GuardPerfectLead();
    const double Beat=60./FMath::Clamp(double(Songs[Song].BPM),30.,300.);
    const double Preferred=Beat*FMath::CeilToInt(1.55/Beat);
    const double InterruptReserve=DoubleContactReserve+.04;
    const double PunchSpacing=.40+GoodSeconds+.04;
    const bool bPartition=bPartitionCityHandChart || bPartitionAstralChart;
    const double MinimumBossBeat=bPartition?ChartWindow.BossStart:0.;
    OutNotes.Reset(Marks.Num());
    ManualBeats.Reset(Marks.Num());
    TArray<FCityRecordedMark> Ordered=Marks;
    Ordered.StableSort([](const auto& A,const auto& B){return A.Sample<B.Sample;});
    for(const FCityRecordedMark& Mark:Ordered)
    {
        const int64 InputSample=Version==1 && Mark.Lane()!=1?
            FMath::Max<int64>(0,Mark.Sample-FMath::RoundToInt64(LegacyChartGuardLead*Track->Rate)):Mark.Sample;
        const double Seconds=double(InputSample)/Track->Rate;
        const int32 Lane=Mark.Lane();
        if (bPartition && ChartWindow.IsMob(Seconds) && Lane != 0)
            AstralEyeBeats.Add({Seconds,Lane==2});
        if (Seconds < MinimumBossBeat) continue;
        const FName Id(*FString::Printf(TEXT("Manual_%05d"),ManualBeats.Num()+1));
        ManualBeats.Add({Id,Mark.Sample,Lane,INDEX_NONE,Seconds});
    }
    ManualBeats.StableSort([](const FManualBeat& A,const FManualBeat& B){return A.Time<B.Time;});

    TArray<double> Guards;
    TArray<int32> Punches;
    int32 FirstGuard=INDEX_NONE,FirstRed=INDEX_NONE;
    for(int32 I=0;I<ManualBeats.Num();++I)
    {
        FManualBeat& Mark=ManualBeats[I];
        if(Mark.Lane==0) Guards.Add(Mark.Time);
        if(Mark.Lane==0 && FirstGuard==INDEX_NONE)FirstGuard=I;
        if(Mark.Lane==2)
        {
            if(FirstRed==INDEX_NONE)FirstRed=I;
            continue;
        }
        if(Mark.Lane==1)Punches.Add(I);
        FNote& Note=OutNotes.AddDefaulted_GetRef();
        Note.ManualBeat=I;
        Note.Id=Mark.Id;
        Note.Wall=INDEX_NONE;
        Note.Attack=Mark.Lane==1;
        Note.Lead=Note.Attack?1.40:1.10;
        Note.Time=Note.Attack?Mark.Time:Mark.Time+Lead;
        if(!Note.Attack)Note.DefenseBeat=Mark.Time;
        Mark.Cue=OutNotes.Num()-1;
    }
    const int32 Opening=bPartition?INDEX_NONE:FirstGuard!=INDEX_NONE?FirstGuard:FirstRed;
    struct FChoice { double Target; int32 Punch; };
    struct FPlacement { int32 Mark; FChoice Choice; TArray<FChoice> Options; };
    TArray<FPlacement> Placed;
    const auto PunchTime=[&](int32 I){return ManualBeats[I].Time;};
    for(int32 I=0;I<ManualBeats.Num();++I)
    {
        const FManualBeat& Red=ManualBeats[I];
        if(Red.Lane!=2 || I==Opening)continue;
        TArray<FChoice> Options;
        // Sharing an existing yellow keeps its original single punch and score. A second hand can interrupt.
        for(int32 P=Algo::LowerBoundBy(Punches,Red.Time-3.,PunchTime);
            P<Punches.Num() && Red.Time-PunchTime(Punches[P])>=InterruptReserve;++P)
            Options.Add({PunchTime(Punches[P]),Punches[P]});
        Options.StableSort([&](const FChoice& A,const FChoice& B)
            {return FMath::Abs(Red.Time-A.Target-Preferred)<FMath::Abs(Red.Time-B.Target-Preferred);});

        // Try nearby musical subdivisions when the red has no compatible yellow. Leave both authored
        // actions untouched and reserve time to change posture on either side of a generated attack.
        const double QuarterBeat=Beat*.25;
        const int32 MaxSteps=FMath::Min(48,FMath::FloorToInt(5.50/QuarterBeat));
        const int32 PreferredStep=FMath::RoundToInt(Preferred/QuarterBeat);
        for(int32 Offset=0;Offset<=MaxSteps;++Offset)
        {
            for(int32 Sign:{1,-1})
            {
                if(Sign==-1 && Offset==0)continue;
                const int32 Step=PreferredStep+Sign*Offset;
                if(Step<1 || Step>MaxSteps)continue;
                const double Target=Red.Time-Step*QuarterBeat;
                if(Target<MinimumBossBeat || Red.Time-Target<InterruptReserve)continue;
                const int32 G=Algo::LowerBound(Guards,Target);
                if((G>0 && Target-Guards[G-1]<Lead+ActionSwitchSeconds) ||
                    (Guards.IsValidIndex(G) && Guards[G]-Target<DoubleContactReserve+ActionSwitchSeconds+LegacyGuardPerfectWindow()))continue;
                const int32 P=Algo::LowerBoundBy(Punches,Target,PunchTime);
                if((P>0 && Target-PunchTime(Punches[P-1])<PunchSpacing) ||
                    (Punches.IsValidIndex(P) && PunchTime(Punches[P])-Target<PunchSpacing))continue;
                Options.Add({Target,INDEX_NONE});
            }
        }

        const auto After=[&](double Previous)
        {
            return Options.IndexOfByPredicate([&](const FChoice& A){return A.Target-Previous>=MinimumDoubleCueSpacing;});
        };
        int32 Chosen=After(Placed.IsEmpty()?-100.:Placed.Last().Choice.Target);
        if(Chosen==INDEX_NONE && !Placed.IsEmpty())
        {
            // A previous optional warning may have occupied this red's only usable slot.
            // Reassign only derived opportunities; authored samples and lanes never change.
            FPlacement& Previous=Placed.Last();
            const double Before=Placed.Num()>1?Placed[Placed.Num()-2].Choice.Target:-100.;
            for(const FChoice& Alternative:Previous.Options)
            {
                if(Alternative.Target-Before<MinimumDoubleCueSpacing)continue;
                Chosen=After(Alternative.Target);
                if(Chosen!=INDEX_NONE){Previous.Choice=Alternative;break;}
            }
        }
        if(Chosen!=INDEX_NONE)
        {
            FChoice Selection=Options[Chosen];
            Placed.Add({I,Selection,MoveTemp(Options)});
        }
    }

    int32 Next=0;
    for(int32 I=0;I<ManualBeats.Num();++I)
    {
        FManualBeat& Red=ManualBeats[I];
        if(Red.Lane!=2)continue;
        const FChoice* Choice=Placed.IsValidIndex(Next) && Placed[Next].Mark==I?&Placed[Next++].Choice:nullptr;
        if(!Choice)
        {
            FNote& Note=OutNotes.AddDefaulted_GetRef();
            Note.ManualBeat=I;
            Note.Id=Red.Id;
            Note.Wall=INDEX_NONE;
            Note.bHeavyOnly=Note.bManualHeavy=true;
            Note.Time=Red.Time;
            Note.DefenseBeat=Red.Time;
            Note.Lead=1.10;
            UE_LOG(LogTemp,Display,TEXT("JX_CHART safeHeavy song=%d red=%s target=%.9f reason=%s"),
                Song,*Red.Id.ToString(),Red.Time,I==Opening?TEXT("opening"):TEXT("noPlayableDoubleInPhrase"));
            continue;
        }
        const bool bShared=Choice->Punch!=INDEX_NONE;
        FNote& Attack=bShared?OutNotes[ManualBeats[Choice->Punch].Cue]:OutNotes.AddDefaulted_GetRef();
        if(bShared)Attack.ManualResponseBeat=I;
        else
        {
            Attack.Id=FName(*FString::Printf(TEXT("%s_Double"),*Red.Id.ToString()));
            Attack.ManualBeat=I;
            Attack.Wall=INDEX_NONE;
            Attack.Attack=true;
            Attack.Lead=1.40;
            Attack.Time=Choice->Target;
        }
        Attack.Response=Red.Time;
        Attack.ResponseBeat=Red.Time;
        Attack.ResponseReferenceId=Red.Id.ToString();
        Attack.bManualHeavy=true;
        UE_LOG(LogTemp,Display,TEXT("JX_CHART heavyPair song=%d red=%s defense=%.9f attack=%s target=%.9f synthesized=%d"),
            Song,*Red.Id.ToString(),Red.Time,*Attack.Id.ToString(),Attack.Time,!bShared);
    }
    OutNotes.StableSort([](const FNote& A,const FNote& B){return A.Time<B.Time;});
    for(int32 N=0;N<OutNotes.Num();++N)
    {
        const FNote& Note=OutNotes[N];
        ManualBeats[Note.ManualBeat].Cue=N;
        if(Note.ManualResponseBeat!=INDEX_NONE)ManualBeats[Note.ManualResponseBeat].Cue=N;
    }
    UE_LOG(LogTemp,Display,TEXT("JX_CHART load song=%d marks=%d notes=%d version=%d"),Song,ManualBeats.Num(),OutNotes.Num(),Version);
}
