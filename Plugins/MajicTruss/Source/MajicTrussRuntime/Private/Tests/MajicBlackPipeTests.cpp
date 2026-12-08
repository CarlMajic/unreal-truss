#include "BlackPipeActor.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace MajicBlackPipe;

namespace
{
constexpr double Offset = 11.0236;

TArray<FPart> OfKind(const TArray<FPart>& Parts, EPart Kind)
{
	return Parts.FilterByPredicate([Kind](const FPart& Part) { return Part.Kind == Kind; });
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMajicBlackPipePlanTest, "Majic.BlackPipe.Plan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMajicBlackPipePlanTest::RunTest(const FString&)
{
	TestTrue(TEXT("144 in is 120 + 24"), StockPieces(144) == TArray<int32>({ 120, 24 }));
	TestTrue(TEXT("14 in is two 7s"), StockPieces(14) == TArray<int32>({ 7, 7 }));
	TestEqual(TEXT("5 in cannot be built"), StockPieces(5).Num(), 0);

	TArray<FPart> Parts;
	TArray<FString> Notes;
	FString Error;
	TestTrue(TEXT("upright builds"), PlanUpright(FVector::ZeroVector, 144, Parts, Error));
	TestEqual(TEXT("base, two pipes, coupler"), Parts.Num(), 4);
	TestTrue(TEXT("coupler at the joint"), OfKind(Parts, EPart::Coupler)[0].Origin.Equals(FVector(0, 0, 304.8), 0.01));

	const TArray<FLine> Uprights = { { FVector(0, 0, 0), FVector(0, 0, 365.76) }, { FVector(304.8, 0, 0), FVector(304.8, 0, 365.76) } };
	const FLine Bar = { FVector(0, 0, 243.84), FVector(304.8, 0, 243.84) };
	Parts.Reset();
	TestTrue(TEXT("crossbar builds"), PlanCrossbar(Bar, false, Uprights, Parts, Notes, Error));
	TestEqual(TEXT("a clamp on each upright"), OfKind(Parts, EPart::Clamp).Num(), 2);
	// up x (+X) = +Y
	TestTrue(TEXT("pipe offset from the upright"), OfKind(Parts, EPart::Pipe)[0].Origin.Equals(FVector(0, Offset, 243.84), 0.01));
	Parts.Reset();
	TestTrue(TEXT("opposite side builds"), PlanCrossbar(Bar, true, Uprights, Parts, Notes, Error));
	TestTrue(TEXT("pipe on the other side"), OfKind(Parts, EPart::Pipe)[0].Origin.Equals(FVector(0, -Offset, 243.84), 0.01));
	Parts.Reset();
	TestFalse(TEXT("crossbar needs an upright"), PlanCrossbar(Bar, false, {}, Parts, Notes, Error));

	const TArray<FLine> Runs = { { FVector(0, 0, 300), FVector(121.92, 0, 300) }, { FVector(60.96, -60.96, 300), FVector(60.96, 60.96, 300) } };
	Parts.Reset();
	TestTrue(TEXT("grid builds"), PlanGrid(Runs, false, Parts, Notes, Error));
	TArray<FPart> Pipes = OfKind(Parts, EPart::Pipe);
	TestEqual(TEXT("two runs"), Pipes.Num(), 2);
	TestEqual(TEXT("one joint"), OfKind(Parts, EPart::Clamp).Num(), 1);
	TestTrue(TEXT("first run is the lower layer"), FMath::IsNearlyEqual(Pipes[0].Origin.Z, 300 - Offset / 2, 0.01));
	TestTrue(TEXT("second run is the upper layer"), FMath::IsNearlyEqual(Pipes[1].Origin.Z, 300 + Offset / 2, 0.01));
	Parts.Reset();
	TestTrue(TEXT("reversed grid builds"), PlanGrid(Runs, true, Parts, Notes, Error));
	TestTrue(TEXT("layers swap"), FMath::IsNearlyEqual(OfKind(Parts, EPart::Pipe)[0].Origin.Z, 300 + Offset / 2, 0.01));

	// A run crossing at 45 degrees: the swivel half's bore (its X axis) follows the other pipe.
	const TArray<FLine> Angled = { Runs[0], { FVector(18, -42.96, 300), FVector(18, -42.96, 300) + FVector(1, 1, 0).GetSafeNormal() * 121.92 } };
	for (const bool bReverse : { false, true })
	{
		Parts.Reset();
		TestTrue(TEXT("angled grid builds"), PlanGrid(Angled, bReverse, Parts, Notes, Error));
		const FPart Fixed = OfKind(Parts, EPart::Clamp)[0];
		const FPart Swivel = OfKind(Parts, EPart::ClampSwivel)[0];
		const FVector First = FVector::XAxisVector;
		const FVector Second = FVector(1, 1, 0).GetSafeNormal();
		const FVector Primary = bReverse ? Second : First;
		const FVector Other = bReverse ? First : Second;
		TestTrue(TEXT("fixed bore on its pipe"), FMath::IsNearlyEqual(FMath::Abs(FVector::DotProduct(Fixed.Y, Primary)), 1.0, 1e-4));
		TestTrue(TEXT("swivel bore on the other pipe"), FMath::IsNearlyEqual(FMath::Abs(FVector::DotProduct(Swivel.X, Other)), 1.0, 1e-4));
		TestTrue(TEXT("both halves share the clamp axis"), Swivel.Z.Equals(Fixed.Z) && Swivel.Origin.Equals(Fixed.Origin));
	}
	return true;
}

#endif
