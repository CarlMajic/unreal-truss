#include "MajicEventLayoutActor.h"
#include "BlackPipeActor.h"

#include "DrapeRunActor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Engine/LevelStreaming.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#include "Game/DMXComponent.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXLibrary.h"
#include "LightFixtureActor.h"
#include "MBPWallActor.h"
#include "MajicEventLayout.h"
#include "MajicLayoutStampComponent.h"
#include "Math/RotationMatrix.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StageDeckActor.h"
#include "TrussStructureActor.h"
#include "VideoWallActor.h"

#if WITH_EDITOR
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#endif

namespace
{
using FObj = TSharedPtr<FJsonObject>;

constexpr double CmPerFoot = 30.48;
constexpr float MaxDrapeHeightFt = 18.333f;

const TCHAR* TypeStage = TEXT("stage");
const TCHAR* TypeTruss = TEXT("truss");
const TCHAR* TypeDrape = TEXT("drape");
const TCHAR* TypeMbp = TEXT("mbp_wall");
const TCHAR* TypeVideoWall = TEXT("video_wall");
const TCHAR* TypeLightMount = TEXT("light_mount");
const TCHAR* TypeFloorLight = TEXT("floor_light");
const TCHAR* TypeBlackPipe = TEXT("black_pipe");

// ---- JSON helpers ----------------------------------------------------------------------

double Num(const FObj& Object, const TCHAR* Key, double Default)
{
	double Value = Default;
	if (Object.IsValid())
	{
		Object->TryGetNumberField(Key, Value);
	}
	return Value;
}

bool Flag(const FObj& Object, const TCHAR* Key, bool Default)
{
	bool Value = Default;
	if (Object.IsValid())
	{
		Object->TryGetBoolField(Key, Value);
	}
	return Value;
}

FString Str(const FObj& Object, const TCHAR* Key, const FString& Default)
{
	FString Value = Default;
	if (Object.IsValid())
	{
		Object->TryGetStringField(Key, Value);
	}
	return Value;
}

FObj Child(const FObj& Object, const TCHAR* Key)
{
	const TSharedPtr<FJsonObject>* Value = nullptr;
	if (Object.IsValid() && Object->TryGetObjectField(Key, Value))
	{
		return *Value;
	}
	return nullptr;
}

TArray<FObj> ObjectList(const FObj& Object, const TCHAR* Key)
{
	TArray<FObj> Out;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Object.IsValid() && Object->TryGetArrayField(Key, Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			if (Value.IsValid() && Value->AsObject().IsValid())
			{
				Out.Add(Value->AsObject());
			}
		}
	}
	return Out;
}

void CopyFields(const FObj& From, const FObj& To)
{
	if (From.IsValid())
	{
		for (const auto& Pair : From->Values)
		{
			To->SetField(FString(Pair.Key), Pair.Value);
		}
	}
}

double Round4(double Value)
{
	return FMath::RoundToDouble(Value * 10000.0) / 10000.0 + 0.0;
}

FString ToText(const FObj& Object)
{
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(Object.ToSharedRef(), Writer);
	return Text;
}

FObj FromText(const FString& Text)
{
	FObj Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
	{
		return MakeShared<FJsonObject>();
	}
	return Object;
}

// ---- Stamp -----------------------------------------------------------------------------

UMajicLayoutStampComponent* FindStamp(AActor* Actor)
{
	return Actor ? Actor->FindComponentByClass<UMajicLayoutStampComponent>() : nullptr;
}

void StampActor(AActor* Actor, const FString& Id, const FString& Name, const FObj& Params)
{
	UMajicLayoutStampComponent* Stamp = FindStamp(Actor);
	if (!Stamp)
	{
		Stamp = NewObject<UMajicLayoutStampComponent>(Actor, TEXT("MajicLayoutStamp"));
		Actor->AddInstanceComponent(Stamp);
		Stamp->RegisterComponent();
	}
	Stamp->Modify();
	Stamp->ItemId = Id;
	Stamp->ItemName = Name;
	Stamp->ParamsJson = ToText(Params.IsValid() ? Params : MakeShared<FJsonObject>());
}

FString NewId(const TCHAR* Prefix, TSet<FString>& Used)
{
	for (;;)
	{
		const FString Candidate = FString::Printf(TEXT("%s-%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(4).ToLower());
		if (!Used.Contains(Candidate))
		{
			Used.Add(Candidate);
			return Candidate;
		}
	}
}

FString ActorName(AActor* Actor, const FString& Fallback)
{
#if WITH_EDITOR
	return Actor->GetActorLabel();
#else
	return Fallback;
#endif
}

void SetActorName(AActor* Actor, const FString& Name)
{
#if WITH_EDITOR
	Actor->SetActorLabel(Name);
#endif
}

// ---- Origin points (in each actor's own frame, cm) ---------------------------------------
// The file's origin is the front-left corner of the footprint; the actors face -Y and the
// world turns them 180 degrees, so that corner is the actor's +X, -Y corner.

FVector StageOrigin(const AStageDeckActor& Actor)
{
	const float StepX = Actor.CellWidthCm + Actor.HorizontalSpacingCm;
	const float StepY = Actor.CellDepthCm + Actor.VerticalSpacingCm;
	const float OriginX = Actor.bCenterOnActor ? (-0.5f * (Actor.Columns - 1) * StepX) : 0.0f;
	const float OriginY = Actor.bCenterOnActor ? (-0.5f * (Actor.Rows - 1) * StepY) : 0.0f;
	return FVector(OriginX + ((Actor.Columns - 1) * StepX) + (0.5f * Actor.CellWidthCm), OriginY - (0.5f * Actor.CellDepthCm), 0.0);
}

FVector BoundsOrigin(AActor& Actor, bool bCenter)
{
	const FBox Box = Actor.CalculateComponentsBoundingBoxInLocalSpace(true);
	if (!Box.IsValid)
	{
		return FVector::ZeroVector;
	}
	if (bCenter)
	{
		return FVector(0.5 * (Box.Min.X + Box.Max.X), 0.5 * (Box.Min.Y + Box.Max.Y), 0.0);
	}
	return FVector(Box.Max.X, Box.Min.Y, 0.0);
}

FVector TrussOrigin(ATrussStructureActor& Actor)
{
	return BoundsOrigin(Actor, Actor.BuildMode == ETrussBuildMode::Tower);
}

FVector DrapeOrigin(const ADrapeRunActor& Actor)
{
	const double RunLengthCm = static_cast<double>(Actor.CurrentSectionCount) * Actor.CurrentSectionLengthFt * CmPerFoot;
	return FVector(Actor.bCenterOnActor ? 0.5 * RunLengthCm : RunLengthCm, 0.0, 0.0);
}

FVector MbpOrigin(AMBPWallActor& Actor)
{
	const FBox Box = Actor.CalculateComponentsBoundingBoxInLocalSpace(true);
	return FVector(Box.IsValid ? Box.Max.X : 0.0, 0.0, 0.0);
}

// ---- Stage -----------------------------------------------------------------------------

bool HeightToPreset(double HeightIn, EStageDeckHeightPreset& OutPreset)
{
	if (FMath::IsNearlyEqual(HeightIn, 8.0)) { OutPreset = EStageDeckHeightPreset::In8; return true; }
	if (FMath::IsNearlyEqual(HeightIn, 12.0)) { OutPreset = EStageDeckHeightPreset::In12; return true; }
	// The inventory deck is 20 in; Unreal's preset for it is labelled 24 in.
	if (FMath::IsNearlyEqual(HeightIn, 20.0) || FMath::IsNearlyEqual(HeightIn, 24.0)) { OutPreset = EStageDeckHeightPreset::In24; return true; }
	if (FMath::IsNearlyEqual(HeightIn, 27.5) || FMath::IsNearlyEqual(HeightIn, 27.0)) { OutPreset = EStageDeckHeightPreset::In27; return true; }
	return false;
}

double PresetToHeight(EStageDeckHeightPreset Preset)
{
	switch (Preset)
	{
	case EStageDeckHeightPreset::In8: return 8.0;
	case EStageDeckHeightPreset::In12: return 12.0;
	case EStageDeckHeightPreset::In24: return 20.0;
	default: return 27.5;
	}
}

// The file's rows run back to front and its columns left to right as seen from the audience.
// The stage actor's row 0 is its front, and its column 0 ends up house right after the 180 degree
// turn, so both indices are flipped, and so are the left and right railings and steps.
bool ApplyStage(AStageDeckActor& Actor, const FObj& Params, TArray<FString>& Notes, FString& OutError)
{
	const int32 Columns = FMath::RoundToInt(Num(Params, TEXT("columns"), 0.0));
	const int32 Rows = FMath::RoundToInt(Num(Params, TEXT("rows"), 0.0));
	if (Columns < 1 || Rows < 1)
	{
		OutError = TEXT("A stage needs columns and rows of at least 1.");
		return false;
	}

	const bool bGrayCarpet = Str(Params, TEXT("surface"), TEXT("black_top")) == TEXT("gray_carpet");
	const FObj Railings = Child(Params, TEXT("railings"));
	const bool bSkirt = Flag(Params, TEXT("skirt"), false);

	FStageDeckBuildDefinition Definition;
	Definition.Columns = Columns;
	Definition.Rows = Rows;
	Definition.DefaultSurfaceStyle = bGrayCarpet ? EStageDeckSurfaceStyle::GrayCarpet : EStageDeckSurfaceStyle::BlackTop;
	Definition.bEnableFrontRailing = Flag(Railings, TEXT("front"), false);
	Definition.bEnableBackRailing = Flag(Railings, TEXT("back"), false);
	Definition.bEnableLeftRailing = Flag(Railings, TEXT("right"), false);
	Definition.bEnableRightRailing = Flag(Railings, TEXT("left"), false);
	Definition.bEnableAutomaticSkirt = bSkirt;

	bool bStepNoted = false;
	for (const FObj& Step : ObjectList(Params, TEXT("steps")))
	{
		const FString Side = Str(Step, TEXT("side"), TEXT(""));
		if (Side == TEXT("right")) { Definition.bEnableLeftStep = true; }
		else if (Side == TEXT("left")) { Definition.bEnableRightStep = true; }
		if (!bStepNoted && Str(Step, TEXT("style"), TEXT("stage_right")) == TEXT("black_carpet"))
		{
			Notes.Add(TEXT("Unreal has only the Stage Right steps; the black carpet style is not built."));
			bStepNoted = true;
		}
	}

	Actor.ApplyBuildDefinition(Definition, false);
	if (bSkirt)
	{
		Actor.bUseDebugSingleSkirt = false;
	}

	FStageDeckCell Off;
	Off.bEnabled = false;
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		for (int32 Column = 0; Column < Columns; ++Column)
		{
			Actor.ApplyCellDefinition(Row, Column, Off, false);
		}
	}

	bool b20Noted = false;
	for (const FObj& Cell : ObjectList(Params, TEXT("cells")))
	{
		const int32 FileRow = FMath::RoundToInt(Num(Cell, TEXT("row"), -1.0));
		const int32 FileColumn = FMath::RoundToInt(Num(Cell, TEXT("col"), -1.0));
		const double HeightIn = Num(Cell, TEXT("height_in"), 0.0);
		FStageDeckCell Out;
		Out.bEnabled = true;
		Out.SurfaceStyle = Definition.DefaultSurfaceStyle;
		if (!HeightToPreset(HeightIn, Out.HeightPreset))
		{
			OutError = FString::Printf(TEXT("Unsupported deck height %g in."), HeightIn);
			return false;
		}
		if (FMath::IsNearlyEqual(HeightIn, 20.0) && !b20Noted)
		{
			Notes.Add(TEXT("20 in decks use Unreal's 24 in preset."));
			b20Noted = true;
		}
		Actor.ApplyCellDefinition(Rows - 1 - FileRow, Columns - 1 - FileColumn, Out, false);
	}

	Actor.RebuildStage();
	return true;
}

FObj ReadStage(const AStageDeckActor& Actor, const FObj& Stamped)
{
	const FObj Out = MakeShared<FJsonObject>();
	CopyFields(Stamped, Out);

	Out->SetNumberField(TEXT("columns"), Actor.Columns);
	Out->SetNumberField(TEXT("rows"), Actor.Rows);

	TArray<TSharedPtr<FJsonValue>> Cells;
	for (int32 FileRow = 0; FileRow < Actor.Rows; ++FileRow)
	{
		for (int32 FileColumn = 0; FileColumn < Actor.Columns; ++FileColumn)
		{
			FStageDeckCell Cell;
			if (!Actor.GetCellDefinition(Actor.Rows - 1 - FileRow, Actor.Columns - 1 - FileColumn, Cell) || !Cell.bEnabled)
			{
				continue;
			}
			const FObj Json = MakeShared<FJsonObject>();
			Json->SetNumberField(TEXT("row"), FileRow);
			Json->SetNumberField(TEXT("col"), FileColumn);
			Json->SetNumberField(TEXT("height_in"), PresetToHeight(Cell.HeightPreset));
			Cells.Add(MakeShared<FJsonValueObject>(Json));
		}
	}
	Out->SetArrayField(TEXT("cells"), Cells);

	Out->SetStringField(TEXT("surface"), Actor.DefaultSurfaceStyle == EStageDeckSurfaceStyle::GrayCarpet ? TEXT("gray_carpet") : TEXT("black_top"));

	const FObj Railings = MakeShared<FJsonObject>();
	Railings->SetBoolField(TEXT("front"), Actor.bEnableFrontRailing);
	Railings->SetBoolField(TEXT("back"), Actor.bEnableBackRailing);
	Railings->SetBoolField(TEXT("left"), Actor.bEnableRightRailing);
	Railings->SetBoolField(TEXT("right"), Actor.bEnableLeftRailing);
	Out->SetObjectField(TEXT("railings"), Railings);

	// Keep the step style the file had for a side; Unreal itself has only one style.
	TMap<FString, FString> StyleBySide;
	for (const FObj& Step : ObjectList(Stamped, TEXT("steps")))
	{
		StyleBySide.Add(Str(Step, TEXT("side"), TEXT("")), Str(Step, TEXT("style"), TEXT("stage_right")));
	}
	TArray<TSharedPtr<FJsonValue>> Steps;
	auto AddStep = [&](bool bEnabled, const TCHAR* Side)
	{
		if (!bEnabled)
		{
			return;
		}
		const FObj Step = MakeShared<FJsonObject>();
		Step->SetStringField(TEXT("side"), Side);
		Step->SetStringField(TEXT("style"), StyleBySide.Contains(Side) ? StyleBySide[Side] : TEXT("stage_right"));
		Steps.Add(MakeShared<FJsonValueObject>(Step));
	};
	AddStep(Actor.bEnableRightStep, TEXT("left"));
	AddStep(Actor.bEnableLeftStep, TEXT("right"));
	Out->SetArrayField(TEXT("steps"), Steps);

	Out->SetBoolField(TEXT("skirt"), Actor.bEnableAutomaticSkirt);
	return Out;
}

// ---- Truss -----------------------------------------------------------------------------

bool PieceFromName(const FString& Name, ETrussPieceType& OutPiece)
{
	if (Name == TEXT("2ft")) { OutPiece = ETrussPieceType::TwoFoot; return true; }
	if (Name == TEXT("4ft")) { OutPiece = ETrussPieceType::FourFoot; return true; }
	if (Name == TEXT("5ft")) { OutPiece = ETrussPieceType::FiveFoot; return true; }
	if (Name == TEXT("8ft")) { OutPiece = ETrussPieceType::EightFoot; return true; }
	if (Name == TEXT("10ft")) { OutPiece = ETrussPieceType::TenFoot; return true; }
	return false;
}

FString NameFromPiece(ETrussPieceType Piece)
{
	switch (Piece)
	{
	case ETrussPieceType::TwoFoot: return TEXT("2ft");
	case ETrussPieceType::FiveFoot: return TEXT("5ft");
	case ETrussPieceType::EightFoot: return TEXT("8ft");
	case ETrussPieceType::TenFoot: return TEXT("10ft");
	default: return TEXT("4ft");
	}
}

bool ApplyTruss(ATrussStructureActor& Actor, const FObj& Params, TArray<FString>& Notes, FString& OutError)
{
	const FString Shape = Str(Params, TEXT("shape"), TEXT(""));
	FTrussBuildDefinition Definition = Actor.GetBuildDefinition();

	if (Shape == TEXT("straight_run"))
	{
		Definition.BuildMode = ETrussBuildMode::StraightRun;
		Definition.LengthFt = Num(Params, TEXT("length_ft"), Definition.LengthFt);
		Definition.StraightRunHeightFt = Num(Params, TEXT("height_ft"), 0.0); // no height: on the floor
	}
	else if (Shape == TEXT("rectangle"))
	{
		Definition.BuildMode = ETrussBuildMode::Rectangle;
		Definition.RectangleLengthFt = Num(Params, TEXT("length_ft"), Definition.RectangleLengthFt);
		Definition.RectangleWidthFt = Num(Params, TEXT("width_ft"), Definition.RectangleWidthFt);
		Definition.RectangleHeightFt = Num(Params, TEXT("height_ft"), 0.0);
		Definition.RectangleLengthBays = FMath::Clamp(FMath::RoundToInt(Num(Params, TEXT("length_bays"), 1.0)), 1, 20);
		Definition.RectangleWidthBays = FMath::Clamp(FMath::RoundToInt(Num(Params, TEXT("width_bays"), 1.0)), 1, 20);
	}
	else if (Shape == TEXT("tower"))
	{
		Definition.BuildMode = ETrussBuildMode::Tower;
		Definition.TowerHeightFt = Num(Params, TEXT("height_ft"), Definition.TowerHeightFt);
		if (Flag(Params, TEXT("t_top"), false))
		{
			Notes.Add(TEXT("Unreal does not build a T-top tower; built a plain tower."));
		}
	}
	else if (Shape == TEXT("arch"))
	{
		Definition.BuildMode = ETrussBuildMode::Arch;
		Definition.ArchWidthFt = Num(Params, TEXT("width_ft"), Definition.ArchWidthFt);
		Definition.ArchHeightFt = Num(Params, TEXT("height_ft"), Definition.ArchHeightFt);
	}
	else if (Shape == TEXT("cube"))
	{
		Definition.BuildMode = ETrussBuildMode::Cube;
		Definition.CubeLengthFt = Num(Params, TEXT("length_ft"), Definition.CubeLengthFt);
		Definition.CubeWidthFt = Num(Params, TEXT("width_ft"), Definition.CubeWidthFt);
		Definition.CubeHeightFt = Num(Params, TEXT("height_ft"), Definition.CubeHeightFt);
	}
	else if (Shape == TEXT("cube_arch"))
	{
		Definition.BuildMode = ETrussBuildMode::CubeArch;
		Definition.CubeArchWidthFt = Num(Params, TEXT("width_ft"), Definition.CubeArchWidthFt);
		Definition.CubeArchHeightFt = Num(Params, TEXT("height_ft"), Definition.CubeArchHeightFt);
		PieceFromName(Str(Params, TEXT("side_spacing_piece"), TEXT("4ft")), Definition.CubeArchSideSpacingPiece);
		PieceFromName(Str(Params, TEXT("depth_spacing_piece"), TEXT("4ft")), Definition.CubeArchDepthSpacingPiece);
	}
	else
	{
		OutError = FString::Printf(TEXT("Unknown truss shape \"%s\"."), *Shape);
		return false;
	}

	Actor.ApplyBuildDefinition(Definition, true);
	return true;
}

FObj ReadTruss(const ATrussStructureActor& Actor, const FObj& Stamped)
{
	const FObj Out = MakeShared<FJsonObject>();
	CopyFields(Stamped, Out);

	const FTrussBuildDefinition Definition = Actor.GetBuildDefinition();
	// A hanging truss's height is where it sits: the height setting plus how far the actor was moved.
	const double LiftFt = Actor.GetActorLocation().Z / 30.48;
	switch (Definition.BuildMode)
	{
	case ETrussBuildMode::StraightRun:
		Out->SetStringField(TEXT("shape"), TEXT("straight_run"));
		Out->SetNumberField(TEXT("length_ft"), Round4(Definition.LengthFt));
		Out->SetNumberField(TEXT("height_ft"), Round4(FMath::Max(0.0, Definition.StraightRunHeightFt + LiftFt)));
		break;
	case ETrussBuildMode::Rectangle:
		Out->SetStringField(TEXT("shape"), TEXT("rectangle"));
		Out->SetNumberField(TEXT("length_ft"), Round4(Definition.RectangleLengthFt));
		Out->SetNumberField(TEXT("width_ft"), Round4(Definition.RectangleWidthFt));
		Out->SetNumberField(TEXT("height_ft"), Round4(FMath::Max(0.0, Definition.RectangleHeightFt + LiftFt)));
		Out->SetNumberField(TEXT("length_bays"), Definition.RectangleLengthBays);
		Out->SetNumberField(TEXT("width_bays"), Definition.RectangleWidthBays);
		break;
	case ETrussBuildMode::Tower:
		Out->SetStringField(TEXT("shape"), TEXT("tower"));
		Out->SetNumberField(TEXT("height_ft"), Round4(Definition.TowerHeightFt));
		break;
	case ETrussBuildMode::Arch:
		Out->SetStringField(TEXT("shape"), TEXT("arch"));
		Out->SetNumberField(TEXT("width_ft"), Round4(Definition.ArchWidthFt));
		Out->SetNumberField(TEXT("height_ft"), Round4(Definition.ArchHeightFt));
		break;
	case ETrussBuildMode::Cube:
		Out->SetStringField(TEXT("shape"), TEXT("cube"));
		Out->SetNumberField(TEXT("length_ft"), Round4(Definition.CubeLengthFt));
		Out->SetNumberField(TEXT("width_ft"), Round4(Definition.CubeWidthFt));
		Out->SetNumberField(TEXT("height_ft"), Round4(Definition.CubeHeightFt));
		break;
	case ETrussBuildMode::CubeArch:
		Out->SetStringField(TEXT("shape"), TEXT("cube_arch"));
		Out->SetNumberField(TEXT("width_ft"), Round4(Definition.CubeArchWidthFt));
		Out->SetNumberField(TEXT("height_ft"), Round4(Definition.CubeArchHeightFt));
		Out->SetStringField(TEXT("side_spacing_piece"), NameFromPiece(Definition.CubeArchSideSpacingPiece));
		Out->SetStringField(TEXT("depth_spacing_piece"), NameFromPiece(Definition.CubeArchDepthSpacingPiece));
		break;
	}
	return Out;
}

// ---- Drape -----------------------------------------------------------------------------

bool ApplyDrape(ADrapeRunActor& Actor, const FObj& Params, TArray<FString>& Notes, FString& OutError)
{
	if (Str(Params, TEXT("kind"), TEXT("regular")) != TEXT("regular"))
	{
		OutError = TEXT("Control drapes are not built in Unreal.");
		return false;
	}

	const double HeightFt = Num(Params, TEXT("height_ft"), 8.0);
	if (HeightFt < 6.0 || HeightFt > MaxDrapeHeightFt)
	{
		Notes.Add(FString::Printf(TEXT("Height %g ft is outside Unreal's 6 to 18.33 ft range; clamped."), HeightFt));
	}

	FDrapeRunBuildDefinition Definition = Actor.GetBuildDefinition();
	Definition.LengthFt = static_cast<float>(FMath::Max(1.0, Num(Params, TEXT("length_ft"), Definition.LengthFt)));
	Definition.HeightFt = static_cast<float>(FMath::Clamp(HeightFt, 6.0, static_cast<double>(MaxDrapeHeightFt)));
	Definition.bShowHardware = Flag(Params, TEXT("hardware"), true);
	Definition.bCenterOnActor = false;
	Actor.bShowDrape = Flag(Params, TEXT("fabric"), true);
	Actor.ApplyBuildDefinition(Definition, true);
	return true;
}

FObj ReadDrape(const ADrapeRunActor& Actor, const FObj& Stamped)
{
	const FObj Out = MakeShared<FJsonObject>();
	CopyFields(Stamped, Out);
	Out->SetStringField(TEXT("kind"), TEXT("regular"));
	Out->SetNumberField(TEXT("length_ft"), Round4(Actor.LengthFt));
	Out->SetNumberField(TEXT("height_ft"), Round4(Actor.HeightFt));
	Out->SetBoolField(TEXT("fabric"), Actor.bShowDrape);
	Out->SetBoolField(TEXT("hardware"), Actor.bShowHardware);
	return Out;
}

// ---- MBP wall --------------------------------------------------------------------------
// The wall's params are the web builder's own payload. The actor's columns run the other way
// round (its column 0 is house right once turned), so columns and end caps are mirrored.

int32 MbpColumns(const FObj& Params)
{
	return FMath::Max(1, FMath::RoundToInt(Num(Params, TEXT("width_ft"), 12.0) / 3.0));
}

bool ApplyMbp(AMBPWallActor& Actor, const FObj& Params, TArray<FString>& Notes, FString& OutError)
{
	const int32 Columns = MbpColumns(Params);
	const FObj Mirrored = MakeShared<FJsonObject>();
	CopyFields(Params, Mirrored);
	Mirrored->SetBoolField(TEXT("left_cap"), Flag(Params, TEXT("right_cap"), false));
	Mirrored->SetBoolField(TEXT("right_cap"), Flag(Params, TEXT("left_cap"), false));

	TArray<TSharedPtr<FJsonValue>> Cells;
	for (const FObj& Cell : ObjectList(Params, TEXT("cells")))
	{
		const FObj Copy = MakeShared<FJsonObject>();
		CopyFields(Cell, Copy);
		Copy->SetNumberField(TEXT("col"), Columns - 1 - FMath::RoundToInt(Num(Cell, TEXT("col"), 0.0)));
		Cells.Add(MakeShared<FJsonValueObject>(Copy));
	}
	Mirrored->SetArrayField(TEXT("cells"), Cells);

	return Actor.ImportWebLayoutFromJson(ToText(Mirrored), OutError);
}

bool WebStyleForSlot(const FMBPPanelSlot& Slot, FString& OutStyle)
{
	switch (Slot.Style)
	{
	case EMBPPanelStyle::Acrylic: OutStyle = TEXT("acrylic"); return true;
	case EMBPPanelStyle::Boxwood: OutStyle = TEXT("greenwall"); return true;
	case EMBPPanelStyle::Drift: OutStyle = TEXT("drift"); return true;
	case EMBPPanelStyle::Geo: OutStyle = TEXT("geowall"); return true;
	case EMBPPanelStyle::Hive: OutStyle = TEXT("hive"); return true;
	case EMBPPanelStyle::Platinum: OutStyle = TEXT("platinum"); return true;
	case EMBPPanelStyle::Blank: OutStyle = TEXT("blank"); return true;
	case EMBPPanelStyle::Shimmer:
		switch (Slot.ShimmerVariant)
		{
		case EMBPShimmerVariant::Red: OutStyle = TEXT("redshimmer"); break;
		case EMBPShimmerVariant::Fuchsia: OutStyle = TEXT("fuchsiashimmer"); break;
		case EMBPShimmerVariant::Holographic: OutStyle = TEXT("holographicshimmer"); break;
		default: OutStyle = TEXT("goldshimmer"); break;
		}
		return true;
	default:
		return false;
	}
}

FObj ReadMbp(const AMBPWallActor& Actor, const FObj& Stamped, TArray<FString>& Notes)
{
	const FObj Out = MakeShared<FJsonObject>();
	CopyFields(Stamped, Out);

	Out->SetNumberField(TEXT("version"), 1);
	Out->SetNumberField(TEXT("width_ft"), Actor.Columns * 3);
	Out->SetNumberField(TEXT("height_ft"), Actor.Rows * 3);

	FString Spacing = TEXT("every_other");
	if (Actor.SupportInterval == 1) { Spacing = TEXT("every"); }
	else if (Actor.SupportInterval == 3) { Spacing = TEXT("every_third"); }
	else if (Actor.SupportInterval >= 99) { Spacing = TEXT("ends"); }
	Out->SetStringField(TEXT("support_spacing"), Spacing);
	Out->SetBoolField(TEXT("left_cap"), Actor.bRightCap);
	Out->SetBoolField(TEXT("right_cap"), Actor.bLeftCap);

	TArray<TSharedPtr<FJsonValue>> Cells;
	bool bCustom = false;
	for (int32 Row = 0; Row < Actor.Rows; ++Row)
	{
		for (int32 Column = 0; Column < Actor.Columns; ++Column)
		{
			FMBPPanelSlot Slot;
			if (!Actor.GetPanelSlot(Row, Column, Slot) || Slot.Style == EMBPPanelStyle::Empty)
			{
				continue;
			}
			FString WebStyle;
			if (!WebStyleForSlot(Slot, WebStyle))
			{
				bCustom = true;
				continue;
			}

			const int32 RawDepthIn = FMath::RoundToInt(Slot.DepthOffsetCm / 2.54f);
			const int32 DepthIn = FMath::Clamp(FMath::RoundToInt(RawDepthIn / 12.0f) * 12, 0, 36);

			const FObj Cell = MakeShared<FJsonObject>();
			Cell->SetNumberField(TEXT("row"), Row);
			Cell->SetNumberField(TEXT("col"), Actor.Columns - 1 - Column);
			Cell->SetStringField(TEXT("style"), WebStyle);
			Cell->SetNumberField(TEXT("depth_in"), DepthIn);
			Cells.Add(MakeShared<FJsonValueObject>(Cell));
		}
	}
	if (bCustom)
	{
		Notes.Add(TEXT("Custom panels have no web style and were left out."));
	}
	Out->SetArrayField(TEXT("cells"), Cells);
	return Out;
}

// ---- Import / export of one kind of actor ------------------------------------------------

// ---- Video wall ------------------------------------------------------------------------
// Unlike the other actors, the video wall's meshes face local +Y (the towers stand toward -Y),
// so the file's rotation is turned 180 degrees for it.

constexpr double VideoWallTurnDeg = 180.0;

// Where the panels really are, in the actor's space, whatever its placement settings say.
FBox VideoWallPanelBounds(const AVideoWallActor& Actor)
{
	FBox Box(ForceInit);
	TInlineComponentArray<UInstancedStaticMeshComponent*> Components(&Actor);
	for (const UInstancedStaticMeshComponent* Component : Components)
	{
		if (!Component->GetName().StartsWith(TEXT("VideoWall_Panel_")) || !Component->GetStaticMesh())
		{
			continue;
		}
		for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
		{
			FTransform Instance;
			Component->GetInstanceTransform(Index, Instance);
			Box += Component->GetStaticMesh()->GetBoundingBox().TransformBy(Instance);
		}
	}
	return Box;
}

// The panels' left edge as the audience sees it, at their front face.
FVector VideoWallOrigin(AVideoWallActor& Actor)
{
	const FBox Panels = VideoWallPanelBounds(Actor);
	return Panels.IsValid ? FVector(Panels.Min.X, Panels.Max.Y, 0.0) : FVector::ZeroVector;
}

bool ApplyVideoWall(AVideoWallActor& Actor, const FObj& Params, TArray<FString>& Notes, FString& OutError)
{
	const FString Vendor = Str(Params, TEXT("vendor"), TEXT("InfiLED"));
	const FString Model = Str(Params, TEXT("model"), TEXT("DB2.6"));
	if (Vendor != TEXT("InfiLED") || Model != TEXT("DB2.6"))
	{
		OutError = FString::Printf(TEXT("only InfiLED DB2.6 panels can be built, not %s %s"), *Vendor, *Model);
		return false;
	}
	const int32 Columns = FMath::RoundToInt(Num(Params, TEXT("columns"), 0.0));
	const int32 Rows = FMath::RoundToInt(Num(Params, TEXT("rows"), 0.0));
	if (Columns < 1 || Columns > 100 || Rows < 1 || Rows > 100)
	{
		OutError = TEXT("columns and rows must be 1 to 100");
		return false;
	}

	Actor.Columns = Columns;
	Actor.Rows = Rows;
	Actor.SupportMode = Str(Params, TEXT("support_mode"), TEXT("ground")) == TEXT("flown")
		? EVideoWallSupportMode::Flown : EVideoWallSupportMode::GroundStacked;
	Actor.SupportSpacing = Str(Params, TEXT("support_spacing"), TEXT("1.0")) == TEXT("1.5")
		? EVideoWallSupportSpacing::OnePointFiveMeters : EVideoWallSupportSpacing::OneMeter;
	Actor.bBuildHTubes = Flag(Params, TEXT("include_h_tubes"), true);
	Actor.bAddRightEdgeTower = Flag(Params, TEXT("add_right_edge_tower"), false);
	Actor.RebuildVideoWall();

	if (!VideoWallPanelBounds(Actor).IsValid)
	{
		OutError = TEXT("the InfiLED panel meshes could not be loaded");
		return false;
	}
	return true;
}

// The actor's height that puts the lowest panel at the file's height. Ground walls stand on the floor.
double VideoWallActorZ(const AVideoWallActor& Actor, const FObj& Params)
{
	return Actor.SupportMode == EVideoWallSupportMode::Flown
		? Num(Params, TEXT("bottom_height_ft"), 0.0) * CmPerFoot - VideoWallPanelBounds(Actor).Min.Z
		: 0.0;
}

FObj ReadVideoWall(const AVideoWallActor& Actor, const FObj& Stamped, TArray<FString>& Notes)
{
	const bool bFlown = Actor.SupportMode == EVideoWallSupportMode::Flown;
	const FObj Params = MakeShared<FJsonObject>();
	CopyFields(Stamped, Params);
	Params->SetStringField(TEXT("vendor"), TEXT("InfiLED"));
	Params->SetStringField(TEXT("model"), TEXT("DB2.6"));
	Params->SetNumberField(TEXT("columns"), Actor.Columns);
	Params->SetNumberField(TEXT("rows"), Actor.Rows);
	Params->SetStringField(TEXT("support_mode"), bFlown ? TEXT("flown") : TEXT("ground"));
	Params->SetStringField(TEXT("support_spacing"), Actor.SupportSpacing == EVideoWallSupportSpacing::OnePointFiveMeters ? TEXT("1.5") : TEXT("1.0"));
	Params->SetBoolField(TEXT("include_h_tubes"), Actor.bBuildHTubes);
	Params->SetBoolField(TEXT("add_right_edge_tower"), Actor.bAddRightEdgeTower);

	double BottomFt = 0.0;
	if (bFlown)
	{
		BottomFt = Round4((Actor.GetActorLocation().Z + VideoWallPanelBounds(Actor).Min.Z) / CmPerFoot);
		if (BottomFt < 0.0)
		{
			Notes.Add(TEXT("the flown wall is below the floor; exported at floor height."));
			BottomFt = 0.0;
		}
	}
	else if (!FMath::IsNearlyZero(Actor.GetActorLocation().Z, 0.5))
	{
		Notes.Add(TEXT("a ground wall can not be raised in the file; exported on the floor."));
	}
	Params->SetNumberField(TEXT("bottom_height_ft"), BottomFt);
	return Params;
}

template <typename T>
T* SpawnActorAtOrigin(UWorld& World)
{
	FActorSpawnParameters Parameters;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	return World.SpawnActor<T>(T::StaticClass(), FTransform::Identity, Parameters);
}

void CollectStampedIds(UWorld& World, TSet<FString>& OutIds)
{
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		if (const UMajicLayoutStampComponent* Stamp = FindStamp(*It))
		{
			OutIds.Add(Stamp->ItemId);
		}
	}
}

// Adds the ids now in the level to the layout actor's list, marking the level changed if it grows.
void RememberItems(UWorld& World, AMajicEventLayoutActor& Layout)
{
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		if (!It->IsA<AStageDeckActor>() && !It->IsA<ATrussStructureActor>() && !It->IsA<ADrapeRunActor>() && !It->IsA<AMBPWallActor>() && !It->IsA<AVideoWallActor>())
		{
			continue;
		}
		const UMajicLayoutStampComponent* Stamp = FindStamp(*It);
		if (Stamp && !Stamp->ItemId.IsEmpty() && !Layout.KnownItemIds.Contains(Stamp->ItemId))
		{
			Layout.Modify();
			Layout.KnownItemIds.Add(Stamp->ItemId);
		}
	}
}

// A duplicated actor carries its original's id. The one still named after the item owns the id,
// otherwise the first found.
TMap<FString, AActor*> FindIdOwners(UWorld& World)
{
	TMap<FString, AActor*> Owners;
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		const UMajicLayoutStampComponent* Stamp = FindStamp(*It);
		if (Stamp && !Stamp->ItemId.IsEmpty()
			&& (!Owners.Contains(Stamp->ItemId) || ActorName(*It, Stamp->ItemName) == Stamp->ItemName))
		{
			Owners.Add(Stamp->ItemId, *It);
		}
	}
	return Owners;
}

// True if part of the level is not loaded or shown, so a missing item may not have been deleted.
bool MayHaveUnseenActors(UWorld& World)
{
	for (const ULevelStreaming* Level : World.GetStreamingLevels())
	{
		if (Level && !Level->IsLevelVisible())
		{
			return true;
		}
	}
	bool bUnseen = false;
#if WITH_EDITOR
	if (UWorldPartition* Partition = World.GetWorldPartition())
	{
		for (const TSubclassOf<AActor> Class : { TSubclassOf<AActor>(AStageDeckActor::StaticClass()), TSubclassOf<AActor>(ATrussStructureActor::StaticClass()),
			TSubclassOf<AActor>(ADrapeRunActor::StaticClass()), TSubclassOf<AActor>(AMBPWallActor::StaticClass()),
			TSubclassOf<AActor>(AVideoWallActor::StaticClass()) })
		{
			FWorldPartitionHelpers::ForEachActorDescInstance(Partition, Class, [&bUnseen](const FWorldPartitionActorDescInstance* Actor)
			{
				bUnseen |= !Actor->IsLoaded();
				return !bUnseen;
			});
		}
	}
#endif
	return bUnseen;
}

// An id for an actor that needs one. It comes from the actor itself, so that exporting again after
// an undo gives the same id instead of adding the item a second time.
FString IdForActor(const AActor& Actor, const TCHAR* Prefix, const TMap<FString, AActor*>& Owners, TSet<FString>& Used)
{
#if WITH_EDITOR
	const FString Id = FString::Printf(TEXT("%s-%s"), Prefix, *Actor.GetActorGuid().ToString(EGuidFormats::Digits).Left(8).ToLower());
	if (Actor.GetActorGuid().IsValid() && !Owners.Contains(Id))
	{
		Used.Add(Id);
		return Id;
	}
#endif
	return NewId(Prefix, Used);
}

bool ReadLightVector(const FObj& Params, const TCHAR* Field, FVector& Out)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Params.IsValid() || !Params->TryGetArrayField(Field, Values) || Values->Num() != 3)
	{
		return false;
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const TSharedPtr<FJsonValue>& Value = (*Values)[Index];
		if (!Value.IsValid() || Value->Type != EJson::Number
			|| !Value->TryGetNumber(Out[Index]) || !FMath::IsFinite(Out[Index]))
		{
			return false;
		}
	}
	return true;
}

FVector EventToUnrealVector(const FVector& Value)
{
	// Match the existing Event Layout floor mapping. Unreal mirrors event Y.
	return FVector(Value.X, -Value.Y, Value.Z);
}

bool ReadLightMount(const FObj& Params, FTransform& Out, FString& Error)
{
	FVector Bore, Axis, Away;
	if (!ReadLightVector(Params, TEXT("bore_center_m"), Bore)
		|| !ReadLightVector(Params, TEXT("chord_axis"), Axis)
		|| !ReadLightVector(Params, TEXT("mount_outward"), Away))
	{
		Error = TEXT("expected three finite numbers in bore_center_m, chord_axis and mount_outward");
		return false;
	}
	if (!FMath::IsNearlyEqual(Axis.Size(), 1.0, 0.0001)
		|| !FMath::IsNearlyEqual(Away.Size(), 1.0, 0.0001)
		|| !FMath::IsNearlyZero(FVector::DotProduct(Axis, Away), 0.0001))
	{
		Error = TEXT("the chord axis and mount outward direction must be perpendicular unit vectors");
		return false;
	}
	// Use the same local mount axes as Unreal's interactive light placement.
	// Construct a proper rotation from the two reflected directions.
	const FQuat Rotation = FRotationMatrix::MakeFromXZ(EventToUnrealVector(Axis), EventToUnrealVector(Away)).ToQuat();
	const FVector Location = EventToUnrealVector(Bore) * 100.0;
	if (Location.ContainsNaN())
	{
		Error = TEXT("the bore-center position is outside the supported numeric range");
		return false;
	}
	Out = FTransform(Rotation, Location);
	return true;
}

bool PlaceImportedLight(ALightFixtureActor& Light, ATrussStructureActor* Truss, const FTransform& Mount)
{
	Light.Modify();
	Light.SlingType = Mount.GetUnitAxis(EAxis::Z).Z < 0 ? ETrussSlingType::UnderSlung : ETrussSlingType::OverSlung;
	Light.bAutoAttachToNearestTrussOnMove = false;
	if (Truss)
	{
		return Light.AttachToTrussAtWorldTransform(Truss, Mount);
	}
	Light.DetachFromTruss();
	Light.SetActorTransform(Mount);
	return true;
}

ALightFixtureActor* ImportLight(UWorld& World, const FMajicLayoutItem& Item,
	const TMap<FString, FMajicLayoutLightAsset>& Assets, const TMap<FString, ATrussStructureActor*>& Trusses,
	ALightFixtureActor* ExistingLight, const FMajicLayoutLightAsset*& OutAsset, FString& Error)
{
	const bool bFloor = Item.Type == TypeFloorLight;
	FTransform Mount;
	if (bFloor)
	{
		FVector Point;
		double Yaw;
		if (!ReadLightVector(Item.Params, TEXT("floor_point_m"), Point)
			|| !Item.Params->HasTypedField<EJson::Number>(TEXT("yaw_deg"))
			|| !Item.Params->TryGetNumberField(TEXT("yaw_deg"), Yaw) || !FMath::IsFinite(Yaw))
		{
			Error = TEXT("expected a finite floor_point_m and yaw_deg");
			return nullptr;
		}
		Mount = FTransform(FRotator(0, -FMath::Fmod(Yaw, 360.0), 0), EventToUnrealVector(Point) * 100.0);
		if (Mount.ContainsNaN())
		{
			Error = TEXT("the floor position is outside the supported numeric range");
			return nullptr;
		}
	}
	else if (!ReadLightMount(Item.Params, Mount, Error))
	{
		return nullptr;
	}
	const FString Hardware = Str(Item.Params, TEXT("hardware_key"), TEXT(""));
	FString Fixture;
	if (Item.Params->HasField(TEXT("fixture_key")) && !Item.Params->HasTypedField<EJson::Null>(TEXT("fixture_key"))
		&& (!Item.Params->TryGetStringField(TEXT("fixture_key"), Fixture) || Fixture.IsEmpty()))
	{
		Error = TEXT("fixture_key must be a nonempty string or null");
		return nullptr;
	}
	if (bFloor ? Fixture.IsEmpty() : Hardware != TEXT("half-cheese-burger"))
	{
		Error = bFloor ? TEXT("floor light requires a fixture_key") : FString::Printf(TEXT("unsupported hardware '%s'"), *Hardware);
		return nullptr;
	}
	const FString& Key = Fixture.IsEmpty() ? Hardware : Fixture;
	const FMajicLayoutLightAsset* Asset = Assets.Find(Key);
	OutAsset = Fixture.IsEmpty() ? nullptr : Asset;
	const FString TrussId = bFloor ? FString() : Str(Item.Params, TEXT("truss_id"), TEXT(""));
	ATrussStructureActor* Truss = Trusses.FindRef(TrussId);
	if (ExistingLight)
	{
		const FObj Previous = FromText(FindStamp(ExistingLight)->ParamsJson);
		if (Str(Previous, TEXT("fixture_key"), TEXT("")) != Fixture
			|| Previous->HasField(TEXT("floor_point_m")) != bFloor)
		{
			Error = TEXT("fixture model or placement type changed for an existing ID; use a new ID for a replacement fixture");
			return nullptr;
		}
		if (!PlaceImportedLight(*ExistingLight, Truss, Mount))
		{
			Error = FString::Printf(TEXT("could not attach the light to truss '%s'"), *TrussId);
			return nullptr;
		}
		return ExistingLight;
	}
	UClass* FixtureClass = Asset ? Asset->FixtureClass.LoadSynchronous() : nullptr;
	if (!FixtureClass || FixtureClass->HasAnyClassFlags(CLASS_Abstract) || FixtureClass->IsChildOf(ALightFixtureActor::StaticClass()))
	{
		Error = FString::Printf(TEXT("no usable Unreal fixture Blueprint mapped for '%s' in Layout Light Assets"), *Key);
		return nullptr;
	}

	UClass* WrapperClass = LoadClass<ALightFixtureActor>(nullptr, TEXT("/Game/Majic_Gear/Lighting/BP_LightFixture.BP_LightFixture_C"));
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Spawn.ObjectFlags |= RF_Transactional;
	ALightFixtureActor* Light = World.SpawnActor<ALightFixtureActor>(
		WrapperClass ? WrapperClass : ALightFixtureActor::StaticClass(), Mount, Spawn);
	if (!Light)
	{
		Error = TEXT("could not spawn the light actor");
		return nullptr;
	}
	Light->FixtureClass = FixtureClass;
	Light->FixturePlacementOffsetCm = bFloor ? Asset->PlacementOffsetCm : Light->FixturePlacementOffsetCm + Asset->PlacementOffsetCm;
	Light->FixturePlacementRotation = bFloor ? Asset->PlacementRotation : (Asset->PlacementRotation.Quaternion()
		* Light->FixturePlacementRotation.Quaternion()).Rotator();
	Light->FixtureScale = bFloor ? Asset->PlacementScale : Light->FixtureScale * Asset->PlacementScale;
	if (!PlaceImportedLight(*Light, Truss, Mount))
	{
		Light->Destroy();
		Error = FString::Printf(TEXT("could not attach the light to truss '%s'"), *TrussId);
		return nullptr;
	}
	if (Light->DMX)
	{
		Light->DMX->SetFixturePatch(nullptr);
	}
	Light->RebuildFixture();
	return Light;
}

FString AutoPatchImportedLight(ALightFixtureActor& Light, const FMajicLayoutLightAsset& Asset,
	UDMXLibrary* Library, const FMajicLayoutItem& Item)
{
	if (!Light.DMX || Light.DMX->GetFixturePatch())
	{
		return FString();
	}
	if (!Library || Asset.DMXFixtureType.IsEmpty() || Asset.DMXMode.IsEmpty())
	{
		return TEXT("unpatched: configure a DMX library, fixture type and mode in Layout Light Assets");
	}
	UDMXEntityFixtureType* FixtureType = nullptr;
	for (UDMXEntityFixtureType* Candidate : Library->GetEntitiesTypeCast<UDMXEntityFixtureType>())
	{
		if (Candidate->GetDisplayName() == Asset.DMXFixtureType)
		{
			FixtureType = Candidate;
			break;
		}
	}
	const int32 ModeIndex = FixtureType ? FixtureType->Modes.IndexOfByPredicate(
		[&Asset](const FDMXFixtureMode& Mode) { return Mode.ModeName == Asset.DMXMode; }) : INDEX_NONE;
	constexpr int32 ChannelsPerUniverse = 512;
	const int32 Span = ModeIndex != INDEX_NONE ? FixtureType->Modes[ModeIndex].ChannelSpan : 0;
	if (Span < 1 || Span > ChannelsPerUniverse)
	{
		return FString::Printf(TEXT("unpatched: library has no valid mode '%s' for fixture type '%s'"),
			*Asset.DMXMode, *Asset.DMXFixtureType);
	}

	TArray<int32> Universes = Library->GetAllLocalUniversesIDsInPorts().Array();
	Universes.Sort();
	const auto Patches = Library->GetEntitiesTypeCast<UDMXEntityFixturePatch>();
	const FString PatchName = FString::Printf(TEXT("%s [%s]"), *FixtureType->GetDisplayName(), *Item.Id);
	// Reuse this item's patch from an earlier import. Unreal suffixes repeated names, so the last match is newest.
	for (int32 Index = Patches.Num() - 1; Index >= 0; --Index)
	{
		UDMXEntityFixturePatch* Patch = Patches[Index];
		if (Patch->GetDisplayName().StartsWith(PatchName) && Patch->GetFixtureType() == FixtureType
			&& Patch->GetActiveModeIndex() == ModeIndex)
		{
			Light.DMX->Modify();
			Light.DMX->SetFixturePatch(Patch);
			Light.RefreshDMXBinding();
			return FString::Printf(TEXT("reused patch at %d.%d (%d channels, %s)"),
				Patch->GetUniverseID(), Patch->GetStartingChannel(), Span, *Asset.DMXMode);
		}
	}
	for (const int32 Universe : Universes)
	{
		TBitArray<> Occupied(false, ChannelsPerUniverse);
		for (const UDMXEntityFixturePatch* Patch : Patches)
		{
			if (Patch->GetUniverseID() != Universe || Patch->GetChannelSpan() <= 0)
			{
				continue;
			}
			const int32 Start = Patch->GetStartingChannel() - 1;
			const int32 End = FMath::Min(ChannelsPerUniverse, Start + Patch->GetChannelSpan());
			for (int32 Index = FMath::Max(0, Start); Index < End; ++Index)
			{
				Occupied[Index] = true;
			}
		}
		int32 FreeCount = 0;
		for (int32 Index = 0; Index < ChannelsPerUniverse; ++Index)
		{
			FreeCount = Occupied[Index] ? 0 : FreeCount + 1;
			if (FreeCount < Span)
			{
				continue;
			}
			FDMXEntityFixturePatchConstructionParams Params;
			Params.FixtureTypeRef.SetEntity(FixtureType);
			Params.ActiveMode = ModeIndex;
			Params.UniverseID = Universe;
			Params.StartingAddress = Index - Span + 2;
#if WITH_EDITOR
			Params.DefaultTransform = Light.GetActorTransform();
#endif
			Library->Modify();
			UDMXEntityFixturePatch* Patch = UDMXEntityFixturePatch::CreateFixturePatchInLibrary(Params, PatchName);
			if (!Patch)
			{
				return TEXT("unpatched: Unreal could not create the fixture patch");
			}
			Light.DMX->Modify();
			Light.DMX->SetFixturePatch(Patch);
			Light.RefreshDMXBinding();
			return FString::Printf(TEXT("patched at %d.%d (%d channels, %s)"), Universe, Params.StartingAddress, Span, *Asset.DMXMode);
		}
	}
	return Universes.IsEmpty() ? TEXT("unpatched: the DMX library has no configured local universes")
		: FString::Printf(TEXT("unpatched: no contiguous block of %d DMX channels in the library's configured universes"), Span);
}

template <typename T>
void ExportActors(UWorld& World, const TCHAR* Type, const TCHAR* IdPrefix, const TMap<FString, AActor*>& Owners, TSet<FString>& UsedIds, TArray<FMajicLayoutItem>& OutItems, TArray<FString>& OutNotes,
	TFunctionRef<FObj(T&, const FObj& Stamped, TArray<FString>& Notes)> ReadParams, TFunctionRef<FVector(T&)> GetOrigin, double TurnDeg = 0.0)
{
	for (TActorIterator<T> It(&World); It; ++It)
	{
		T* Actor = *It;
		UMajicLayoutStampComponent* Stamp = FindStamp(Actor);
		const FObj Stamped = Stamp ? FromText(Stamp->ParamsJson) : MakeShared<FJsonObject>();

		FMajicLayoutItem Item;
		Item.Type = Type;
		Item.Id = (Stamp && Owners.FindRef(Stamp->ItemId) == Actor) ? Stamp->ItemId : IdForActor(*Actor, IdPrefix, Owners, UsedIds);
		Item.Name = ActorName(Actor, Stamp ? Stamp->ItemName : Item.Id);
		if (Item.Name.IsEmpty())
		{
			Item.Name = Item.Id;
		}

		TArray<FString> Notes;
		Item.Params = ReadParams(*Actor, Stamped, Notes);
		for (const FString& Note : Notes)
		{
			OutNotes.Add(FString::Printf(TEXT("%s: %s"), *Item.Id, *Note));
		}

		MajicEventLayout::ReadOriginFromTransform(Actor->GetActorTransform(), GetOrigin(*Actor), Item.XFt, Item.YFt, Item.RotationDeg);
		Item.RotationDeg = FRotator::NormalizeAxis(Item.RotationDeg - TurnDeg);
		StampActor(Actor, Item.Id, Item.Name, Item.Params);
		OutItems.Add(MoveTemp(Item));
	}
}

// ---- Black pipe ----------------------------------------------------------------------

// An item-relative [x, y, z] in feet as a point in the file frame, in cm.
bool PipePoint(const FObj& Object, const TCHAR* Key, const FMajicLayoutItem& Item, FVector& Out)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object.IsValid() || !Object->TryGetArrayField(Key, Values) || Values->Num() != 3)
	{
		return false;
	}
	const FVector Local((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber(), (*Values)[2]->AsNumber());
	Out = (FRotator(0, Item.RotationDeg, 0).RotateVector(Local) + FVector(Item.XFt, Item.YFt, 0)) * CmPerFoot;
	return true;
}

// Where the level's uprights are now, even if moved, in the file frame.
TArray<MajicBlackPipe::FLine> LevelUprights(UWorld& World)
{
	TArray<MajicBlackPipe::FLine> Out;
	for (TActorIterator<ABlackPipeActor> It(&World); It; ++It)
	{
		if (It->UprightLengthCm <= 0.0)
		{
			continue;
		}
		const FVector Bottom = It->GetActorTransform().TransformPosition(FVector(0, 0, It->UprightBaseCm));
		const FVector Top = It->GetActorTransform().TransformPosition(FVector(0, 0, It->UprightBaseCm + It->UprightLengthCm));
		Out.Add({ FVector(Bottom.X, -Bottom.Y, Bottom.Z), FVector(Top.X, -Top.Y, Top.Z) });
	}
	return Out;
}

ABlackPipeActor* ImportBlackPipe(UWorld& World, const FMajicLayoutItem& Item, TArray<FString>& Notes, FString& Error)
{
	const FString Shape = Str(Item.Params, TEXT("shape"), TEXT(""));
	TArray<MajicBlackPipe::FPart> Parts;
	double BaseCm = 0.0;
	double LengthCm = 0.0;
	if (Shape == TEXT("upright"))
	{
		const int32 LengthIn = FMath::RoundToInt32(Num(Item.Params, TEXT("length_in"), 0));
		BaseCm = Num(Item.Params, TEXT("z_ft"), 0) * CmPerFoot;
		LengthCm = LengthIn * 2.54;
		if (!MajicBlackPipe::PlanUpright(FVector(Item.XFt * CmPerFoot, Item.YFt * CmPerFoot, BaseCm), LengthIn, Parts, Error))
		{
			return nullptr;
		}
	}
	else if (Shape == TEXT("crossbar"))
	{
		MajicBlackPipe::FLine Bar;
		if (!PipePoint(Item.Params, TEXT("start_ft"), Item, Bar.Start) || !PipePoint(Item.Params, TEXT("end_ft"), Item, Bar.End))
		{
			Error = TEXT("a crossbar needs start_ft and end_ft");
			return nullptr;
		}
		if (!MajicBlackPipe::PlanCrossbar(Bar, Flag(Item.Params, TEXT("opposite_side"), false), LevelUprights(World), Parts, Notes, Error))
		{
			return nullptr;
		}
	}
	else if (Shape == TEXT("grid"))
	{
		TArray<MajicBlackPipe::FLine> Runs;
		for (const FObj& Run : ObjectList(Item.Params, TEXT("runs")))
		{
			MajicBlackPipe::FLine Line;
			if (!PipePoint(Run, TEXT("start_ft"), Item, Line.Start) || !PipePoint(Run, TEXT("end_ft"), Item, Line.End))
			{
				Error = TEXT("every grid run needs start_ft and end_ft");
				return nullptr;
			}
			Runs.Add(Line);
		}
		if (!MajicBlackPipe::PlanGrid(Runs, Flag(Item.Params, TEXT("reverse_layers"), false), Parts, Notes, Error))
		{
			return nullptr;
		}
	}
	else
	{
		Error = FString::Printf(TEXT("unknown black pipe shape \"%s\""), *Shape);
		return nullptr;
	}

	ABlackPipeActor* Pipe = SpawnActorAtOrigin<ABlackPipeActor>(World);
	if (!Pipe || !Pipe->Build(Parts, Item.XFt, Item.YFt, Item.RotationDeg, Error))
	{
		if (Pipe)
		{
			Pipe->Destroy();
		}
		return nullptr;
	}
	Pipe->UprightBaseCm = BaseCm;
	Pipe->UprightLengthCm = LengthCm;
	return Pipe;
}
}

AMajicEventLayoutActor::AMajicEventLayoutActor()
{
	PrimaryActorTick.bCanEverTick = false;
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	LayoutLightAssets.FindOrAdd(TEXT("aura")).FixtureClass = TSoftClassPtr<AActor>(
		FSoftObjectPath(TEXT("/Game/Majic_Gear/Lighting/BP_Aura.BP_Aura_C")));
	LayoutLightAssets.FindOrAdd(TEXT("axiom")).FixtureClass = TSoftClassPtr<AActor>(
		FSoftObjectPath(TEXT("/Game/Majic_Gear/Lighting/BP_Axiom.BP_Axiom_C")));
	LayoutLightAssets.FindOrAdd(TEXT("lustr")).FixtureClass = TSoftClassPtr<AActor>(
		FSoftObjectPath(TEXT("/Game/Majic_Gear/Lighting/BP_Lustr.BP_Lustr_C")));
	LayoutLightAssets.FindOrAdd(TEXT("outpost-ranger")).FixtureClass = TSoftClassPtr<AActor>(
		FSoftObjectPath(TEXT("/Game/Majic_Gear/Lighting/BP_OutpostRanger.BP_OutpostRanger_C")));
	LayoutLightAssets.FindOrAdd(TEXT("skybox")).FixtureClass = TSoftClassPtr<AActor>(
		FSoftObjectPath(TEXT("/Game/Majic_Gear/Lighting/BP_Skybox.BP_Skybox_C")));
	LayoutLightAssets.FindOrAdd(TEXT("shape-shifter")).FixtureClass = TSoftClassPtr<AActor>(
		FSoftObjectPath(TEXT("/Game/Majic_Gear/Lighting/BP_MovingMatrix.BP_MovingMatrix_C")));
	LayoutLightAssets[TEXT("shape-shifter")].DMXFixtureType = TEXT("Shapeshifter C1");
	LayoutLightAssets[TEXT("shape-shifter")].DMXMode = TEXT("Mode 1");
	LayoutLightAssets[TEXT("aura")].DMXFixtureType = TEXT("MAC Aura XB");
	LayoutLightAssets[TEXT("aura")].DMXMode = TEXT("Standard");
	LayoutLightAssets[TEXT("axiom")].DMXFixtureType = TEXT("MAC Axiom Hybrid");
	LayoutLightAssets[TEXT("axiom")].DMXMode = TEXT("Basic");
	LayoutLightAssets[TEXT("lustr")].DMXFixtureType = TEXT("S4 Series 3 Lustr X8 36Deg");
	LayoutLightAssets[TEXT("lustr")].DMXMode = TEXT("Direct");
	LayoutLightAssets[TEXT("outpost-ranger")].DMXFixtureType = TEXT("Outpost Ranger");
	LayoutLightAssets[TEXT("outpost-ranger")].DMXMode = TEXT("9 Channel Mode");
	LayoutDMXLibrary = TSoftObjectPtr<UDMXLibrary>(FSoftObjectPath(TEXT("/Game/DMX_Lights/DMX_MovingHead.DMX_MovingHead")));
}

bool AMajicEventLayoutActor::ImportLayoutFile(const FString& FilePath, TArray<FString>& OutLines)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OutLines.Add(TEXT("There is no world to build in."));
		return false;
	}

	FMajicLayoutDoc Doc;
	FString Error;
	if (!MajicEventLayout::LoadFile(FilePath, Doc, Error))
	{
		OutLines.Add(Error);
		return false;
	}

	TSet<FString> ExistingIds;
	CollectStampedIds(*World, ExistingIds);

	int32 Built = 0;
	int32 Skipped = 0;
	int32 Updated = 0;
	for (const FMajicLayoutItem& Item : Doc.Items)
	{
		const bool bStage = Item.Type == TypeStage;
		const bool bTruss = Item.Type == TypeTruss;
		const bool bDrape = Item.Type == TypeDrape;
		const bool bMbp = Item.Type == TypeMbp;
		const bool bVideoWall = Item.Type == TypeVideoWall;
		if (!bStage && !bTruss && !bDrape && !bMbp && !bVideoWall)
		{
			continue; // another program's item type: kept in the file, nothing to build
		}
		if (ExistingIds.Contains(Item.Id))
		{
			OutLines.Add(FString::Printf(TEXT("Skipped '%s': already in the level."), *Item.Id));
			continue;
		}

		TArray<FString> Notes;
		FString ItemError;
		AActor* Actor = nullptr;
		FVector Origin = FVector::ZeroVector;
		bool bOk = false;

		if (bStage)
		{
			AStageDeckActor* Stage = SpawnActorAtOrigin<AStageDeckActor>(*World);
			Actor = Stage;
			bOk = Stage && ApplyStage(*Stage, Item.Params, Notes, ItemError);
			if (bOk) { Origin = StageOrigin(*Stage); }
		}
		else if (bTruss)
		{
			ATrussStructureActor* Truss = SpawnActorAtOrigin<ATrussStructureActor>(*World);
			Actor = Truss;
			bOk = Truss && ApplyTruss(*Truss, Item.Params, Notes, ItemError);
			if (bOk) { Origin = TrussOrigin(*Truss); }
		}
		else if (bDrape)
		{
			ADrapeRunActor* Drape = SpawnActorAtOrigin<ADrapeRunActor>(*World);
			Actor = Drape;
			bOk = Drape && ApplyDrape(*Drape, Item.Params, Notes, ItemError);
			if (bOk) { Origin = DrapeOrigin(*Drape); }
		}
		else if (bVideoWall)
		{
			AVideoWallActor* Wall = SpawnActorAtOrigin<AVideoWallActor>(*World);
			Actor = Wall;
			bOk = Wall && ApplyVideoWall(*Wall, Item.Params, Notes, ItemError);
			if (bOk) { Origin = VideoWallOrigin(*Wall); }
		}
		else
		{
			AMBPWallActor* Wall = SpawnActorAtOrigin<AMBPWallActor>(*World);
			Actor = Wall;
			bOk = Wall && ApplyMbp(*Wall, Item.Params, Notes, ItemError);
			if (bOk) { Origin = MbpOrigin(*Wall); }
		}

		if (!bOk)
		{
			OutLines.Add(FString::Printf(TEXT("Failed '%s': %s"), *Item.Id, ItemError.IsEmpty() ? TEXT("could not spawn the actor") : *ItemError));
			if (Actor)
			{
				Actor->Destroy();
			}
			++Skipped;
			continue;
		}

		Actor->SetActorTransform(MajicEventLayout::ActorTransformForOrigin(Item.XFt, Item.YFt, Item.RotationDeg + (bVideoWall ? VideoWallTurnDeg : 0.0), Origin));
		if (bVideoWall)
		{
			FVector Location = Actor->GetActorLocation();
			Location.Z = VideoWallActorZ(*CastChecked<AVideoWallActor>(Actor), Item.Params);
			Actor->SetActorLocation(Location);
		}
		SetActorName(Actor, Item.Name);
		StampActor(Actor, Item.Id, Item.Name, Item.Params);
		for (const FString& Note : Notes)
		{
			OutLines.Add(FString::Printf(TEXT("'%s': %s"), *Item.Id, *Note));
		}
		++Built;
	}

	// Uprights first: crossbars clamp to them.
	TArray<const FMajicLayoutItem*> Pipes;
	TSet<FString> Unbuilt;
	for (const FMajicLayoutItem& Item : Doc.Items)
	{
		if (Item.Type == TypeBlackPipe)
		{
			Pipes.Add(&Item);
		}
		else if (Item.Type != TypeStage && Item.Type != TypeTruss && Item.Type != TypeDrape && Item.Type != TypeMbp
			&& Item.Type != TypeVideoWall && Item.Type != TypeLightMount && Item.Type != TypeFloorLight)
		{
			Unbuilt.Add(Item.Type);
		}
	}
	Pipes.StableSort([](const FMajicLayoutItem& A, const FMajicLayoutItem& B)
	{
		return Str(A.Params, TEXT("shape"), TEXT("")) == TEXT("upright") && Str(B.Params, TEXT("shape"), TEXT("")) != TEXT("upright");
	});
	for (const FMajicLayoutItem* Item : Pipes)
	{
		if (ExistingIds.Contains(Item->Id))
		{
			OutLines.Add(FString::Printf(TEXT("Skipped '%s': already in the level."), *Item->Id));
			continue;
		}
		TArray<FString> Notes;
		FString ItemError;
		ABlackPipeActor* Pipe = ImportBlackPipe(*World, *Item, Notes, ItemError);
		if (!Pipe)
		{
			OutLines.Add(FString::Printf(TEXT("Failed '%s': %s"), *Item->Id, *ItemError));
			++Skipped;
			continue;
		}
		SetActorName(Pipe, Item->Name);
		StampActor(Pipe, Item->Id, Item->Name, Item->Params);
		for (const FString& Note : Notes)
		{
			OutLines.Add(FString::Printf(TEXT("'%s': %s"), *Item->Id, *Note));
		}
		++Built;
	}
	for (const FString& Type : Unbuilt)
	{
		OutLines.Add(FString::Printf(TEXT("Unreal does not build '%s' items; they stay in the file."), *Type));
	}

	TMap<FString, ATrussStructureActor*> Trusses;
	for (const TPair<FString, AActor*>& Entry : FindIdOwners(*World))
	{
		if (ATrussStructureActor* Truss = Cast<ATrussStructureActor>(Entry.Value))
		{
			Trusses.Add(Entry.Key, Truss);
		}
	}
	TMap<FString, ALightFixtureActor*> ExistingLights;
	for (TActorIterator<ALightFixtureActor> It(World); It; ++It)
	{
		if (const UMajicLayoutStampComponent* Stamp = FindStamp(*It); Stamp && !Stamp->ItemId.IsEmpty())
		{
			ExistingLights.Add(Stamp->ItemId, *It);
		}
	}
	for (const FMajicLayoutItem& Item : Doc.Items)
	{
		if (Item.Type != TypeLightMount && Item.Type != TypeFloorLight)
		{
			continue;
		}
		ALightFixtureActor* ExistingLight = ExistingLights.FindRef(Item.Id);
		if (!ExistingLight && ExistingIds.Contains(Item.Id))
		{
			OutLines.Add(FString::Printf(TEXT("Skipped '%s': already in the level."), *Item.Id));
			continue;
		}
		FString ItemError;
		const FMajicLayoutLightAsset* Asset = nullptr;
		ALightFixtureActor* Light = ImportLight(*World, Item, LayoutLightAssets, Trusses, ExistingLight, Asset, ItemError);
		if (!Light)
		{
			OutLines.Add(FString::Printf(TEXT("Skipped light '%s': %s."), *Item.Id, *ItemError));
			++Skipped;
			continue;
		}
		SetActorName(Light, Item.Name);
		StampActor(Light, Item.Id, Item.Name, Item.Params);
		if (Asset && Light->DMX && !Light->DMX->GetFixturePatch())
		{
			const FString Result = AutoPatchImportedLight(*Light, *Asset, LayoutDMXLibrary.LoadSynchronous(), Item);
			OutLines.Add(FString::Printf(TEXT("'%s': %s."), *Item.Id, *Result));
		}
		if (ExistingLight) { ++Updated; } else { ++Built; }
	}

	RememberItems(*World, *this);

	OutLines.Insert(FString::Printf(TEXT("Imported %d item(s)%s%s."), Built,
		Updated > 0 ? *FString::Printf(TEXT(", updated %d light(s)"), Updated) : TEXT(""),
		Skipped > 0 ? *FString::Printf(TEXT(", %d failed"), Skipped) : TEXT("")), 0);
	if (!FilePath.IsEmpty())
	{
		LayoutFile = FPaths::ConvertRelativePathToFull(FilePath);
	}
	return true;
}

bool AMajicEventLayoutActor::ExportLayoutFile(const FString& FilePath, TArray<FString>& OutLines)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OutLines.Add(TEXT("There is no world to read."));
		return false;
	}

	FMajicLayoutDoc Doc;
	FString Error;
	if (FPaths::FileExists(FilePath))
	{
		if (!MajicEventLayout::LoadFile(FilePath, Doc, Error))
		{
			OutLines.Add(Error);
			return false;
		}
	}

	TSet<FString> UsedIds;
	CollectStampedIds(*World, UsedIds);
	for (const FMajicLayoutItem& Existing : Doc.Items)
	{
		UsedIds.Add(Existing.Id);
	}

	TArray<FMajicLayoutItem> Items;
	TArray<FString> Notes;
	const TMap<FString, AActor*> Owners = FindIdOwners(*World);
	ExportActors<AStageDeckActor>(*World, TypeStage, TEXT("stage"), Owners, UsedIds, Items, Notes,
		[](AStageDeckActor& Actor, const FObj& Stamped, TArray<FString>&) { return ReadStage(Actor, Stamped); },
		[](AStageDeckActor& Actor) { return StageOrigin(Actor); });
	ExportActors<ATrussStructureActor>(*World, TypeTruss, TEXT("truss"), Owners, UsedIds, Items, Notes,
		[](ATrussStructureActor& Actor, const FObj& Stamped, TArray<FString>&) { return ReadTruss(Actor, Stamped); },
		[](ATrussStructureActor& Actor) { return TrussOrigin(Actor); });
	ExportActors<ADrapeRunActor>(*World, TypeDrape, TEXT("drape"), Owners, UsedIds, Items, Notes,
		[](ADrapeRunActor& Actor, const FObj& Stamped, TArray<FString>&) { return ReadDrape(Actor, Stamped); },
		[](ADrapeRunActor& Actor) { return DrapeOrigin(Actor); });
	ExportActors<AMBPWallActor>(*World, TypeMbp, TEXT("mbp"), Owners, UsedIds, Items, Notes,
		[](AMBPWallActor& Actor, const FObj& Stamped, TArray<FString>& ItemNotes) { return ReadMbp(Actor, Stamped, ItemNotes); },
		[](AMBPWallActor& Actor) { return MbpOrigin(Actor); });
	ExportActors<AVideoWallActor>(*World, TypeVideoWall, TEXT("video_wall"), Owners, UsedIds, Items, Notes,
		[](AVideoWallActor& Actor, const FObj& Stamped, TArray<FString>& ItemNotes) { return ReadVideoWall(Actor, Stamped, ItemNotes); },
		[](AVideoWallActor& Actor) { return VideoWallOrigin(Actor); }, VideoWallTurnDeg);

	const TSet<FString> Replaced = { TypeStage, TypeTruss, TypeDrape, TypeMbp, TypeVideoWall };
	TSet<FString> Remembered;
	const bool bUnseen = MayHaveUnseenActors(*World);
	for (TActorIterator<AMajicEventLayoutActor> It(World); It && !bUnseen; ++It)
	{
		Remembered.Append(It->KnownItemIds);
	}
	if (bUnseen)
	{
		Notes.Add(TEXT("Part of the level is not loaded or shown, so nothing was removed from the file."));
	}
	const FMajicMergeCounts Counts = MajicEventLayout::MergeItems(Doc, Items, Replaced, Remembered, [](const FMajicLayoutItem& Existing)
	{
		// Control drapes are only built by Blender; Unreal can not hold them, so the file keeps them.
		return Existing.Type == TypeDrape && Str(Existing.Params, TEXT("kind"), TEXT("regular")) != TEXT("regular");
	});

	if (!MajicEventLayout::SaveFile(FilePath, Doc, Error))
	{
		OutLines.Add(Error);
		return false;
	}

	RememberItems(*World, *this);
	OutLines.Add(FString::Printf(TEXT("Exported to %s: %d written, %d kept, %d removed."), *FilePath, Counts.Written, Counts.Kept, Counts.Removed));
	OutLines.Append(Notes);
	LayoutFile = FPaths::ConvertRelativePathToFull(FilePath);
	return true;
}

void AMajicEventLayoutActor::ImportEventLayout()
{
#if WITH_EDITOR
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(TEXT("The file picker is unavailable.")));
		return;
	}

	TArray<FString> SelectedFiles;
	const FString StartDirectory = LayoutFile.IsEmpty() ? FPaths::ProjectDir() : FPaths::GetPath(LayoutFile);
	if (!DesktopPlatform->OpenFileDialog(nullptr, TEXT("Import Event Layout"), StartDirectory, TEXT(""),
		TEXT("Majic Event Layout (*.json)|*.json"), EFileDialogFlags::None, SelectedFiles) || SelectedFiles.IsEmpty())
	{
		return;
	}

	TArray<FString> Lines;
	ImportLayoutFile(SelectedFiles[0], Lines);
	FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(FString::Join(Lines, TEXT("\n"))), FText::FromString(TEXT("Import Event Layout")));
#endif
}

void AMajicEventLayoutActor::ExportEventLayout()
{
#if WITH_EDITOR
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(TEXT("The file picker is unavailable.")));
		return;
	}

	TArray<FString> SelectedFiles;
	const FString StartDirectory = LayoutFile.IsEmpty() ? FPaths::ProjectDir() : FPaths::GetPath(LayoutFile);
	const FString StartName = LayoutFile.IsEmpty() ? TEXT("event-layout.json") : FPaths::GetCleanFilename(LayoutFile);
	if (!DesktopPlatform->SaveFileDialog(nullptr, TEXT("Export Event Layout"), StartDirectory, StartName,
		TEXT("Majic Event Layout (*.json)|*.json"), EFileDialogFlags::None, SelectedFiles) || SelectedFiles.IsEmpty())
	{
		return;
	}

	TArray<FString> Lines;
	ExportLayoutFile(SelectedFiles[0], Lines);
	FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(FString::Join(Lines, TEXT("\n"))), FText::FromString(TEXT("Export Event Layout")));
#endif
}
