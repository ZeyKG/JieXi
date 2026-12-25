#include "JXAstralEyeSky.h"
#include "JXFractureRoom.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

AJXAstralEyeSky::AJXAstralEyeSky()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("SkyOrigin")));
    SkyMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SkyShell"));
    SkyMesh->SetupAttachment(RootComponent);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    SkyMesh->SetStaticMesh(Sphere.Object);
    SkyMesh->SetRelativeScale3D(FVector(900.));
    SkyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SkyMesh->SetGenerateOverlapEvents(false);
    SkyMesh->SetCanEverAffectNavigation(false);
    SkyMesh->SetCastShadow(false);
    SkyMesh->SetTranslucentSortPriority(-100);
    SkyMesh->bVisibleInReflectionCaptures = false;
    SkyMesh->bVisibleInRealTimeSkyCaptures = false;
    SkyMesh->SetHiddenInGame(true);
}

void AJXAstralEyeSky::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    SkyMesh->SetMaterial(0, SkyMaterial);
    SkyMesh->SetVisibility(SkyMaterial != nullptr);
}

void AJXAstralEyeSky::StartRound(const FVector& EyePosition, float InitialYaw, UJXFractureRoom* Room)
{
    HideForRound();
    if (!SkyMaterial) return;
    const FRotator Heading(0., InitialYaw, 0.);
    SetActorLocationAndRotation(EyePosition, Heading);
    if (!SkyInstance) SkyInstance = SkyMesh->CreateDynamicMaterialInstance(0, SkyMaterial);
    if (!SkyInstance) return;
    if (const ULevel* Level = GetLevel())
    {
        static const FName NightDome(TEXT("MI_S2_AstralNight"));
        static const FName PreviewDome(TEXT("M_JX_OutdoorSky_Reality"));
        for (AActor* Actor : Level->Actors)
        {
            if (!IsValid(Actor) || Actor == this || Actor->IsHidden()) continue;
            const UStaticMeshComponent* Mesh = Actor->FindComponentByClass<UStaticMeshComponent>();
            const UMaterialInterface* Material = Mesh ? Mesh->GetMaterial(0) : nullptr;
            if (!Material || (Material->GetFName() != NightDome && Material->GetFName() != PreviewDome)) continue;
            SuppressedBackdrops.Add(Actor);
            Actor->SetActorHiddenInGame(true);
        }
    }
    const FVector Forward = Heading.Vector();
    const FLinearColor Aim(Forward.X, Forward.Y, 0.f, 1.f);
    SkyInstance->SetVectorParameterValue(TEXT("EyeForward"), Aim);
    SkyInstance->SetScalarParameterValue(TEXT("SkyOpacity"), 1.f);
    if (Room && CanopyWallMaterial)
    {
        UMaterialInstanceDynamic* Projection = UMaterialInstanceDynamic::Create(CanopyWallMaterial, this);
        if (Room->SetBarrierProjection(Projection, true))
        {
            WallInstance = Projection;
            ProjectedRoom = Room;
            Projection->SetVectorParameterValue(TEXT("SkyOrigin"), FLinearColor(EyePosition.X, EyePosition.Y, EyePosition.Z, 1.f));
            Projection->SetVectorParameterValue(TEXT("EyeForward"), Aim);
            float Tempo = 95.f;
            SkyInstance->GetScalarParameterValue(FMaterialParameterInfo(TEXT("TempoBPM")), Tempo);
            Projection->SetScalarParameterValue(TEXT("TempoBPM"), Tempo);
            Projection->SetScalarParameterValue(TEXT("SkyOpacity"), 1.f);
        }
    }
    SkyMesh->SetVisibility(true);
    SkyMesh->SetHiddenInGame(false);
    SetSongTime(0.);
}

void AJXAstralEyeSky::SetSongTime(double Seconds)
{
    if (!SkyInstance || SkyMesh->bHiddenInGame) return;
    const float SongSeconds = FMath::Max(0.f, static_cast<float>(Seconds));
    SkyInstance->SetScalarParameterValue(TEXT("SongSeconds"), SongSeconds);
    if (WallInstance)
        WallInstance->SetScalarParameterValue(TEXT("SongSeconds"), SongSeconds);
}

void AJXAstralEyeSky::HideForRound()
{
    SkyMesh->SetHiddenInGame(true);
    if (UJXFractureRoom* Room = ProjectedRoom.Get())
        Room->SetBarrierProjection(WallInstance, false);
    ProjectedRoom.Reset();
    WallInstance = nullptr;
    for (const auto& Backdrop : SuppressedBackdrops)
        if (AActor* Actor = Backdrop.Get()) Actor->SetActorHiddenInGame(false);
    SuppressedBackdrops.Reset();
}

void AJXAstralEyeSky::EndPlay(const EEndPlayReason::Type Reason)
{
    HideForRound();
    Super::EndPlay(Reason);
}
