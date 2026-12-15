// IoTwin - spawn a level from an installation JSON: see the header.

#include "IoTwinInstallationImporter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Systems/BreakerActor.h"
#include "Systems/ElectricalCableActor.h"
#include "Systems/LampActor.h"
#include "Systems/MotorActor.h"
#include "Systems/PowerSourceActor.h"
#include "Systems/WallSwitchActor.h"

namespace
{
/** Spawn one actor per device type; returns nullptr for types without an actor. */
AActor* SpawnDevice(UWorld* World, const FString& Id, const FString& Type, const FString& Label, FVector Location)
{
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* Actor = nullptr;
	if (Type == TEXT("supply"))
	{
		Actor = World->SpawnActor<APowerSourceActor>(APowerSourceActor::StaticClass(), Location, FRotator::ZeroRotator, Params);
	}
	else if (Type == TEXT("breaker") || Type == TEXT("rcd") || Type == TEXT("fuse"))
	{
		Actor = World->SpawnActor<ABreakerActor>(ABreakerActor::StaticClass(), Location, FRotator::ZeroRotator, Params);
	}
	else if (Type == TEXT("motor"))
	{
		Actor = World->SpawnActor<AMotorActor>(AMotorActor::StaticClass(), Location, FRotator::ZeroRotator, Params);
	}
	else if (Type == TEXT("load"))
	{
		Actor = World->SpawnActor<ALampActor>(ALampActor::StaticClass(), Location, FRotator::ZeroRotator, Params);
	}
	else if (Type == TEXT("switch"))
	{
		Actor = World->SpawnActor<AWallSwitchActor>(AWallSwitchActor::StaticClass(), Location, FRotator::ZeroRotator, Params);
	}
	if (Actor != nullptr)
	{
		Actor->SetActorLabel(Label.IsEmpty() ? Id : Label);
	}
	return Actor;
}

/** The port of an actor that can carry wires (lamp/motor), else nullptr. */
UElectricalPortComponent* GetPort(AActor* Actor)
{
	if (ALampActor* Lamp = Cast<ALampActor>(Actor))
	{
		return Lamp->Port;
	}
	if (AMotorActor* Motor = Cast<AMotorActor>(Actor))
	{
		return Motor->Port;
	}
	return nullptr;
}
}

int32 UIoTwinInstallationImporter::SpawnInstallationFile(UWorld* World, const FString& FilePath)
{
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *FilePath))
	{
		return -1;
	}
	return SpawnInstallation(World, Json);
}

int32 UIoTwinInstallationImporter::SpawnInstallation(UWorld* World, const FString& Json)
{
	if (World == nullptr)
	{
		return -1;
	}
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return -1;
	}

	const TArray<TSharedPtr<FJsonValue>>* Devices = nullptr;
	if (!Root->TryGetArrayField(TEXT("devices"), Devices))
	{
		return -1;
	}

	TMap<FString, AActor*> Spawned;
	int32 Count = 0;
	int32 Slot = 0;
	for (const TSharedPtr<FJsonValue>& Value : *Devices)
	{
		const TSharedPtr<FJsonObject>* Device = nullptr;
		if (!Value->TryGetObject(Device) || Device->IsEmpty())
		{
			continue;
		}
		FString Id, Type, Label;
		(*Device)->TryGetStringField(TEXT("id"), Id);
		(*Device)->TryGetStringField(TEXT("type"), Type);
		(*Device)->TryGetStringField(TEXT("label"), Label);
		// A row per 10 devices, 2 m apart, so nothing spawns on top of itself.
		const FVector Location(Slot % 10 * 200.0f, Slot / 10 * 200.0f, 50.0f);
		Slot++;
		if (AActor* Actor = SpawnDevice(World, Id, Type, Label, Location))
		{
			Spawned.Add(Id, Actor);
			Count++;
		}
	}

	// Cables between two ports that both got an actor (lamp/motor only for now).
	const TArray<TSharedPtr<FJsonValue>>* Connections = nullptr;
	if (Root->TryGetArrayField(TEXT("connections"), Connections))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Connections)
		{
			const TSharedPtr<FJsonObject>* Con = nullptr;
			if (!Value->TryGetObject(Con) || Con->IsEmpty())
			{
				continue;
			}
			FString From, To;
			(*Con)->TryGetStringField(TEXT("from"), From);
			(*Con)->TryGetStringField(TEXT("to"), To);
			const FString DeviceA = From.Left(From.Find(TEXT(":")));
			const FString DeviceB = To.Left(To.Find(TEXT(":")));
			AElectricalCableActor* Cable = nullptr;
			AActor** A = Spawned.Find(DeviceA);
			AActor** B = Spawned.Find(DeviceB);
			if (A != nullptr && B != nullptr)
			{
				UElectricalPortComponent* PortA = GetPort(*A);
				UElectricalPortComponent* PortB = GetPort(*B);
				if (PortA != nullptr && PortB != nullptr)
				{
					Cable = World->SpawnActor<AElectricalCableActor>(
					    AElectricalCableActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator);
					Cable->ConnectBetween(PortA, PortB);
					Count++;
				}
			}
		}
	}
	return Count;
}
