// IoTwin - breaker/fuse digital twin: thermal bar tracks the load current, trip is visible.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Electrical/ElectricalElement.h"
#include "elsim.h"
#include "BreakerActor.generated.h"

class UHeatBarComponent;
class UStaticMeshComponent;

/**
 * Digital twin of a circuit breaker, fuse or RCD (Phase B: breaker thermal bar
 * + trip time). It adds an EL_BREAKER/EL_FUSE/EL_RCD device to the electrical
 * model (terminals "in"/"out", wire them with cables) and every frame feeds
 * the thermal bar with a simplified I^2 heating model and watches the trip
 * state of the simulation.
 */
UCLASS()
class IOTWIN_API ABreakerActor : public AActor, public IElectricalElement
{
	GENERATED_BODY()

public:
	ABreakerActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Breaker")
	USceneComponent* Root;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Breaker")
	UStaticMeshComponent* Body;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Breaker")
	UHeatBarComponent* HeatBar;

	/** Device type in the electrical model. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Breaker")
	TEnumAsByte<ElDeviceType> DeviceType = EL_BREAKER;

	/** Device id in the electrical model; empty = generated from the actor name. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Breaker")
	FString BreakerId;

	/** Rated current In (A): drives the thermal bar (full rise at I = In). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Breaker", meta=(ClampMin=0.5))
	float RatedCurrentA = 16.0f;

	/** Ambient temperature of the thermal bar (°C). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Breaker")
	float AmbientC = 20.0f;

	/** Temperature rise (K) of the bar at full load current (I = In). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Breaker", meta=(ClampMin=1.0))
	float FullLoadRiseC = 60.0f;

	/** True while the simulation reports the breaker tripped / fuse blown. */
	UPROPERTY(BlueprintReadOnly, Category="Breaker")
	bool bTripped = false;

	/** Simulated time (s) the breaker tripped at; -1 while closed. */
	UPROPERTY(BlueprintReadOnly, Category="Breaker")
	float TrippedAtS = -1.0f;

	/** Fires when the breaker trips (or a fuse blows), with the current at that moment. */
	UFUNCTION(BlueprintImplementableEvent, Category="Breaker")
	void OnTripped(float CurrentA);

	//~ IElectricalElement
	virtual void DescribeElectrical(FElectricalModelBuilder& Builder) override;
	virtual void ApplyElectrical(const UIoTwinElectricalSubsystem& Simulation) override;

private:
	/** Resolved device id (set by DescribeElectrical). */
	FString ResolvedId;
};
