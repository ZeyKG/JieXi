#include "JXHealthBarWidget.h"
#include "JXGameFont.h"
#include "Blueprint/WidgetTree.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"

TSharedRef<SWidget> UJXHealthBarWidget::RebuildWidget()
{
    UPanelWidget* ExistingPanel = WidgetTree ? Cast<UPanelWidget>(WidgetTree->RootWidget) : nullptr;
    if (WidgetTree && (!WidgetTree->RootWidget || (ExistingPanel && ExistingPanel->GetChildrenCount() == 0)))
    {
        UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("HealthRoot"));
        TitleText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("TitleText"));
        HealthProgress = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), TEXT("HealthProgress"));
        HintText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("HintText"));
        FSlateFontInfo Font = TitleText->GetFont(); Font.Size = 18; TitleText->SetFont(Font);
        Font.Size = 13; HintText->SetFont(Font);
        Root->AddChildToVerticalBox(TitleText);
        Root->AddChildToVerticalBox(HealthProgress);
        Root->AddChildToVerticalBox(HintText);
        WidgetTree->RootWidget = Root;
    }
    if (UFont* GameFont = JXGameFont::Load())
    {
        for (UTextBlock* Text : {TitleText.Get(), HintText.Get()})
        {
            if (!Text) continue;
            FSlateFontInfo Font = Text->GetFont();
            Font.FontObject = GameFont;
            Font.TypefaceFontName = TEXT("Regular");
            Font.OutlineSettings.OutlineSize = 0;
            Font.OutlineSettings.OutlineColor = FLinearColor::White;
            Text->SetFont(Font);
            Text->SetColorAndOpacity(FSlateColor(FLinearColor::White));
        }
    }
    return Super::RebuildWidget();
}
void UJXHealthBarWidget::PresentHealth(float Current, float Maximum, FText Label, FLinearColor Color, FText Hint)
{
    CachedCurrent=Current; CachedMaximum=Maximum; CachedLabel=Label; CachedColor=Color; CachedHint=Hint;
    if (bPresentationReady) ApplyPresentation();
}
void UJXHealthBarWidget::NativeConstruct()
{
    Super::NativeConstruct();
    bPresentationReady=true;
    // World-space widgets are built lazily, after the actor's BeginPlay. Do not
    // lose health events delivered before the widget tree exists.
    ApplyPresentation();
}
void UJXHealthBarWidget::NativeDestruct() { bPresentationReady=false; Super::NativeDestruct(); }
void UJXHealthBarWidget::ApplyPresentation()
{
    if (TitleText) TitleText->SetText(FText::Format(FText::FromString(TEXT("{0}  {1}/{2}")),CachedLabel,FText::AsNumber(CachedCurrent),FText::AsNumber(CachedMaximum)));
    if (HealthProgress) { HealthProgress->SetPercent(CachedMaximum>0.f?FMath::Clamp(CachedCurrent/CachedMaximum,0.f,1.f):0.f); HealthProgress->SetFillColorAndOpacity(CachedColor); }
    if (HintText) HintText->SetText(CachedHint);
    OnHealthPresented(CachedCurrent,CachedMaximum);
}
