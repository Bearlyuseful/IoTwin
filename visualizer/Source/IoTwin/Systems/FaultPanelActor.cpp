// IoTwin - fault panel (Phase C): see FaultPanelActor.h.

#include "FaultPanelActor.h"

#include "Components/StaticMeshComponent.h"
#include "Electrical/IoTwinElectricalSubsystem.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "UObject/ConstructorHelpers.h"

AFaultPanelActor::AFaultPanelActor()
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
	Body->SetRelativeScale3D(FVector(0.6f, 0.3f, 0.4f));
}

UIoTwinElectricalSubsystem* AFaultPanelActor::GetSubsystem() const
{
	const UWorld* World = GetWorld();
	return World != nullptr ? World->GetSubsystem<UIoTwinElectricalSubsystem>() : nullptr;
}

bool AFaultPanelActor::Apply()
{
	UIoTwinElectricalSubsystem* Simulation = GetSubsystem();
	const bool bOk = Simulation != nullptr && Simulation->ApplyFault(FaultKind, Seed);
	OnFaultApplied(bOk);
	return bOk;
}

bool AFaultPanelActor::Clear()
{
	UIoTwinElectricalSubsystem* Simulation = GetSubsystem();
	const bool bOk = Simulation != nullptr && Simulation->ClearFaults();
	OnFaultsCleared();
	return bOk;
}
