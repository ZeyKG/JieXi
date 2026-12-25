#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "RulesArc.generated.h"

namespace RuleLayout
{
    constexpr int Width=360, Height=504;
    constexpr float Spacing=26.5f;
}

// Independent panels placed on a cylinder around the initial viewing position.
UCLASS(BlueprintType)
class URulesArc : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere,Category="Motion",meta=(ClampMin="0",ClampMax="20",DisplayName="图标跳动高度")) float BobHeight=9.f;
    UPROPERTY(EditAnywhere,Category="Motion",meta=(ClampMin="2",ClampMax="20",DisplayName="旋转周期（秒）")) float TurnPeriod=5.4f;
    UPROPERTY() FLinearColor FocusTint=FLinearColor(.86f,1,.19f,1);
    UPROPERTY() float FocusScale=1.29f;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(ClampMin="38",ClampMax="100",Units="cm",DisplayName="观看距离")) float DistanceCm=52;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(ClampMin="20",ClampMax="31",Units="deg",DisplayName="左右卡片圆心角")) float StepDegrees=RuleLayout::Spacing;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(ClampMin="0.85",ClampMax="1.25",DisplayName="整体界面比例")) float InterfaceScale=1.11f;
    UPROPERTY(EditAnywhere,Category="Motion",meta=(DisplayName="优先使用眼动追踪")) bool UseEyeGaze=true;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(DisplayName="自动跟随眼高")) bool FollowHeight=true;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(ClampMin="0.75",ClampMax="1.1",DisplayName="坐姿界面比例")) float SeatedScale=.9f;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(ClampMin="-25",ClampMax="25",Units="cm",DisplayName="整体高度偏移")) float HeightOffset=0.f;
    UPROPERTY(EditAnywhere,Category="Motion",meta=(ClampMin="1",ClampMax="1.25",DisplayName="选中卡片缩放")) float SelectedScale=1.17f;
    UPROPERTY() float PulsePeriod=1.35f;
    UPROPERTY() float DecorSpeed=1.f;
    UPROPERTY(EditAnywhere,Category="Motion",meta=(ClampMin="0.06",ClampMax="0.6",DisplayName="图标厚度比例")) float Relief=.26f;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(ClampMin="0.70",ClampMax="1.10",DisplayName="卡片大小")) float CardScale=1;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(DisplayName="左卡位移（厘米）")) FVector LeftOffset=FVector::ZeroVector;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(DisplayName="中卡位移（厘米）")) FVector CenterOffset=FVector::ZeroVector;
    UPROPERTY(EditAnywhere,Category="Arc",meta=(DisplayName="右卡位移（厘米）")) FVector RightOffset=FVector::ZeroVector;
    UPROPERTY(EditAnywhere,Category="Start",meta=(DisplayName="开始按钮位移（厘米）")) FVector StartOffset=FVector::ZeroVector;
    UPROPERTY(EditAnywhere,Category="Start",meta=(ClampMin="0.65",ClampMax="1.5",DisplayName="开始按钮大小")) float StartScale=1;
};
