// IoTwin - fault panel (Phase C): pick kind + seed, inject or clear faults.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FaultPanelActor.generated.h"

class UIoTwinElectricalSubsystem;

/**
 * Training fault panel (Phase C: "fault panel, kind + seed, replayable").
 * Thin wrapper around the subsystem: ApplyFault(kind, seed) with a fixed seed
 * replays the exact same fault; ClearFaults removes them all.
 */
UCLASS()
class IOTWIN_API AFaultPanelActor : public AActor
{
	GENERATED_BODY()

public:
	AFaultPanelActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="FaultPanel")
	USceneComponent* Root;

	/** Fault kind: insulation, short, open-l, open-n, open-pe, wrong-breaker,
	 *  swap-n-pe, overload; empty = random 1-3 faults. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FaultPanel")
	FString FaultKind;

	/** Seed >= 0 makes random faults deterministic (replayable). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FaultPanel")
	int32 Seed = -1;

	/** Injects the fault via the subsystem; fires OnFaultApplied. */
	UFUNCTION(BlueprintCallable, Category="FaultPanel")
	bool Apply();

	/** Removes all faults; fires OnFaultsCleared. */
	UFUNCTION(BlueprintCallable, Category="FaultPanel")
	bool Clear();

	UFUNCTION(BlueprintImplementableEvent, Category="FaultPanel")
	void OnFaultApplied(bool bOk);

	UFUNCTION(BlueprintImplementableEvent, Category="FaultPanel")
	void OnFaultsCleared();

private:
	UIoTwinElectricalSubsystem* GetSubsystem() const;
};
