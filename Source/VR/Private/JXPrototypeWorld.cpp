#include "JXPrototypeWorld.h"
#include "BWBallEmitter.h"
#include "JXPortal.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "UObject/ConstructorHelpers.h"

AJXPrototypeWorld::AJXPrototypeWorld()
{
    PrimaryActorTick.bCanEverTick = false;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    CubeMesh = Cube.Object; CylinderMesh = Cylinder.Object; SphereMesh = Sphere.Object;
    EmitterClass = ABWBallEmitter::StaticClass();
    HubMap = TSoftObjectPtr<UWorld>(FSoftObjectPath(TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorReality.L_JX_OutdoorReality")));
    CityMap = TSoftObjectPtr<UWorld>(FSoftObjectPath(TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorCity.L_JX_OutdoorCity")));
    GroveMap = TSoftObjectPtr<UWorld>(FSoftObjectPath(TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorGrove.L_JX_OutdoorGrove")));
    AstralMap = TSoftObjectPtr<UWorld>(FSoftObjectPath(TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorAstral.L_JX_OutdoorAstral")));
}

void AJXPrototypeWorld::Block(UStaticMesh* Mesh, UMaterialInterface* Material, const FVector& Location, const FVector& Scale, const FRotator& Rotation, bool bCollision)
{
    if (!Mesh) return;
    AActor* Piece = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), Location, Rotation);
    if (!Piece) return;
    UStaticMeshComponent* Visual = NewObject<UStaticMeshComponent>(Piece);
    Piece->SetRootComponent(Visual);
    Visual->SetMobility(EComponentMobility::Movable);
    Visual->SetStaticMesh(Mesh);
    if (Material) Visual->SetMaterial(0, Material);
    Visual->SetWorldTransform(FTransform(Rotation, Location, Scale));
    Visual->SetCollisionProfileName(bCollision ? TEXT("BlockAll") : TEXT("NoCollision"));
    Visual->RegisterComponent();
}

void AJXPrototypeWorld::MakePortal(const FVector& Location, const FVector& Destination, const FLinearColor& Color, const TCHAR* Text, UMaterialInterface* Material, TSoftObjectPtr<UWorld> Map)
{
    const FTransform Transform(FRotator::ZeroRotator, Location);
    AJXPortal* Portal = GetWorld()->SpawnActorDeferred<AJXPortal>(AJXPortal::StaticClass(), Transform);
    if (!Portal) return;
    Portal->Destination = Destination;
    Portal->DestinationMap = Map;
    Portal->PortalColor = Color;
    Portal->PortalLabel = FText::FromString(Text);
    Portal->PortalMaterial = Material;
    Portal->FinishSpawning(Transform);
}

void AJXPrototypeWorld::BeginPlay()
{
    Super::BeginPlay();
    const bool bLegacy = WorldArea == EJXPrototypeArea::LegacyAll;
    const bool bBuildHub = bLegacy || WorldArea == EJXPrototypeArea::Hub;
    if (bBuildHub)
    {
        Block(CubeMesh, HubMaterial, FVector(0,0,-25), FVector(18,15,.5));
        Block(CubeMesh, HubMaterial, FVector(850,0,230), FVector(.5,15,5));
        Block(CubeMesh, HubMaterial, FVector(0,-750,230), FVector(18,.5,5));
        Block(CubeMesh, HubMaterial, FVector(0,750,230), FVector(18,.5,5));
    }
    const FVector Centers[] = { FVector(10000,0,0), FVector(20000,0,0), FVector(30000,0,0) };
    UMaterialInterface* Bases[] = { CityMaterial, GroveMaterial, AstralMaterial };
    UMaterialInterface* Accents[] = { CityAccent, GroveAccent, AstralAccent };
    const TSoftObjectPtr<UWorld> Maps[] = { CityMap, GroveMap, AstralMap };
    const float Intervals[] = { CityFireInterval, GroveFireInterval, AstralFireInterval };
    const float Speeds[] = { CityBallSpeed, GroveBallSpeed, AstralBallSpeed };
    const FLinearColor Colors[] = { FLinearColor(1,.03f,.02f), FLinearColor(1,.55f,.05f), FLinearColor(.07f,.2f,1) };
    const TCHAR* Names[] = { TEXT("INVERTED CITY"), TEXT("PULSE GROVE"), TEXT("ASTRAL CORRIDOR") };
    for (int32 I = 0; I < 3; ++I)
    {
        const bool bBuildWorld = bLegacy || static_cast<int32>(WorldArea) == I + 2;
        if (!bBuildHub && !bBuildWorld) continue;
        const FVector C = bLegacy ? Centers[I] : FVector::ZeroVector;
        if (bBuildHub)
        {
            MakePortal(FVector(650, (I - 1) * 350, 120), Centers[I] + FVector(0,0,96), Colors[I], Names[I], Accents[I], bLegacy ? TSoftObjectPtr<UWorld>() : Maps[I]);
        const float DoorY = (I - 1) * 350.f;
        if (I == 0)
        {
            // Suspended red architectural fragments around the city entrance.
            for (int32 N = 0; N < 6; ++N)
                Block(CubeMesh, Accents[I], FVector(585 - N * 12, DoorY + (N % 2 ? 125 : -125), 45 + 37 * N), FVector(.18,.30,.25), FRotator(10*N,0,15*N), false);
        }
        else if (I == 1)
        {
            // Amber root-like strands, leaving the portal trigger unobstructed.
            for (int32 N = 0; N < 5; ++N)
                Block(CylinderMesh, Accents[I], FVector(590, DoorY + (N - 2) * 60, 35), FVector(.12,.12,1.2), FRotator(20,0,(N-2)*20), false);
        }
        else
        {
            // Blue orbital markers trace a broken ring around the portal.
            for (int32 N = 0; N < 12; ++N)
            {
                const float Angle = 2.f * PI * N / 12.f;
                Block(SphereMesh, Accents[I], FVector(590, DoorY + 125.f * FMath::Cos(Angle), 120.f + 135.f * FMath::Sin(Angle)), FVector(.12), FRotator::ZeroRotator, false);
            }
        }
        }
        if (!bBuildWorld) continue;
        MakePortal(C + FVector(-650,0,120), FVector(0,0,96), Colors[I], TEXT("RETURN"), Accents[I], bLegacy ? TSoftObjectPtr<UWorld>() : HubMap);
        Block(CubeMesh, Bases[I], C + FVector(200,0,-25), FVector(24,18,.5));
        Block(CubeMesh, Bases[I], C + FVector(200,-900,300), FVector(24,.5,6));
        Block(CubeMesh, Bases[I], C + FVector(200,900,300), FVector(24,.5,6));
        // The silhouette and scale differ per world; meshes/materials are editable.
        for (int32 N = 0; N < 5; ++N)
        {
            const float X = 100.f + N * 260.f;
            const float Height = 300.f + (N % 3) * 100.f;
            if (I == 0)
            {
                Block(CubeMesh, Bases[I], C + FVector(X, -670, 650 - Height * .5f), FVector(1.4,1.4,Height/100.f));
                Block(CubeMesh, Accents[I], C + FVector(X, 650, 150 + N * 50), FVector(.3,.8,.3), FRotator(0,0,18.f * N), false);
            }
            else if (I == 1)
            {
                Block(CubeMesh, Bases[I], C + FVector(X, -650, Height*.5f), FVector(1.5,1.5,Height/100.f));
                Block(CylinderMesh, Accents[I], C + FVector(X, 650, 200), FVector(.5,.5,4), FRotator(35,0,N*12), false);
            }
            else
            {
                Block(SphereMesh, Accents[I], C + FVector(X, (N % 2 ? -650 : 650), 200 + 80*N), FVector(.4,.4,.4), FRotator::ZeroRotator, false);
                Block(CylinderMesh, Bases[I], C + FVector(X, -650, 200), FVector(.2,.2,4), FRotator(0,0,45), false);
            }
        }
        if (EmitterClass)
        {
            const FTransform EnemyTransform(FRotator(0,180,0), C + FVector(1150,0,150));
            ABWBallEmitter* Enemy = GetWorld()->SpawnActorDeferred<ABWBallEmitter>(EmitterClass, EnemyTransform);
            if (Enemy)
            {
                Enemy->BallMaterial = Accents[I];
                Enemy->FireInterval = Intervals[I];
                Enemy->IncomingSpeed = Speeds[I];
                Enemy->FinishSpawning(EnemyTransform);
                if (Accents[I]) Enemy->Visual->SetMaterial(0, Accents[I]);
            }
        }
    }
}
