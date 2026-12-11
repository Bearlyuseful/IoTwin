// IoTwin - binds a byte of a CAN frame to an actor.

#include "Bus/CanByteSignalComponent.h"

#include "Bus/IoTwinBusSubsystem.h"
#include "GameFramework/Actor.h"
#include "IoTwin.h"

UCanByteSignalComponent::UCanByteSignalComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UCanByteSignalComponent::Configure(ECanSignalDirection InDirection, int32 InId, bool bInExtendedId, int32 InByteIndex)
{
	Direction = InDirection;
	bExtendedId = bInExtendedId;
	CanId = bInExtendedId ? FString::Printf(TEXT("%08X"), InId) : FString::Printf(TEXT("%03X"), InId);
	ByteIndex = FMath::Clamp(InByteIndex, 0, 7);
}

FString UCanByteSignalComponent::Describe() const
{
	return FString::Printf(TEXT("0x%s byte %d"), *CanId, ByteIndex);
}

void UCanByteSignalComponent::BeginPlay()
{
	Super::BeginPlay();

	if (!FCanFrame::ParseId(CanId, bExtendedId, ResolvedId))
	{
		UE_LOG(LogIoTwinBus, Warning, TEXT("%s: invalid CAN id '%s', signal disabled"), *GetPathName(), *CanId);
		ResolvedId = INDEX_NONE;
		return;
	}

	UIoTwinBusSubsystem* Subsystem = UIoTwinBusSubsystem::Get(this);
	Bus = Subsystem;
	if (Subsystem == nullptr)
	{
		return;
	}
	Subsystem->OnConnectionChanged.AddDynamic(this, &UCanByteSignalComponent::HandleConnectionChanged);

	if (Direction == ECanSignalDirection::Receive)
	{
		Subsystem->OnFrameReceived.AddDynamic(this, &UCanByteSignalComponent::HandleFrame);
		FCanFrame Last;
		if (Subsystem->GetLastFrame(ResolvedId, bExtendedId, Last))
		{
			HandleFrame(Last);
		}
	}
	else if (TransmitCycleSeconds > 0.f)
	{
		SetComponentTickEnabled(true);
	}
}

void UCanByteSignalComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UIoTwinBusSubsystem* Subsystem = Bus.Get())
	{
		Subsystem->OnFrameReceived.RemoveDynamic(this, &UCanByteSignalComponent::HandleFrame);
		Subsystem->OnConnectionChanged.RemoveDynamic(this, &UCanByteSignalComponent::HandleConnectionChanged);
	}
	Super::EndPlay(EndPlayReason);
}

void UCanByteSignalComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	TimeSinceTransmit += DeltaTime;
	if (bHasValue && TransmitCycleSeconds > 0.f && TimeSinceTransmit >= TransmitCycleSeconds)
	{
		Transmit();
	}
}

void UCanByteSignalComponent::SetValue(uint8 NewValue)
{
	const bool bChanged = !bHasValue || NewValue != Value;
	ApplyValue(NewValue);
	if (Direction == ECanSignalDirection::Transmit && bChanged)
	{
		Transmit();
	}
}

void UCanByteSignalComponent::ForceTransmit()
{
	if (Direction == ECanSignalDirection::Transmit)
	{
		Transmit();
	}
}

bool UCanByteSignalComponent::Matches(const FCanFrame& Frame) const
{
	return ResolvedId != INDEX_NONE && Frame.Id == ResolvedId && Frame.bExtended == bExtendedId && !Frame.bRemote;
}

void UCanByteSignalComponent::HandleFrame(const FCanFrame& Frame)
{
	if (!Matches(Frame))
	{
		return;
	}
	if (!Frame.Data.IsValidIndex(ByteIndex))
	{
		UE_LOG(LogIoTwinBus, Verbose, TEXT("%s: frame %s too short for byte %d"), *GetPathName(), *Frame.ToString(), ByteIndex);
		return;
	}
	ApplyValue(Frame.Data[ByteIndex]);
}

void UCanByteSignalComponent::HandleConnectionChanged(bool bConnected)
{
	if (Direction != ECanSignalDirection::Transmit)
	{
		return;
	}
	if (!bConnected)
	{
		// Nodes may have restarted meanwhile: announce the value again after reconnecting.
		bTransmitPending = bHasValue;
		return;
	}
	if (bHasValue && bTransmitPending)
	{
		Transmit();
	}
}

void UCanByteSignalComponent::ApplyValue(uint8 NewValue)
{
	const bool bChanged = !bHasValue || NewValue != Value;
	Value = NewValue;
	bHasValue = true;
	if (bChanged)
	{
		OnValueChanged.Broadcast(Value);
	}
}

void UCanByteSignalComponent::Transmit()
{
	TimeSinceTransmit = 0.f;
	UIoTwinBusSubsystem* Subsystem = Bus.Get();
	if (Subsystem == nullptr || ResolvedId == INDEX_NONE)
	{
		bTransmitPending = true;
		return;
	}
	// Another component may bind a different byte of the same CAN id (e.g. the
	// wall switch sends its state in byte 0 and the event origin in byte 2).
	// Base the frame on the last one seen so no field is lost, instead of
	// overwriting the id with a frame that only carries this byte.
	TArray<uint8> Data;
	FCanFrame Last;
	if (Subsystem->GetLastFrame(ResolvedId, bExtendedId, Last) && Last.Data.Num() > 0)
	{
		Data = Last.Data;
	}
	if (Data.Num() <= static_cast<size_t>(ByteIndex))
	{
		Data.SetNum(ByteIndex + 1);
	}
	Data[ByteIndex] = Value;
	bTransmitPending = !Subsystem->SendFrame(FCanFrame::MakeData(ResolvedId, MoveTemp(Data), bExtendedId));
}