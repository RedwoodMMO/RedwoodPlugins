// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "SIOJsonValue.h"

#include "Types/RedwoodTypesSagas.h"

#include "RedwoodPluginLibrary.generated.h"

// Blueprint conversions between structs and what plugins send and receive. Use
// these rather than SocketIO's own, which name booleans differently. (The
// RedwoodAngelscript plugin gives scripts their own versions of the struct
// functions, under the same names.)
UCLASS()
class REDWOOD_API URedwoodPluginLibrary : public UBlueprintFunctionLibrary {
  GENERATED_BODY()

public:
  // `MailId` becomes `mailId`, and a boolean `bUnreadOnly` becomes
  // `unreadOnly`. With Omit Defaults, fields that still have the struct's
  // default value are left out, for a plugin with optional fields.
  UFUNCTION(
    BlueprintPure,
    CustomThunk,
    Category = "Redwood|Plugins",
    meta = (CustomStructureParam = "Struct", NotInAngelscript)
  )
  static USIOJsonValue *StructToPluginPayload(
    const int32 &Struct, bool bOmitDefaults = false
  );
  DECLARE_FUNCTION(execStructToPluginPayload);

  // Fills a struct from a plugin's result or event. Fields the plugin didn't
  // send keep their defaults. False when a field has the wrong type.
  UFUNCTION(
    BlueprintCallable,
    CustomThunk,
    Category = "Redwood|Plugins",
    meta = (CustomStructureParam = "Struct", NotInAngelscript)
  )
  static bool PluginResultToStruct(USIOJsonValue *Value, int32 &Struct);
  DECLARE_FUNCTION(execPluginResultToStruct);

  // The saga in a plugin's result, for a method that started one (a purchase,
  // say). False when there is none.
  UFUNCTION(BlueprintCallable, Category = "Redwood|Sagas")
  static bool GetSagaFromPluginResult(USIOJsonValue *Value, FRedwoodSaga &Saga);

  // What a completed saga reported; read it with Plugin Result To Struct.
  UFUNCTION(BlueprintPure, Category = "Redwood|Sagas")
  static USIOJsonValue *GetSagaOutput(const FRedwoodSaga &Saga);
};
