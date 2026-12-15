// IoTwin - reusable thermal bar: a small bar whose colour and height track a temperature.

#include "HeatBarComponent.h"

UHeatBarComponent::UHeatBarComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetRelativeScale3D(FVector(1.0f, 1.0f, 0.2f));
}

void UHeatBarComponent::BeginPlay()
{
	Super::BeginPlay();
	Refresh();
}

void UHeatBarComponent::SetTemperature(float NewTempC)
{
	TemperatureC = NewTempC;
	Refresh();
}

void UHeatBarComponent::Refresh()
{
	const float T = FMath::Clamp(TemperatureC, 20.0f, FullHeatC);
	const float Alpha = (T - 20.0f) / FMath::Max(1.0f, FullHeatC - 20.0f);

	// Green -> amber -> red.
	const float R = FMath::Clamp(Alpha * 2.0f, 0.0f, 1.0f);
	const float G = FMath::Clamp(1.0f - Alpha, 0.0f, 1.0f);
	const FLinearColor Colour(R, G, 0.1f, 1.0f);

	if (UMaterialInterface* Source = GetMaterial(0))
	{
		if (UMaterialInstanceDynamic* Mat = CreateDynamicMaterialInstance(0, Source))
		{
			Mat->SetVectorParameterValue(TEXT("Colour"), Colour);
		}
	}

	// Height grows from 20 % to 100 % of FullHeightCm.
	const float Height = FullHeightCm * FMath::Lerp(0.2f, 1.0f, Alpha);
	SetRelativeScale3D(FVector(1.0f, 1.0f, Height / 60.0f)); // bar mesh is 60 cm tall at scale 1
}
