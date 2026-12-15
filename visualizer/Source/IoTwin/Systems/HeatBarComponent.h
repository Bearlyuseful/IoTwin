// IoTwin - reusable thermal bar: a small bar whose colour and height track a temperature.

#pragma once

#include "Components/StaticMeshComponent.h"
#include "HeatBarComponent.generated.h"

/**
 * A visual temperature indicator (Phase B). Attach it to any actor that receives
 * temperature updates (cables today, breakers/fuses later) and call SetTemperature.
 * Colour ramps green (cold) -> amber -> red (hot); the bar grows with temperature.
 */
UCLASS(ClassGroup=(IoTwin), meta=(BlueprintSpawnableComponent))
class IOTWIN_API UHeatBarComponent : public UStaticMeshComponent
{
	GENERATED_BODY()

public:
	UHeatBarComponent();

	/** Temperature in °C that drives colour and height. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HeatBar")
	float TemperatureC = 20.0f;

	/** Temperature at which the bar is fully red and at full height. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HeatBar", meta=(ClampMin=30.0))
	float FullHeatC = 90.0f;

	/** Height of the bar at FullHeatC (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HeatBar", meta=(ClampMin=1.0))
	float FullHeightCm = 12.0f;

	/** Updates colour and height from TemperatureC. Call after changing it. */
	UFUNCTION(BlueprintCallable, Category="HeatBar")
	void Refresh();

	/** Convenience: set TemperatureC and Refresh in one call. */
	UFUNCTION(BlueprintCallable, Category="HeatBar")
	void SetTemperature(float NewTempC);

protected:
	virtual void BeginPlay() override;
};
