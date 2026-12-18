#include "JXRealityWorldManager.h"
#include "BWBallEmitter.h"
#include "BWEnergyBall.h"
#include "Components/LightComponent.h"
#include "Engine/PostProcessVolume.h"
#include "EngineUtils.h"

AJXRealityWorldManager::AJXRealityWorldManager()
{
    PrimaryActorTick.bCanEverTick = false;
}

void AJXRealityWorldManager::BeginPlay()
{
    Super::BeginPlay();
    for (TActorIterator<AActor> It(GetWorld()); It; ++It)
    {
        AActor* Actor = *It;
        if (Actor == this) continue;
        EJXPrototypeArea Area = EJXPrototypeArea::Hub;
        if (Actor->ActorHasTag(CityActorTag)) Area = EJXPrototypeArea::City;
        else if (Actor->ActorHasTag(GroveActorTag)) Area = EJXPrototypeArea::Grove;
        else if (Actor->ActorHasTag(AstralActorTag)) Area = EJXPrototypeArea::Astral;
        else continue;
        FThemeActor& Item = ThemeActors.AddDefaulted_GetRef();
        Item.Actor = Actor;
        Item.Theme = Area;
        Item.bOriginallyHidden = Actor->IsHidden();
        Item.bOriginallyCollidable = Actor->GetActorEnableCollision();
        if (const APostProcessVolume* Volume = Cast<APostProcessVolume>(Actor)) Item.bOriginallyPostProcessEnabled = Volume->bEnabled;
        TArray<ULightComponent*> Lights;
        Actor->GetComponents<ULightComponent>(Lights);
        for (ULightComponent* Light : Lights)
        {
            if (!Light) continue;
            FThemeLight& LightState = Item.Lights.AddDefaulted_GetRef();
            LightState.Component = Light;
            LightState.bOriginallyVisible = Light->GetVisibleFlag();
        }
    }
    if (InitialTheme != EJXPrototypeArea::Hub && InitialTheme != EJXPrototypeArea::City && InitialTheme != EJXPrototypeArea::Grove && InitialTheme != EJXPrototypeArea::Astral)
        InitialTheme = EJXPrototypeArea::Hub;
    CurrentTheme = InitialTheme;
    ApplyTheme(CurrentTheme);
}

void AJXRealityWorldManager::ApplyTheme(EJXPrototypeArea Theme)
{
    for (const FThemeActor& Item : ThemeActors)
    {
        AActor* Actor = Item.Actor.Get();
        if (!Actor) continue;
        const bool bActive = Item.Theme == Theme;
        Actor->SetActorHiddenInGame(!bActive || Item.bOriginallyHidden);
        Actor->SetActorEnableCollision(bActive && Item.bOriginallyCollidable);
        if (ABWBallEmitter* Enemy = Cast<ABWBallEmitter>(Actor)) Enemy->SetThemeActive(bActive);
        if (APostProcessVolume* Volume = Cast<APostProcessVolume>(Actor)) Volume->bEnabled = bActive && Item.bOriginallyPostProcessEnabled;
        for (const FThemeLight& ItemLight : Item.Lights)
            if (ULightComponent* Light = ItemLight.Component.Get()) Light->SetVisibility(bActive && ItemLight.bOriginallyVisible);
    }
}

bool AJXRealityWorldManager::SetTheme(EJXPrototypeArea Theme)
{
    if (Theme != EJXPrototypeArea::Hub && Theme != EJXPrototypeArea::City && Theme != EJXPrototypeArea::Grove && Theme != EJXPrototypeArea::Astral) return false;
    if (Theme == CurrentTheme) return true;
    const EJXPrototypeArea Previous = CurrentTheme;
    CurrentTheme = Theme;
    if (bClearBallsOnThemeChange)
        for (TActorIterator<ABWEnergyBall> It(GetWorld()); It; ++It) It->Destroy();
    ApplyTheme(Theme);
    OnThemeChanged.Broadcast(Previous, Theme);
    return true;
}

void AJXRealityWorldManager::CrossPortal(EJXPrototypeArea PortalTheme)
{
    if (PortalTheme != EJXPrototypeArea::City && PortalTheme != EJXPrototypeArea::Grove && PortalTheme != EJXPrototypeArea::Astral) return;
    SetTheme(CurrentTheme == PortalTheme ? EJXPrototypeArea::Hub : PortalTheme);
}
