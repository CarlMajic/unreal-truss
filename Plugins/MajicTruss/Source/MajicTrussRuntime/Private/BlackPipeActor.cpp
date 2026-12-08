#include "BlackPipeActor.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "MajicEventLayout.h"
#include "Templates/Greater.h"

namespace
{
constexpr double CmPerInch = 2.54;
constexpr double ClampOffsetCm = 11.0236;   // pipe centre to pipe centre through a cheeseburger
constexpr double ToleranceCm = 0.25 * CmPerInch;
constexpr double PipeMeshStartCm = 11.0197; // the imported pipe meshes start this far up their Z axis
const int32 Stock[] = { 120, 96, 72, 48, 36, 24, 12, 7 };

using MajicBlackPipe::EPart;
using MajicBlackPipe::FLine;
using MajicBlackPipe::FPart;

// A part turned the shortest way from one of its own axes onto a direction.
FPart Aligned(EPart Kind, const FVector& Origin, const FVector& SourceAxis, const FVector& Direction, int32 LengthIn = 0)
{
	const FQuat Turn = FQuat::FindBetweenNormals(SourceAxis, Direction);
	return { Kind, LengthIn, Origin, Turn.RotateVector(FVector::XAxisVector), Turn.RotateVector(FVector::YAxisVector), Turn.RotateVector(FVector::ZAxisVector) };
}

void AddRun(const FVector& Start, const FVector& Direction, const TArray<int32>& Pieces, TArray<FPart>& OutParts)
{
	FVector Cursor = Start;
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		OutParts.Add(Aligned(EPart::Pipe, Cursor, FVector::ZAxisVector, Direction, Pieces[Index]));
		Cursor += Direction * (Pieces[Index] * CmPerInch);
		if (Index < Pieces.Num() - 1)
		{
			OutParts.Add(Aligned(EPart::Coupler, Cursor, FVector::XAxisVector, Direction));
		}
	}
}

// Blender's clamp: its Y axis is the primary bore and its X axis the secondary bore. The half on the
// secondary pipe swivels about the clamp's Z axis, which runs through both pipes.
void AddClamp(const FVector& Origin, const FVector& Primary, const FVector& Secondary, TArray<FPart>& OutParts)
{
	const FVector Square = (Secondary - Primary * FVector::DotProduct(Secondary, Primary)).GetSafeNormal();
	const FVector Z = FVector::CrossProduct(Square, Primary);
	OutParts.Add({ EPart::Clamp, 0, Origin, Square, Primary, Z });
	const double Cos = FVector::DotProduct(Secondary, Square);
	const double Sin = FVector::DotProduct(Secondary, Primary);
	OutParts.Add({ EPart::ClampSwivel, 0, Origin, Square * Cos + Primary * Sin, Primary * Cos - Square * Sin, Z });
}

bool Pieces(const FLine& Line, TArray<int32>& OutPieces, FString& OutError)
{
	const double LengthIn = FVector::Dist(Line.Start, Line.End) / CmPerInch;
	OutPieces = MajicBlackPipe::StockPieces(LengthIn);
	if (OutPieces.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%.3f in is not an exact buildable stock length."), LengthIn);
		return false;
	}
	return true;
}

FString MeshPath(const FPart& Part)
{
	switch (Part.Kind)
	{
	case EPart::Base:
		return TEXT("/Game/Majic_Gear/Rigging/Altman_Base/StaticMeshes/Altman_Base.Altman_Base");
	case EPart::Coupler:
		return TEXT("/Game/Majic_Gear/Black_Pipe/Coupler/SM_Coupler.SM_Coupler");
	case EPart::Clamp:
		return TEXT("/Game/Majic_Gear/Black_Pipe/Cheeseburger_90/SM_Cheeseburger_Fixed.SM_Cheeseburger_Fixed");
	case EPart::ClampSwivel:
		return TEXT("/Game/Majic_Gear/Black_Pipe/Cheeseburger_90/SM_Cheeseburger_Swivel.SM_Cheeseburger_Swivel");
	default:
		return FString::Printf(TEXT("/Game/Majic_Gear/Rigging/%dinch_Black_Pipe/StaticMeshes/%dinch_Black_Pipe.%dinch_Black_Pipe"),
			Part.LengthIn, Part.LengthIn, Part.LengthIn);
	}
}
}

namespace MajicBlackPipe
{
TArray<int32> StockPieces(double LengthIn)
{
	const int32 Target = FMath::RoundToInt32(LengthIn);
	if (Target <= 0 || Target > 12000 || FMath::Abs(LengthIn - Target) > 0.05)
	{
		return {};
	}
	// Longest pieces are tried first and only a strictly shorter list replaces one, so ties keep the longer pieces.
	TArray<TArray<int32>> Best;
	Best.SetNum(Target + 1);
	for (int32 Total = 1; Total <= Target; ++Total)
	{
		for (const int32 Piece : Stock)
		{
			const int32 Previous = Total - Piece;
			if (Previous < 0 || (Previous > 0 && Best[Previous].IsEmpty()))
			{
				continue;
			}
			if (Best[Total].IsEmpty() || Best[Previous].Num() + 1 < Best[Total].Num())
			{
				Best[Total] = Best[Previous];
				Best[Total].Add(Piece);
				Best[Total].Sort(TGreater<int32>());
			}
		}
	}
	return Best[Target];
}

bool PlanUpright(const FVector& Base, int32 LengthIn, TArray<FPart>& OutParts, FString& OutError)
{
	TArray<int32> Run;
	if (!Pieces({ Base, Base + FVector(0, 0, LengthIn * CmPerInch) }, Run, OutError))
	{
		return false;
	}
	OutParts.Add({ EPart::Base, 0, Base });
	AddRun(Base, FVector::ZAxisVector, Run, OutParts);
	return true;
}

bool PlanCrossbar(const FLine& Bar, bool bOpposite, const TArray<FLine>& Uprights,
	TArray<FPart>& OutParts, TArray<FString>& OutNotes, FString& OutError)
{
	TArray<int32> Run;
	if (!Pieces(Bar, Run, OutError))
	{
		return false;
	}
	const FVector Direction = (Bar.End - Bar.Start).GetSafeNormal();
	TArray<FVector> Points;
	FVector Reference = FVector::ZAxisVector;
	for (const FLine& Upright : Uprights)
	{
		const FVector Axis = (Upright.End - Upright.Start).GetSafeNormal();
		if (FMath::Abs(FVector::DotProduct(Direction, Axis)) > 0.985)
		{
			continue;
		}
		FVector OnBar, OnUpright;
		FMath::SegmentDistToSegmentSafe(Bar.Start, Bar.End, Upright.Start, Upright.End, OnBar, OnUpright);
		if (FVector::Dist(OnBar, OnUpright) <= ToleranceCm)
		{
			Reference = Points.IsEmpty() ? Axis : Reference;
			Points.Add(OnBar);
		}
	}
	if (Points.IsEmpty())
	{
		OutError = TEXT("The crossbar must cross at least one upright.");
		return false;
	}
	const double Side = bOpposite ? -1.0 : 1.0;
	const FVector Normal = FVector::CrossProduct(Reference, Direction).GetSafeNormal() * Side;
	AddRun(Bar.Start + Normal * ClampOffsetCm, Direction, Run, OutParts);
	for (const FVector& Point : Points)
	{
		AddClamp(Point, Reference * Side, Direction, OutParts);
	}
	return true;
}

bool PlanGrid(const TArray<FLine>& Runs, bool bReverseLayers,
	TArray<FPart>& OutParts, TArray<FString>& OutNotes, FString& OutError)
{
	if (Runs.Num() < 2)
	{
		OutError = TEXT("A grid needs at least two runs.");
		return false;
	}
	TArray<TArray<int32>> RunPieces;
	TArray<FVector> Directions;
	for (const FLine& Line : Runs)
	{
		if (!Pieces(Line, RunPieces.AddDefaulted_GetRef(), OutError))
		{
			return false;
		}
		Directions.Add((Line.End - Line.Start).GetSafeNormal());
	}

	FVector Normal = FVector::ZeroVector;
	for (int32 First = 0; First < Runs.Num() && Normal.IsZero(); ++First)
	{
		for (int32 Second = First + 1; Second < Runs.Num() && Normal.IsZero(); ++Second)
		{
			const FVector Cross = FVector::CrossProduct(Directions[First], Directions[Second]);
			Normal = Cross.Size() > 1e-5 ? Cross.GetSafeNormal() : FVector::ZeroVector;
		}
	}
	if (Normal.IsZero())
	{
		OutError = TEXT("The grid needs at least two non-parallel runs.");
		return false;
	}
	for (const FLine& Line : Runs)
	{
		if (FMath::Abs(FVector::DotProduct(Line.Start - Runs[0].Start, Normal)) > ToleranceCm
			|| FMath::Abs(FVector::DotProduct(Line.End - Runs[0].Start, Normal)) > ToleranceCm)
		{
			OutError = TEXT("All grid runs must lie in one plane.");
			return false;
		}
	}

	struct FJoint { int32 First; int32 Second; FVector Point; };
	TArray<FJoint> Joints;
	for (int32 First = 0; First < Runs.Num(); ++First)
	{
		for (int32 Second = First + 1; Second < Runs.Num(); ++Second)
		{
			if (FVector::CrossProduct(Directions[First], Directions[Second]).Size() <= 1e-5)
			{
				continue;
			}
			FVector OnFirst, OnSecond;
			FMath::SegmentDistToSegmentSafe(Runs[First].Start, Runs[First].End, Runs[Second].Start, Runs[Second].End, OnFirst, OnSecond);
			if (FVector::Dist(OnFirst, OnSecond) > ToleranceCm)
			{
				continue;
			}
			const FVector Point = (OnFirst + OnSecond) * 0.5;
			if (Joints.ContainsByPredicate([&Point](const FJoint& Joint) { return FVector::Dist(Joint.Point, Point) <= ToleranceCm; }))
			{
				OutError = TEXT("Three or more runs meet at one point; one clamp connects two runs.");
				return false;
			}
			Joints.Add({ First, Second, Point });
		}
	}
	if (Joints.IsEmpty())
	{
		OutError = TEXT("No connected or crossing grid runs were found.");
		return false;
	}

	// Crossing runs go on opposite layers.
	TArray<int32> Layer;
	Layer.Init(INDEX_NONE, Runs.Num());
	for (int32 Start = 0; Start < Runs.Num(); ++Start)
	{
		if (Layer[Start] != INDEX_NONE)
		{
			continue;
		}
		Layer[Start] = 0;
		TArray<int32> Queue = { Start };
		while (!Queue.IsEmpty())
		{
			const int32 Current = Queue.Pop();
			for (const FJoint& Joint : Joints)
			{
				if (Joint.First != Current && Joint.Second != Current)
				{
					continue;
				}
				const int32 Other = Joint.First == Current ? Joint.Second : Joint.First;
				if (Layer[Other] == INDEX_NONE)
				{
					Layer[Other] = 1 - Layer[Current];
					Queue.Add(Other);
				}
				else if (Layer[Other] == Layer[Current])
				{
					OutError = TEXT("The runs form an odd loop; alternating pipe layers need even loops.");
					return false;
				}
			}
		}
	}

	// A file counts layers along the plane normal whose first non-zero of (x, up, -y) is positive.
	bool bFlipped = false;
	for (const double Value : { Normal.X, Normal.Z, -Normal.Y })
	{
		if (FMath::Abs(Value) > 1e-6)
		{
			bFlipped = Value < 0;
			break;
		}
	}
	if (bReverseLayers != bFlipped)
	{
		for (int32& Value : Layer)
		{
			Value = 1 - Value;
		}
	}

	const double Half = ClampOffsetCm / 2.0;
	for (int32 Index = 0; Index < Runs.Num(); ++Index)
	{
		AddRun(Runs[Index].Start + Normal * (Layer[Index] ? Half : -Half), Directions[Index], RunPieces[Index], OutParts);
	}
	for (const FJoint& Joint : Joints)
	{
		const int32 Primary = Layer[Joint.First] == 0 ? Joint.First : Joint.Second;
		const int32 Other = Primary == Joint.First ? Joint.Second : Joint.First;
		FVector Secondary = Directions[Other];
		if (FVector::DotProduct(FVector::CrossProduct(Directions[Primary], Secondary), Normal) < 0.0)
		{
			Secondary = -Secondary;
		}
		AddClamp(Joint.Point - Normal * Half, Directions[Primary], Secondary, OutParts);
	}
	return true;
}
}

ABlackPipeActor::ABlackPipeActor()
{
	PrimaryActorTick.bCanEverTick = false;
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
}

bool ABlackPipeActor::Build(const TArray<FPart>& Parts, double XFt, double YFt, double RotationDeg, FString& OutError)
{
	const FTransform Actor = MajicEventLayout::ActorTransformForOrigin(XFt, YFt, RotationDeg, FVector::ZeroVector);
	SetActorTransform(Actor);
	// The file is right-handed and Unreal is not: world Y is the file's -y.
	const auto Mirror = [](const FVector& Value) { return FVector(Value.X, -Value.Y, Value.Z); };
	for (const FPart& Part : Parts)
	{
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *MeshPath(Part));
		if (!Mesh)
		{
			OutError = FString::Printf(TEXT("Missing mesh %s."), *MeshPath(Part));
			return false;
		}
		const auto Local = [&](const FVector& Direction) { return Actor.InverseTransformVectorNoScale(Mirror(Direction)); };
		// Importing a mesh also mirrors its Y axis. The Altman base was imported already standing up.
		const FVector X = Local(Part.X);
		const FVector Y = -Local(Part.Y);
		const FVector Z = Local(Part.Z);
		FVector Location = Actor.InverseTransformPositionNoScale(Mirror(Part.Origin));
		if (Part.Kind == EPart::Pipe)
		{
			Location -= Z * PipeMeshStartCm;
		}

		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transactional);
		Component->SetStaticMesh(Mesh);
		Component->SetupAttachment(SceneRoot);
		Component->SetRelativeTransform(FTransform(FMatrix(X, Y, Z, FVector::ZeroVector).ToQuat(), Location));
		AddInstanceComponent(Component);
		Component->RegisterComponent();
	}
	return true;
}
