#include "JXMobileArena.h"
#include "Components/InstancedStaticMeshComponent.h"

AJXArenaBlock::AJXArenaBlock()
{
    PrimaryActorTick.bCanEverTick = false;
    Buildings = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Buildings"));
    SetRootComponent(Buildings);
    Buildings->SetMobility(EComponentMobility::Static);
    Buildings->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Buildings->SetGenerateOverlapEvents(false);
    Buildings->SetCanEverAffectNavigation(false);
}
