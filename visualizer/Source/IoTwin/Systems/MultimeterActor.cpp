// IoTwin - multimeter (Phase C): see MultimeterActor.h.

#include "MultimeterActor.h"

#include "Components/StaticMeshComponent.h"
#include "Electrical/IoTwinElectricalSubsystem.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "UObject/ConstructorHelpers.h"

AMultimeterActor::AMultimeterActor()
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
	Body->SetRelativeScale3D(FVector(0.5f, 0.3f, 0.7f));
}

UIoTwinElectricalSubsystem* AMultimeterActor::GetSubsystem() const
{
	const UWorld* World = GetWorld();
	return World != nullptr ? World->GetSubsystem<UIoTwinElectricalSubsystem>() : nullptr;
}

bool AMultimeterActor::CheckSafety()
{
	UIoTwinElectricalSubsystem* Simulation = GetSubsystem();
	LastError.Reset();
	if (Simulation == nullptr || ProbeA.IsEmpty() || ProbeB.IsEmpty())
	{
		bSafeToMeasure = false;
		LastError = TEXT("no subsystem or probes");
		return false;
	}
	float Volts = 0.0f;
	if (!Simulation->MeasureVoltage(ProbeA, ProbeB, Volts))
	{
		bSafeToMeasure = false;
		LastError = TEXT("unknown terminal");
		return false;
	}
	// Five safety rules, step "prove dead": below EL_SAFE_VOLTAGE (50 V) the
	// circuit counts as dead and Z/Riso may run.
	bSafeToMeasure = FMath::Abs(Volts) <= 50.0f;
	LastValue = Volts;
	return bSafeToMeasure;
}

bool AMultimeterActor::Measure()
{
	UIoTwinElectricalSubsystem* Simulation = GetSubsystem();
	LastError.Reset();
	if (Simulation == nullptr || ProbeA.IsEmpty() || ProbeB.IsEmpty())
	{
		LastError = TEXT("no subsystem or probes");
		OnMeasured(false);
		return false;
	}

	bool bOk = false;
	switch (Mode)
	{
	case EIoTwinMeasureMode::Volts:
	{
		float Volts = 0.0f;
		bOk = Simulation->MeasureVoltage(ProbeA, ProbeB, Volts);
		LastValue = Volts;
		bSafeToMeasure = bOk && FMath::Abs(Volts) <= 50.0f;
		break;
	}
	case EIoTwinMeasureMode::Impedance:
	{
		if (!bSafeToMeasure && !CheckSafety())
		{
			LastError = TEXT("not safe to measure (prove dead first)");
			OnMeasured(false);
			return false;
		}
		float Ohm = 0.0f;
		bOk = Simulation->MeasureImpedance(ProbeA, ProbeB, Ohm, LastFaultCurrentA);
		LastValue = Ohm;
		break;
	}
	case EIoTwinMeasureMode::Insulation:
	{
		if (!bSafeToMeasure && !CheckSafety())
		{
			LastError = TEXT("not safe to measure (prove dead first)");
			OnMeasured(false);
			return false;
		}
		float Ohm = 0.0f;
		bOk = Simulation->MeasureInsulation(ProbeA, ProbeB, Ohm);
		LastValue = Ohm;
		break;
	}
	}
	if (!bOk)
	{
		LastError = TEXT("unknown terminal");
	}
	OnMeasured(bOk);
	return bOk;
}
