// IoTwin - spawn a level from an installation JSON (Phase D: scale).

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "IoTwinInstallationImporter.generated.h"

/**
 * Imports an installation JSON (same format as the CLI, e.g.
 * data/installations/big-house-96.json) into a level: every device becomes
 * the actor that matches its type (supply -> PowerSourceActor, breaker ->
 * BreakerActor, motor -> MotorActor, load -> LampActor, switch ->
 * WallSwitchActor) and every cable connection becomes an AElectricalCableActor
 * between the two ports. Devices without an actor (sockets, junctions) are
 * skipped with a warning. Positions: a simple row per room, 2 m apart.
 */
UCLASS()
class IOTWIN_API UIoTwinInstallationImporter : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** @return Number of actors spawned; -1 on parse error. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Import")
	static int32 SpawnInstallation(UWorld* World, const FString& Json);

	/** Same, reading the file from disk. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Import")
	static int32 SpawnInstallationFile(UWorld* World, const FString& FilePath);
};
