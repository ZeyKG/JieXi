#include "JXOpeningSession.h"
#include "JXWallConcert.h"
#include "WristUI/KitPaint.h"
#include "CanvasItem.h"
#include "HeadMountedDisplayFunctionLibrary.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Components/AudioComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "CanvasTypes.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "MediaPlayer.h"
#include "MediaSoundComponent.h"
#include "MediaTexture.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Sound/SoundBase.h"

namespace
{
    constexpr float SkipFade = .72f;
    constexpr float RevealTime = 1.35f;
    constexpr float MusicLead = 3.2f;
}

void UJXOpeningSession::Begin(AJXWallConcert& Room)
{
    End();
    if (USoundBase* Score = LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/UI/JieXi/S_JX_Menu_DOX.S_JX_Menu_DOX")))
    {
        Lobby = NewObject<UAudioComponent>(&Room);
        Lobby->bAutoActivate = false;
        Lobby->bAllowSpatialization = false;
        Lobby->bIsUISound = true;
        Lobby->SetSound(Score);
        Lobby->RegisterComponent();
    }

    const bool bReturning = bSeen;
    bSeen = true;
    if (bReturning || FParse::Param(FCommandLine::Get(),TEXT("JXSkipOpening")))
    {
        SetLobby(true, 1.65f);
        return;
    }

    CaptionFont = LoadObject<UFont>(nullptr, TEXT("/Game/BetweenWorlds/UI/Type/F_JieXi.F_JieXi"));
    if (!ensureMsgf(CaptionFont, TEXT("Missing film typeface F_JieXi"))) CaptionFont = JXGameFont::Load();
    Phase = EPhase::Film;
    Swipes[0]=Swipes[1]=FJXFilmSwipe{};
    Position = Elapsed = Stall = 0.f;
    bEnded = false;
    Player = NewObject<UMediaPlayer>(this);
    Player->PlayOnOpen = true;
#if PLATFORM_WINDOWS || PLATFORM_ANDROID
    Player->SetDesiredPlayerName(TEXT("ElectraPlayer"));
#endif
    Player->OnEndReached.AddDynamic(this, &UJXOpeningSession::OnFilmEnd);
    Picture = NewObject<UMediaTexture>(this);
    Picture->NewStyleOutput = true;
    Picture->SetMediaPlayer(Player);
    Picture->UpdateResource();

    Soundtrack = NewObject<UMediaSoundComponent>(&Room);
    Soundtrack->bAutoActivate = false;
    Soundtrack->bAllowSpatialization = false;
    Soundtrack->bIsUISound = true;
    Soundtrack->RegisterComponent();
    Soundtrack->SetMediaPlayer(Player);
    Soundtrack->Start();

    const TCHAR* Movie=PLATFORM_ANDROID ? TEXT("Movies/JX_MobileFilm.mp4") : TEXT("Movies/JX_NextSecond.mp4");
    const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / Movie);
    UE_LOG(LogTemp, Display, TEXT("JX_INTRO opening %s"), *File);
    if (!Player->OpenFile(File)) Reveal(TEXT("open failed"));
}

void UJXOpeningSession::OnFilmEnd()
{
    // The callback can run from inside a media tick. Close on the room's tick.
    bEnded = true;
}

void UJXOpeningSession::SetLobby(bool bAudible, float Seconds)
{
    if (!Lobby || bLobbyRequested == bAudible) return;
    bLobbyRequested = bAudible;
    if (bAudible)
        Lobby->FadeIn(Seconds, 1.f, 0.f, EAudioFaderCurve::Sin);
    else
        Lobby->FadeOut(Seconds, 0.f, EAudioFaderCurve::Sin);
    UE_LOG(LogTemp,Display,TEXT("JX_LOBBY DOX %s fade=%.2f film=%.3f world=%.3f"),
        bAudible ? TEXT("enter") : TEXT("exit"), Seconds, Position, Lobby->GetWorld()->GetTimeSeconds());
}

void UJXOpeningSession::ReleaseFilm()
{
    if (Soundtrack)
    {
        Soundtrack->Stop();
        Soundtrack->SetMediaPlayer(nullptr);
        Soundtrack->DestroyComponent();
        Soundtrack = nullptr;
    }
    CaptionFont = nullptr;
    if (Picture) Picture->SetMediaPlayer(nullptr);
    Picture = nullptr;
    if (Player)
    {
        Player->OnEndReached.RemoveDynamic(this, &UJXOpeningSession::OnFilmEnd);
        Player->Close();
        Player = nullptr;
    }
}

void UJXOpeningSession::End()
{
    ReleaseFilm();
    if (Lobby)
    {
        Lobby->Stop();
        Lobby->DestroyComponent();
        Lobby = nullptr;
    }
    bLobbyRequested = false;
    Phase = EPhase::Lobby;
}

void UJXOpeningSession::Reveal(const TCHAR* Reason)
{
    UE_LOG(LogTemp,Display,TEXT("JX_INTRO reveal reason=%s last=%.3f seconds=%.2f"), Reason, Position, Elapsed);
    ReleaseFilm();
    SetLobby(true, 1.65f);
    Phase = EPhase::Reveal;
    Elapsed = 0.f;
}

bool FJXFilmSwipe::Sample(const FVector& Palm,const FVector& ViewRight,double Now,double UnitsPerMetre)
{
    const double Dt=Now-LastTime;
    const bool Reset=StartTime<0. || Dt<=0. || Dt>.12 || Now-StartTime>.58 ||
        FVector::Dist(Palm,Last)>UnitsPerMetre*(.035+4.*Dt) ||
        (Palm-Start).Dot(Right)>0. || Right.Dot(ViewRight)<.85;
    if(Reset)
    {
        Start=Palm;
        StartTime=Now;
        Right=ViewRight;
    }
    Last=Palm;
    LastTime=Now;
    const FVector Delta=(Palm-Start)/UnitsPerMetre;
    const double Left=-Delta.Dot(Right);
    return Now-StartTime>=.08 && Left>=.18 && (Delta+Right*Left).Size()<=Left*.68;
}

bool UJXOpeningSession::SwipeToSkip(APlayerController& Viewer)
{
    if(Phase!=EPhase::Film || !UHeadMountedDisplayFunctionLibrary::IsHeadMountedDisplayEnabled())return false;
    FVector Eye;
    FRotator Look;
    Viewer.GetPlayerViewPoint(Eye,Look);
    const FVector Right=Look.Quaternion().GetRightVector();
    const double Units=UHeadMountedDisplayFunctionLibrary::GetWorldToMetersScale(&Viewer);
    if(!FApp::HasVRFocus() || Units<=0.)
    {
        Swipes[0]=Swipes[1]=FJXFilmSwipe{};
        return false;
    }
    for(int32 Side=0; Side<2; ++Side)
    {
        FXRHandTrackingState Hand;
        UHeadMountedDisplayFunctionLibrary::GetHandTrackingState(&Viewer,EXRSpaceType::UnrealWorldSpace,
            Side?EControllerHand::Right:EControllerHand::Left,Hand);
        const int32 Index=int32(EHandKeypoint::Palm);
        if(!Hand.bValid || Hand.TrackingStatus!=ETrackingStatus::Tracked ||
            !Hand.HandKeyLocations.IsValidIndex(Index) || Hand.HandKeyLocations[Index].ContainsNaN() ||
            (Hand.HandKeyLocations[Index]-Eye).Dot(Look.Vector())<.10*Units)
        {
            Swipes[Side]=FJXFilmSwipe{};
            continue;
        }
        if(Swipes[Side].Sample(Hand.HandKeyLocations[Index],Right,FPlatformTime::Seconds(),Units))
        {
            UE_LOG(LogTemp,Display,TEXT("JX_INTRO left swipe hand=%d time=%.3f"),Side,Position);
            return true;
        }
    }
    return false;
}

void UJXOpeningSession::Advance(float Dt, bool bSkip)
{
    Elapsed += Dt;
    if (Phase == EPhase::Reveal)
    {
        if (Elapsed >= RevealTime)
        {
            Phase = EPhase::Lobby;
            UE_LOG(LogTemp,Display,TEXT("JX_INTRO room ready music=%d"), Lobby && Lobby->IsPlaying());
        }
        return;
    }
    if (Phase == EPhase::Skip)
    {
        if (Elapsed >= SkipFade) Reveal(TEXT("skip"));
        return;
    }
    if (!Player) return;
    if (bEnded) { Reveal(TEXT("complete")); return; }
    if (Player->HasError()) { Reveal(TEXT("decoder failed")); return; }
    if (bSkip)
    {
        Phase = EPhase::Skip;
        Elapsed = 0.f;
        Soundtrack->FadeOut(SkipFade, 0.f, EAudioFaderCurve::Sin);
        SetLobby(true, 1.25f);
        return;
    }

    // Media time, not world time, keeps the dissolve aligned during slow starts.
    const double Now = Player->GetTime().GetTotalSeconds();
    if (Now > Position)
    {
        if (Position == 0.)
            UE_LOG(LogTemp,Display,TEXT("JX_INTRO playing player=%s duration=%.3f"),
                *Player->GetPlayerName().ToString(), Player->GetDuration().GetTotalSeconds());
        Position = Now;
        Stall = 0.f;
    }
    else Stall += Dt;
    if (Stall > 6.f || (Position > 3. && Picture->GetSurfaceWidth() <= 2))
    {
        Reveal(TEXT("media stalled"));
        return;
    }
    const double Duration = Player->GetDuration().GetTotalSeconds();
    if (Duration > MusicLead && Duration - Position <= MusicLead)
    {
        // Keep the clock strike audible. The film has its own authored release.
        SetLobby(true, MusicLead);
        if (!Player->IsPlaying() && Stall > .25f && Duration - Position < .15)
            Reveal(TEXT("last frame"));
    }
}

namespace
{
    // Cues from the V5 master. Media position keeps text aligned across slow
    // decoder startup, frame drops and the 30/60 fps versions of the film.
    struct FFilmCue
    {
        double Start, End;
        const TCHAR* Text;
    };
    constexpr FFilmCue FilmCues[] =
    {
        {0.27, 3.41, TEXT("三个世界，各自走着自己的时间。")},
        {3.57, 5.91, TEXT("同一刻，它们一齐坠向毁灭。")},
        {6.07, 9.41, TEXT("三位守护者做了同一个决定。")},
        {9.57, 12.41, TEXT("把时间停在毁灭前的最后一秒。")},
        {12.57, 15.91, TEXT("人们活了下来。灾难也留在了那一秒里。")},
        {16.07, 18.91, TEXT("那一秒不堪重负，裂开了一道缝。")},
        {19.07, 21.91, TEXT("这道「界隙」，开在了你家的墙上。")},
        {22.07, 25.91, TEXT("一滴水悬在半空，迟迟没有落地。")},
        {26.07, 28.91, TEXT("再不打破封印，你的世界也会停住。")},
        {29.07, 31.41, TEXT("你刚砸开墙，就听见一声「住手！」")},
        {31.57, 35.41, TEXT("「我一松手，整座城都会掉下去。」")},
        {35.57, 39.41, TEXT("原来，守护者也困在了那一秒里。")},
        {39.57, 42.91, TEXT("在墙的这一边，你的时间还在走。")},
        {43.07, 46.41, TEXT("你能借他一首歌的时间。")},
        {46.57, 49.91, TEXT("拳套把封住的那一秒慢慢拉长。")},
        {50.07, 52.91, TEXT("原本同时落下的冲击，被拆进每一拍。")},
        {53.07, 56.91, TEXT("这一次，你和他一起接住。")},
        {57.06, 59.58, TEXT("让两个世界，都有下一秒。")},
    };

    constexpr float FilmWidth = 1920.f;
    constexpr float FilmHeight = 960.f;
    constexpr float CaptionHeight = 96.f;
    constexpr double CaptionY = FilmHeight + CaptionHeight * .5;
    constexpr double CaptionFadeIn = .50;
    constexpr double CaptionFadeOut = .60;

    void FilmText(const BWKit::FHUDPaint& D, UFont* Font, const TCHAR* Text, double X,
                  float Points, FLinearColor Ink)
    {
        if (Ink.A <= 0.f) return;
        FSlateFontInfo Face(Font, FMath::Max(9.f, Points * D.Zoom), TEXT("Regular"));
        Face.LetterSpacing = 35;
        const FVector2D Center = D.Origin + FVector2D(X, CaptionY) * D.Zoom;
        FCanvasTextItem Label(Center.RoundToVector(), FText::FromString(Text), Face, Ink);
        Label.bCentreX = Label.bCentreY = true;
        Label.bDontCorrectStereoscopic = true;
        Label.EnableShadow(BWKit::Color(0x171521), FVector2D(0., FMath::Max(1.f, 1.6f * D.Zoom)));
        D.Target.DrawItem(Label);
    }

    void FilmSkipHint(const BWKit::FHUDPaint& D, UFont* Font, double T, float A)
    {
        FilmText(D, Font, TEXT("左滑跳过"), 1596., 22.f, BWKit::Color(0xF0EAFF, A));

        // Only the arrows move along the subtitle baseline.
        const double Lead = 1496. - 14. * FMath::SmoothStep(.12, .76, T);
        for (int32 I = 0; I < 2; ++I)
        {
            const FVector2D Tip = D.Origin + FVector2D(Lead + 13. * I, CaptionY) * D.Zoom;
            const float Stroke = FMath::Max(1.5f, 3.4f * D.Zoom);
            const FLinearColor Tint = BWKit::Color(I ? 0xB69BFF : 0xE1D7FF, A * (I ? .78f : 1.f));
            for (float Sign : {-1.f, 1.f})
            {
                FCanvasTileItem Arm(Tip - FVector2D(0., Stroke * .5), FVector2D(14. * D.Zoom, Stroke), Tint);
                Arm.PivotPoint = FVector2D(0., .5);
                Arm.Rotation = FRotator(0., Sign * 45., 0.);
                Arm.BlendMode = D.bWriteAlpha ? SE_BLEND_AlphaBlend : SE_BLEND_Translucent;
                D.Target.DrawItem(Arm);
            }
        }
    }
}

void UJXOpeningSession::Draw(AJXWallHUD& Hud, FVector2D View) const
{
    const bool Stereo = GEngine && GEngine->IsStereoscopic3D();
    const bool Ready = Picture && Picture->GetSurfaceWidth() > 2 && Picture->GetSurfaceHeight() > 2 && Picture->GetResource();
    if (!Ready || Revealing())
    {
        // No placeholder while buffering, and no retained quad after playback.
        Hud.ReleaseOpeningStereo();
        return;
    }

    const auto Paint = [&](UCanvas& Canvas, FVector2D Bounds)
    {
        if (Bounds.X <= 0. || Bounds.Y <= 0. || !Canvas.Canvas) return;
        const bool Panel = &Canvas != Hud.WallCanvas();
        BWKit::FHUDPaint D(Hud, Canvas, Bounds, Panel);
        const FVector2D Layout(FilmWidth, FilmHeight + CaptionHeight);
        D.Zoom = float(FMath::Min(Bounds.X / Layout.X, Bounds.Y / Layout.Y)) * (Panel ? 1.f : .90f);
        D.Origin = (Bounds - Layout * D.Zoom) * .5;
        // Keep a small top margin even in a height-limited desktop viewport.
        if (!Panel) D.Origin.Y -= 52. * D.Zoom;
        const float Gain = Phase == EPhase::Skip ? 1.f - FMath::SmoothStep(0.f, SkipFade, Elapsed) : 1.f;
        const float Alpha = Gain * float(FMath::SmoothStep(.03, .36, Position) * (1. - FMath::SmoothStep(59.58, 60., Position)));
        FCanvasTileItem Film(D.Origin, Picture->GetResource(), FVector2D(FilmWidth, FilmHeight) * D.Zoom,
                             FLinearColor::White.CopyWithNewOpacity(Alpha));
        Film.BlendMode = Panel ? SE_BLEND_AlphaBlend : SE_BLEND_Translucent;
        Canvas.DrawItem(Film);
        if (!CaptionFont) return;

        const bool PreviousAlpha = Canvas.Canvas->IsWriteDestinationAlphaSet();
        if (Panel) Canvas.Canvas->SetWriteDestinationAlpha(true);
        // Extend below the entire film, including the skip hint. Keep the
        // strip steady between cues and fade it with the swipe transition.
        D.Rule(0.f, FilmHeight, FilmWidth, CaptionHeight, FLinearColor::Black.CopyWithNewOpacity(Gain));
        for (const FFilmCue& Cue : FilmCues)
        {
            if (Position < Cue.Start) break;
            if (Position >= Cue.End) continue;
            const double In = FMath::SmoothStep(Cue.Start, Cue.Start + CaptionFadeIn, Position);
            const double Out = FMath::SmoothStep(Cue.End - CaptionFadeOut, Cue.End, Position);
            const float Opacity = Gain * float(In * (1. - Out));
            FilmText(D, CaptionFont, Cue.Text, 960., 32.f, BWKit::White(Opacity));
            break;
        }
        // Keep the skip affordance through subtitle gaps and the last frame.
        FilmSkipHint(D, CaptionFont, FMath::Frac(Position * .50), Gain);
        if (Panel) Canvas.Canvas->SetWriteDestinationAlpha(PreviousAlpha);
    };
    if (Stereo && Hud.DrawOpeningStereo(nullptr, Paint)) return;
    if (UCanvas* Screen = Hud.WallCanvas()) Paint(*Screen, View);
}
