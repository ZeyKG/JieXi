#include "JXRiftSelect.h"
#include "JXFractureRoom.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

void FJXRiftLayout::Arrange(const UJXFractureRoom& Room, int32 Seed, float LocalAngle)
{
    Bounds = FVector(Room.HalfSizeCm,Room.HeightCm);
    Scale = FMath::Min(1.,FMath::Min3(Bounds.X/232.,Bounds.Y/248.,Bounds.Z/285.));
    RelativeSpin = LocalAngle;
    // Keep one route per ID throughout this visit. Randomness never depends
    // on time or drag direction. The two routes share neither slope nor depth.
    FRandomStream Stream(Seed);
    FRandomStream Routes(Seed ^ 0x536A4B);
    const bool bFirstLeft = Routes.FRand() < .5f;
    const double FirstRise = Routes.FRand() < .5f ? 1. : -1.;
    const double Accent = Stream.FRand() < .5f ? -1. : 1.;
    for (int32 I=0; I<Count; ++I)
    {
        const int32 HomePage = I/2;
        const double Side = SlotFor(HomePage,I) == 0 ? -1. : 1.;
        // Pair a steep arch with a longer return along the wall. Randomize
        // the direction of each exit independently of the reading side.
        bVault[I] = (Side<0.) == (HomePage==0 ? bFirstLeft : !bFirstLeft);
        const double BaseAngle = FMath::DegreesToRadians(HomePage==0 ? 30. : -30.);
        const double Vertical = Side*FMath::Sign(BaseAngle);
        Rise[I] = bVault[I] || Routes.FRand() < .67f ? Vertical : -Vertical;
        const double Range = Stream.FRandRange(99.f,117.f);
        const double Depth = Stream.FRandRange(177.f,195.f);
        // Steer away from the equator. Preserve breathing room for the
        // glyphs, without pinning their baseline to the camera.
        const double Tilt = Vertical*(bVault[I] ? Stream.FRandRange(.37f,.61f) : Stream.FRandRange(-.18f,.41f))
            + .045*Accent*FirstRise;
        const double Angle = Tilt + Side*LocalAngle;
        const double Elevation = Angle/(1.+.44*Angle*Angle);
        const double Y = Side*Range*FMath::Cos(Elevation);
        const double Z = Range*FMath::Sin(Elevation);
        Station[I] = FVector(Depth+Side*4.*FMath::Sin(LocalAngle),Y,Core.Z+Z);
        const double Pitch = .91*FMath::Tanh((Tilt*.94+Stream.FRandRange(-.38f,.34f)
            + Side*LocalAngle)/.91);
        const double Lean = Stream.FRandRange(-.27f,.30f);
        Heading[I] = FVector(Lean,Side*FMath::Cos(Pitch),FMath::Sin(Pitch)).GetSafeNormal();
    }
}

void FJXRiftWeave::Create(UJXFractureRoom& Room)
{
    auto* Ribbon = NewObject<UProceduralMeshComponent>(Room.GetOwner(), NAME_None,
        RF_Transient | RF_DuplicateTransient | RF_TextExportTransient);
#if WITH_EDITOR
    const bool bPreview = Room.GetWorld()->WorldType == EWorldType::Editor;
    if (bPreview)
    {
        Ribbon->SetIsVisualizationComponent(true);
        Ribbon->SetHiddenInGame(true);
        Ribbon->ComponentTags.Add(TEXT("JXRoomGenerated"));
    }
#endif
    Ribbon->SetupAttachment(&Room);
    Ribbon->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Ribbon->SetCastShadow(false);
    Ribbon->SetCanEverAffectNavigation(false);
    Ribbon->SetRenderInMainPass(false);
#if PLATFORM_WINDOWS
    Glyphs.Reset(LoadObject<UTexture2D>(nullptr,TEXT("/Game/BetweenWorlds/Materials/RiftGlyphs.RiftGlyphs")));
    Labels.Reset(LoadObject<UTexture2D>(nullptr,TEXT("/Game/BetweenWorlds/UI/BetweenWorlds/T_BWKit_V2Rift.T_BWKit_V2Rift")));
    if (Glyphs.IsValid()) Ribbon->SetRenderInMainPass(false);
#endif
    Ribbon->RegisterComponent();
    Mesh = Ribbon;
    Seed = FMath::Rand();
#if WITH_EDITOR
    FParse::Value(FCommandLine::Get(), TEXT("JXRiftSeed="), Seed);
    if (bPreview) Seed = 813;
    UE_LOG(LogTemp,Display,TEXT("JX_RIFT layout seed %d"),Seed);
#endif
}

// A distinct snapshot keeps the render thread independent of the next gesture.
void FJXRiftWeave::Update(const FJXRiftLayout&, float, float, float)
{
    Surface = MakeShared<FJXRiftSurface>();
    Surface->Glyphs = Glyphs.Get();
    Surface->Labels = Labels.Get();
}
