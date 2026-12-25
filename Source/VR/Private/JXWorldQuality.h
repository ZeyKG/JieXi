#pragma once

#include "JXAutoRoom.h"
#if WITH_JX_PICO_ROOM_SCENE
#include "Android/AndroidPlatformMisc.h"
#include "Engine/Engine.h"
#include "HAL/PlatformProcess.h"
#include "IHeadMountedDisplay.h"
#include "IXRTrackingSystem.h"
#endif

namespace JXWorldQuality
{
inline bool IsTrialUltra(const FString& Package,const FString& Model,const FString& Product,const FString& Headset)
{
    return JXAutoRoom::AllowsTestSurface(Package,Model,Product,Headset) ||
        (Headset.Equals(TEXT("PICO 4 Ultra HMD"),ESearchCase::IgnoreCase) &&
         JXAutoRoom::AllowsTestSurface(Package,Model,Product,TEXT("PICO 4 Ultra")));
}

inline int32 ResolveQuality(bool bSpacePro,int32 Saved)
{
    return Saved>=0 && Saved<=2 ? Saved : (bSpacePro ? 2 : 1);
}

inline const TCHAR* SettingsKey(bool bSpacePro)
{
    return bSpacePro ? TEXT("SpaceProQuality") : TEXT("Quality");
}

struct FPolicy
{
    float Target, Density, Floor;
    int32 Foveation, Aniso;
    bool bSuper;
};

inline FPolicy Resolve(bool bSpacePro,bool bTrialUltra,int32 Quality,bool bCombat,float BaseTarget,
    float RecommendedFloor,float SpaceFloor,int32 BaseFoveation,int32 BaseAniso)
{
    const bool bClear=Quality==2 && (bSpacePro || bTrialUltra);
    const float Target=bClear ? 100.f : Quality==0 && bTrialUltra ? 60.f : BaseTarget;
    // Only recommended mode delegates the primary fraction to the PICO adaptive scaler.
    const float Density=!bCombat || Quality==2 ? 1.f : Quality==0 ? .60f : 0.f;
    const float Floor=bCombat && Quality==1 ? FMath::Clamp(bSpacePro ? SpaceFloor : RecommendedFloor,0.f,1.f) : 0.f;
    return {Target,Density,Floor,bClear ? 0 : BaseFoveation,bClear ? 8 : BaseAniso,
        bCombat && (Quality==2 || Floor>0.f)};
}

#if WITH_JX_PICO_ROOM_SCENE
struct FDevice
{
    FString Name;
    bool bSpacePro, bTrialUltra;
};

inline const FDevice& Device()
{
    static const FDevice Result=[]()
    {
        const auto* HMD=GEngine && GEngine->XRSystem.IsValid() ? GEngine->XRSystem->GetHMDDevice() : nullptr;
        const FString Headset=HMD ? HMD->GetHMDName().ToString() : FString();
        const FString Model=FAndroidMisc::GetDeviceModel(),Product=FAndroidMisc::GetProductName();
        const bool bPro=JXAutoRoom::IsSpacePro(Headset) || JXAutoRoom::IsSpacePro(Model) || JXAutoRoom::IsSpacePro(Product);
        return FDevice{Headset+TEXT(" ")+Model,bPro,IsTrialUltra(FPlatformProcess::GetGameBundleId(),Model,Product,Headset)};
    }();
    return Result;
}
#endif

inline bool UseSpaceProSettings()
{
#if WITH_JX_PICO_ROOM_SCENE
    return Device().bSpacePro;
#else
    return false;
#endif
}
}
