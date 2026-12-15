// IoTwin - electrical simulation of the scene (in-process adapter, ADR 0008).

#include "Electrical/IoTwinElectricalSubsystem.h"

#include "Core/GM_Simulation.h"
#include "Electrical/ElectricalElement.h"
#include "Electrical/ElectricalModelBuilder.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "IoTwin.h"
#include "el_faultgen.h"
#include "el_rules.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Systems/ElectricalDeviceComponent.h"
#include "Systems/ElectricalPortComponent.h"

#include <atomic>

/**
 * Simulation thread: steps the session with a fixed time step in real time.
 * It only touches the session (lock-free towards the game thread) and never
 * waits for a frame. After a hitch (debugger, loading) it does not try to
 * catch up in a burst.
 */
class FElectricalSimulationThread : public FRunnable
{
public:
	FElectricalSimulationThread(ElSession* InSession, double InStep) : Session(InSession), Step(InStep)
	{
		Thread = FRunnableThread::Create(this, TEXT("IoTwinElectrical"), 0, TPri_AboveNormal);
	}

	virtual ~FElectricalSimulationThread() override
	{
		if (Thread)
		{
			Thread->Kill(/*bShouldWait=*/true);
			delete Thread;
		}
	}

	virtual uint32 Run() override
	{
		double Next = FPlatformTime::Seconds();
		while (!bStop.load())
		{
			const double Start = FPlatformTime::Seconds();
			el_session_step(Session, Step);
			const double End = FPlatformTime::Seconds();
			LastStepNanoseconds.store(static_cast<int64>((End - Start) * 1e9));
			Next += Step;
			if (End - Next > 0.25)
			{
				Next = End;
			}
			else if (Next > End)
			{
				FPlatformProcess::SleepNoStats(static_cast<float>(Next - End));
			}
		}
		return 0;
	}

	virtual void Stop() override { bStop.store(true); }

	bool IsValid() const { return Thread != nullptr; }

	std::atomic<int64> LastStepNanoseconds{0};

private:
	ElSession* Session;
	double Step;
	std::atomic<bool> bStop{false};
	FRunnableThread* Thread = nullptr;
};

void UIoTwinElectricalSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bEnabled = !FParse::Param(FCommandLine::Get(), TEXT("IoTwinElectricalDisabled"));
	double After = 0.0;
	if (FParse::Value(FCommandLine::Get(), TEXT("IoTwinShortCircuitAfter="), After) && After > 0.0)
	{
		ShortCircuitAfter = After;
	}
	StartTime = FPlatformTime::Seconds();
}

void UIoTwinElectricalSubsystem::Deinitialize()
{
	Stop();
	Super::Deinitialize();
}

bool UIoTwinElectricalSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UIoTwinElectricalSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UIoTwinElectricalSubsystem, STATGROUP_Tickables);
}

UIoTwinElectricalSubsystem* UIoTwinElectricalSubsystem::Get(const UObject* WorldContextObject)
{
	const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UIoTwinElectricalSubsystem>() : nullptr;
}

void UIoTwinElectricalSubsystem::Stop()
{
	// The thread goes first: it is the only other user of the session.
	delete Runner;
	Runner = nullptr;
	el_session_destroy(Session);
	Session = nullptr;
	DeviceIds.Reset();
	ConnectionIds.Reset();
	ConnectionTemps.Reset();
	States.Reset();
	PortIds.Reset();
	Elements.Reset();
	DisplayNames.Reset();
	bShortCircuit = false;
}

void UIoTwinElectricalSubsystem::Rebuild()
{
	Stop();
	bTopologyDirty = false;
	UWorld* World = GetWorld();
	if (!bEnabled || World == nullptr)
	{
		return;
	}

	// Keep switch/breaker positions across the rebuild: snapshot the on-states
	// of the old model and re-apply them to the new one below (a step towards
	// incremental topology: breaker states survive wiring changes).
	TMap<FString, bool> SavedOn;
	if (Session != nullptr)
	{
		const ElModel* Old = el_session_model(Session);
		for (size_t i = 0; i < Old->device_count; ++i)
		{
			if (Old->devices[i].on)
			{
				SavedOn.Add(UTF8_TO_TCHAR(Old->devices[i].id), true);
			}
		}
	}

	ElModel Model;
	el_model_init(&Model);
	FElectricalModelBuilder Builder(Model);

	// 1. Every port is a junction (L, N, PE).
	TArray<UElectricalPortComponent*> Ports;
	TArray<IElectricalElement*> Found;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		TArray<UElectricalPortComponent*> ActorPorts;
		Actor->GetComponents(ActorPorts);
		Ports.Append(ActorPorts);
		if (IElectricalElement* Element = Cast<IElectricalElement>(Actor))
		{
			Found.Add(Element);
			Elements.Add(Actor);
		}
		for (UActorComponent* Component : Actor->GetComponents())
		{
			if (IElectricalElement* Element = Cast<IElectricalElement>(Component))
			{
				Found.Add(Element);
				Elements.Add(Component);
			}
		}
	}
	for (const UElectricalPortComponent* Port : Ports)
	{
		const FString Id = Builder.AddPort(Port);
		if (!Id.IsEmpty())
		{
			PortIds.Add(Port, Id);
		}
	}

	// 2. Supplies, loads, cables, ...
	for (IElectricalElement* Element : Found)
	{
		Element->DescribeElectrical(Builder);
	}

	// 3. Remaining wires between ports: short links for L, N and PE.
	for (const UElectricalPortComponent* Port : Ports)
	{
		for (const UElectricalPortComponent* Other : Port->GetConnections())
		{
			if (Other == nullptr || Other < Port || Builder.IsWireClaimed(Port, Other) || !PortIds.Contains(Other))
			{
				continue; // each wire once
			}
			Builder.ClaimWire(Port, Other);
			const FString A = Builder.PortId(Port);
			const FString B = Builder.PortId(Other);
			for (const TCHAR* Terminal : {TEXT("L"), TEXT("N"), TEXT("PE")})
			{
				Builder.Connect(A + TEXT(":") + Terminal, B + TEXT(":") + Terminal, Terminal);
			}
		}
	}

	bool bHasSupply = false;
	for (size_t i = 0; i < Model.device_count; ++i)
	{
		bHasSupply |= Model.devices[i].type == EL_SUPPLY;
	}
	if (!bHasSupply)
	{
		el_model_free(&Model);
		UE_LOG(LogIoTwin, Log, TEXT("Electrical simulation: no supply in the scene, not started"));
		return;
	}

	const size_t DeviceCount = Model.device_count;
	const size_t ConnectionCount = Model.connection_count;
	// Events name devices by id ("PowerSourceActor_0.F1"); the HUD shows their labels ("F1 B10").
	for (size_t i = 0; i < DeviceCount; ++i)
	{
		if (Model.devices[i].label[0] != '\0')
		{
			DisplayNames.Add(UTF8_TO_TCHAR(Model.devices[i].id), UTF8_TO_TCHAR(Model.devices[i].label));
		}
	}
	Session = el_session_create(&Model);
	if (Session == nullptr)
	{
		UE_LOG(LogIoTwin, Error, TEXT("Electrical simulation: out of memory"));
		return;
	}
	for (const TPair<FString, bool>& Saved : SavedOn)
	{
		el_model_set_on(el_session_model(Session), TCHAR_TO_UTF8(*Saved.Key), 1.0);
	}
	for (size_t i = 0; i < DeviceCount; ++i)
	{
		DeviceIds.Add(UTF8_TO_TCHAR(el_session_device_id(Session, i)), static_cast<int32>(i));
	}
	const ElModel* Built = el_session_model(Session);
	for (size_t i = 0; i < ConnectionCount; ++i)
	{
		ConnectionIds.Add(UTF8_TO_TCHAR(Built->connections[i].id), static_cast<int32>(i));
	}
	States.SetNum(static_cast<int32>(DeviceCount));
	Runner = new FElectricalSimulationThread(Session, FMath::Max(0.001, static_cast<double>(StepSeconds)));
	UE_LOG(LogIoTwin, Log, TEXT("Electrical simulation started: %d devices, %d conductors, %d elements, step %.0f ms%s"),
		static_cast<int32>(DeviceCount), static_cast<int32>(ConnectionCount), Elements.Num(), StepSeconds * 1000.0f,
		Builder.GetFailures() > 0 ? TEXT(" (with errors, see above)") : TEXT(""));
}

void UIoTwinElectricalSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (bTopologyDirty)
	{
		Rebuild();
	}
	if (Session == nullptr)
	{
		return;
	}
	ApplySnapshot();

	if (ShortCircuitAfter > 0.0 && FPlatformTime::Seconds() - StartTime >= ShortCircuitAfter)
	{
		ShortCircuitAfter = -1.0;
		// The port of a load, preferably the one of the generated demo (the lamp).
		const UElectricalDeviceComponent* Target = nullptr;
		for (const TWeakObjectPtr<UObject>& Object : Elements)
		{
			const UElectricalDeviceComponent* Load = Cast<UElectricalDeviceComponent>(Object.Get());
			if (Load && Load->InputPort && (Target == nullptr || Load->GetOwner()->ActorHasTag(AGM_Simulation::DemoTag)))
			{
				Target = Load;
			}
		}
		if (Target)
		{
			UE_LOG(LogIoTwin, Log, TEXT("Short circuit at %s (-IoTwinShortCircuitAfter)"), *GetPortDeviceId(Target->InputPort));
			ToggleShortCircuit(Target->InputPort);
		}
	}
}

void UIoTwinElectricalSubsystem::ApplySnapshot()
{
	const ElSnapshot* Snapshot = el_session_snapshot(Session);
	if (Snapshot->step > 0)
	{
		SimulatedTime = Snapshot->time_s;
		const int32 Count = FMath::Min(States.Num(), static_cast<int32>(Snapshot->device_count));
		for (int32 i = 0; i < Count; ++i)
		{
			const ElDeviceState& In = Snapshot->devices[i];
			FIoTwinElectricalState& Out = States[i];
			Out.Voltage = static_cast<float>(In.voltage_v);
			Out.Current = static_cast<float>(In.current_a);
			Out.Power = static_cast<float>(In.power_w);
			Out.ResidualCurrent = static_cast<float>(In.residual_a);
			Out.Level = static_cast<float>(In.level);
			Out.bOn = (In.flags & EL_STATE_ON) != 0;
			Out.bTripped = (In.flags & EL_STATE_TRIPPED) != 0;
			Out.bPowered = (In.flags & EL_STATE_POWERED) != 0;
		}
		ConnectionTemps.SetNum(static_cast<int32>(Snapshot->connection_count));
		for (size_t i = 0; i < Snapshot->connection_count; ++i)
		{
			ConnectionTemps[i] = static_cast<float>(Snapshot->connection_temp_c[i]);
		}
	}

	ElEvent Event;
	while (el_session_next_event(Session, &Event))
	{
		FString Message = UTF8_TO_TCHAR(Event.text);
		UE_LOG(LogIoTwin, Log, TEXT("Electrical: %.2f s  %s"), Event.time_s, *Message);
		FString Device;
		FString Rest;
		if (Message.Split(TEXT(" "), &Device, &Rest))
		{
			if (const FString* Label = DisplayNames.Find(Device))
			{
				Message = *Label + TEXT(" ") + Rest;
			}
		}
		const FString Text = FString::Printf(TEXT("%.2f s  %s"), Event.time_s, *Message);
		RecentEvents.Add(Text);
		if (RecentEvents.Num() > 5)
		{
			RecentEvents.RemoveAt(0);
		}
		OnElectricalEvent.Broadcast(Text);
		const EIoTwinElectricalEventCategory Category = ClassifyEvent(Message);
		OnElectricalEventCategorized.Broadcast(Text, Category);
		OnMqttEvent.Broadcast(Text, Category);
		OnMqttDeviceEvent.Broadcast(Device, CategoryKindName(Category), Text);
	}

	for (const TPair<TWeakObjectPtr<const UElectricalPortComponent>, FString>& Port : PortIds)
	{
		if (UElectricalPortComponent* Component = const_cast<UElectricalPortComponent*>(Port.Key.Get()))
		{
			Component->SetSimulatedVoltage(GetPortVoltage(Component));
		}
	}
	for (const TWeakObjectPtr<UObject>& Object : Elements)
	{
		if (IElectricalElement* Element = Cast<IElectricalElement>(Object.Get()))
		{
			Element->ApplyElectrical(*this);
		}
	}
}

bool UIoTwinElectricalSubsystem::SendCommand(const ElCommand& Command)
{
	if (Session == nullptr)
	{
		return false;
	}
	if (!el_session_send(Session, &Command))
	{
		UE_LOG(LogIoTwin, Warning, TEXT("Electrical simulation: command queue full"));
		return false;
	}
	return true;
}

bool UIoTwinElectricalSubsystem::GetDeviceState(const FString& DeviceId, FIoTwinElectricalState& OutState) const
{
	const int32* Index = DeviceIds.Find(DeviceId);
	if (Index == nullptr || !States.IsValidIndex(*Index) || SimulatedTime <= 0.0)
	{
		return false;
	}
	OutState = States[*Index];
	return true;
}

FString UIoTwinElectricalSubsystem::GetPortDeviceId(const UElectricalPortComponent* Port) const
{
	const FString* Id = PortIds.Find(Port);
	return Id ? *Id : FString();
}

float UIoTwinElectricalSubsystem::GetPortVoltage(const UElectricalPortComponent* Port) const
{
	FIoTwinElectricalState State;
	return GetDeviceState(GetPortDeviceId(Port), State) ? State.Voltage : 0.0f;
}

float UIoTwinElectricalSubsystem::GetLastStepMicroseconds() const
{
	return Runner ? static_cast<float>(Runner->LastStepNanoseconds.load()) / 1000.0f : 0.0f;
}

bool UIoTwinElectricalSubsystem::SetDeviceOn(const FString& DeviceId, bool bOn)
{
	return SendCommand(el_command(EL_CMD_SET_ON, TCHAR_TO_UTF8(*DeviceId), nullptr, bOn ? 1.0 : 0.0));
}

bool UIoTwinElectricalSubsystem::SetDimmerLevel(const FString& DeviceId, float Level)
{
	return SendCommand(el_command(EL_CMD_SET_LEVEL, TCHAR_TO_UTF8(*DeviceId), nullptr, FMath::Clamp(Level, 0.0f, 1.0f)));
}

bool UIoTwinElectricalSubsystem::AddFault(const FString& TerminalA, const FString& TerminalB, float Ohm)
{
	const FTCHARToUTF8 A(*TerminalA);
	const FTCHARToUTF8 B(*TerminalB);
	return SendCommand(el_command(EL_CMD_ADD_FAULT, A.Get(), B.Get(), FMath::Max(0.0f, Ohm)));
}

bool UIoTwinElectricalSubsystem::ClearFaults()
{
	bShortCircuit = false;
	return SendCommand(el_command(EL_CMD_CLEAR_FAULTS, nullptr, nullptr, 0.0));
}

bool UIoTwinElectricalSubsystem::ToggleShortCircuit(UElectricalPortComponent* Port)
{
	if (bShortCircuit)
	{
		return ClearFaults();
	}
	const FString Id = GetPortDeviceId(Port);
	if (Id.IsEmpty() || !AddFault(Id + TEXT(":L"), Id + TEXT(":N"), 0.0f))
	{
		return false;
	}
	bShortCircuit = true;
	return true;
}

int32 UIoTwinElectricalSubsystem::ResetProtection()
{
	int32 Count = 0;
	for (const TPair<FString, int32>& Device : DeviceIds)
	{
		if (States.IsValidIndex(Device.Value) && States[Device.Value].bTripped &&
			SendCommand(el_command(EL_CMD_RESET, TCHAR_TO_UTF8(*Device.Key), nullptr, 0.0)))
		{
			++Count;
		}
	}
	return Count;
}

FString UIoTwinElectricalSubsystem::CategoryKindName(EIoTwinElectricalEventCategory Category)
{
	// Lower-case kind token for the iotwin/events/<device>/<kind> topic scheme.
	switch (Category)
	{
	case EIoTwinElectricalEventCategory::Trip:		return TEXT("trip");
	case EIoTwinElectricalEventCategory::Overheat:	return TEXT("overheat");
	case EIoTwinElectricalEventCategory::Residual:	return TEXT("residual");
	case EIoTwinElectricalEventCategory::Fault:		return TEXT("fault");
	default:										return TEXT("info");
	}
}

EIoTwinElectricalEventCategory UIoTwinElectricalSubsystem::ClassifyEvent(const FString& Message)
{
	// The core sends free text; the category is a keyword match so the visual
	// language can colour events without the core knowing about UE.
	if (Message.Contains(TEXT("trip"), ESearchCase::IgnoreCase))
	{
		return EIoTwinElectricalEventCategory::Trip;
	}
	if (Message.Contains(TEXT("overheat"), ESearchCase::IgnoreCase) ||
		Message.Contains(TEXT("temperature"), ESearchCase::IgnoreCase))
	{
		return EIoTwinElectricalEventCategory::Overheat;
	}
	if (Message.Contains(TEXT("residual"), ESearchCase::IgnoreCase) ||
		Message.Contains(TEXT("RCD"), ESearchCase::ExactCase))
	{
		return EIoTwinElectricalEventCategory::Residual;
	}
	if (Message.Contains(TEXT("fault"), ESearchCase::IgnoreCase))
	{
		return EIoTwinElectricalEventCategory::Fault;
	}
	return EIoTwinElectricalEventCategory::Info;
}

bool UIoTwinElectricalSubsystem::RunRules(const FString& RuleId, TArray<FIoTwinRuleResult>& OutResults)
{
	OutResults.Reset();
	if (Session == nullptr)
	{
		return false;
	}
	ElRuleResult Results[64];
	const FTCHARToUTF8 Id(*RuleId);
	const size_t Count = el_rules_run(el_session_model(Session), RuleId.IsEmpty() ? nullptr : Id.Get(), Results, 64);
	for (size_t i = 0; i < Count; ++i)
	{
		FIoTwinRuleResult& Out = OutResults.AddDefaulted_GetRef();
		Out.Id = UTF8_TO_TCHAR(Results[i].id);
		Out.Verdict = UTF8_TO_TCHAR(el_rule_verdict_name(Results[i].verdict));
		Out.Target = UTF8_TO_TCHAR(Results[i].target);
		Out.Message = UTF8_TO_TCHAR(Results[i].message);
	}
	return Count > 0 || RuleId.IsEmpty();
}

bool UIoTwinElectricalSubsystem::ApplyFault(const FString& Kind, int32 Seed)
{
	if (Session == nullptr)
	{
		return false;
	}
	ElModel* Model = el_session_model(Session);
	if (Kind.IsEmpty())
	{
		ElFaultPlan Plans[3];
		return el_faultgen_random(Model, static_cast<uint32_t>(FMath::Max(0, Seed)), Plans, 3) > 0;
	}
	const FTCHARToUTF8 Name(*Kind);
	ElFaultKind FaultKind;
	if (!el_faultgen_kind_from_name(Name.Get(), &FaultKind))
	{
		return false;
	}
	ElFaultPlan Plan;
	FMemory::Memset(&Plan, 0, sizeof(Plan));
	return el_faultgen_apply(Model, FaultKind, &Plan);
}

bool UIoTwinElectricalSubsystem::StartTraining(const FString& Kind)
{
	if (Session == nullptr)
	{
		return false;
	}
	ElModel* Model = el_session_model(Session);
	ElFaultKind FaultKind = EL_FGEN_INSULATION;
	if (!Kind.IsEmpty())
	{
		const FTCHARToUTF8 Name(*Kind);
		if (!el_faultgen_kind_from_name(Name.Get(), &FaultKind))
		{
			return false;
		}
	}
	FMemory::Memset(&Training, 0, sizeof(Training));
	bTraining = el_training_begin(Model, &Training, FaultKind);
	return bTraining;
}

bool UIoTwinElectricalSubsystem::TrainIsolate(const FString& BreakerId)
{
	return Session != nullptr && bTraining &&
	       el_training_isolate(el_session_model(Session), &Training, TCHAR_TO_UTF8(*BreakerId));
}

bool UIoTwinElectricalSubsystem::TrainVerify(const FString& TerminalA, const FString& TerminalB)
{
	return Session != nullptr && bTraining &&
	       el_training_verify(el_session_model(Session), &Training, TCHAR_TO_UTF8(*TerminalA),
	                          TCHAR_TO_UTF8(*TerminalB));
}

bool UIoTwinElectricalSubsystem::TrainFix()
{
	return Session != nullptr && bTraining && el_training_fix(el_session_model(Session), &Training);
}

bool UIoTwinElectricalSubsystem::TrainRestore(const FString& BreakerId)
{
	const bool Ok = Session != nullptr && bTraining &&
	                el_training_restore(el_session_model(Session), &Training, TCHAR_TO_UTF8(*BreakerId));
	if (Ok && Training.stage == EL_TRAIN_DONE)
	{
		bTraining = false;
	}
	return Ok;
}

double UIoTwinElectricalSubsystem::GetTrainingScore() const
{
	return Session != nullptr && bTraining ? el_training_score(el_session_model(Session), &Training) : 0.0;
}

void UIoTwinElectricalSubsystem::GetTrainingRules(TArray<bool>& OutRules) const
{
	OutRules.Reset(5);
	for (int i = 0; i < 5; i++)
	{
		OutRules.Add(bTraining && Training.rules[i]);
	}
}

bool UIoTwinElectricalSubsystem::MeasureVoltage(const FString& TerminalA, const FString& TerminalB, float& OutVolts)
{
	if (Session == nullptr)
	{
		return false;
	}
	const FTCHARToUTF8 A(*TerminalA);
	const FTCHARToUTF8 B(*TerminalB);
	ElPhasor Voltage;
	if (!el_model_measure_voltage(el_session_model(Session), A.Get(), B.Get(), &Voltage))
	{
		return false;
	}
	OutVolts = static_cast<float>(FMath::Sqrt(Voltage.re * Voltage.re + Voltage.im * Voltage.im));
	return true;
}

bool UIoTwinElectricalSubsystem::MeasureImpedance(const FString& TerminalA, const FString& TerminalB, float& OutOhm,
	float& OutFaultCurrentA)
{
	if (Session == nullptr)
	{
		return false;
	}
	const FTCHARToUTF8 A(*TerminalA);
	const FTCHARToUTF8 B(*TerminalB);
	ElPhasor Impedance;
	if (!el_model_measure_impedance(el_session_model(Session), A.Get(), B.Get(), &Impedance))
	{
		return false;
	}
	OutOhm = static_cast<float>(FMath::Sqrt(Impedance.re * Impedance.re + Impedance.im * Impedance.im));
	// Fault current: supply voltage over the loop impedance (magnitude).
	OutFaultCurrentA = OutOhm > 0.0f ? 230.0f / OutOhm : 0.0f;
	return true;
}

bool UIoTwinElectricalSubsystem::MeasureInsulation(const FString& TerminalA, const FString& TerminalB, float& OutOhm)
{
	if (Session == nullptr)
	{
		return false;
	}
	const FTCHARToUTF8 A(*TerminalA);
	const FTCHARToUTF8 B(*TerminalB);
	double Ohm = 0.0;
	if (!el_model_measure_insulation(el_session_model(Session), A.Get(), B.Get(), &Ohm))
	{
		return false;
	}
	OutOhm = static_cast<float>(Ohm);
	return true;
}

bool UIoTwinElectricalSubsystem::SetConnectionOpen(const FString& ConnectionId, bool bOpen)
{
	return SendCommand(el_command(EL_CMD_SET_OPEN, TCHAR_TO_UTF8(*ConnectionId), nullptr, bOpen ? 1.0 : 0.0));
}

bool UIoTwinElectricalSubsystem::PressTest(const FString& RcdId)
{
	return SendCommand(el_command(EL_CMD_PRESS_TEST, TCHAR_TO_UTF8(*RcdId), nullptr, 0.0));
}

bool UIoTwinElectricalSubsystem::GetCableTempC(const FString& ConnectionId, float& OutTempC) const
{
	const int32* Index = ConnectionIds.Find(ConnectionId);
	if (Index == nullptr || !ConnectionTemps.IsValidIndex(*Index))
	{
		return false;
	}
	OutTempC = ConnectionTemps[*Index];
	return true;
}

void UIoTwinElectricalSubsystem::GetConnectionTemps(TArray<FString>& OutConnectionIds, TArray<float>& OutTempC) const
{
	OutConnectionIds.Reset(ConnectionIds.Num());
	OutTempC.Reset(ConnectionTemps.Num());
	for (const TPair<FString, int32>& Pair : ConnectionIds)
	{
		OutConnectionIds.Add(Pair.Key);
		OutTempC.Add(ConnectionTemps.IsValidIndex(Pair.Value) ? ConnectionTemps[Pair.Value] : 0.0f);
	}
}
