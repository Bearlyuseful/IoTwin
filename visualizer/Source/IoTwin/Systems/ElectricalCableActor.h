// IoTwin - cable: two ports that conduct to each other, drawn as a hanging cable.

#pragma once

#include "CoreMinimal.h"
#include "ElectricalPortComponent.h"
#include "Electrical/ElectricalElement.h"
#include "GameFramework/Actor.h"
#include "ElectricalCableActor.generated.h"

class UCableComponent;
class UHeatBarComponent;

/** In the electrical simulation: a three-core copper cable (L, N, PE) between its ends. */
UCLASS()
class IOTWIN_API AElectricalCableActor : public AActor, public IElectricalElement
{
	GENERATED_BODY()

public:
	// Sets default values for this actor's properties
	AElectricalCableActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Cable")
	USceneComponent* Root;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Cable")
	UElectricalPortComponent* EndA;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Cable")
	UElectricalPortComponent* EndB;

	/** Visual cable from EndA to EndB. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Cable")
	UCableComponent* CableMesh;

	/** Phase B thermal bar: colour/height track the hottest conductor. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Cable")
	UHeatBarComponent* HeatBar;

	/** Cable length relative to the distance of its ends (> 1 = sagging). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Cable", meta=(ClampMin=1.0))
	float Slack = 1.15f;

	/** Cross-section of each conductor in mm^2 (NYM-J 3x1.5 = 1.5). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Cable", meta=(ClampMin=0.5))
	float CrossSection = 1.5f;

	/** Length in m used by the simulation: distance of the ends times Slack. */
	UFUNCTION(BlueprintPure, Category="Cable")
	float GetLengthMeters() const;

	/** Conductor temperature in °C (newest snapshot; ambient while unsolved). */
	UFUNCTION(BlueprintPure, Category="Cable")
	float GetSimulatedTempC() const { return SimulatedTempC; }

	virtual void DescribeElectrical(FElectricalModelBuilder& Builder) override;
	virtual void ApplyElectrical(const UIoTwinElectricalSubsystem& Simulation) override;

	/** The cable temperature changed (Phase B: colour ramp, emissive above 60 °C). */
	UFUNCTION(BlueprintImplementableEvent, Category="Cable")
	void OnTemperatureChanged(float TempC);

	/** Moves the cable ends to A and B and wires them (A - EndA ... EndB - B). */
	UFUNCTION(BlueprintCallable, Category="Cable")
	void ConnectBetween(UElectricalPortComponent* A, UElectricalPortComponent* B);

	/** Updates the visual cable after moving an end. */
	UFUNCTION(BlueprintCallable, Category="Cable")
	void RefreshCable();

protected:
	virtual void OnConstruction(const FTransform& Transform) override;

private:
	/** Connection ids of this cable (L, N, PE), set in DescribeElectrical. */
	TArray<FString> ConnectionIds;
	/** Ambient 20 °C (EL_AMBIENT_C); updated from the snapshot in ApplyElectrical. */
	float SimulatedTempC = 20.0f;
};
