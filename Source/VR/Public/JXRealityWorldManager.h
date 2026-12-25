#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXPrototypeWorld.h"
#include "JXRealityWorldManager.generated.h"

class ULightComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FJXRealityThemeChanged, EJXPrototypeArea, PreviousTheme, EJXPrototypeArea, CurrentTheme);

/** Single-player in-place world appearance coordinator. Untagged room actors remain present. */
UCLASS(Blueprintable)
class VR_API AJXRealityWorldManager : public AActor
{
    GENERATED_BODY()
public:
    AJXRealityWorldManager();
    virtual void BeginPlay() override;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Reality") FName CityActorTag = TEXT("JX_City");
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Reality") FName GroveActorTag = TEXT("JX_Grove");
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Reality") FName AstralActorTag = TEXT("JX_Astral");
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Reality") EJXPrototypeArea InitialTheme = EJXPrototypeArea::Hub;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Reality") bool bClearBallsOnThemeChange = true;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="JX|Reality") EJXPrototypeArea CurrentTheme = EJXPrototypeArea::Hub;
    UPROPERTY(BlueprintAssignable, Category="JX|Reality") FJXRealityThemeChanged OnThemeChanged;

    /** Hub means the unmodified simulated room. No level load or pawn movement occurs. */
    UFUNCTION(BlueprintCallable, Category="JX|Reality") bool SetTheme(EJXPrototypeArea Theme);
    UFUNCTION(BlueprintCallable, Category="JX|Reality") void CrossPortal(EJXPrototypeArea PortalTheme);

private:
    struct FThemeLight
    {
        TWeakObjectPtr<ULightComponent> Component;
        bool bOriginallyVisible = false;
    };
    struct FThemeActor
    {
        TWeakObjectPtr<AActor> Actor;
        EJXPrototypeArea Theme = EJXPrototypeArea::Hub;
        bool bOriginallyHidden = false;
        bool bOriginallyCollidable = false;
        bool bOriginallyPostProcessEnabled = false;
        TArray<FThemeLight> Lights;
    };
    TArray<FThemeActor> ThemeActors;
    void ApplyTheme(EJXPrototypeArea Theme);
};
