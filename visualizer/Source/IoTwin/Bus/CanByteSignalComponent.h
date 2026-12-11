// IoTwin - binds a byte of a CAN frame to an actor.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Bus/CanSignalComponent.h" // ECanSignalDirection
#include "CanByteSignalComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnCanByteSignalChanged, uint8, Value);

/**
 * Binds a byte of a CAN frame to an actor.
 * For transmit: sets the specified byte in the frame and sends it on the bus.
 * For receive: reads the specified byte from incoming frames and fires OnValueChanged.
 */
UCLASS(ClassGroup = ("IoTwin"), meta = (BlueprintSpawnableComponent))
class IOTWIN_API UCanByteSignalComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UCanByteSignalComponent();

	/** Direction in which the signal flows. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "CAN")
	ECanSignalDirection Direction = ECanSignalDirection::Receive;

	/** Identifier in hex as written on the bus, e.g. "100". */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "CAN")
	FString CanId = TEXT("100");

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "CAN")
	bool bExtendedId = false;

	/** Byte index (0-7) in the CAN frame data. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "CAN", meta = (ClampMin = 0, ClampMax = 7))
	int32 ByteIndex = 0;

	/** Transmit only: resend the value periodically (0 = only on change and on reconnect). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "CAN", meta = (ClampMin = 0.0, Units = "s"))
	float TransmitCycleSeconds = 0.f;

	/** Fired when the value changes. */
	UPROPERTY(BlueprintAssignable, Category = "CAN")
	FOnCanByteSignalChanged OnValueChanged;

	UFUNCTION(BlueprintPure, Category = "CAN")
	uint8 GetValue() const { return Value; }

	/** Sets the value to transmit. */
	UFUNCTION(BlueprintCallable, Category = "CAN")
	void SetValue(uint8 NewValue);

	/**
	 * Sends the current value even if it did not change. Useful to re-assert a
	 * byte after another component of the same CAN id sent a frame based on the
	 * last one seen (which may not carry this byte yet).
	 */
	void ForceTransmit();

	/** Configures the signal in one call (convenience). */
	UFUNCTION(BlueprintCallable, Category = "CAN")
	void Configure(ECanSignalDirection InDirection, int32 InId, bool bInExtendedId, int32 InByteIndex);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	FString Describe() const;
	UFUNCTION()
	void HandleFrame(const FCanFrame& Frame);
	UFUNCTION()
	void HandleConnectionChanged(bool bConnected);
	void ApplyValue(uint8 NewValue);
	void Transmit();
	bool Matches(const FCanFrame& Frame) const;

	TWeakObjectPtr<class UIoTwinBusSubsystem> Bus;
	int32 ResolvedId = INDEX_NONE;
	float TimeSinceTransmit = 0.f;
	bool bHasValue = false;
	bool bTransmitPending = false;
	uint8 Value = 0;
};