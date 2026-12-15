// IoTwin - 400 V motor/fan actor (Phase D): three-phase device with cos phi.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Electrical/ElectricalElement.h"
#include "MotorActor.generated.h"

class UElectricalPortComponent;
class UStaticMeshComponent;

/**
 * Digital twin of a 400 V three-phase motor or fan (Phase D). Adds an
 * EL_MOTOR device (star-connected, L1/L2/L3/PE) to the electrical model and
 * wires its L1 to the actor's port; L2/L3 stay open (balanced star, so the
 * simulation still runs). cos phi (power_factor) makes the current lag.
 */
UCLASS()
class IOTWIN_API AMotorActor : public AActor, public IElectricalElement
{
	GENERATED_BODY()

public:
	AMotorActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Motor")
	USceneComponent* Root;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Motor")
	UStaticMeshComponent* Body;

	/** Port whose L terminal feeds the motor's L1. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Motor")
	UElectricalPortComponent* Port;

	/** Device id in the model; empty = generated from the actor name. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Motor")
	FString MotorId;

	/** Real power at rated voltage (W). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Motor", meta=(ClampMin=1.0))
	float RatedPowerW = 2000.0f;

	/** Line voltage (V); 400 for a three-phase motor. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Motor", meta=(ClampMin=1.0))
	float VoltageV = 400.0f;

	/** cos phi: 1 resistive, < 1 inductive (current lags). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Motor", meta=(ClampMin=0.1, ClampMax=1.0))
	float PowerFactor = 0.8f;

	//~ IElectricalElement
	virtual void DescribeElectrical(FElectricalModelBuilder& Builder) override;
};
