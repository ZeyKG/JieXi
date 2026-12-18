#include "JXOpeningSession.h"
#include "JXWallConcert.h"
#include "JXGameFont.h"
#include "CanvasItem.h"
#include "HeadMountedDisplayFunctionLibrary.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Components/AudioComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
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

    Phase = EPhase::Film;
    HintFont=JXGameFont::Load();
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

void UJXOpeningSession::Draw(AJXWallHUD& Hud, FVector2D View) const
{
    if (Revealing())
    {
        Hud.ReleaseOpeningStereo();
        Hud.DrawRect(FLinearColor(0,0,0,1.f-FMath::SmoothStep(0.f,RevealTime,Elapsed)),0,0,View.X,View.Y);
        return;
    }
    Hud.DrawRect(FLinearColor::Black,0,0,View.X,View.Y);
    if (!Picture || Picture->GetSurfaceWidth() <= 2 || Picture->GetSurfaceHeight() <= 2 || !Picture->GetResource()) return;
    const float Gain = Phase == EPhase::Skip ? 1.f-FMath::SmoothStep(0.f,SkipFade,Elapsed) : 1.f;
    const bool Stereo=GEngine && GEngine->IsStereoscopic3D();
    const auto Paint = [this,Gain](UCanvas& Canvas, FVector2D Bounds)
    {
        if (Bounds.X<=0. || Bounds.Y<=0.) return;
        const double Width = FMath::Min(Bounds.X, Bounds.Y * 2.);
        const FVector2D Extent(Width,Width*.5);
        Canvas.K2_DrawTexture(Picture,(Bounds-Extent)*.5,Extent,FVector2D::ZeroVector,FVector2D(1.,1.),
            FLinearColor(Gain,Gain,Gain,1.f),BLEND_Opaque);
        // One pass in movie time. The swipe gesture remains available throughout the film.
        constexpr double HintStart=11., HintDuration=2.25;
        if(!HintFont || Phase!=EPhase::Film || Position<HintStart || Position>=HintStart+HintDuration)return;
        const double Phase01=(Position-HintStart)/HintDuration;
        const double S=.88*Width/1440.;
        const float Alpha=float(FMath::SmoothStep(0.,.14,Phase01)*(1.-FMath::SmoothStep(.70,1.,Phase01)));
        const FVector2D Center(Bounds.X*.5,Bounds.Y*.5+Extent.Y*.405);
        // Interpolate across a single surface. Overlapping strips make dark seams,
        // and Canvas lines ignore alpha during the fade.
        const FTexture* White=Canvas.DefaultTexture ? Canvas.DefaultTexture->GetResource() : nullptr;
        if(!White)return;
        FCanvasTriangleItem Batch(Center,Center,Center,White);
        Batch.BlendMode=SE_BLEND_Translucent;
        Batch.TriangleList.Reset(14);
        const auto Quad=[&](FVector2D A,FVector2D B,FVector2D C,FVector2D D,FLinearColor Top,FLinearColor Bottom)
        {
            FCanvasUVTri Face;
            Face.V0_UV=Face.V1_UV=Face.V2_UV=FVector2D(.5,.5);
            Face.V0_Pos=A; Face.V1_Pos=B; Face.V2_Pos=C;
            Face.V0_Color=Face.V1_Color=Top;
            Face.V2_Color=Bottom;
            Batch.TriangleList.Add(Face);
            Face.V1_Pos=C; Face.V2_Pos=D;
            Face.V1_Color=Bottom;
            Batch.TriangleList.Add(Face);
        };
        const FVector2D Base=(Bounds-Extent)*.5+FVector2D(0,Extent.Y);
        const FVector2D Across(Width,0),Top=Base-FVector2D(0,Extent.Y*.23);
        Quad(Top,Top+Across,Base+Across,Base,FLinearColor::Transparent,FLinearColor(0,0,0,.88f*Alpha));
        const FVector2D Arrow=Center-FVector2D((106.+48.*FMath::SmoothStep(.08,.78,Phase01))*S,0);
        for(int32 I=0;I<3;++I)
        {
            const FVector2D Tip=Arrow+FVector2D(12.*I*S,0);
            const FLinearColor Tint(.43f,.79f,1.f,Alpha*(1.f-.23f*I));
            for(double Sign : {-1.,1.})
            {
                const FVector2D End=Tip+FVector2D(9.*S,Sign*9.*S);
                const FVector2D Edge(3.5*S,0.);
                Quad(Tip,Tip+Edge,End+Edge,End,Tint,Tint);
            }
        }
        Canvas.DrawItem(Batch);
        const FLinearColor Ink(.74f,.90f,1.f,Alpha);
        FCanvasTextItem Label(Center+FVector2D(38*S,0),FText::FromString(TEXT("向左滑动跳过")),
            FSlateFontInfo(HintFont,26*S),Ink);
        Label.bCentreX=Label.bCentreY=true;
        Label.EnableShadow(FLinearColor(0,0,0,.78f*Alpha));
        Canvas.DrawItem(Label);
        Label.Position.X+=.65;
        Canvas.DrawItem(Label);
    };
    if (Stereo && Hud.DrawOpeningStereo(nullptr, Paint)) return;
    Paint(*Hud.WallCanvas(),View);
}

