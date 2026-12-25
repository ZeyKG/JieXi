#include "JXMRScene.h"

#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/Level.h"
#include "Engine/Light.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "JXPortal.h"

namespace
{
    bool KeepInHub(const AActor& Actor)
    {
        if (Actor.ActorHasTag(TEXT("JX_MRKeep")) || Actor.ActorHasTag(TEXT("JX_PreviewCity")) ||
            Actor.ActorHasTag(TEXT("JX_PreviewAstral")) || Actor.ActorHasTag(TEXT("JX_PreviewGrove")) ||
            Actor.ActorHasTag(TEXT("JX_PreviewReality")) || Actor.IsA<ALight>() || Actor.IsA<ASkyLight>())
            return true;
        for (const AActor* Parent = &Actor; Parent; Parent = Parent->GetAttachParentActor())
            if (Parent->IsA<AJXPortal>()) return true;
        return false;
    }
}

void FJXMRScene::Update(ULevel* HubLevel)
{
    if (ConfiguredLevel.Get() == HubLevel && HubLevel) return;
    Restore();
    if (!IsValid(HubLevel)) return;
    ConfiguredLevel = HubLevel;

    for (AActor* Actor : HubLevel->Actors)
    {
        if (!IsValid(Actor) || Actor->IsHidden() || KeepInHub(*Actor)) continue;
        if (APostProcessVolume* Volume = Cast<APostProcessVolume>(Actor))
        {
            if (Volume->bEnabled)
            {
                Volume->bEnabled = false;
                DisabledPostProcess.Add(Volume);
            }
            continue;
        }
        HideComponent(Actor->FindComponentByClass<USkyAtmosphereComponent>());
        HideComponent(Actor->FindComponentByClass<UVolumetricCloudComponent>());
        HideComponent(Actor->FindComponentByClass<UExponentialHeightFogComponent>());
        Actor->SetActorHiddenInGame(true);
        HiddenActors.Add(Actor);
    }
    UE_LOG(LogTemp, Display, TEXT("JX MR: reality camera layer, %d virtual hub actors hidden"), HiddenActors.Num());
}

void FJXMRScene::Restore()
{
    for (const auto& Entry : HiddenActors)
        if (AActor* Actor = Entry.Get()) Actor->SetActorHiddenInGame(false);
    for (const auto& Entry : HiddenComponents)
        if (USceneComponent* Component = Entry.Get()) Component->SetVisibility(true);
    for (const auto& Entry : DisabledPostProcess)
        if (APostProcessVolume* Volume = Entry.Get()) Volume->bEnabled = true;
    HiddenActors.Reset();
    HiddenComponents.Reset();
    DisabledPostProcess.Reset();
    ConfiguredLevel.Reset();
}

void FJXMRScene::HideComponent(USceneComponent* Component)
{
    if (!Component || !Component->IsVisible()) return;
    Component->SetVisibility(false);
    HiddenComponents.Add(Component);
}
