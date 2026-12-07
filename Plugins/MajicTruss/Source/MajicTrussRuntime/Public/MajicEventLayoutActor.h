#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "UObject/SoftObjectPtr.h"
#include "MajicEventLayoutActor.generated.h"

class UDMXLibrary;

USTRUCT(BlueprintType)
struct MAJICTRUSSRUNTIME_API FMajicLayoutLightAsset
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting")
	TSoftClassPtr<AActor> FixtureClass;

	// Relative to a mount frame with X along the chord and Z away from it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting", meta = (Units = "cm"))
	FVector PlacementOffsetCm = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting")
	FRotator PlacementRotation = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting")
	FVector PlacementScale = FVector::OneVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting|DMX")
	FString DMXFixtureType;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting|DMX")
	FString DMXMode;
};

// Place one of these in a level, then use its Import / Export buttons in the Details panel.
// Import also builds supported light mounts after the truss is in place.
// Export writes the ones in the level back, keeping every other item the file holds.
UCLASS(BlueprintType)
class MAJICTRUSSRUNTIME_API AMajicEventLayoutActor : public AActor
{
	GENERATED_BODY()

public:
	AMajicEventLayoutActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Event Layout")
	TObjectPtr<USceneComponent> SceneRoot;

	// The file used by the last import or export; the file pickers start here.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event Layout", meta = (FilePathFilter = "json"))
	FString LayoutFile;

	// Ids of the stages, trusses, drapes, MBP walls and video walls this level has had, so that export can tell
	// a deleted item from one the level never built. Saved with the level.
	UPROPERTY()
	TArray<FString> KnownItemIds;

	// Keys are the fixture keys used by Fusion/Blender. Use the hardware key
	// for an optional clamp-only Blueprint, e.g. half-cheese-burger.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event Layout|Lighting")
	TMap<FString, FMajicLayoutLightAsset> LayoutLightAssets;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event Layout|Lighting")
	TSoftObjectPtr<UDMXLibrary> LayoutDMXLibrary;

	// Builds new items and updates the placement of matching imported lights.
	UFUNCTION(BlueprintCallable, Category = "Event Layout")
	bool ImportLayoutFile(const FString& FilePath, TArray<FString>& OutLines);

	// Writes the level's stages, trusses, drapes, MBP walls and video walls into the file.
	UFUNCTION(BlueprintCallable, Category = "Event Layout")
	bool ExportLayoutFile(const FString& FilePath, TArray<FString>& OutLines);

	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Event Layout", meta = (DisplayName = "Import Event Layout"))
	void ImportEventLayout();

	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Event Layout", meta = (DisplayName = "Export Event Layout"))
	void ExportEventLayout();
};
