#include "BWKitAtlas.h"
#include "KitSlices.inl"
#include "../JXVisualAssets.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Components/WidgetComponent.h"
#include "Materials/MaterialInterface.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif

void BWKit::InstallPass(UWidgetComponent* Panel)
{
#if PLATFORM_WINDOWS
    if(Panel && Panel->GetWorld() && Panel->GetWorld()->GetFeatureLevel()>=ERHIFeatureLevel::SM5)
    {
        static const TCHAR Path[]=TEXT("/Game/BetweenWorlds/UI/BetweenWorlds/M_BWKit_Desktop.M_BWKit_Desktop");
        if(auto* Material=LoadObject<UMaterialInterface>(nullptr,Path))
            Panel->SetMaterial(0,Material);
        if(auto* Bank=Panel->GetWorld()->GetSubsystem<UBWKitAtlas>())Bank->RegisterPlane(Panel);
    }
#endif
}


UTexture2D* UBWKitAtlas::Resolve(int32 Index)
{
    check(IsInGameThread());
    if(!ensure(Index>=0 && Index<int32(UE_ARRAY_COUNT(BWKit::Sheets))))return nullptr;
    if(ActiveSheets.IsEmpty())
    {
        ActiveSheets.SetNum(UE_ARRAY_COUNT(BWKit::Sheets));
        LastUse.SetNumZeroed(ActiveSheets.Num());
        GetWorld()->GetTimerManager().SetTimer(Collect,this,&UBWKitAtlas::Retire,4.f,true);
    }
    LastUse[Index]=FPlatformTime::Seconds();
    auto& Asset=ActiveSheets[Index];
    if(!Asset)
    {
        const auto& Sheet=BWKit::Sheets[Index];
        const FString Path=FString(JXVisual::Directory)+Sheet.Name+TEXT(".")+Sheet.Name;
        Asset=LoadObject<UTexture2D>(nullptr,*Path);
#if WITH_EDITOR
        // The editor can briefly return a 32 px placeholder for a cold asset.
        if(Asset && Asset->IsCompiling())
        {
            UTexture* Pending[]={Asset.Get()};
            FTextureCompilingManager::Get().FinishCompilation(MakeArrayView(Pending));
        }
#endif
        if(!ensureMsgf(Asset && Asset->GetSizeX()==Sheet.W && Asset->GetSizeY()==Sheet.H,
            TEXT("Expected Kit sheet %s %dx%d"),*Path,Sheet.W,Sheet.H)){Asset=nullptr;return nullptr;}
    }
    return Asset;
}

void UBWKitAtlas::Retire()
{
    const double Now=FPlatformTime::Seconds();
    for(int32 I=0;I<ActiveSheets.Num();++I)
        if(ActiveSheets[I] && I!=BWKit::Life.Sheet && Now-LastUse[I]>14.)
            ActiveSheets[I]=nullptr;
}

void UBWKitAtlas::Deinitialize()
{
    GetWorld()->GetTimerManager().ClearTimer(Collect);
    ReleasePlanes();
    ActiveSheets.Reset();
    LastUse.Reset();
    Super::Deinitialize();
}
