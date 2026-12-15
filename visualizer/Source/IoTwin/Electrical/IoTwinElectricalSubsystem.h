// IoTwin - electrical simulation of the scene (in-process adapter, ADR 0008).

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"

#include "el_session.h"
#include "el_training.h"

#include "IoTwinElectricalSubsystem.generated.h"

class FElectricalSimulationThread;
class IElectricalElement;
class UElectricalPortComponent;

/** Electrical state of one simulated device, as Blueprints see it. */
USTRUCT(BlueprintType)
struct FIoTwinElectricalState
{
	GENERATED_BODY()

	/** Load, socket, junction (port): voltage L-N in V. */
	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	float Voltage = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	float Current = 0.0f;

	/** Load: active power in W. */
	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	float Power = 0.0f;

	/** RCD: residual current in A. */
	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	float ResidualCurrent = 0.0f;

	/** Dimmer: 0..1. */
	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	float Level = 1.0f;

	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	bool bOn = false;

	/** Breaker/RCD tripped, fuse blown. */
	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	bool bTripped = false;

	/** Load supplied. */
	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	bool bPowered = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnElectricalEvent, const FString&, Text);

/** Event category, so the visual language (Phase B) can colour and filter. */
UENUM(BlueprintType)
enum class EIoTwinElectricalEventCategory : uint8
{
	Info UMETA(DisplayName="Info"),
	Trip UMETA(DisplayName="Trip"),
	Overheat UMETA(DisplayName="Overheat"),
	Residual UMETA(DisplayName="Residual current"),
	Fault UMETA(DisplayName="Fault")
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnElectricalEventCategorized, const FString&, Text,
	EIoTwinElectricalEventCategory, Category);

/** Same as OnElectricalEventCategorized, for an MQTT bridge: Blueprint can wire
 *  this to a publisher on iotwin/events/<device>/<category> (the topic scheme
 *  of mqtt_encode_event_publish in libs/mqtt). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnMqttEvent, const FString&, Text,
	EIoTwinElectricalEventCategory, Category);

/** Per-device variant for retained PUBLISH: DeviceId is the first token of the
 *  event message, Kind the lower-cased category. Blueprint wires this to a
 *  publisher on iotwin/events/<DeviceId>/<Kind> (mqtt_encode_event_publish). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnMqttDeviceEvent, const FString&, DeviceId,
	const FString&, Kind, const FString&, Text);

/** One rule check result (el_rules.h), as Blueprints see it. */
USTRUCT(BlueprintType)
struct FIoTwinRuleResult
{
	GENERATED_BODY()

	/** Rule id, e.g. "breaker-rating". */
	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	FString Id;

	/** "pass", "warn", "fail" or "n/a". */
	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	FString Verdict;

	/** Device or connection the rule looked at, empty if none. */
	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	FString Target;

	UPROPERTY(BlueprintReadOnly, Category="IoTwin|Electrical")
	FString Message;
};

/**
 * Runs the electrical simulation core (libs/elsim) for the scene:
 *
 *  - builds the model from the scene (ports become junctions, IElectricalElement
 *    actors and components add devices and cables) and rebuilds it when the
 *    wiring changes;
 *  - steps it in its own thread with a fixed time step (default 10 ms),
 *    independent of the frame rate;
 *  - takes the newest snapshot and the events every frame and hands them to
 *    the elements; commands (switch, dim, faults, reset) go the other way.
 *
 * Unreal owns the topology, the simulator every electrical value.
 * -IoTwinElectricalDisabled switches it off, -IoTwinShortCircuitAfter=<s>
 * puts a short circuit on the first load after s seconds (smoke tests).
 */
UCLASS()
class IOTWIN_API UIoTwinElectricalSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	static UIoTwinElectricalSubsystem* Get(const UObject* WorldContextObject);

	/** The wiring changed: the model is rebuilt in the next frame (electrical state starts fresh). */
	void NotifyTopologyChanged() { bTopologyDirty = true; }

	/** Queues a command for the next simulation step. */
	bool SendCommand(const ElCommand& Command);

	/** Newest state of a device; false if unknown or not computed yet. */
	bool GetDeviceState(const FString& DeviceId, FIoTwinElectricalState& OutState) const;

	/** Voltage L-N at a port (0 if the port is not part of the model). */
	float GetPortVoltage(const UElectricalPortComponent* Port) const;

	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool SetDeviceOn(const FString& DeviceId, bool bOn);

	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool SetDimmerLevel(const FString& DeviceId, float Level);

	/** Impedance between two terminals ("device:terminal"), 0 Ohm = short circuit. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool AddFault(const FString& TerminalA, const FString& TerminalB, float Ohm = 0.0f);

	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool ClearFaults();

	/** Short circuit L-N at a port, or removes all faults if one was set this way. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool ToggleShortCircuit(UElectricalPortComponent* Port);

	UFUNCTION(BlueprintPure, Category="IoTwin|Electrical")
	bool HasShortCircuit() const { return bShortCircuit; }

	/** Re-arms every tripped breaker/RCD and replaces blown fuses. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	int32 ResetProtection();

	/** Junction id of a port in the model (for faults: "<id>:L"). */
	FString GetPortDeviceId(const UElectricalPortComponent* Port) const;

	UFUNCTION(BlueprintPure, Category="IoTwin|Electrical")
	bool IsRunning() const { return Session != nullptr; }

	/** Simulated time in s. */
	UFUNCTION(BlueprintPure, Category="IoTwin|Electrical")
	double GetSimulatedTime() const { return SimulatedTime; }

	/** Duration of the last simulation step in microseconds (the real-time budget is the step). */
	UFUNCTION(BlueprintPure, Category="IoTwin|Electrical")
	float GetLastStepMicroseconds() const;

	int32 GetDeviceCount() const { return DeviceIds.Num(); }

	/** Latest events, newest last ("1.20 s  F1 tripped (...)"). */
	const TArray<FString>& GetRecentEvents() const { return RecentEvents; }

	UPROPERTY(BlueprintAssignable, Category="IoTwin|Electrical")
	FOnElectricalEvent OnElectricalEvent;

	/** Same events, with a category (trip/overheat/residual/fault/info). */
	UPROPERTY(BlueprintAssignable, Category="IoTwin|Electrical")
	FOnElectricalEventCategorized OnElectricalEventCategorized;

	/** Mirror of the categorized event for an MQTT bridge (see FOnMqttEvent). */
	FOnMqttEvent OnMqttEvent;

	/** Same events with device id + kind, for a retained per-device PUBLISH. */
	UPROPERTY(BlueprintAssignable, Category="IoTwin|Electrical")
	FOnMqttDeviceEvent OnMqttDeviceEvent;

	/** Runs the installation checks (el_rules); empty RuleId runs all. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool RunRules(const FString& RuleId, TArray<FIoTwinRuleResult>& OutResults);

	/** Injects one training fault (el_faultgen). Kind: insulation, short, open-l,
	 *  open-n, open-pe, wrong-breaker, swap-n-pe, overload; empty = random.
	 *  Seed >= 0 makes random faults deterministic. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool ApplyFault(const FString& Kind, int32 Seed);

	/** @name Training flow (five safety rules, el_training) */
	/**@{
	 * Starts the flow with a fault of @p Kind (empty = insulation). Then
	 * isolate/verify/fix/restore in order; the score is 20 per stage. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool StartTraining(const FString& Kind);

	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool TrainIsolate(const FString& BreakerId);

	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool TrainVerify(const FString& TerminalA, const FString& TerminalB);

	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool TrainFix();

	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool TrainRestore(const FString& BreakerId);

	/** Current stage 0..4 (isolate, verify, fix, restore, done), -1 if none. */
	UFUNCTION(BlueprintPure, Category="IoTwin|Electrical")
	int32 GetTrainingStage() const { return bTraining ? static_cast<int32>(Training.stage) : -1; }

	/** 0..100: 20 per completed stage, 100 when done and no rule fails. */
	UFUNCTION(BlueprintPure, Category="IoTwin|Electrical")
	double GetTrainingScore() const;

	/** The five safety rules proven so far, in order. */
	UFUNCTION(BlueprintPure, Category="IoTwin|Electrical")
	void GetTrainingRules(TArray<bool>& OutRules) const;
	/**@} */

	/** Voltage between two terminals ("device:terminal"), in V. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool MeasureVoltage(const FString& TerminalA, const FString& TerminalB, float& OutVolts);

	/** Loop impedance between two terminals in Ohm and the fault current it implies. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool MeasureImpedance(const FString& TerminalA, const FString& TerminalB, float& OutOhm, float& OutFaultCurrentA);

	/** Insulation resistance in Ohm (refused while the circuit is live). */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool MeasureInsulation(const FString& TerminalA, const FString& TerminalB, float& OutOhm);

	/** Interrupts or restores a conductor by connection id (el_session EL_CMD_SET_OPEN). */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool SetConnectionOpen(const FString& ConnectionId, bool bOpen);

	/** Presses the test button of an RCD. */
	UFUNCTION(BlueprintCallable, Category="IoTwin|Electrical")
	bool PressTest(const FString& RcdId);

	/** Cable temperature of a connection in °C (from the snapshot; false if unknown). */
	UFUNCTION(BlueprintPure, Category="IoTwin|Electrical")
	bool GetCableTempC(const FString& ConnectionId, float& OutTempC) const;

	/** All conductor temperatures (connection id + °C), for HUD and colour ramps. */
	UFUNCTION(BlueprintPure, Category="IoTwin|Electrical")
	void GetConnectionTemps(TArray<FString>& OutConnectionIds, TArray<float>& OutTempC) const;

	/** Simulated time per step in s. */
	UPROPERTY(EditAnywhere, Category="IoTwin|Electrical")
	float StepSeconds = 0.01f;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void Rebuild();
	void Stop();
	void ApplySnapshot();

	ElSession* Session = nullptr;
	FElectricalSimulationThread* Runner = nullptr;
	bool bTopologyDirty = true;
	bool bEnabled = true;
	bool bShortCircuit = false;
	double SimulatedTime = 0.0;
	double ShortCircuitAfter = -1.0;
	double StartTime = 0.0;

	/** Snapshot index per device id. */
	TMap<FString, int32> DeviceIds;
	/** Snapshot index per connection id (cable temperatures). */
	TMap<FString, int32> ConnectionIds;
	/** Newest conductor temperatures, indexed like the snapshot. */
	TArray<float> ConnectionTemps;

	/** Event text -> category (keyword match; the core sends free text). */
	static EIoTwinElectricalEventCategory ClassifyEvent(const FString& Message);
	static FString CategoryKindName(EIoTwinElectricalEventCategory Category);
	TArray<FIoTwinElectricalState> States;
	TMap<TWeakObjectPtr<const UElectricalPortComponent>, FString> PortIds;
	TArray<TWeakObjectPtr<UObject>> Elements;
	TArray<FString> RecentEvents;
	/** Label per device id, for readable events. */
	TMap<FString, FString> DisplayNames;

	/** Training flow state (el_training); bTraining false when no flow runs. */
	ElTraining Training;
	bool bTraining = false;
};
