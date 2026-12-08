#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "DMXTypes.h"
#include "ShapeshifterSegments.generated.h"

class UDMXEntityFixturePatch;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMeshComponent;
class USpotLightComponent;

struct FShapeshifterSection
{
	float Pan = 0.0f;
	float Tilt = 0.0f;
	FLinearColor Color = FLinearColor::Black;
	float Dimmer = 0.0f;
};

struct FShapeshifterState
{
	// 0 = center, 1-6 = outer.
	FShapeshifterSection Sections[7];
	// True while a strobe or color effect needs updating over time.
	bool bAnimated = false;
};

/** ByChannel holds 0..1 values keyed by a function's first channel in the 79 channel mode. */
MAJICTRUSSRUNTIME_API FShapeshifterState DecodeShapeshifter(const TMap<int32, float>& ByChannel, float RangeDegrees, double Time = 0.0, int32 Seed = 0);

/** Drives the owner's SectionCenter and SectionPivot1..6 components from DMX. */
UCLASS(ClassGroup = (Majic), meta = (BlueprintSpawnableComponent))
class MAJICTRUSSRUNTIME_API UShapeshifterSegmentsComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UShapeshifterSegmentsComponent();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	float SectionRangeDegrees = 18.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	float IntensityScale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	float SectionDistanceMax = 1000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	float BeamAngle = 17.0f;

	/** Full angle of the evenly lit centre of each beam; it fades out from here to BeamAngle. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	float InnerBeamAngle = 10.0f;

	/** The visible cone from each section. Turn off if several heads cost too much frame rate. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	bool bShowBeams = true;

	/** Width of each cone where it leaves the section, in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	float LensRadius = 5.0f;

	/** Spotlight rotation relative to its section pivot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	FRotator BeamRotation = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	int32 LensMaterialSlot = 0;

	/** Material with a vector parameter named Color, used as emissive. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shapeshifter")
	TObjectPtr<UMaterialInterface> LensMaterial;

	void ApplyDMX(UDMXEntityFixturePatch* Patch, const FDMXNormalizedAttributeValueMap& Values);

	/** Returns the head to its undriven look: straight sections, no section light or glow. */
	void ResetSections();

	virtual void OnRegister() override;
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	struct FSectionParts
	{
		TWeakObjectPtr<USceneComponent> Pivot;
		TWeakObjectPtr<USpotLightComponent> Light;
		TWeakObjectPtr<UMaterialInstanceDynamic> Lens;
		TWeakObjectPtr<UStaticMeshComponent> Beam;
		TWeakObjectPtr<UMaterialInstanceDynamic> BeamMaterial;
		FQuat AuthoredRotation = FQuat::Identity;
	};

	TArray<FSectionParts> Parts;

	TMap<int32, float> LastByChannel;

	bool CreateParts();
	void Render();

	UFUNCTION()
	void HandleDMXReceived(UDMXEntityFixturePatch* Patch, const FDMXNormalizedAttributeValueMap& Values);
};
