#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BlackPipeActor.generated.h"

// Black pipe builds, ported from the Blender Black Pipe Builder. All planning is done in the
// layout file's frame (right-handed, Z up) in centimetres, so it matches Blender's math.
namespace MajicBlackPipe
{
	enum class EPart : uint8 { Base, Pipe, Coupler, Clamp, ClampSwivel };

	struct FPart
	{
		EPart Kind = EPart::Pipe;
		int32 LengthIn = 0;
		FVector Origin = FVector::ZeroVector;
		// Where the Blender part's own X, Y and Z axes point.
		FVector X = FVector::XAxisVector;
		FVector Y = FVector::YAxisVector;
		FVector Z = FVector::ZAxisVector;
	};

	struct FLine
	{
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
	};

	// Fewest stock pieces adding up to the length, longest first. Empty if it cannot be built.
	MAJICTRUSSRUNTIME_API TArray<int32> StockPieces(double LengthIn);

	MAJICTRUSSRUNTIME_API bool PlanUpright(const FVector& Base, int32 LengthIn, TArray<FPart>& OutParts, FString& OutError);
	MAJICTRUSSRUNTIME_API bool PlanCrossbar(const FLine& Bar, bool bOpposite, const TArray<FLine>& Uprights,
		TArray<FPart>& OutParts, TArray<FString>& OutNotes, FString& OutError);
	MAJICTRUSSRUNTIME_API bool PlanGrid(const TArray<FLine>& Runs, bool bReverseLayers,
		TArray<FPart>& OutParts, TArray<FString>& OutNotes, FString& OutError);
}

UCLASS()
class MAJICTRUSSRUNTIME_API ABlackPipeActor : public AActor
{
	GENERATED_BODY()

public:
	ABlackPipeActor();

	// Parts are given in the file frame; the actor transform must already be set from the item position.
	bool Build(const TArray<MajicBlackPipe::FPart>& Parts, double XFt, double YFt, double RotationDeg, FString& OutError);

	// Set for uprights, so that crossbars can clamp to them. Actor-local, cm.
	UPROPERTY(VisibleAnywhere, Category = "Black Pipe")
	double UprightBaseCm = 0.0;

	UPROPERTY(VisibleAnywhere, Category = "Black Pipe")
	double UprightLengthCm = 0.0;

private:
	UPROPERTY(VisibleAnywhere, Category = "Black Pipe")
	TObjectPtr<USceneComponent> SceneRoot;
};
