// IoTwin - 400 V motor/fan actor (Phase D): see MotorActor.h.

#include "MotorActor.h"

#include "Components/StaticMeshComponent.h"
#include "Electrical/ElectricalModelBuilder.h"
#include "ElectricalPortComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

AMotorActor::AMotorActor()
{
	PrimaryActorTick.bCanEverTick = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (CylinderMesh.Succeeded())
	{
		Body->SetStaticMesh(CylinderMesh.Object);
	}
	Body->SetRelativeScale3D(FVector(0.4f, 0.4f, 0.6f));
	Body->SetRelativeRotation(FRotator(0.0f, 0.0f, 90.0f));

	Port = CreateDefaultSubobject<UElectricalPortComponent>(TEXT("ElectricalPort"));
	Port->SetupAttachment(Root);
}

void AMotorActor::DescribeElectrical(FElectricalModelBuilder& Builder)
{
	const FString Id = MotorId.IsEmpty() ? Builder.MakeId(this, TEXT("motor")) : Builder.SanitizeId(MotorId);
	FElectricalDeviceRef Device = Builder.AddDevice(Id, EL_MOTOR, GetName());
	if (Device)
	{
		Device->rated_power_w = RatedPowerW;
		Device->voltage_v = VoltageV;
		Device->power_factor = PowerFactor;
	}
	const FString Junction = Builder.PortId(Port);
	if (!Junction.IsEmpty())
	{
		// L1 from the port's L; L2/L3 stay open (balanced star tolerates it).
		Builder.Connect(Junction + TEXT(":L"), Id + TEXT(":L1"), TEXT("L"));
	}
}
