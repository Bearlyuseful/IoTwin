// IoTwin - multimeter (Phase C): U / Z / Riso between two terminals, with the five-safety-rules gate.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MultimeterActor.generated.h"

class UIoTwinElectricalSubsystem;

/** What the multimeter measures. */
UENUM(BlueprintType)
enum class EIoTwinMeasureMode : uint8
{
	Volts UMETA(DisplayName="Voltage (V)"),
	Impedance UMETA(DisplayName="Loop impedance (Z)"),
	Insulation UMETA(DisplayName="Insulation (Riso)")
};

/**
 * Training multimeter (Phase C). Probe terminals are "device:terminal" strings
 * (same form as the CLI). Z and Riso are gated by the five safety rules: the
 * circuit under test must be isolated and proved dead (< EL_SAFE_VOLTAGE = 50 V)
 * before the measurement runs; Volts always works and sets the gate state.
 */
UCLASS()
class IOTWIN_API AMultimeterActor : public AActor
{
	GENERATED_BODY()

public:
	AMultimeterActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Multimeter")
	USceneComponent* Root;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Multimeter")
	UStaticMeshComponent* Body;

	/** Probe A terminal, "device:terminal" (e.g. "socket-1:L"). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Multimeter")
	FString ProbeA;

	/** Probe B terminal, "device:terminal". */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Multimeter")
	FString ProbeB;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Multimeter")
	EIoTwinMeasureMode Mode = EIoTwinMeasureMode::Volts;

	/** Last reading; Ohm for Z/Riso, volts for V. */
	UPROPERTY(BlueprintReadOnly, Category="Multimeter")
	float LastValue = 0.0f;

	/** Fault current of the last Z measurement (A). */
	UPROPERTY(BlueprintReadOnly, Category="Multimeter")
	float LastFaultCurrentA = 0.0f;

	/** True while the probed circuit is proved dead (< 50 V): Z/Riso allowed. */
	UPROPERTY(BlueprintReadOnly, Category="Multimeter")
	bool bSafeToMeasure = false;

	/** Last failure, e.g. "not safe to measure" or "unknown terminal". */
	UPROPERTY(BlueprintReadOnly, Category="Multimeter")
	FString LastError;

	/** Fires after every Measure() attempt, success or not. */
	UFUNCTION(BlueprintImplementableEvent, Category="Multimeter")
	void OnMeasured(bool bOk);

	/** Runs the measurement according to Mode; Z/Riso need bSafeToMeasure. */
	UFUNCTION(BlueprintCallable, Category="Multimeter")
	bool Measure();

	/** Re-checks the gate: measures V between the probes, sets bSafeToMeasure. */
	UFUNCTION(BlueprintCallable, Category="Multimeter")
	bool CheckSafety();

private:
	UIoTwinElectricalSubsystem* GetSubsystem() const;
};
