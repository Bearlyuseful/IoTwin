// IoTwin - breaker/fuse digital twin: see BreakerActor.h.

#include "BreakerActor.h"

#include "Components/StaticMeshComponent.h"
#include "Electrical/ElectricalModelBuilder.h"
#include "Electrical/IoTwinElectricalSubsystem.h"
#include "Engine/StaticMesh.h"
#include "HeatBarComponent.h"
#include "UObject/ConstructorHelpers.h"

ABreakerActor::ABreakerActor()
{
	PrimaryActorTick.bCanEverTick = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> BoxMesh(TEXT("/Engine/BasicShapes/Box.Box"));
	if (BoxMesh.Succeeded())
	{
		Body->SetStaticMesh(BoxMesh.Object);
	}
	Body->SetRelativeScale3D(FVector(0.4f, 0.3f, 0.6f));

	HeatBar = CreateDefaultSubobject<UHeatBarComponent>(TEXT("HeatBar"));
	HeatBar->SetupAttachment(Root);
	HeatBar->SetRelativeLocation(FVector(0.0f, 0.0f, 6.0f));
}

void ABreakerActor::DescribeElectrical(FElectricalModelBuilder& Builder)
{
	const FString Id = BreakerId.IsEmpty() ? Builder.MakeId(this, TEXT("breaker")) : Builder.SanitizeId(BreakerId);
	ResolvedId = Id;
	FElectricalDeviceRef Device = Builder.AddDevice(Id, DeviceType, GetName());
	if (Device)
	{
		Device->rated_current_a = RatedCurrentA;
	}
}

void ABreakerActor::ApplyElectrical(const UIoTwinElectricalSubsystem& Simulation)
{
	if (ResolvedId.IsEmpty())
	{
		return;
	}
	FIoTwinElectricalState State;
	if (!Simulation.GetDeviceState(ResolvedId, State))
	{
		return;
	}

	// Simplified thermal model: rise ~ (I/In)^2, no transient (visual only).
	const float Ratio = RatedCurrentA > 0.0f ? FMath::Clamp(State.Current / RatedCurrentA, 0.0f, 4.0f) : 0.0f;
	const float TempC = AmbientC + FullLoadRiseC * Ratio * Ratio;
	if (HeatBar)
	{
		HeatBar->SetTemperature(TempC);
	}

	if (State.bTripped && !bTripped)
	{
		bTripped = true;
		TrippedAtS = static_cast<float>(Simulation.GetSimulatedTime());
		OnTripped(State.Current);
	}
	else if (!State.bTripped && bTripped)
	{
		bTripped = false;
		TrippedAtS = -1.0f;
	}
}
