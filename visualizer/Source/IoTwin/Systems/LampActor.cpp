// IoTwin - lamp: port -> device -> light, with a visible bulb.

#include "LampActor.h"

#include "Bus/CanByteSignalComponent.h"
#include "Components/StaticMeshComponent.h"
#include "IoTwin.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

ALampActor::ALampActor()
{
	PrimaryActorTick.bCanEverTick = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	Port = CreateDefaultSubobject<UElectricalPortComponent>(TEXT("ElectricalPort"));
	Port->SetupAttachment(Root);

	Device = CreateDefaultSubobject<UElectricalDeviceComponent>(TEXT("ElectricalDevice"));
	Device->SetComponentTickEnabled(true);

	Light = CreateDefaultSubobject<ULightEmitterComponent>(TEXT("LightEmitter"));
	Light->SetupAttachment(Root);
	// Just below the bulb, so the bulb itself is lit and appears to glow.
	Light->SetRelativeLocation(FVector(0.0f, 0.0f, -16.0f));
	Light->SetComponentTickEnabled(true);

	Bulb = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Bulb"));
	Bulb->SetupAttachment(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ColorMaterial(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (SphereMesh.Succeeded())
	{
		Bulb->SetStaticMesh(SphereMesh.Object);
	}
	BulbBaseMaterial = ColorMaterial.Object;
	Bulb->SetRelativeScale3D(FVector(0.25f));
	// The light sits inside the bulb: the bulb must not block it.
	Bulb->SetCastShadow(false);
	Bulb->SetCollisionProfileName(TEXT("NoCollision"));

	OriginSignal = CreateDefaultSubobject<UCanByteSignalComponent>(TEXT("OriginSignal"));
	OriginSignal->Configure(ECanSignalDirection::Receive, 0x200, false, 2);
}

void ALampActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	if (Device && Port && Device->InputPort == nullptr)
	{
		Device->InputPort = Port;
	}
	if (Light && Device && Light->Device == nullptr)
	{
		Light->Device = Device;
	}
}

void ALampActor::BeginPlay()
{
	Super::BeginPlay();

	if (Bulb && Bulb->GetStaticMesh() && BulbBaseMaterial)
	{
		BulbMaterial = UMaterialInstanceDynamic::Create(BulbBaseMaterial, this);
		Bulb->SetMaterial(0, BulbMaterial);
	}
	if (Device)
	{
		Device->OnPoweredChanged.AddDynamic(this, &ALampActor::HandlePoweredChanged);
		Device->OnPowerLevelChanged.AddDynamic(this, &ALampActor::HandlePowerLevelChanged);
		HandlePoweredChanged(Device->bIsPowered);
	}
	if (OriginSignal)
	{
		OriginSignal->OnValueChanged.AddDynamic(this, &ALampActor::HandleOriginChanged);
	}
}

void ALampActor::HandlePoweredChanged(bool bPowered)
{
	if (BulbMaterial)
	{
		const float Level = (bPowered && Device) ? Device->PowerLevel : 0.0f;
		
		// Determine the color based on power state and origin
		FLinearColor TargetColor;
		if (!bPowered)
		{
			TargetColor = BulbOffColor; // Red for OFF state
		}
		else if (OriginSignal && OriginSignal->GetValue() == 0x01) // Nucleo board
		{
			TargetColor = NucleoOnColor; // Green for Nucleo-triggered ON state
		}
		else if (OriginSignal && OriginSignal->GetValue() == 0x02) // Shortcuts
		{
			TargetColor = ShortcutOnColor; // Blue for shortcut-triggered ON state
		}
		else // Default case or no origin signal
		{
			TargetColor = BulbOnColor; // White as default
		}
		
		BulbMaterial->SetVectorParameterValue(TEXT("Color"), FMath::Lerp(BulbOffColor, TargetColor, bPowered ? FMath::Max(Level, 0.15f) : 0.0f));

		const uint8 Origin = OriginSignal ? OriginSignal->GetValue() : 0;
		UE_LOG(LogIoTwin, Log, TEXT("%s: powered=%d origin=0x%02X level=%.2f"),
			*GetName(), bPowered ? 1 : 0, Origin, Level);
	}
}

void ALampActor::HandlePowerLevelChanged(float Level)
{
	HandlePoweredChanged(Device && Device->bIsPowered);
}

void ALampActor::HandleOriginChanged(uint8 Origin)
{
	// Store the origin for use when determining bulb color
	// The actual color change will be handled in HandlePoweredChanged
	if (BulbMaterial)
	{
		HandlePoweredChanged(Device && Device->bIsPowered);
	}
}
