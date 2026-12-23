#if WITH_EDITOR
#include "CoreMinimal.h"
#include "Engine/Font.h"
#include "Engine/FontFace.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#include "AssetRegistry/AssetRegistryModule.h"

// Run once on a clean checkout without the three generated assets. The two
// upstream fonts are unmodified. Licenses are staged from Content/Legal/Type.
namespace JXTypefaceEditor
{
    template<class T> T* Make(const FString& Name)
    {
        const FString Path = TEXT("/Game/BetweenWorlds/UI/Type/") + Name;
        if (FPackageName::DoesPackageExist(Path)) return nullptr;
        return NewObject<T>(CreatePackage(*Path), *Name, RF_Public | RF_Standalone);
    }

    bool Save(UObject* Object)
    {
        FAssetRegistryModule::AssetCreated(Object);
        UPackage* Package = Object->GetOutermost();
        const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        return UPackage::SavePackage(Package, Object, *File, Args);
    }

    UFontFace* Face(const TCHAR* Name, const TCHAR* File)
    {
        TArray<uint8> Data;
        const FString Relative = FString(TEXT("BetweenWorlds/UI/Type/")) + File;
        if (!FFileHelper::LoadFileToArray(Data, *(FPaths::ProjectContentDir() / Relative))) return nullptr;
        auto* Result = Make<UFontFace>(Name);
        if (!Result || Data.IsEmpty()) return nullptr;
        Result->InitializeFromBulkData(Relative, EFontHinting::AutoLight, Data.GetData(), Data.Num());
        Result->LoadingPolicy = EFontLoadingPolicy::Inline;
        return Save(Result) ? Result : nullptr;
    }

    void Generate()
    {
        auto* Latin = Face(TEXT("FF_Orbitron"), TEXT("Orbitron.ttf"));
        auto* Han = Face(TEXT("FF_GlowSC"), TEXT("GlowSansSC-Normal-Regular.otf"));
        auto* Font = Make<UFont>(TEXT("F_JieXi"));
        if (!Font || !Latin || !Han) return;
        Font->FontCacheType = EFontCacheType::Runtime;
        auto& Composite = Font->GetMutableInternalCompositeFont();
        Composite = FCompositeFont();
        auto& Main = Composite.DefaultTypeface.Fonts.Emplace_GetRef(FName(TEXT("Regular")));
        Main.Font = FFontData(Latin);
        auto& CJK = Composite.SubTypefaces.AddDefaulted_GetRef();
        CJK.CharacterRanges.Add(FInt32Range::Inclusive(0x80, 0x10ffff));
        CJK.Typeface.Fonts.Emplace_GetRef(FName(TEXT("Regular"))).Font = FFontData(Han);
        // Match the compact line box of the Latin HUD numerals.
        CJK.ScalingFactor = .95f;
        if (Save(Font)) UE_LOG(LogTemp, Display, TEXT("JX_TYPE ready %s"), *Font->GetPathName());
    }
    static FAutoConsoleCommand Build(TEXT("jx.BuildTypeface"), TEXT("Create JieXi composite type assets"), FConsoleCommandDelegate::CreateStatic(&Generate));
}
#endif
