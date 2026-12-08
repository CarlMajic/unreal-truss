#include "Misc/AutomationTest.h"

#include "DMXFixtureActor.h"
#include "DrapeRunActor.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Engine.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/DMXComponent.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXLibrary.h"
#include "LightFixtureActor.h"
#include "MBPWallActor.h"
#include "MajicEventLayout.h"
#include "MajicEventLayoutActor.h"
#include "MajicLayoutStampComponent.h"
#include "Misc/FileHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "StageDeckActor.h"
#include "TrussStructureActor.h"
#include "VideoWallActor.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
struct FScopedLayoutTestWorld
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	FScopedLayoutTestWorld()
	{
		if (World) { GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World); }
	}
	~FScopedLayoutTestWorld()
	{
		if (World)
		{
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		}
	}
};

const TCHAR* SampleLayout = TEXT(R"JSON({
  "format": "majic-event-layout",
  "version": 1,
  "event": { "name": "Test Event", "notes": "kept" },
  "items": [
    { "id": "stage-1", "type": "stage", "name": "Main Stage",
      "position": { "x_ft": 6, "y_ft": 10, "rotation_deg": 0 },
      "params": { "columns": 3, "rows": 2,
        "cells": [ { "row": 0, "col": 0, "height_in": 12 }, { "row": 0, "col": 1, "height_in": 12 },
                   { "row": 1, "col": 0, "height_in": 20 }, { "row": 1, "col": 1, "height_in": 20 }, { "row": 1, "col": 2, "height_in": 20 } ],
        "railings": { "front": true, "back": false, "left": true, "right": false },
        "steps": [ { "side": "right", "style": "stage_right" } ], "skirt": true } },
    { "id": "truss-1", "type": "truss", "name": "Rect",
      "position": { "x_ft": -20, "y_ft": 8, "rotation_deg": 90 },
      "params": { "shape": "rectangle", "length_ft": 20, "width_ft": 16, "height_ft": 10, "length_bays": 2, "width_bays": 1 } },
    { "id": "drape-1", "type": "drape", "name": "Back Drape",
      "position": { "x_ft": 0, "y_ft": 32, "rotation_deg": 0 },
      "params": { "kind": "regular", "length_ft": 40, "height_ft": 8, "fabric": true, "hardware": true } },
    { "id": "drape-ctl", "type": "drape", "name": "Control",
      "position": { "x_ft": 0, "y_ft": 0, "rotation_deg": 0 },
      "params": { "kind": "control", "panels": 3, "height_ft": 8 } },
    { "id": "mbp-1", "type": "mbp_wall", "name": "Wall",
      "position": { "x_ft": 10, "y_ft": 30, "rotation_deg": 180 },
      "params": { "version": 1, "width_ft": 6, "height_ft": 6, "support_spacing": "every_other", "left_cap": true, "right_cap": false,
        "cells": [ { "row": 0, "col": 0, "style": "geowall", "depth_in": 0 }, { "row": 0, "col": 1, "style": "acrylic", "depth_in": 12 } ] } },
    { "id": "lights-1", "type": "lighting_rig", "name": "Unknown", "position": { "x_ft": 1, "y_ft": 2, "rotation_deg": 3 }, "params": { "anything": 7 } }
  ]
})JSON");

FString TestFile(const TCHAR* Name, const TCHAR* Text)
{
	const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MajicLayoutTest"), Name);
	FFileHelper::SaveStringToFile(Text, *Path);
	return Path;
}

TArray<FString> FileIds(const FString& Path)
{
	FMajicLayoutDoc Doc;
	FString Error;
	MajicEventLayout::LoadFile(Path, Doc, Error);
	TArray<FString> Ids;
	for (const FMajicLayoutItem& Item : Doc.Items) { Ids.Add(Item.Id); }
	return Ids;
}

template <typename T>
T* FirstActor(UWorld* World)
{
	TActorIterator<T> It(World);
	return It ? *It : nullptr;
}

// What Duplicate does in the editor: another actor carrying the same stamp.
AStageDeckActor* CopyStage(UWorld* World, const TCHAR* Label)
{
	AStageDeckActor* Copy = World->SpawnActor<AStageDeckActor>();
	UMajicLayoutStampComponent* Stamp = NewObject<UMajicLayoutStampComponent>(Copy);
	Copy->AddInstanceComponent(Stamp);
	Stamp->RegisterComponent();
	Stamp->ItemId = TEXT("stage-1");
	Stamp->ItemName = TEXT("Main Stage");
	Copy->SetActorLabel(Label);
	return Copy;
}

FString StampedId(const AActor* Actor)
{
	return Actor->FindComponentByClass<UMajicLayoutStampComponent>()->ItemId;
}

int32 StageCount(const FString& Path)
{
	FMajicLayoutDoc Doc;
	FString Error;
	MajicEventLayout::LoadFile(Path, Doc, Error);
	int32 Count = 0;
	for (const FMajicLayoutItem& Item : Doc.Items) { Count += Item.Type == TEXT("stage") ? 1 : 0; }
	return Count;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutParseTest, "Majic.EventLayout.Parse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutParseTest::RunTest(const FString& Parameters)
{
	FMajicLayoutDoc Doc;
	FString Error;
	TestTrue(TEXT("sample parses"), MajicEventLayout::Parse(SampleLayout, Doc, Error));
	TestEqual(TEXT("item count"), Doc.Items.Num(), 6);
	TestEqual(TEXT("stage x"), Doc.Items[0].XFt, 6.0);
	TestEqual(TEXT("truss rotation"), Doc.Items[1].RotationDeg, 90.0);
	TestEqual(TEXT("unknown type kept"), Doc.Items[5].Type, FString(TEXT("lighting_rig")));

	TestFalse(TEXT("wrong format rejected"), MajicEventLayout::Parse(TEXT(R"({"format":"other","version":1,"items":[]})"), Doc, Error));
	TestFalse(TEXT("later version rejected"), MajicEventLayout::Parse(TEXT(R"({"format":"majic-event-layout","version":2,"items":[]})"), Doc, Error));
	TestFalse(TEXT("duplicate id rejected"), MajicEventLayout::Parse(
		TEXT(R"({"format":"majic-event-layout","version":1,"items":[{"id":"a","type":"x","params":{}},{"id":"a","type":"x","params":{}}]})"), Doc, Error));
	TestFalse(TEXT("missing params rejected"), MajicEventLayout::Parse(
		TEXT(R"({"format":"majic-event-layout","version":1,"items":[{"id":"a","type":"x"}]})"), Doc, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutMergeTest, "Majic.EventLayout.Merge", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutMergeTest::RunTest(const FString& Parameters)
{
	FMajicLayoutDoc Doc;
	FString Error;
	MajicEventLayout::Parse(SampleLayout, Doc, Error);

	FMajicLayoutItem NewStage;
	NewStage.Id = TEXT("stage-new");
	NewStage.Type = TEXT("stage");
	NewStage.Params = MakeShared<FJsonObject>();
	const TSet<FString> Replaced = { TEXT("stage"), TEXT("drape") };
	const FMajicMergeCounts Counts = MajicEventLayout::MergeItems(Doc, { NewStage }, Replaced, { TEXT("stage-1") },
		[](const FMajicLayoutItem& Item) { return Item.Id == TEXT("drape-ctl"); });
	TestEqual(TEXT("written"), Counts.Written, 1);
	TestEqual(TEXT("removed"), Counts.Removed, 1);
	TestEqual(TEXT("kept"), Counts.Kept, 5);

	TArray<FString> Ids;
	for (const FMajicLayoutItem& Item : Doc.Items) { Ids.Add(Item.Id); }
	TestFalse(TEXT("deleted stage removed"), Ids.Contains(TEXT("stage-1")));
	TestTrue(TEXT("drape the level never had is kept"), Ids.Contains(TEXT("drape-1")));
	TestTrue(TEXT("control drape kept"), Ids.Contains(TEXT("drape-ctl")));
	TestTrue(TEXT("new stage added"), Ids.Contains(TEXT("stage-new")));
	TestTrue(TEXT("truss kept"), Ids.Contains(TEXT("truss-1")));
	TestTrue(TEXT("unknown type kept"), Ids.Contains(TEXT("lights-1")));

	FMajicLayoutDoc Again;
	TestTrue(TEXT("serialized file parses again"), MajicEventLayout::Parse(MajicEventLayout::Serialize(Doc), Again, Error));
	TestEqual(TEXT("round trip item count"), Again.Items.Num(), Doc.Items.Num());
	TestTrue(TEXT("event metadata kept"), Again.Event.IsValid() && Again.Event->GetStringField(TEXT("notes")) == TEXT("kept"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutPlacementTest, "Majic.EventLayout.Placement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutPlacementTest::RunTest(const FString& Parameters)
{
	// Origin at x 10 ft, y 20 ft (away from the audience), not rotated: world X = 304.8, Y = -609.6,
	// and the actor is turned 180 degrees so its front (-Y) faces the audience at +Y.
	const FTransform Plain = MajicEventLayout::ActorTransformForOrigin(10.0, 20.0, 0.0, FVector::ZeroVector);
	TestTrue(TEXT("location"), Plain.GetLocation().Equals(FVector(304.8, -609.6, 0.0), 0.01));
	TestEqual(TEXT("yaw 180"), FMath::Abs(Plain.Rotator().Yaw), 180.0, 0.01);

	// A rotation of +90 (counter-clockwise from above) is a clockwise yaw of -90 from the base 180.
	const FTransform Turned = MajicEventLayout::ActorTransformForOrigin(0.0, 0.0, 90.0, FVector::ZeroVector);
	TestEqual(TEXT("yaw 90"), Turned.Rotator().Yaw, 90.0, 0.01);

	const FVector Corner(731.52, -60.96, 0.0);
	const double Cases[][3] = { {6.0, 10.0, 0.0}, {-20.0, 8.0, 90.0}, {0.0, 32.0, 180.0}, {12.5, -3.25, -45.0} };
	for (const double* Case : Cases)
	{
		const FTransform Transform = MajicEventLayout::ActorTransformForOrigin(Case[0], Case[1], Case[2], Corner);
		double X = 0.0, Y = 0.0, Rotation = 0.0;
		MajicEventLayout::ReadOriginFromTransform(Transform, Corner, X, Y, Rotation);
		TestEqual(TEXT("round trip x"), X, Case[0], 0.001);
		TestEqual(TEXT("round trip y"), Y, Case[1], 0.001);
		TestEqual(TEXT("round trip rotation"), Rotation, Case[2], 0.001);
	}
	return true;
}

// A rectangle with bays has a corner block at every grid crossing, like the Fusion rectangle.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicTrussRectangleBaysTest, "Majic.Truss.RectangleBays", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicTrussRectangleBaysTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::Editor && Context.World())
		{
			World = Context.World();
		}
	}
	if (!TestNotNull(TEXT("editor world"), World))
	{
		return false;
	}

	ATrussStructureActor* Truss = World->SpawnActor<ATrussStructureActor>();
	Truss->BuildMode = ETrussBuildMode::Rectangle;
	Truss->RectangleLengthFt = 40.0f;
	Truss->RectangleWidthFt = 16.0f;

	auto CountDistinct = [](UInstancedStaticMeshComponent* Ism, bool bX)
	{
		TArray<int32> Values;
		for (int32 I = 0; I < Ism->GetInstanceCount(); ++I)
		{
			FTransform Local;
			Ism->GetInstanceTransform(I, Local, false);
			Values.AddUnique(FMath::RoundToInt((bX ? Local.GetLocation().X : Local.GetLocation().Y) / 5.0));
		}
		return Values.Num();
	};

	Truss->RectangleLengthBays = 1;
	Truss->RectangleWidthBays = 1;
	Truss->BuildRectangle();
	TestEqual(TEXT("1x1 has 4 corners"), Truss->CornerBlockInstances->GetInstanceCount(), 4);
	const FBox Plain = Truss->SelectionBounds->Bounds.GetBox();

	Truss->RectangleLengthBays = 2;
	Truss->RectangleWidthBays = 1;
	Truss->BuildRectangle();
	TestEqual(TEXT("2x1 has 6 corners"), Truss->CornerBlockInstances->GetInstanceCount(), 6);
	TestEqual(TEXT("2x1 has 3 corner columns"), CountDistinct(Truss->CornerBlockInstances, true), 3);
	TestEqual(TEXT("2x1 has 2 corner rows"), CountDistinct(Truss->CornerBlockInstances, false), 2);
	const FBox Bayed = Truss->SelectionBounds->Bounds.GetBox();
	// Truss comes in fixed piece sizes, so each bay rounds to the nearest combination: the outer size
	// may move by a couple of centimetres, never by a piece.
	TestEqual(TEXT("bays keep the outer length"), Bayed.GetSize().X, Plain.GetSize().X, 15.0);
	TestEqual(TEXT("bays keep the outer width"), Bayed.GetSize().Y, Plain.GetSize().Y, 15.0);

	Truss->RectangleLengthBays = 3;
	Truss->RectangleWidthBays = 2;
	Truss->BuildRectangle();
	TestEqual(TEXT("3x2 has 12 corners"), Truss->CornerBlockInstances->GetInstanceCount(), 12);

	Truss->Destroy();
	return true;
}

// ---- Free light mounting ------------------------------------------------------------------

namespace
{
UWorld* EditorWorldForTests()
{
	UWorld* World = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::Editor && Context.World())
		{
			World = Context.World();
		}
	}
	return World;
}

ATrussStructureActor* SpawnBayedTruss(UWorld* World)
{
	ATrussStructureActor* Truss = World->SpawnActor<ATrussStructureActor>();
	Truss->BuildMode = ETrussBuildMode::Rectangle;
	Truss->RectangleLengthFt = 40.0f;
	Truss->RectangleWidthFt = 16.0f;
	Truss->RectangleHeightFt = 10.0f;
	Truss->RectangleLengthBays = 2;
	Truss->RectangleWidthBays = 1;
	Truss->BuildRectangle();
	return Truss;
}
}

// A point at the middle of a 2x1 rectangle snaps to the center support run, not the front or back run.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicTrussRailMountTest, "Majic.Truss.RailMount", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicTrussRailMountTest::RunTest(const FString& Parameters)
{
	UWorld* World = EditorWorldForTests();
	if (!TestNotNull(TEXT("editor world"), World))
	{
		return false;
	}
	ATrussStructureActor* Truss = SpawnBayedTruss(World);
	const FBox Bounds = Truss->SelectionBounds->Bounds.GetBox();
	const FVector Middle = Bounds.GetCenter();

	FTransform Top;
	TestTrue(TEXT("over slung snap found"), Truss->FindNearestRailMount(FVector(Middle.X, Middle.Y, Bounds.Max.Z), ETrussSlingType::OverSlung, Top));
	// The center run lies across the width, at the middle of the length: the mount is on it, a long way
	// (about 8 ft) from the front and back runs and from either end.
	TestEqual(TEXT("mount x is on the center run"), Top.GetLocation().X, Middle.X, 60.0);

	FTransform Bottom;
	TestTrue(TEXT("under slung snap found"), Truss->FindNearestRailMount(FVector(Middle.X, Middle.Y, Bounds.Min.Z), ETrussSlingType::UnderSlung, Bottom));
	TestTrue(TEXT("under slung rail is lower than over slung"), Bottom.GetLocation().Z < Top.GetLocation().Z - 15.0);
	TestTrue(TEXT("under slung light is turned over"), Bottom.GetUnitAxis(EAxis::Z).Z < -0.5);
	TestTrue(TEXT("over slung light is upright"), Top.GetUnitAxis(EAxis::Z).Z > 0.5);

	// A point at the far end snaps near that end, so the snap follows the point and not a fixed span.
	FTransform End;
	TestTrue(TEXT("end snap found"), Truss->FindNearestRailMount(FVector(Bounds.Min.X + 20.0, Middle.Y, Bounds.Max.Z), ETrussSlingType::OverSlung, End));
	TestTrue(TEXT("end snap is near the end, not the center"), End.GetLocation().X < Middle.X - 300.0);

	Truss->Destroy();
	return true;
}

// A light keeps its place when the truss is resized, and moves with the truss when it is moved or turned.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLightFreeMountTest, "Majic.Truss.LightFreeMount", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLightFreeMountTest::RunTest(const FString& Parameters)
{
	UWorld* World = EditorWorldForTests();
	if (!TestNotNull(TEXT("editor world"), World))
	{
		return false;
	}
	ATrussStructureActor* Truss = SpawnBayedTruss(World);
	const FBox Bounds = Truss->SelectionBounds->Bounds.GetBox();
	const FVector Point(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Max.Z);

	ALightFixtureActor* Light = World->SpawnActor<ALightFixtureActor>();
	TestTrue(TEXT("attach succeeds"), Light->AttachToTrussAtWorldLocation(Truss, Point));
	TestTrue(TEXT("attach is a free mount"), Light->bFreeMount);
	const FVector Placed = Light->GetActorLocation();
	const FVector LocalPlaced = Truss->GetActorTransform().InverseTransformPosition(Placed);

	// Resize: the light stays where it was.
	Truss->RectangleLengthFt = 60.0f;
	Truss->BuildRectangle();
	Light->ApplyStoredMountTransform();
	TestTrue(TEXT("light stays put when the truss is resized"), Light->GetActorLocation().Equals(Placed, 0.5));

	// Move and turn: the light keeps its place relative to the truss.
	Truss->SetActorTransform(FTransform(FRotator(0.0, 90.0, 0.0), FVector(500.0, 200.0, 0.0)));
	Light->ApplyStoredMountTransform();
	const FVector Expected = Truss->GetActorTransform().TransformPosition(LocalPlaced);
	TestTrue(TEXT("light moves with the truss"), Light->GetActorLocation().Equals(Expected, 0.5));

	Light->Destroy();
	Truss->Destroy();
	return true;
}

// A light saved with the old span and rail data still lands where the old code put it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLightLegacyMountTest, "Majic.Truss.LightLegacyMount", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLightLegacyMountTest::RunTest(const FString& Parameters)
{
	UWorld* World = EditorWorldForTests();
	if (!TestNotNull(TEXT("editor world"), World))
	{
		return false;
	}
	ATrussStructureActor* Truss = World->SpawnActor<ATrussStructureActor>();
	Truss->BuildMode = ETrussBuildMode::Rectangle;
	Truss->BuildRectangle();
	const FBox Bounds = Truss->SelectionBounds->Bounds.GetBox();

	FMountedFixtureDefinition Definition;
	TestTrue(TEXT("legacy definition built"), Truss->BuildMountedFixtureDefinition(nullptr, ETrussSlingType::OverSlung, FVector(Bounds.GetCenter().X, Bounds.Min.Y, Bounds.Max.Z), Definition));
	FTransform Expected;
	TestTrue(TEXT("legacy transform found"), Truss->GetFixtureMountTransformFromDefinition(Definition, Expected));

	ALightFixtureActor* Light = World->SpawnActor<ALightFixtureActor>();
	Light->AttachedTruss = Truss;
	Light->MountDefinition = Definition;
	Light->bAttachedToTruss = true;
	Light->bFreeMount = false;
	TestTrue(TEXT("legacy apply succeeds"), Light->ApplyStoredMountTransform());
	TestTrue(TEXT("legacy light lands where the old code put it"), Light->GetActorLocation().Equals(Expected.GetLocation(), 0.5));

	Light->Destroy();
	Truss->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutLightMountTest, "Majic.EventLayout.LightMounts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutLightMountTest::RunTest(const FString& Parameters)
{
	FScopedLayoutTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!TestNotNull(TEXT("editor world"), World))
	{
		return false;
	}

	// Mount before truss deliberately. The portable pose comes from the same
	// v1 JSON shape emitted by both Blender and Fusion.
	const FString Json = TEXT(R"JSON({
		"format": "majic-event-layout", "version": 1,
		"items": [
			{"id":"mount-ue-test-1","type":"light_mount","name":"Imported Aura",
			 "params":{"fixture_key":"aura","hardware_key":"half-cheese-burger",
			 "bore_center_m":[0.81,0.127,2.276],"chord_axis":[1,0,0],
			 "mount_outward":[0,0.6,-0.8],"truss_id":"truss-ue-test-1"}},
			{"id":"mount-ue-test-2","type":"light_mount","name":"Independent Axiom",
			 "params":{"fixture_key":"axiom","hardware_key":"half-cheese-burger",
			 "bore_center_m":[1,2,3],"chord_axis":[0,0,1],
			 "mount_outward":[0,1,0],"truss_id":"missing-truss"}},
			{"id":"mount-ue-test-3","type":"light_mount",
			 "params":{"fixture_key":null,"hardware_key":"half-cheese-burger",
			 "bore_center_m":[1,2,3],"chord_axis":[0,0,1],"mount_outward":[0,1,0]}},
			{"id":"floor-ue-test-1","type":"floor_light","name":"Imported Outpost Ranger",
			 "params":{"fixture_key":"outpost-ranger","floor_point_m":[2,3,0.4],"yaw_deg":90}},
			{"id":"truss-ue-test-1","type":"truss","name":"Imported Run",
			 "params":{"shape":"straight_run","length_ft":4,"height_ft":7.874016}}
		]
	})JSON");
	const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MajicLayoutTest"), TEXT("lights.json"));
	if (!TestTrue(TEXT("write test layout"), FFileHelper::SaveStringToFile(Json, *Path)))
	{
		return false;
	}
	AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
	UDMXLibrary* OriginalLibrary = Layout->LayoutDMXLibrary.LoadSynchronous();
	UDMXLibrary* TestLibrary = OriginalLibrary ? DuplicateObject<UDMXLibrary>(OriginalLibrary, GetTransientPackage()) : nullptr;
	Layout->LayoutDMXLibrary = TestLibrary;
	TestNotNull(TEXT("isolated copy of DMX library"), TestLibrary);
	TArray<FString> Lines;
	TestTrue(TEXT("import succeeds"), Layout->ImportLayoutFile(Path, Lines));
	TestTrue(TEXT("an unmapped clamp is reported"), FString::Join(Lines, TEXT("\n")).Contains(TEXT("no usable Unreal fixture Blueprint mapped for 'half-cheese-burger'")));
	ALightFixtureActor* Attached = nullptr;
	ALightFixtureActor* Independent = nullptr;
	ALightFixtureActor* FloorLight = nullptr;
	ATrussStructureActor* Truss = nullptr;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		const UMajicLayoutStampComponent* Stamp = It->FindComponentByClass<UMajicLayoutStampComponent>();
		if (Stamp && Stamp->ItemId == TEXT("mount-ue-test-1")) { Attached = Cast<ALightFixtureActor>(*It); }
		if (Stamp && Stamp->ItemId == TEXT("mount-ue-test-2")) { Independent = Cast<ALightFixtureActor>(*It); }
		if (Stamp && Stamp->ItemId == TEXT("floor-ue-test-1")) { FloorLight = Cast<ALightFixtureActor>(*It); }
		if (Stamp && Stamp->ItemId == TEXT("truss-ue-test-1")) { Truss = Cast<ATrussStructureActor>(*It); }
	}
	if (TestNotNull(TEXT("Aura"), Attached) && TestNotNull(TEXT("imported truss"), Truss))
	{
		TestNotNull(TEXT("spawned Aura Blueprint"), Attached->GetSpawnedFixtureActor());
		TestTrue(TEXT("attaches by layout ID"), Attached->GetAttachParentActor() == Truss && Attached->bFreeMount);
		TestTrue(TEXT("meters and Y reflection"), Attached->GetActorLocation().Equals(FVector(81, -12.7, 227.6), 0.001));
		TestTrue(TEXT("roll and Y reflection"), Attached->GetActorTransform().GetUnitAxis(EAxis::Z).Equals(FVector(0, -0.6, -0.8), 0.0001));
		Truss->AddActorWorldOffset(FVector(12, 0, 0));
		TestTrue(TEXT("moves with truss"), Attached->GetActorLocation().Equals(FVector(93, -12.7, 227.6), 0.001));
	}
	if (TestNotNull(TEXT("Axiom"), Independent))
	{
		TestNull(TEXT("missing truss leaves independent light"), Independent->GetAttachParentActor());
		TestTrue(TEXT("vertical chord is retained"), Independent->GetActorForwardVector().Equals(FVector::UpVector, 0.0001));
	}
	UDMXEntityFixturePatch* AuraPatch = Attached ? Attached->DMX->GetFixturePatch() : nullptr;
	UDMXEntityFixturePatch* FloorPatch = FloorLight ? FloorLight->DMX->GetFixturePatch() : nullptr;
	TestNotNull(TEXT("Aura received a patch"), AuraPatch);
	TestNotNull(TEXT("Outpost Ranger received a patch"), FloorPatch);
	if (FloorLight)
	{
		TestNull(TEXT("floor fixture stays independent"), FloorLight->GetAttachParentActor());
		TestTrue(TEXT("floor position and heading"), FloorLight->GetActorLocation().Equals(FVector(200, -300, 40), 0.001)
			&& FloorLight->GetActorForwardVector().Equals(-FVector::RightVector, 0.001));
	}
	if (AuraPatch && FloorPatch)
	{
		TestEqual(TEXT("Aura Standard span"), AuraPatch->GetChannelSpan(), 14);
		TestEqual(TEXT("Outpost Ranger span"), FloorPatch->GetChannelSpan(), 9);
		TestTrue(TEXT("patch ranges do not overlap"), AuraPatch->GetUniverseID() != FloorPatch->GetUniverseID()
			|| AuraPatch->GetStartingChannel() + AuraPatch->GetChannelSpan() <= FloorPatch->GetStartingChannel()
			|| FloorPatch->GetStartingChannel() + FloorPatch->GetChannelSpan() <= AuraPatch->GetStartingChannel());
		// Reserve the first 504 channels, leaving eight at the universe boundary.
		// Existing patches in this disposable library can overlap these reservations.
		FDMXEntityFixturePatchConstructionParams Reserve;
		Reserve.FixtureTypeRef.SetEntity(AuraPatch->GetFixtureType());
		Reserve.ActiveMode = AuraPatch->GetActiveModeIndex();
		Reserve.UniverseID = 1;
		for (int32 Start = 1; Start <= 491; Start += 14)
		{
			Reserve.StartingAddress = Start;
			UDMXEntityFixturePatch::CreateFixturePatchInLibrary(Reserve, TEXT("Test reservation"), false);
		}
	}
	Lines.Reset();
	FString Reimport = Json.Replace(TEXT("[0.81,0.127,2.276]"), TEXT("[0.95,0.127,2.276]"));
	Reimport.ReplaceInline(TEXT("{\"id\":\"truss-ue-test-1\""), TEXT(R"JSON(
		{"id":"floor-ue-test-2","type":"floor_light","params":{"fixture_key":"outpost-ranger","floor_point_m":[4,3,0.4],"yaw_deg":0}},
		{"id":"mount-ue-test-4","type":"light_mount","params":{"fixture_key":"aura","hardware_key":"half-cheese-burger",
		 "bore_center_m":[2,0.127,2.276],"chord_axis":[1,0,0],"mount_outward":[0,0.6,-0.8],"truss_id":"truss-ue-test-1"}},
		{"id":"truss-ue-test-1")JSON"));
	TestTrue(TEXT("write updated layout"), FFileHelper::SaveStringToFile(Reimport, *Path));
	TestTrue(TEXT("repeat import succeeds"), Layout->ImportLayoutFile(Path, Lines));
	if (Attached)
	{
		TestTrue(TEXT("reimport updates position in place"), Attached->GetActorLocation().Equals(FVector(95, -12.7, 227.6), 0.001));
		TestTrue(TEXT("reimport retains patch"), Attached->DMX->GetFixturePatch() == AuraPatch);
	}
	int32 FixtureCount = 0;
	for (TActorIterator<ALightFixtureActor> It(World); It; ++It)
	{
		const UMajicLayoutStampComponent* Stamp = It->FindComponentByClass<UMajicLayoutStampComponent>();
		if (Stamp && Stamp->ItemId == TEXT("mount-ue-test-1")) { ++FixtureCount; }
		if (Stamp && Stamp->ItemId == TEXT("floor-ue-test-2"))
		{
			UDMXEntityFixturePatch* NewPatch = It->DMX->GetFixturePatch();
			TestTrue(TEXT("new instance receives a distinct patch"), NewPatch && NewPatch != FloorPatch);
			if (NewPatch) { TestEqual(TEXT("9 channels cannot fit in the last 8 of universe 1"), NewPatch->GetUniverseID(), 2); }
			It->Destroy();
		}
		if (Stamp && Stamp->ItemId == TEXT("mount-ue-test-4"))
		{
			UDMXEntityFixturePatch* NewPatch = It->DMX->GetFixturePatch();
			TestTrue(TEXT("identical fixture gets its own patch"), NewPatch && NewPatch != AuraPatch);
			ADMXFixtureActor* First = Attached ? Cast<ADMXFixtureActor>(Attached->GetSpawnedFixtureActor()) : nullptr;
			ADMXFixtureActor* Second = Cast<ADMXFixtureActor>(It->GetSpawnedFixtureActor());
			if (TestTrue(TEXT("both Aura instances have spotlights"), First && First->SpotLight && Second && Second->SpotLight) && NewPatch)
			{
				const float FirstIntensity = First->SpotLight->Intensity;
				FDMXNormalizedAttributeValueMap Values;
				const FDMXAttributeName Dimmer(TEXT("Dimmer"));
				Values.Map.Add(Dimmer, 1.0f);
				NewPatch->OnFixturePatchReceivedDMXNative.Broadcast(NewPatch, Values);
				TestTrue(TEXT("second Aura lights up"), Second->SpotLight->Intensity > 0.0f);
				Values.Map[Dimmer] = 0.0f;
				NewPatch->OnFixturePatchReceivedDMXNative.Broadcast(NewPatch, Values);
				TestEqual(TEXT("second Aura dims independently"), Second->SpotLight->Intensity, 0.0f);
				TestEqual(TEXT("first Aura intensity is unchanged"), First->SpotLight->Intensity, FirstIntensity);
			}
			It->Destroy();
		}
	}
	TestEqual(TEXT("no duplicate after reimport"), FixtureCount, 1);
	// A light imported afresh (another level) takes back the patch the library already holds for its id.
	if (Attached)
	{
		Attached->Destroy();
		Lines.Reset();
		TestTrue(TEXT("fresh import succeeds"), Layout->ImportLayoutFile(Path, Lines));
		Attached = nullptr;
		for (TActorIterator<ALightFixtureActor> It(World); It; ++It)
		{
			const UMajicLayoutStampComponent* Stamp = It->FindComponentByClass<UMajicLayoutStampComponent>();
			if (Stamp && Stamp->ItemId == TEXT("mount-ue-test-1")) { Attached = *It; }
		}
		TestTrue(TEXT("fresh light reuses its patch"), Attached && Attached->DMX->GetFixturePatch() == AuraPatch);
	}
	if (Attached) { Attached->Destroy(); }
	if (Independent) { Independent->Destroy(); }
	if (FloorLight) { FloorLight->Destroy(); }
	if (Truss) { Truss->Destroy(); }

	FString SamplePath;
	if (FParse::Value(FCommandLine::Get(), TEXT("MajicLightLayoutSample="), SamplePath))
	{
		FMajicLayoutDoc Sample;
		FString SampleError;
		if (TestTrue(TEXT("load the Blender export"), MajicEventLayout::LoadFile(SamplePath, Sample, SampleError)))
		{
			Lines.Reset();
			TestTrue(TEXT("import the Blender export"), Layout->ImportLayoutFile(SamplePath, Lines));
			for (const FString& Line : Lines) { AddInfo(Line); }
			int32 ActualLights = 0;
			TArray<AActor*> ImportedActors;
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				const UMajicLayoutStampComponent* Stamp = It->FindComponentByClass<UMajicLayoutStampComponent>();
				if (!Stamp) { continue; }
				const FMajicLayoutItem* Item = Sample.Items.FindByPredicate(
					[Stamp](const FMajicLayoutItem& Row) { return Row.Id == Stamp->ItemId; });
				if (!Item) { continue; }
				ImportedActors.Add(*It);
				if (ALightFixtureActor* Light = Cast<ALightFixtureActor>(*It))
				{
					++ActualLights;
					TestNotNull(TEXT("real Blueprint instance"), Light->GetSpawnedFixtureActor());
					const TArray<TSharedPtr<FJsonValue>>& Point = Item->Params->GetArrayField(TEXT("bore_center_m"));
					const FVector Expected(100.0 * Point[0]->AsNumber(), -100.0 * Point[1]->AsNumber(), 100.0 * Point[2]->AsNumber());
					TestTrue(TEXT("real export pose matches"), Light->GetActorLocation().Equals(Expected, 0.001));
					TestNotNull(TEXT("real export light attached to truss"), Light->AttachedTruss.Get());
				}
			}
			const int32 ExpectedLights = Sample.Items.FilterByPredicate(
				[](const FMajicLayoutItem& Item) { return Item.Type == TEXT("light_mount"); }).Num();
			TestTrue(TEXT("Blender export has lights"), ExpectedLights > 0);
			TestEqual(TEXT("all Blender lights imported"), ActualLights, ExpectedLights);
			for (AActor* Actor : ImportedActors) { Actor->Destroy(); }
		}
		else
		{
			AddError(SampleError);
		}
	}
	Layout->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutActorsTest, "Majic.EventLayout.Actors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutActorsTest::RunTest(const FString& Parameters)
{
	FScopedLayoutTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!TestNotNull(TEXT("editor world"), World))
	{
		return false;
	}
	TArray<AActor*> Spawned;

	const FString InPath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MajicLayoutTest"), TEXT("in.json"));
	const FString OutPath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MajicLayoutTest"), TEXT("out.json"));
	FFileHelper::SaveStringToFile(SampleLayout, *InPath);

	AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
	Spawned.Add(Layout);
	TArray<FString> Lines;
	TestTrue(TEXT("import succeeds"), Layout->ImportLayoutFile(InPath, Lines));
	for (const FString& Line : Lines) { AddInfo(Line); }

	int32 Stages = 0, Trusses = 0, Drapes = 0, Walls = 0;
	for (TActorIterator<AStageDeckActor> It(World); It; ++It) { ++Stages; }
	for (TActorIterator<ATrussStructureActor> It(World); It; ++It) { ++Trusses; }
	for (TActorIterator<ADrapeRunActor> It(World); It; ++It) { ++Drapes; }
	for (TActorIterator<AMBPWallActor> It(World); It; ++It) { ++Walls; }
	TestEqual(TEXT("stages built"), Stages, 1);
	TestEqual(TEXT("trusses built"), Trusses, 1);
	TestEqual(TEXT("drapes built (control skipped)"), Drapes, 1);
	TestEqual(TEXT("mbp walls built"), Walls, 1);

	// The stage's front-left corner must land at (6 ft, 10 ft).
	for (TActorIterator<AStageDeckActor> It(World); It; ++It)
	{
		const FVector Corner(((It->Columns - 1) * It->CellWidthCm) + (0.5f * It->CellWidthCm), -0.5f * It->CellDepthCm, 0.0);
		double X = 0.0, Y = 0.0, Rotation = 0.0;
		MajicEventLayout::ReadOriginFromTransform(It->GetActorTransform(), Corner, X, Y, Rotation);
		TestEqual(TEXT("stage x"), X, 6.0, 0.01);
		TestEqual(TEXT("stage y"), Y, 10.0, 0.01);
	}


	// The stage's deck cells must sit exactly on the 8 ft x 4 ft grid, front row (file row 1) at
	// y 10..14 ft and the back row at y 14..18 ft, with house left at the lower x.
	for (TActorIterator<AStageDeckActor> It(World); It; ++It)
	{
		TArray<FVector2D> Centers;
		TArray<UInstancedStaticMeshComponent*> Isms;
		It->GetComponents<UInstancedStaticMeshComponent>(Isms);
		for (UInstancedStaticMeshComponent* Ism : Isms)
		{
			for (int32 I = 0; I < Ism->GetInstanceCount(); ++I)
			{
				FTransform World_;
				Ism->GetInstanceTransform(I, World_, true);
				Centers.Add(FVector2D(World_.GetLocation().X / 30.48, -World_.GetLocation().Y / 30.48));
			}
		}
		const FVector2D Expected[] = { {10.0, 12.0}, {18.0, 12.0}, {26.0, 12.0}, {10.0, 16.0}, {18.0, 16.0} };
		for (const FVector2D& Cell : Expected)
		{
			TestTrue(*FString::Printf(TEXT("deck at (%g, %g) ft"), Cell.X, Cell.Y),
				Centers.ContainsByPredicate([&Cell](const FVector2D& Center) { return FVector2D::Distance(Center, Cell) < 0.1; }));
		}
		TestFalse(TEXT("no deck where the file left a cell empty"),
			Centers.ContainsByPredicate([](const FVector2D& Center) { return FVector2D::Distance(Center, FVector2D(26.0, 16.0)) < 0.1; }));
	}

	// Where the built geometry really sits, in file coordinates (x right, y away from the audience),
	// as an independent check of each actor's origin point. Pieces overhang by up to a foot or so.
	auto ExpectFootprint = [this](UBoxComponent* Selection, const TCHAR* What, double MinX, double MaxX, double MinY, double MaxY)
	{
		const FBox Box = Selection->Bounds.GetBox();
		const double Tolerance = 2.5;
		TestEqual(*FString::Printf(TEXT("%s min x"), What), Box.Min.X / 30.48, MinX, Tolerance);
		TestEqual(*FString::Printf(TEXT("%s max x"), What), Box.Max.X / 30.48, MaxX, Tolerance);
		TestEqual(*FString::Printf(TEXT("%s min y"), What), -Box.Max.Y / 30.48, MinY, Tolerance);
		TestEqual(*FString::Printf(TEXT("%s max y"), What), -Box.Min.Y / 30.48, MaxY, Tolerance);
	};
		for (TActorIterator<ATrussStructureActor> It(World); It; ++It) { ExpectFootprint(It->SelectionBounds, TEXT("truss"), -36.0, -20.0, 8.0, 28.0); }
	for (TActorIterator<ATrussStructureActor> It(World); It; ++It)
	{
		TestEqual(TEXT("truss length bays imported"), It->RectangleLengthBays, 2);
		TestEqual(TEXT("truss width bays imported"), It->RectangleWidthBays, 1);
	}
	for (TActorIterator<ADrapeRunActor> It(World); It; ++It) { ExpectFootprint(It->SelectionBounds, TEXT("drape"), 0.0, 40.0, 31.0, 33.0); }
	for (TActorIterator<AMBPWallActor> It(World); It; ++It) { ExpectFootprint(It->SelectionBounds, TEXT("mbp wall"), 4.0, 10.0, 28.0, 32.0); }

	// Export into a copy of the input: every built item comes back with its id, and the item types
	// Unreal does not build (the unknown rig, the control drape) are still in the file.
	FFileHelper::SaveStringToFile(SampleLayout, *OutPath);
	Lines.Reset();
	TestTrue(TEXT("export succeeds"), Layout->ExportLayoutFile(OutPath, Lines));
	for (const FString& Line : Lines) { AddInfo(Line); }

	FMajicLayoutDoc Out;
	FString Error;
	TestTrue(TEXT("exported file parses"), MajicEventLayout::LoadFile(OutPath, Out, Error));
	TArray<FString> Ids;
	for (const FMajicLayoutItem& Item : Out.Items) { Ids.Add(Item.Id); }
	for (const TCHAR* Id : { TEXT("stage-1"), TEXT("truss-1"), TEXT("drape-1"), TEXT("drape-ctl"), TEXT("mbp-1"), TEXT("lights-1") })
	{
		TestTrue(FString::Printf(TEXT("%s kept"), Id), Ids.Contains(Id));
	}
	for (const FMajicLayoutItem& Item : Out.Items)
	{
		if (Item.Id == TEXT("stage-1") || Item.Id == TEXT("truss-1") || Item.Id == TEXT("drape-1") || Item.Id == TEXT("mbp-1"))
		{
			const FMajicLayoutItem* Original = nullptr;
			FMajicLayoutDoc In;
			MajicEventLayout::Parse(SampleLayout, In, Error);
			for (const FMajicLayoutItem& Candidate : In.Items) { if (Candidate.Id == Item.Id) { Original = &Candidate; } }
			if (Item.Id == TEXT("truss-1"))
			{
				int32 LengthBays = 0, WidthBays = 0;
				Item.Params->TryGetNumberField(TEXT("length_bays"), LengthBays);
				Item.Params->TryGetNumberField(TEXT("width_bays"), WidthBays);
				TestEqual(TEXT("truss length bays exported"), LengthBays, 2);
				TestEqual(TEXT("truss width bays exported"), WidthBays, 1);
			}
			if (Original)
			{
				TestEqual(*FString::Printf(TEXT("%s x"), *Item.Id), Item.XFt, Original->XFt, 0.01);
				TestEqual(*FString::Printf(TEXT("%s y"), *Item.Id), Item.YFt, Original->YFt, 0.01);
				TestEqual(*FString::Printf(TEXT("%s rotation"), *Item.Id), Item.RotationDeg, Original->RotationDeg, 0.01);
			}
		}
	}

	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->FindComponentByClass<UMajicLayoutStampComponent>())
		{
			Spawned.Add(*It);
		}
	}
	for (AActor* Actor : Spawned)
	{
		Actor->Destroy();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutSaveTest, "Majic.EventLayout.Save", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutSaveTest::RunTest(const FString& Parameters)
{
	FMajicLayoutDoc Doc, Again;
	FString Error;
	TestTrue(TEXT("parses"), MajicEventLayout::Parse(
		TEXT(R"({"format":"majic-event-layout","version":1,"venue":"kept","items":[]})"), Doc, Error));
	TestTrue(TEXT("parses again"), MajicEventLayout::Parse(MajicEventLayout::Serialize(Doc), Again, Error));
	TestTrue(TEXT("top-level field kept"), MajicEventLayout::Serialize(Again).Contains(TEXT("\"venue\"")));

	const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MajicLayoutTest"), TEXT("save.json"));
	IFileManager& Files = IFileManager::Get();
	IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
	Platform.SetReadOnly(*Path, false);
	Files.DeleteDirectory(*(Path + TEXT(".tmp")), false, true);
	Files.Delete(*(Path + TEXT(".tmp")));
	FFileHelper::SaveStringToFile(TEXT("original"), *Path);

	FString Text;
	Files.MakeDirectory(*(Path + TEXT(".tmp")), true);
	TestFalse(TEXT("save fails when the temporary file cannot be written"), MajicEventLayout::SaveFile(Path, Doc, Error));
	FFileHelper::LoadFileToString(Text, *Path);
	TestEqual(TEXT("file untouched"), Text, FString(TEXT("original")));
	Files.DeleteDirectory(*(Path + TEXT(".tmp")), false, true);

	FFileHelper::SaveStringToFile(TEXT("original"), *Path);
	Platform.SetReadOnly(*Path, true);
	TestFalse(TEXT("save to a read-only file fails"), MajicEventLayout::SaveFile(Path, Doc, Error));
	FFileHelper::LoadFileToString(Text, *Path);
	TestEqual(TEXT("read-only file untouched"), Text, FString(TEXT("original")));
	Platform.SetReadOnly(*Path, false);

	TestTrue(TEXT("normal save succeeds"), MajicEventLayout::SaveFile(Path, Doc, Error));
	TestTrue(TEXT("saved file loads"), MajicEventLayout::LoadFile(Path, Again, Error));
	TestFalse(TEXT("no temporary file left"), Files.FileExists(*(Path + TEXT(".tmp"))));

	// An earlier failed swap left the only copy in the temporary file: do not write over it.
	Files.Delete(*Path);
	FFileHelper::SaveStringToFile(TEXT("only copy"), *(Path + TEXT(".tmp")));
	TestFalse(TEXT("refuses to overwrite a rescued copy"), MajicEventLayout::SaveFile(Path, Doc, Error));
	FFileHelper::LoadFileToString(Text, *(Path + TEXT(".tmp")));
	TestEqual(TEXT("rescued copy untouched"), Text, FString(TEXT("only copy")));
	Files.Delete(*(Path + TEXT(".tmp")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutRememberedTest, "Majic.EventLayout.Remembered", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutRememberedTest::RunTest(const FString& Parameters)
{
	TArray<FString> Lines;
	{
		// A level that never had the items (or was imported before the list existed) removes nothing.
		FScopedLayoutTestWorld TestWorld;
		const FString Path = TestFile(TEXT("empty.json"), SampleLayout);
		TestWorld.World->SpawnActor<AMajicEventLayoutActor>()->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("empty level keeps everything"), FileIds(Path).Num(), 6);
	}
	{
		FScopedLayoutTestWorld TestWorld;
		UWorld* World = TestWorld.World;
		const FString Path = TestFile(TEXT("remember.json"), SampleLayout);
		AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
		Layout->ImportLayoutFile(Path, Lines);
		FirstActor<AStageDeckActor>(World)->Destroy();
		Lines.Reset();
		Layout->ExportLayoutFile(Path, Lines);
		TestFalse(TEXT("deleted stage removed"), FileIds(Path).Contains(TEXT("stage-1")));
		TestTrue(TEXT("message counts the removal"), Lines.Num() > 0 && Lines[0].Contains(TEXT("1 removed")));

		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		FMajicLayoutDoc Doc;
		FString Error;
		MajicEventLayout::Parse(Text, Doc, Error);
		FMajicLayoutItem Extra;
		Extra.Id = TEXT("stage-extra");
		Extra.Type = TEXT("stage");
		Extra.Params = MakeShared<FJsonObject>();
		Doc.Items.Add(Extra);
		MajicEventLayout::SaveFile(Path, Doc, Error);
		Layout->ExportLayoutFile(Path, Lines);
		TestTrue(TEXT("item added by someone else kept"), FileIds(Path).Contains(TEXT("stage-extra")));
	}
	{
		FScopedLayoutTestWorld TestWorld;
		UWorld* World = TestWorld.World;
		const FString Path = TestFile(TEXT("two.json"), SampleLayout);
		World->SpawnActor<AMajicEventLayoutActor>()->ImportLayoutFile(Path, Lines);
		FirstActor<ATrussStructureActor>(World)->Destroy();
		World->SpawnActor<AMajicEventLayoutActor>()->ExportLayoutFile(Path, Lines);
		TestFalse(TEXT("a second layout actor knows the first one's items"), FileIds(Path).Contains(TEXT("truss-1")));
	}
	{
		// With part of the level not loaded, a missing item may only be unloaded.
		FScopedLayoutTestWorld TestWorld;
		UWorld* World = TestWorld.World;
		const FString Path = TestFile(TEXT("unloaded.json"), SampleLayout);
		AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
		Layout->ImportLayoutFile(Path, Lines);
		FirstActor<AStageDeckActor>(World)->Destroy();
		ULevelStreamingDynamic* Sublevel = NewObject<ULevelStreamingDynamic>(World);
		World->AddStreamingLevel(Sublevel);
		Lines.Reset();
		Layout->ExportLayoutFile(Path, Lines);
		TestTrue(TEXT("nothing removed while a sublevel is hidden"), FileIds(Path).Contains(TEXT("stage-1")));
		TestTrue(TEXT("says why"), Lines.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("not loaded")); }));
		World->RemoveStreamingLevel(Sublevel);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutCopiesTest, "Majic.EventLayout.Copies", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutCopiesTest::RunTest(const FString& Parameters)
{
	TArray<FString> Lines;
	{
		FScopedLayoutTestWorld TestWorld;
		UWorld* World = TestWorld.World;
		const FString Path = TestFile(TEXT("copies.json"), SampleLayout);
		AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
		Layout->ImportLayoutFile(Path, Lines);
		AStageDeckActor* Original = FirstActor<AStageDeckActor>(World);
		AStageDeckActor* Copy = CopyStage(World, TEXT("Main Stage2"));

		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("both stages written"), StageCount(Path), 2);
		TestEqual(TEXT("original keeps its id"), StampedId(Original), FString(TEXT("stage-1")));
		const FString CopyId = StampedId(Copy);
		TestNotEqual(TEXT("copy gets a new id"), CopyId, FString(TEXT("stage-1")));

		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("still two stages"), StageCount(Path), 2);
		TestEqual(TEXT("copy id is stable"), StampedId(Copy), CopyId);

		// Undoing an export puts the copy's old stamp and the old list back.
		Copy->FindComponentByClass<UMajicLayoutStampComponent>()->ItemId = TEXT("stage-1");
		Copy->FindComponentByClass<UMajicLayoutStampComponent>()->ItemName = TEXT("Main Stage");
		Layout->KnownItemIds.Remove(CopyId);
		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("export after undo adds no third stage"), StageCount(Path), 2);
		TestEqual(TEXT("export after undo gives the same id"), StampedId(Copy), CopyId);

		Original->Destroy();
		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("one stage left"), StageCount(Path), 1);
		TestTrue(TEXT("it is the copy"), FileIds(Path).Contains(CopyId));
	}
	{
		// The actor still carrying the item's name keeps the id, even if it is not found first.
		FScopedLayoutTestWorld TestWorld;
		UWorld* World = TestWorld.World;
		const FString Path = TestFile(TEXT("renamed.json"), SampleLayout);
		AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
		Layout->ImportLayoutFile(Path, Lines);
		AStageDeckActor* First = FirstActor<AStageDeckActor>(World);
		First->SetActorLabel(TEXT("Main Stage2"));
		AStageDeckActor* Named = CopyStage(World, TEXT("Main Stage"));
		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("named actor keeps the id"), StampedId(Named), FString(TEXT("stage-1")));
		TestNotEqual(TEXT("other actor gets a new id"), StampedId(First), FString(TEXT("stage-1")));
	}
	{
		// The original was deleted before any export: the copy simply is the item.
		FScopedLayoutTestWorld TestWorld;
		UWorld* World = TestWorld.World;
		const FString Path = TestFile(TEXT("orphan.json"), SampleLayout);
		AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
		Layout->ImportLayoutFile(Path, Lines);
		AStageDeckActor* Original = FirstActor<AStageDeckActor>(World);
		AStageDeckActor* Copy = CopyStage(World, TEXT("Main Stage2"));
		Original->Destroy();
		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("written once"), StageCount(Path), 1);
		TestEqual(TEXT("copy keeps the id"), StampedId(Copy), FString(TEXT("stage-1")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutTrussHeightTest, "Majic.EventLayout.TrussHeight", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutTrussHeightTest::RunTest(const FString& Parameters)
{
	TArray<FString> Lines;
	auto Height = [](const FString& Path, const TCHAR* Id)
	{
		FMajicLayoutDoc Doc;
		FString Error;
		MajicEventLayout::LoadFile(Path, Doc, Error);
		double Value = -1.0;
		for (const FMajicLayoutItem& Item : Doc.Items) { if (Item.Id == Id) { Item.Params->TryGetNumberField(TEXT("height_ft"), Value); } }
		return Value;
	};
	{
		FScopedLayoutTestWorld TestWorld;
		UWorld* World = TestWorld.World;
		const FString Path = TestFile(TEXT("floor.json"), TEXT(R"JSON({ "format": "majic-event-layout", "version": 1, "items": [
			{ "id": "run", "type": "truss", "params": { "shape": "straight_run", "length_ft": 20 } },
			{ "id": "rect", "type": "truss", "params": { "shape": "rectangle", "length_ft": 20, "width_ft": 16 } } ] })JSON"));
		World->SpawnActor<AMajicEventLayoutActor>()->ImportLayoutFile(Path, Lines);
		int32 Count = 0;
		for (TActorIterator<ATrussStructureActor> It(World); It; ++It, ++Count)
		{
			const FTrussBuildDefinition Definition = It->GetBuildDefinition();
			TestEqual(TEXT("floor truss height"),
				Definition.BuildMode == ETrussBuildMode::StraightRun ? Definition.StraightRunHeightFt : Definition.RectangleHeightFt, 0.0f);
		}
		TestEqual(TEXT("both built"), Count, 2);
	}
	{
		FScopedLayoutTestWorld TestWorld;
		UWorld* World = TestWorld.World;
		const FString Path = TestFile(TEXT("moved.json"), TEXT(R"JSON({ "format": "majic-event-layout", "version": 1, "items": [
			{ "id": "run", "type": "truss", "params": { "shape": "straight_run", "length_ft": 20, "height_ft": 10 } } ] })JSON"));
		AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
		Layout->ImportLayoutFile(Path, Lines);
		ATrussStructureActor* Truss = FirstActor<ATrussStructureActor>(World);
		Truss->AddActorWorldOffset(FVector(0.0, 0.0, 5.0 * 30.48));
		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("raised truss"), Height(Path, TEXT("run")), 15.0, 0.001);
		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("raised truss, exported again"), Height(Path, TEXT("run")), 15.0, 0.001);
		Truss->AddActorWorldOffset(FVector(0.0, 0.0, -25.0 * 30.48));
		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("below the floor"), Height(Path, TEXT("run")), 0.0, 0.001);
	}
	{
		FScopedLayoutTestWorld TestWorld;
		UWorld* World = TestWorld.World;
		const FString Path = TestFile(TEXT("tower.json"), TEXT(R"JSON({ "format": "majic-event-layout", "version": 1, "items": [
			{ "id": "tower", "type": "truss", "params": { "shape": "tower", "height_ft": 8 } } ] })JSON"));
		AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
		Layout->ImportLayoutFile(Path, Lines);
		FirstActor<ATrussStructureActor>(World)->AddActorWorldOffset(FVector(0.0, 0.0, 5.0 * 30.48));
		Layout->ExportLayoutFile(Path, Lines);
		TestEqual(TEXT("tower height unchanged"), Height(Path, TEXT("tower")), 8.0, 0.001);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicVideoWallHTubesTest, "Majic.VideoWall.HTubes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicVideoWallHTubesTest::RunTest(const FString& Parameters)
{
	FScopedLayoutTestWorld TestWorld;
	AVideoWallActor* Wall = TestWorld.World->SpawnActor<AVideoWallActor>();
	Wall->Columns = 4;
	Wall->Rows = 2;
	Wall->SupportSpacing = EVideoWallSupportSpacing::OnePointFiveMeters;
	Wall->bAddRightEdgeTower = true;

	// X of every instance in one bucket's first mesh.
	auto TubeXs = [Wall](const TCHAR* Prefix)
	{
		TArray<double> Xs;
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components(Wall);
		for (UInstancedStaticMeshComponent* Component : Components)
		{
			if (!Component->GetName().StartsWith(Prefix)) { continue; }
			for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
			{
				FTransform Instance;
				Component->GetInstanceTransform(Index, Instance);
				Xs.Add(Instance.GetLocation().X);
			}
			break;
		}
		return Xs;
	};

	Wall->RebuildVideoWall();
	TestEqual(TEXT("500 mm gap gets no H-tube"), TubeXs(TEXT("VideoWall_HTubeOuter_")).Num(), 1);

	Wall->Columns = 5;
	Wall->RebuildVideoWall();
	const TArray<double> Outer = TubeXs(TEXT("VideoWall_HTubeOuter_"));
	const TArray<double> Inner = TubeXs(TEXT("VideoWall_HTubeInner_"));
	if (TestEqual(TEXT("one tube per gap"), Outer.Num(), 2) && TestEqual(TEXT("inner parts per gap"), Inner.Num(), 2))
	{
		TestEqual(TEXT("1500 outer"), Outer[0], 0.0, 0.1);
		TestEqual(TEXT("1500 inner extended"), Inner[0], 50.0, 0.1);
		TestEqual(TEXT("1000 outer"), Outer[1], 150.0, 0.1);
		TestEqual(TEXT("1000 inner closed"), Inner[1], 150.0, 0.1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicLayoutVideoWallTest, "Majic.EventLayout.VideoWall", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMajicLayoutVideoWallTest::RunTest(const FString& Parameters)
{
	const TCHAR* Layout4 = TEXT(R"JSON({ "format": "majic-event-layout", "version": 1, "event": { "name": "Walls" }, "items": [
		{ "id": "vw-g", "type": "video_wall", "name": "Ground", "position": { "x_ft": 10, "y_ft": 20, "rotation_deg": 90 },
		  "params": { "columns": 4, "rows": 2, "support_spacing": "1.5", "include_h_tubes": false, "add_right_edge_tower": true, "extra": 5 } },
		{ "id": "vw-f", "type": "video_wall", "name": "Flown", "position": { "x_ft": 2, "y_ft": 30, "rotation_deg": 0 },
		  "params": { "columns": 5, "rows": 2, "support_mode": "flown", "bottom_height_ft": 8 } },
		{ "id": "vw-bad", "type": "video_wall", "name": "Other", "position": { "x_ft": 0, "y_ft": 0, "rotation_deg": 0 },
		  "params": { "columns": 2, "rows": 2, "model": "DB3.9" } },
		{ "id": "lights-1", "type": "lighting_rig", "name": "Unknown", "position": { "x_ft": 1, "y_ft": 2, "rotation_deg": 3 }, "params": { "anything": 7 } } ] })JSON");

	FScopedLayoutTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	const FString InPath = TestFile(TEXT("walls.json"), Layout4);
	const FString OutPath = TestFile(TEXT("walls-out.json"), Layout4);
	AMajicEventLayoutActor* Layout = World->SpawnActor<AMajicEventLayoutActor>();
	TArray<FString> Lines;
	TestTrue(TEXT("import succeeds"), Layout->ImportLayoutFile(InPath, Lines));
	TestTrue(TEXT("other model reported"), FString::Join(Lines, TEXT("\n")).Contains(TEXT("DB3.9")));

	auto Walls = [World]()
	{
		TMap<FString, AVideoWallActor*> Found;
		for (TActorIterator<AVideoWallActor> It(World); It; ++It) { Found.Add(StampedId(*It), *It); }
		return Found;
	};
	auto PanelBox = [](AVideoWallActor* Wall)
	{
		FBox Box(ForceInit);
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components(Wall);
		for (UInstancedStaticMeshComponent* Component : Components)
		{
			if (!Component->GetName().StartsWith(TEXT("VideoWall_Panel_"))) { continue; }
			for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
			{
				FTransform Instance;
				Component->GetInstanceTransform(Index, Instance);
				Box += Component->GetStaticMesh()->GetBoundingBox().TransformBy(Instance * Wall->GetActorTransform());
			}
		}
		return Box;
	};

	AVideoWallActor* Ground = Walls().FindRef(TEXT("vw-g"));
	AVideoWallActor* Flown = Walls().FindRef(TEXT("vw-f"));
	if (!TestEqual(TEXT("two walls built"), Walls().Num(), 2) || !Ground || !Flown) { return false; }
	TestEqual(TEXT("columns"), Ground->Columns, 4);
	TestEqual(TEXT("rows"), Ground->Rows, 2);
	TestTrue(TEXT("ground"), Ground->SupportMode == EVideoWallSupportMode::GroundStacked);
	TestTrue(TEXT("spacing"), Ground->SupportSpacing == EVideoWallSupportSpacing::OnePointFiveMeters);
	TestFalse(TEXT("h-tubes off"), Ground->bBuildHTubes);
	TestTrue(TEXT("edge tower"), Ground->bAddRightEdgeTower);
	TestTrue(TEXT("flown"), Flown->SupportMode == EVideoWallSupportMode::Flown);

	// Rotation 0: front faces the audience (world +Y), left edge at x. Rotation 90: front faces world +X.
	const FBox FlownBox = PanelBox(Flown);
	TestEqual(TEXT("flown left edge"), FlownBox.Min.X, 2 * 30.48, 0.5);
	TestEqual(TEXT("flown front face"), FlownBox.Max.Y, -30 * 30.48, 0.5);
	TestEqual(TEXT("flown bottom"), FlownBox.Min.Z, 8 * 30.48, 0.5);
	const FBox GroundBox = PanelBox(Ground);
	TestEqual(TEXT("turned front face"), GroundBox.Max.X, 10 * 30.48, 0.5);
	TestEqual(TEXT("turned left edge"), GroundBox.Max.Y, -20 * 30.48, 0.5);
	TestEqual(TEXT("ground on floor"), Ground->GetActorLocation().Z, 0.0, 0.01);

	Lines.Reset();
	Layout->ImportLayoutFile(InPath, Lines);
	TestEqual(TEXT("second import adds nothing"), Walls().Num(), 2);

	auto Item = [](const FString& Path, const TCHAR* Id)
	{
		FMajicLayoutDoc Doc;
		FString Error;
		MajicEventLayout::LoadFile(Path, Doc, Error);
		for (const FMajicLayoutItem& Found : Doc.Items) { if (Found.Id == Id) { return Found; } }
		return FMajicLayoutItem();
	};
	auto CheckPlace = [this, &Item, &OutPath](const TCHAR* Id, double X, double Y, double Rotation)
	{
		const FMajicLayoutItem Out = Item(OutPath, Id);
		TestEqual(TEXT("x"), Out.XFt, X, 0.001);
		TestEqual(TEXT("y"), Out.YFt, Y, 0.001);
		TestEqual(TEXT("rotation"), Out.RotationDeg, Rotation, 0.001);
	};

	Lines.Reset();
	TestTrue(TEXT("export succeeds"), Layout->ExportLayoutFile(OutPath, Lines));
	CheckPlace(TEXT("vw-g"), 10, 20, 90);
	CheckPlace(TEXT("vw-f"), 2, 30, 0);
	const FMajicLayoutItem OutGround = Item(OutPath, TEXT("vw-g"));
	TestEqual(TEXT("type"), OutGround.Type, FString(TEXT("video_wall")));
	TestEqual(TEXT("columns out"), OutGround.Params->GetIntegerField(TEXT("columns")), 4);
	TestEqual(TEXT("mode out"), OutGround.Params->GetStringField(TEXT("support_mode")), FString(TEXT("ground")));
	TestEqual(TEXT("spacing out"), OutGround.Params->GetStringField(TEXT("support_spacing")), FString(TEXT("1.5")));
	TestFalse(TEXT("h-tubes out"), OutGround.Params->GetBoolField(TEXT("include_h_tubes")));
	TestEqual(TEXT("unused param kept"), OutGround.Params->GetIntegerField(TEXT("extra")), 5);
	TestEqual(TEXT("height out"), Item(OutPath, TEXT("vw-f")).Params->GetNumberField(TEXT("bottom_height_ft")), 8.0, 0.001);
	TestTrue(TEXT("other model kept"), FileIds(OutPath).Contains(TEXT("vw-bad")));
	TestTrue(TEXT("unknown kept"), FileIds(OutPath).Contains(TEXT("lights-1")));

	// Centring the actor moves the panels; the file must follow the panels, not the actor.
	Flown->bCenterOnActor = true;
	Flown->RebuildVideoWall();
	const FBox Centred = PanelBox(Flown);
	Ground->AddActorWorldOffset(FVector(0, 0, 40));
	Lines.Reset();
	Layout->ExportLayoutFile(OutPath, Lines);
	TestEqual(TEXT("corner follows panels"), Item(OutPath, TEXT("vw-f")).XFt, Centred.Min.X / 30.48, 0.001);
	TestEqual(TEXT("height follows panels"), Item(OutPath, TEXT("vw-f")).Params->GetNumberField(TEXT("bottom_height_ft")), Centred.Min.Z / 30.48, 0.001);
	TestEqual(TEXT("lifted ground wall exports on the floor"), Item(OutPath, TEXT("vw-g")).Params->GetNumberField(TEXT("bottom_height_ft")), 0.0);
	TestTrue(TEXT("and says so"), FString::Join(Lines, TEXT("\n")).Contains(TEXT("vw-g")));

	Flown->Destroy();
	Lines.Reset();
	Layout->ExportLayoutFile(OutPath, Lines);
	TestFalse(TEXT("deleted wall leaves the file"), FileIds(OutPath).Contains(TEXT("vw-f")));

	FScopedLayoutTestWorld Empty;
	const FString KeptPath = TestFile(TEXT("walls-kept.json"), Layout4);
	Lines.Reset();
	Empty.World->SpawnActor<AMajicEventLayoutActor>()->ExportLayoutFile(KeptPath, Lines);
	TestEqual(TEXT("a level that never held walls removes none"), FileIds(KeptPath).Num(), 4);
	return true;
}

#endif
