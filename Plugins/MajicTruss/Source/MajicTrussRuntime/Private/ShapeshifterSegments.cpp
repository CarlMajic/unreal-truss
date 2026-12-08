#include "ShapeshifterSegments.h"

#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DMXFixtureActor.h"
#include "Engine/StaticMesh.h"
#include "Game/DMXComponent.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXEntityFixtureType.h"
#include "LightFixtureActor.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	constexpr int32 SectionCount = 7;
	constexpr int32 ModeChannels = 79;

	uint32 StepHash(double Step, int32 Seed)
	{
		const int64 Key[2] = {static_cast<int64>(Step), Seed};
		return FCrc::MemCrc32(Key, sizeof(Key));
	}

	// The manual gives the DMX ranges but no speeds, so the rates here are estimates.
	bool IsShutterOpen(int32 Shutter, int32 Function, double Time, int32 Seed)
	{
		if (Shutter <= 23 || Shutter >= 230)
		{
			return Shutter >= 230;
		}
		const double FlashesPerSecond = FMath::Lerp(1.0, 20.0, (Shutter - 24) / 205.0);
		if (Function <= 23)
		{
			return FMath::Frac(Time * FlashesPerSecond) < 0.5;
		}
		// 230 and up is the random strobe that all fixtures share.
		return (StepHash(FMath::FloorToDouble(Time * FlashesPerSecond * 2.0), Function >= 230 ? 0 : Seed) & 1) != 0;
	}

	USceneComponent* FindPivot(const AActor* Owner, int32 Index)
	{
		const FName Name = Index == 0 ? FName(TEXT("SectionCenter")) : FName(*FString::Printf(TEXT("SectionPivot%d"), Index));
		TArray<USceneComponent*> Components;
		Owner->GetComponents(Components);
		USceneComponent** Found = Components.FindByPredicate([Name](const USceneComponent* Component) { return Component->GetFName() == Name; });
		return Found ? *Found : nullptr;
	}

	FQuat AuthoredRotationOf(const USceneComponent* Pivot)
	{
		return CastChecked<USceneComponent>(Pivot->GetArchetype())->GetRelativeRotation().Quaternion();
	}

	FName SectionLightName(int32 Index)
	{
		return FName(*FString::Printf(TEXT("SectionLight%d"), Index));
	}

	FName SectionBeamName(int32 Index)
	{
		return FName(*FString::Printf(TEXT("SectionBeam%d"), Index));
	}

	// The brightness one section gets of the head's output.
	float SectionOutput(const AActor* Owner, float Scale)
	{
		const ADMXFixtureActor* Fixture = Cast<ADMXFixtureActor>(Owner);
		return Scale * (Fixture ? Fixture->LightIntensityMax * Fixture->SpotlightIntensityScale : 2000.0f) / SectionCount;
	}

	// The LEDs are the small meshes attached to the section's mesh.
	TArray<UStaticMeshComponent*> FindLeds(const USceneComponent* Pivot)
	{
		TArray<USceneComponent*> Descendants;
		Pivot->GetChildrenComponents(true, Descendants);
		TArray<UStaticMeshComponent*> Leds;
		for (USceneComponent* Descendant : Descendants)
		{
			UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Descendant);
			if (Mesh && Mesh->GetAttachParent() != Pivot)
			{
				Leds.Add(Mesh);
			}
		}
		return Leds;
	}
}

FShapeshifterState DecodeShapeshifter(const TMap<int32, float>& ByChannel, float RangeDegrees, double Time, int32 Seed)
{
	auto Value = [&ByChannel](int32 Channel, float Missing)
	{
		const float* Found = ByChannel.Find(Channel);
		return Found ? *Found : Missing;
	};

	auto Dmx = [&Value](int32 Channel, float Missing)
	{
		return FMath::RoundToInt(Value(Channel, Missing) * 255.0f);
	};

	FShapeshifterState State;
	const int32 Shutter = Dmx(10, 1.0f);
	const float Master = IsShutterOpen(Shutter, Dmx(9, 0.0f), Time, Seed) ? Value(11, 0.0f) : 0.0f;
	State.bAnimated = Shutter > 23 && Shutter < 230;
	const int32 HeadMix = Dmx(8, 0.0f);

	// Channel 17 picks a module movement and 18 its speed (stopped below 4, as on the fixture). The
	// four patterns are our own: the manual does not describe the ones built into the light.
	const int32 Effect = Dmx(17, 0.0f);
	const int32 Rate = Dmx(18, 0.0f);
	const double Phase = Rate >= 4 ? Time * FMath::Lerp(0.05, 1.5, (Rate - 4) / 251.0) * UE_DOUBLE_TWO_PI : 0.0;
	State.bAnimated |= Effect >= 8 && Rate >= 4;

	for (int32 Index = 0; Index < SectionCount; ++Index)
	{
		FShapeshifterSection& Section = State.Sections[Index];
		// The center starts at 26; outer sections are 8 channels each from 32, after their pan and tilt.
		const int32 Base = 32 + 8 * (Index - 1);
		const int32 Red = Index == 0 ? 26 : Base + 2;
		const int32 Dimmer = Index == 0 ? 30 : Base + 6;
		if (Index > 0)
		{
			Section.Pan = (Value(Base, 0.5f) - 0.5f) * 2.0f * RangeDegrees;
			Section.Tilt = (Value(Base + 1, 0.5f) - 0.5f) * 2.0f * RangeDegrees;
		}
		if (Index > 0 && Effect >= 8)
		{
			// Where this module sits, counter-clockwise from the right seen from the front.
			const double Around = FMath::DegreesToRadians(60.0 * Index);
			double Toward = Around;
			double Reach = RangeDegrees;
			if (Effect < 70) // flower: all open and close
			{
				Reach *= FMath::Cos(Phase);
			}
			else if (Effect < 132) // wave: the opening travels around the ring
			{
				Reach *= FMath::Cos(Phase - Around);
			}
			else if (Effect < 194) // circle: all aim the same way and go round
			{
				Toward = Phase;
			}
			else // swirl: each circles, offset from its neighbors
			{
				Toward += Phase;
			}
			// Negative pan and tilt aim a beam to the viewer's right and up.
			Section.Pan = static_cast<float>(-Reach * FMath::Cos(Toward));
			Section.Tilt = static_cast<float>(-Reach * FMath::Sin(Toward));
		}
		Section.Color = FLinearColor(Value(Red, 0.0f), Value(Red + 1, 0.0f), Value(Red + 2, 0.0f));
		Section.Dimmer = Value(Dimmer, 0.0f) * Master;

		// A section's own color function wins; otherwise the head's applies.
		const int32 OwnMix = Dmx(Index == 0 ? 29 : Base + 5, 0.0f);
		const int32 Mix = OwnMix >= 16 ? OwnMix : HeadMix;
		if (Mix >= 16 && Mix <= 31)
		{
			Section.Color = FLinearColor(1.0f - Section.Color.R, 1.0f - Section.Color.G, 1.0f - Section.Color.B);
		}
		else if (Mix >= 32 && Mix <= 63)
		{
			// The red channel sets the speed of the cycle and random functions.
			const float Speed = Section.Color.R;
			const float Hue = Mix <= 47
				? static_cast<float>(FMath::Frac(Time * FMath::Lerp(0.05, 1.0, Speed)) * 360.0)
				: static_cast<float>(StepHash(FMath::FloorToDouble(Time * FMath::Lerp(0.2, 5.0, Speed)), Seed + Index) % 360);
			Section.Color = FLinearColor(Hue, 1.0f, 1.0f).HSVToLinearRGB();
			State.bAnimated = true;
		}
	}
	return State;
}

void UShapeshifterSegmentsComponent::ApplyDMX(UDMXEntityFixturePatch* Patch, const FDMXNormalizedAttributeValueMap& Values)
{
	const FDMXFixtureMode* Mode = Patch ? Patch->GetActiveMode() : nullptr;
	if (!Mode)
	{
		return;
	}

	TMap<int32, float> ByChannel;
	int32 LastChannel = 0;
	for (const FDMXFixtureFunction& Function : Mode->Functions)
	{
		LastChannel = FMath::Max(LastChannel, Function.Channel + Function.GetNumChannels() - 1);
		if (const float* Found = Values.Map.Find(Function.Attribute))
		{
			ByChannel.Add(Function.Channel, *Found);
		}
	}
	if (LastChannel != ModeChannels)
	{
		return;
	}

	LastByChannel = MoveTemp(ByChannel);
	Render();
}

UShapeshifterSegmentsComponent::UShapeshifterSegmentsComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	bTickInEditor = true;
}

void UShapeshifterSegmentsComponent::ResetSections()
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	for (int32 Index = 0; Index < SectionCount; ++Index)
	{
		if (USpotLightComponent* Light = FindObjectFast<USpotLightComponent>(Owner, SectionLightName(Index)))
		{
			Light->SetIntensity(0.0f);
		}
		if (UStaticMeshComponent* Beam = FindObjectFast<UStaticMeshComponent>(Owner, SectionBeamName(Index)))
		{
			Beam->SetVisibility(false);
		}
		USceneComponent* Pivot = FindPivot(Owner, Index);
		if (!Pivot)
		{
			continue;
		}
		Pivot->SetRelativeRotation(AuthoredRotationOf(Pivot));
		for (UStaticMeshComponent* Led : FindLeds(Pivot))
		{
			if (Cast<UMaterialInstanceDynamic>(Led->GetMaterial(LensMaterialSlot)))
			{
				const UStaticMeshComponent* Authored = CastChecked<UStaticMeshComponent>(Led->GetArchetype());
				Led->SetMaterial(LensMaterialSlot, Authored->OverrideMaterials.IsValidIndex(LensMaterialSlot) ? Authored->OverrideMaterials[LensMaterialSlot].Get() : nullptr);
			}
		}
	}

	if (ADMXFixtureActor* Fixture = Cast<ADMXFixtureActor>(Owner); Fixture && Fixture->SpotLight)
	{
		Fixture->SpotLight->SetVisibility(true);
	}

	Parts.Reset();
	LastByChannel.Reset();
	SetComponentTickEnabled(false);
}

void UShapeshifterSegmentsComponent::OnRegister()
{
	Super::OnRegister();

	// A level or copy can carry the last DMX look with it; start undriven.
	ResetSections();
}

void UShapeshifterSegmentsComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	Render();
}

void UShapeshifterSegmentsComponent::Render()
{
	if (!CreateParts())
	{
		return;
	}

	const FShapeshifterState State = DecodeShapeshifter(LastByChannel, SectionRangeDegrees, GetWorld()->GetTimeSeconds(), static_cast<int32>(GetOwner()->GetUniqueID()));
	for (int32 Index = 0; Index < SectionCount; ++Index)
	{
		const FShapeshifterSection& Section = State.Sections[Index];
		const FSectionParts& Part = Parts[Index];
		Part.Pivot->SetRelativeRotation(Part.AuthoredRotation * FRotator(0.0f, Section.Pan, Section.Tilt).Quaternion());
		Part.Light->SetLightColor(Section.Color);
		// The same brightness rule as other fixtures, with the head's output shared by the sections.
		const float Steradians = UE_TWO_PI * (1.0f - Part.Light->GetCosHalfConeAngle());
		Part.Light->SetIntensity(Section.Dimmer * SectionOutput(GetOwner(), IntensityScale) / FMath::Max(Steradians, KINDA_SMALL_NUMBER));
		if (Part.BeamMaterial.IsValid())
		{
			Part.BeamMaterial->SetVectorParameterValue(TEXT("DMX Color"), Section.Color);
			Part.BeamMaterial->SetScalarParameterValue(TEXT("DMX Dimmer"), Section.Dimmer);
			Part.Beam->SetVisibility(bShowBeams && Section.Dimmer > 0.0f);
		}
		if (Part.Lens.IsValid())
		{
			Part.Lens->SetVectorParameterValue(TEXT("Color"), Section.Color * Section.Dimmer);
		}
	}
	SetComponentTickEnabled(State.bAnimated);
}

void UShapeshifterSegmentsComponent::BeginPlay()
{
	Super::BeginPlay();

	if (UDMXComponent* DMX = GetOwner()->FindComponentByClass<UDMXComponent>())
	{
		DMX->OnFixturePatchReceived.AddUniqueDynamic(this, &UShapeshifterSegmentsComponent::HandleDMXReceived);
	}
}

bool UShapeshifterSegmentsComponent::CreateParts()
{
	if (Parts.Num() == SectionCount && !Parts.ContainsByPredicate([](const FSectionParts& Part) { return !Part.Pivot.IsValid() || !Part.Light.IsValid(); }))
	{
		return true;
	}

	AActor* Owner = GetOwner();
	Parts.Reset();
	for (int32 Index = 0; Index < SectionCount; ++Index)
	{
		USceneComponent* Pivot = FindPivot(Owner, Index);
		if (!Pivot)
		{
			Parts.Reset();
			return false;
		}

		FSectionParts& Part = Parts.AddDefaulted_GetRef();
		Part.Pivot = Pivot;
		Part.AuthoredRotation = AuthoredRotationOf(Pivot);

		// A construction rerun replaces this component but can leave its lights behind, so reuse them by name.
		USpotLightComponent* Light = FindObjectFast<USpotLightComponent>(Owner, SectionLightName(Index));
		if (!IsValid(Light))
		{
			Light = NewObject<USpotLightComponent>(Owner, SectionLightName(Index), RF_Transient);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetupAttachment(Pivot);
			const ALightFixtureActor* Wrapper = Cast<ALightFixtureActor>(Owner->GetParentActor());
			Light->SetCastShadows(!Wrapper || Wrapper->bCastShadows);
			Light->RegisterComponent();
		}
		Light->SetRelativeRotation(BeamRotation);
		Light->SetOuterConeAngle(BeamAngle * 0.5f);
		Light->SetInnerConeAngle(InnerBeamAngle * 0.5f);
		Light->SetAttenuationRadius(SectionDistanceMax);
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Part.Light = Light;

		// The visible cone in the air, drawn the way the engine's DMX fixtures draw theirs.
		UStaticMeshComponent* Beam = FindObjectFast<UStaticMeshComponent>(Owner, SectionBeamName(Index));
		if (!IsValid(Beam))
		{
			Beam = NewObject<UStaticMeshComponent>(Owner, SectionBeamName(Index), RF_Transient);
			Beam->SetMobility(EComponentMobility::Movable);
			Beam->SetupAttachment(Pivot);
			Beam->SetUsingAbsoluteScale(true);
			Beam->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Beam->SetCastShadow(false);
			Beam->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/DMXFixtures/LightFixtures/Meshes/SM_Beam_RM.SM_Beam_RM")));
			Beam->SetVisibility(false);
			Beam->RegisterComponent();
		}
		// The cone mesh runs along its negative Z axis.
		Beam->SetRelativeRotation(FRotationMatrix::MakeFromZ(-BeamRotation.Vector()).Rotator());
		if (UMaterialInterface* Source = LoadObject<UMaterialInterface>(nullptr, TEXT("/DMXFixtures/LightFixtures/DMX_Materials/MI_Beam.MI_Beam")))
		{
			UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Source, this);
			Material->SetFlags(RF_Transient);
			Material->SetScalarParameterValue(TEXT("DMX Max Light Distance"), SectionDistanceMax);
			Material->SetScalarParameterValue(TEXT("DMX Max Light Intensity"), SectionOutput(Owner, IntensityScale));
			Material->SetScalarParameterValue(TEXT("DMX Zoom"), BeamAngle);
			Material->SetScalarParameterValue(TEXT("DMX Lens Radius"), LensRadius);
			Beam->SetMaterial(0, Material);
			Part.Beam = Beam;
			Part.BeamMaterial = Material;
		}

		UMaterialInstanceDynamic* Lens = LensMaterial ? UMaterialInstanceDynamic::Create(LensMaterial, this) : nullptr;
		if (!Lens)
		{
			continue;
		}
		// Never saved, so a reopened level shows the authored LEDs.
		Lens->SetFlags(RF_Transient);
		for (UStaticMeshComponent* Led : FindLeds(Pivot))
		{
			Led->SetMaterial(LensMaterialSlot, Lens);
			Part.Lens = Lens;
		}
	}

	// The section lights sit inside the head, so the head must not shadow them.
	TArray<USceneComponent*> HeadParts;
	if (const USceneComponent* Head = Parts[0].Pivot->GetAttachParent())
	{
		Head->GetChildrenComponents(true, HeadParts);
	}
	for (USceneComponent* HeadPart : HeadParts)
	{
		if (UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(HeadPart))
		{
			Mesh->SetCastShadow(false);
		}
	}

	// The seven section lights replace the fixture's single matrix spotlight.
	if (ADMXFixtureActor* Fixture = Cast<ADMXFixtureActor>(Owner); Fixture && Fixture->SpotLight)
	{
		Fixture->SpotLight->SetVisibility(false);
	}
	return true;
}

void UShapeshifterSegmentsComponent::HandleDMXReceived(UDMXEntityFixturePatch* Patch, const FDMXNormalizedAttributeValueMap& Values)
{
	ApplyDMX(Patch, Values);
}
