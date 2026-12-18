#include "JXHealthBarComponent.h"
#include "JXHealthBarWidget.h"
#include "Camera/PlayerCameraManager.h"
#include "Kismet/GameplayStatics.h"

UJXHealthBarComponent::UJXHealthBarComponent()
{
    SetWidgetClass(UJXHealthBarWidget::StaticClass());
    SetWidgetSpace(EWidgetSpace::World);
    SetDrawSize(FVector2D(280.f,80.f));
    SetTwoSided(true);
    SetTickMode(ETickMode::Enabled);
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetRelativeScale3D(FVector(.15f));
    PrimaryComponentTick.bCanEverTick = true;
}
void UJXHealthBarComponent::BeginPlay() { Super::BeginPlay(); AuthoredScale=GetComponentScale(); InitWidget(); Refresh(); }
void UJXHealthBarComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (bFaceLocalCamera && IsVisible())
        if (const APlayerCameraManager* View = UGameplayStatics::GetPlayerCameraManager(this,0))
        {
            SetWorldRotation((View->GetCameraLocation() - GetComponentLocation()).Rotation());
            if (bKeepReadableSize)
                SetWorldScale3D(AuthoredScale * FMath::Clamp(FVector::Distance(View->GetCameraLocation(),GetComponentLocation())/FMath::Max(50.f,ReferenceDistance),1.f,FMath::Max(1.f,MaximumScaleMultiplier)));
        }
}
void UJXHealthBarComponent::UpdateHealth(float Current, float Maximum) { CachedHealth = Current; CachedMax = Maximum; Refresh(); }
void UJXHealthBarComponent::SetHint(FText NewHint) { Hint = NewHint; Refresh(); }
void UJXHealthBarComponent::Refresh()
{
    if (UJXHealthBarWidget* UI = Cast<UJXHealthBarWidget>(GetUserWidgetObject())) UI->PresentHealth(CachedHealth, CachedMax, DisplayLabel, BarColor, Hint);
    RequestRedraw();
}
