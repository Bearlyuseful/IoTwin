// IoTwin - rule inspector (Phase C): see RuleInspectorActor.h.

#include "RuleInspectorActor.h"

#include "Components/StaticMeshComponent.h"
#include "Electrical/IoTwinElectricalSubsystem.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "UObject/ConstructorHelpers.h"

ARuleInspectorActor::ARuleInspectorActor()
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
	Body->SetRelativeScale3D(FVector(0.5f, 0.3f, 0.5f));
}

UIoTwinElectricalSubsystem* ARuleInspectorActor::GetSubsystem() const
{
	const UWorld* World = GetWorld();
	return World != nullptr ? World->GetSubsystem<UIoTwinElectricalSubsystem>() : nullptr;
}

bool ARuleInspectorActor::Run(const FString& RuleId)
{
	UIoTwinElectricalSubsystem* Simulation = GetSubsystem();
	Results.Reset();
	const bool bOk = Simulation != nullptr && Simulation->RunRules(RuleId, Results);
	OnRulesRun(bOk);
	return bOk;
}
