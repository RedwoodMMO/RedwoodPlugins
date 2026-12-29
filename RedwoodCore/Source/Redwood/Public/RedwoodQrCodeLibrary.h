// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "RedwoodQrCodeLibrary.generated.h"

class UTexture2D;

// Makes QR codes, for example of the URL where a player approves a login on
// their phone.
UCLASS()
class REDWOOD_API URedwoodQrCodeLibrary : public UBlueprintFunctionLibrary {
  GENERATED_BODY()

public:
  // Turns the text into a square of `OutSize` by `OutSize` modules, row by row
  // from the top left. True is dark. Returns false if the text is too long,
  // which is after 2953 bytes of UTF-8.
  UFUNCTION(BlueprintCallable, Category = "Redwood")
  static bool EncodeQrCode(
    const FString &Text, int32 &OutSize, TArray<bool> &OutModules
  );

  // Makes a texture to show in the UI. Keep it alive with a property or a
  // widget's brush, like any other texture. Scanners need the light border
  // around the code, and dark modules on a light background.
  // A module is at most 16 pixels wide, and the border at most 8 modules.
  // Returns null if the text is too long, and on dedicated servers.
  UFUNCTION(BlueprintCallable, Category = "Redwood")
  static UTexture2D *MakeQrCodeTexture(
    const FString &Text,
    int32 PixelsPerModule = 8,
    int32 QuietZoneModules = 4,
    FLinearColor DarkColor = FLinearColor::Black,
    FLinearColor LightColor = FLinearColor::White
  );
};
