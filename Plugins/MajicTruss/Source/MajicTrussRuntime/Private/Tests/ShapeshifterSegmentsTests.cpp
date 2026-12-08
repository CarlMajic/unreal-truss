#include "ShapeshifterSegments.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/ChildActorComponent.h"
#include "DMXFixtureActor.h"
#include "Game/DMXComponent.h"
#include "Components/SpotLightComponent.h"
#include "LightFixtureActor.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXEntityFixtureType.h"
#include "Library/DMXLibrary.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapeshifterDecodeTest, "Majic.Shapeshifter.Decode", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FShapeshifterDecodeTest::RunTest(const FString& Parameters)
{
	for (int32 N = 1; N <= 6; ++N)
	{
		const int32 Base = 32 + 8 * (N - 1);
		const TMap<int32, float> ByChannel = {{11, 0.5f}, {Base, 1.0f}, {Base + 1, 0.0f}, {Base + 2, 1.0f}, {Base + 6, 0.5f}};
		const FShapeshifterState State = DecodeShapeshifter(ByChannel, 30.0f);
		for (int32 Index = 0; Index < 7; ++Index)
		{
			const FShapeshifterSection& Section = State.Sections[Index];
			const FString What = FString::Printf(TEXT("input %d, section %d"), N, Index);
			TestEqual(What + TEXT(" pan"), Section.Pan, Index == N ? 30.0f : 0.0f);
			TestEqual(What + TEXT(" tilt"), Section.Tilt, Index == N ? -30.0f : 0.0f);
			TestEqual(What + TEXT(" dimmer"), Section.Dimmer, Index == N ? 0.25f : 0.0f);
			if (Index == N)
			{
				TestEqual(What + TEXT(" color"), Section.Color, FLinearColor(1.0f, 0.0f, 0.0f));
			}
		}
	}

	for (const FShapeshifterSection& Section : DecodeShapeshifter({}, 30.0f).Sections)
	{
		TestTrue(TEXT("no DMX is dark and straight"), Section.Pan == 0.0f && Section.Tilt == 0.0f && Section.Dimmer == 0.0f);
	}

	const FShapeshifterState Center = DecodeShapeshifter({{11, 1.0f}, {26, 1.0f}, {30, 1.0f}}, 30.0f);
	TestEqual(TEXT("center dimmer"), Center.Sections[0].Dimmer, 1.0f);
	TestEqual(TEXT("center color"), Center.Sections[0].Color, FLinearColor(1.0f, 0.0f, 0.0f));
	TestEqual(TEXT("center pan"), Center.Sections[0].Pan, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapeshifterEffectsTest, "Majic.Shapeshifter.Effects", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FShapeshifterEffectsTest::RunTest(const FString& Parameters)
{
	auto Decode = [](TMap<int32, int32> Dmx, double Time)
	{
		// Center section, full red, full master and center dimmer.
		TMap<int32, float> ByChannel = {{11, 1.0f}, {26, 1.0f}, {30, 1.0f}};
		for (const TPair<int32, int32>& Value : Dmx)
		{
			ByChannel.Add(Value.Key, Value.Value / 255.0f);
		}
		return DecodeShapeshifter(ByChannel, 18.0f, Time, 7);
	};

	TestEqual(TEXT("no effect leaves pan to its fader"), Decode({{17, 7}, {32, 255}}, 1.0).Sections[1].Pan, 18.0f);
	TestFalse(TEXT("a stopped effect is still"), Decode({{17, 8}, {18, 3}}, 1.0).bAnimated);
	for (const int32 Effect : {8, 70, 132, 194})
	{
		const FString What = FString::Printf(TEXT("effect %d"), Effect);
		const FShapeshifterState Early = Decode({{17, Effect}, {18, 128}}, 0.1);
		const FShapeshifterState Later = Decode({{17, Effect}, {18, 128}}, 0.4);
		TestTrue(What + TEXT(" animates"), Early.bAnimated);
		TestTrue(What + TEXT(" moves"), Early.Sections[1].Pan != Later.Sections[1].Pan || Early.Sections[1].Tilt != Later.Sections[1].Tilt);
		TestTrue(What + TEXT(" keeps the center still"), Early.Sections[0].Pan == 0.0f && Early.Sections[0].Tilt == 0.0f);
		for (const FShapeshifterSection& Section : Early.Sections)
		{
			TestTrue(What + TEXT(" stays in range"), FMath::Abs(Section.Pan) <= 18.01f && FMath::Abs(Section.Tilt) <= 18.01f);
		}
	}

	TestEqual(TEXT("shutter closed"), Decode({{10, 0}}, 0.0).Sections[0].Dimmer, 0.0f);
	TestEqual(TEXT("shutter closed top"), Decode({{10, 23}}, 0.0).Sections[0].Dimmer, 0.0f);
	TestEqual(TEXT("shutter open"), Decode({{10, 230}}, 0.0).Sections[0].Dimmer, 1.0f);
	TestFalse(TEXT("open shutter is still"), Decode({{10, 255}}, 0.0).bAnimated);

	for (const int32 Function : {0, 100, 240})
	{
		bool bLit = false;
		bool bDark = false;
		for (int32 Step = 0; Step < 400; ++Step)
		{
			const float Dimmer = Decode({{9, Function}, {10, 128}}, Step * 0.01).Sections[0].Dimmer;
			bLit |= Dimmer == 1.0f;
			bDark |= Dimmer == 0.0f;
		}
		TestTrue(FString::Printf(TEXT("strobe %d flashes"), Function), bLit && bDark);
		TestTrue(TEXT("strobe animates"), Decode({{9, Function}, {10, 128}}, 0.0).bAnimated);
	}

	const FLinearColor Cyan(0.0f, 1.0f, 1.0f);
	TestEqual(TEXT("section CMY"), Decode({{29, 20}}, 0.0).Sections[0].Color, Cyan);
	TestEqual(TEXT("head CMY reaches sections"), Decode({{8, 20}}, 0.0).Sections[0].Color, Cyan);
	for (const int32 Mode : {40, 55})
	{
		bool bChanged = false;
		const FLinearColor First = Decode({{29, Mode}}, 0.0).Sections[0].Color;
		for (int32 Step = 1; Step < 100; ++Step)
		{
			bChanged |= !Decode({{29, Mode}}, Step * 0.1).Sections[0].Color.Equals(First);
		}
		TestTrue(FString::Printf(TEXT("color function %d changes"), Mode), bChanged);
		TestTrue(TEXT("color function animates"), Decode({{29, Mode}}, 0.0).bAnimated);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapeshifterBlueprintTest, "Majic.Shapeshifter.Blueprint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FShapeshifterBlueprintTest::RunTest(const FString& Parameters)
{
	UClass* FixtureClass = LoadClass<AActor>(nullptr, TEXT("/Game/Majic_Gear/Lighting/BP_MovingMatrix.BP_MovingMatrix_C"));
	if (!TestNotNull(TEXT("BP_MovingMatrix"), FixtureClass))
	{
		return false;
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false);
	GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World);
	ALightFixtureActor* Light = World->SpawnActor<ALightFixtureActor>();
	Light->FixtureClass = FixtureClass;
	Light->RerunConstructionScripts();

	auto Child = [Light]() { return Light->FindComponentByClass<UChildActorComponent>()->GetChildActor(); };
	auto SectionLights = [&Child]()
	{
		TArray<USpotLightComponent*> All;
		Child()->GetComponents(All);
		return All.FilterByPredicate([](const USpotLightComponent* Spot) { return Spot->GetName().StartsWith(TEXT("SectionLight")); });
	};

	UShapeshifterSegmentsComponent* Driver = Child() ? Child()->FindComponentByClass<UShapeshifterSegmentsComponent>() : nullptr;
	if (TestNotNull(TEXT("driver"), Driver))
	{
		UDMXLibrary* Library = NewObject<UDMXLibrary>(GetTransientPackage());
		FDMXFixtureMode Mode;
		FDMXFixtureFunction Function;
		Function.Channel = 79;
		Mode.Functions.Add(Function);
		FDMXEntityFixtureTypeConstructionParams TypeParams;
		TypeParams.ParentDMXLibrary = Library;
		TypeParams.Modes = {Mode};
		FDMXEntityFixturePatchConstructionParams PatchParams;
		PatchParams.FixtureTypeRef.SetEntity(UDMXEntityFixtureType::CreateFixtureTypeInLibrary(TypeParams, TEXT("Type"), false));
		Driver->ApplyDMX(UDMXEntityFixturePatch::CreateFixturePatchInLibrary(PatchParams, TEXT("Patch"), false), FDMXNormalizedAttributeValueMap());
		TestEqual(TEXT("section lights"), SectionLights().Num(), 7);

		// The stopped flower effect is fully open: every outer beam must lean away from the center.
		Function.Channel = 17;
		Function.Attribute = FDMXAttributeName(TEXT("PositionEffect"));
		TypeParams.Modes[0].Functions.Insert(Function, 0);
		PatchParams.FixtureTypeRef.SetEntity(UDMXEntityFixtureType::CreateFixtureTypeInLibrary(TypeParams, TEXT("FlowerType"), false));
		FDMXNormalizedAttributeValueMap Flower;
		Flower.Map.Add(Function.Attribute, 8.0f / 255.0f);
		Driver->ApplyDMX(UDMXEntityFixturePatch::CreateFixturePatchInLibrary(PatchParams, TEXT("FlowerPatch"), false), Flower);
		TArray<USpotLightComponent*> Spots = SectionLights();
		Spots.Sort([](const USpotLightComponent& A, const USpotLightComponent& B) { return A.GetName() < B.GetName(); });
		for (int32 Index = 1; Index < Spots.Num(); ++Index)
		{
			const FVector Outward = (Spots[Index]->GetComponentLocation() - Spots[0]->GetComponentLocation()).GetSafeNormal();
			const FVector Lean = Spots[Index]->GetForwardVector() - Spots[0]->GetForwardVector();
			TestTrue(FString::Printf(TEXT("flower opens section %d outward"), Index), FVector::DotProduct(Lean, Outward) > 0.25);
		}

		// Starting play reapplies the wrapper's rendering settings to every light on the fixture.
		Light->DispatchBeginPlay();
		TestEqual(TEXT("section lights survive"), SectionLights().Num(), 7);
		for (const USpotLightComponent* Spot : SectionLights())
		{
			TestTrue(TEXT("play leaves section shadows on"), bool(Spot->CastShadows));
		}

		Light->RerunConstructionScripts();
		TestTrue(TEXT("no duplicates after rerun"), SectionLights().Num() <= 7);
		for (const USpotLightComponent* Spot : SectionLights())
		{
			TestTrue(TEXT("rerun leaves section shadows on"), bool(Spot->CastShadows));
		}
	}

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLightFunctionTest, "Majic.LightFixture.LightFunction", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLightFunctionTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ALightFixtureActor* Light = World->SpawnActor<ALightFixtureActor>();
	Light->FixtureClass = TSoftClassPtr<AActor>(FSoftObjectPath(TEXT("/Game/Majic_Gear/Lighting/BP_Aura.BP_Aura_C")));
	Light->RerunConstructionScripts();

	FDMXEntityFixtureTypeConstructionParams TypeParams;
	TypeParams.ParentDMXLibrary = NewObject<UDMXLibrary>(GetTransientPackage());
	TypeParams.Modes = {FDMXFixtureMode()};
	FDMXEntityFixturePatchConstructionParams PatchParams;
	PatchParams.FixtureTypeRef.SetEntity(UDMXEntityFixtureType::CreateFixtureTypeInLibrary(TypeParams, TEXT("Type"), false));
	UDMXEntityFixturePatch* Patch = UDMXEntityFixturePatch::CreateFixturePatchInLibrary(PatchParams, TEXT("Patch"), false);
	Light->DMX->SetFixturePatch(Patch);
	Light->RebuildFixture();

	ADMXFixtureActor* Aura =Cast<ADMXFixtureActor>(Light->FindComponentByClass<UChildActorComponent>()->GetChildActor());
	if (TestNotNull(TEXT("aura"), Aura) && TestNotNull(TEXT("its light function"), Aura->DynamicMaterialSpotLight.Get()))
	{
		// A leftover copy on the spotlight, as after a rebuild. The next DMX frame must replace it.
		Aura->SpotLight->SetLightFunctionMaterial(UMaterialInstanceDynamic::Create(Aura->SpotLightMaterialInstance, GetTransientPackage()));
		Patch->OnFixturePatchReceivedDMXNative.Broadcast(Patch, FDMXNormalizedAttributeValueMap());
		TestTrue(TEXT("spotlight uses the live light function"), Aura->SpotLight->LightFunctionMaterial == Aura->DynamicMaterialSpotLight);
	}

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapeshifterApplyTest, "Majic.Shapeshifter.Apply", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FShapeshifterApplyTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false);
	GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World);

	AActor* Actor = World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"));
	Actor->SetRootComponent(Root);
	Root->RegisterComponent();
	TArray<USceneComponent*> Pivots;
	for (int32 Index = 0; Index < 7; ++Index)
	{
		const FName Name = Index == 0 ? FName(TEXT("SectionCenter")) : FName(*FString::Printf(TEXT("SectionPivot%d"), Index));
		USceneComponent* Pivot = NewObject<USceneComponent>(Actor, Name);
		Pivot->SetupAttachment(Root);
		Pivot->RegisterComponent();
		Actor->AddInstanceComponent(Pivot);
		Pivots.Add(Pivot);
	}
	UShapeshifterSegmentsComponent* Driver = NewObject<UShapeshifterSegmentsComponent>(Actor);
	Driver->RegisterComponent();
	Driver->LensMaterial = UMaterial::GetDefaultMaterial(MD_Surface);

	UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
	Shell->SetupAttachment(Pivots[2]);
	Shell->RegisterComponent();
	UStaticMeshComponent* Led = NewObject<UStaticMeshComponent>(Actor);
	Led->SetupAttachment(Shell);
	Led->RegisterComponent();

	UDMXLibrary* Library = NewObject<UDMXLibrary>(GetTransientPackage());
	auto MakePatch = [Library](const TArray<int32>& Channels)
	{
		FDMXFixtureMode Mode;
		Mode.ModeName = TEXT("Test");
		for (const int32 Channel : Channels)
		{
			FDMXFixtureFunction Function;
			Function.Attribute = FDMXAttributeName(FName(*FString::Printf(TEXT("Ch%d"), Channel)));
			Function.Channel = Channel;
			Mode.Functions.Add(Function);
		}
		FDMXEntityFixtureTypeConstructionParams TypeParams;
		TypeParams.ParentDMXLibrary = Library;
		TypeParams.Modes = {Mode};
		FDMXEntityFixturePatchConstructionParams PatchParams;
		PatchParams.FixtureTypeRef.SetEntity(UDMXEntityFixtureType::CreateFixtureTypeInLibrary(TypeParams, TEXT("Type"), false));
		return UDMXEntityFixturePatch::CreateFixturePatchInLibrary(PatchParams, TEXT("Patch"), false);
	};

	TArray<int32> AllChannels;
	for (int32 Channel = 1; Channel <= 79; ++Channel)
	{
		AllChannels.Add(Channel);
	}
	UDMXEntityFixturePatch* Patch = MakePatch(AllChannels);

	// Section 2 starts at channel 40.
	FDMXNormalizedAttributeValueMap Values;
	for (const TPair<int32, float>& Value : TMap<int32, float>{{11, 1.0f}, {40, 1.0f}, {41, 1.0f}, {42, 1.0f}, {46, 1.0f}})
	{
		Values.Map.Add(FDMXAttributeName(FName(*FString::Printf(TEXT("Ch%d"), Value.Key))), Value.Value);
	}
	Driver->ApplyDMX(Patch, Values);
	Driver->ApplyDMX(Patch, Values);

	for (int32 Index = 0; Index < 7; ++Index)
	{
		TestEqual(FString::Printf(TEXT("pivot %d yaw"), Index), Pivots[Index]->GetRelativeRotation().Yaw, Index == 2 ? 18.0 : 0.0, 0.01);
		TestEqual(FString::Printf(TEXT("pivot %d roll"), Index), Pivots[Index]->GetRelativeRotation().Roll, Index == 2 ? 18.0 : 0.0, 0.01);
	}
	TArray<USpotLightComponent*> Lights;
	Actor->GetComponents(Lights);
	TestEqual(TEXT("one spotlight per section"), Lights.Num(), 7);
	for (const USpotLightComponent* Light : Lights)
	{
		const bool bSecond = Light->GetAttachParent() == Pivots[2];
		// 2000 into a 17 degree beam, shared by seven sections.
		TestEqual(TEXT("intensity"), Light->Intensity, bSecond ? 4140.0f : 0.0f, 10.0f);
		TestTrue(TEXT("same units as the engine fixtures"), Light->IntensityUnits == ELightUnits::Candelas);
		TestEqual(TEXT("inner cone"), Light->InnerConeAngle, 5.0f);
		if (bSecond)
		{
			TestEqual(TEXT("color"), Light->GetLightColor(), FLinearColor(1.0f, 0.0f, 0.0f));
		}
	}

	TestNotNull(TEXT("LED glows"), Cast<UMaterialInstanceDynamic>(Led->GetMaterial(0)));
	TestNull(TEXT("section body keeps its material"), Cast<UMaterialInstanceDynamic>(Shell->GetMaterial(0)));

	Driver->ApplyDMX(MakePatch({1}), FDMXNormalizedAttributeValueMap());
	TestEqual(TEXT("other mode leaves pivots alone"), Pivots[2]->GetRelativeRotation().Yaw, 18.0, 0.01);

	TArray<UStaticMeshComponent*> Meshes;
	Pivots[2]->GetOwner()->GetComponents(Meshes);
	int32 Cones = 0;
	for (const UStaticMeshComponent* Mesh : Meshes)
	{
		if (Mesh->GetName().StartsWith(TEXT("SectionBeam")))
		{
			++Cones;
			TestEqual(TEXT("only a lit section shows its cone"), Mesh->IsVisible(), Mesh->GetAttachParent() == Pivots[2]);
			// The engine's cone mesh runs along its negative Z.
			for (const USpotLightComponent* Light : Lights)
			{
				if (Light->GetAttachParent() == Mesh->GetAttachParent())
				{
					TestTrue(TEXT("cone points where its light does"), FVector::DotProduct(-Mesh->GetUpVector(), Light->GetForwardVector()) > 0.99);
				}
			}
		}
	}
	TestEqual(TEXT("one cone per section"), Cones, 7);

	Driver->ResetSections();
	TestEqual(TEXT("reset straightens"), Pivots[2]->GetRelativeRotation().Yaw, 0.0, 0.01);
	for (const USpotLightComponent* Light : Lights)
	{
		TestEqual(TEXT("reset is dark"), Light->Intensity, 0.0f);
	}
	TestNull(TEXT("reset removes the glow"), Cast<UMaterialInstanceDynamic>(Led->GetMaterial(0)));

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif
