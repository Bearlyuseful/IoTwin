// IoTwin - rule inspector (Phase C): run el_rules, expose verdicts.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Electrical/IoTwinElectricalSubsystem.h"
#include "RuleInspectorActor.generated.h"

/**
 * Rule inspector (Phase C). Runs the installation checks (el_rules via the
 * subsystem) and keeps the verdicts for a HUD/inspector widget: rule id, pass/
 * fail, message. Click-to-focus is editor-side (select the device by id).
 */
UCLASS()
class IOTWIN_API ARuleInspectorActor : public AActor
{
	GENERATED_BODY()

public:
	ARuleInspectorActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Rules")
	USceneComponent* Root;

	/** Verdicts of the last Run() call, in rule order. */
	UPROPERTY(BlueprintReadOnly, Category="Rules")
	TArray<FIoTwinRuleResult> Results;

	/** Empty RuleId runs all rules; otherwise only that one (e.g. "breaker-rating"). */
	UFUNCTION(BlueprintCallable, Category="Rules")
	bool Run(const FString& RuleId = FString());

	UFUNCTION(BlueprintImplementableEvent, Category="Rules")
	void OnRulesRun(bool bOk);

private:
	UIoTwinElectricalSubsystem* GetSubsystem() const;
};
