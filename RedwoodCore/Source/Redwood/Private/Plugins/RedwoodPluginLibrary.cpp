// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodPluginLibrary.h"
#include "Plugins/RedwoodPluginJson.h"

// Blueprint calls the exec functions below instead of these.
USIOJsonValue *URedwoodPluginLibrary::StructToPluginPayload(
  const int32 &Struct, bool bOmitDefaults
) {
  checkNoEntry();
  return nullptr;
}

bool URedwoodPluginLibrary::PluginResultToStruct(
  USIOJsonValue *Value, int32 &Struct
) {
  checkNoEntry();
  return false;
}

bool URedwoodPluginLibrary::GetSagaFromPluginResult(
  USIOJsonValue *Value, FRedwoodSaga &Saga
) {
  return IsValid(Value) && FRedwoodSaga::FromJson(Value->GetRootValue(), Saga);
}

USIOJsonValue *URedwoodPluginLibrary::GetSagaOutput(const FRedwoodSaga &Saga) {
  USIOJsonValue *Value = NewObject<USIOJsonValue>();
  TSharedPtr<FJsonValue> Output = Saga.Output;
  if (!Output.IsValid()) {
    Output = MakeShared<FJsonValueNull>();
  }
  Value->SetRootValue(Output);
  return Value;
}

DEFINE_FUNCTION(URedwoodPluginLibrary::execStructToPluginPayload) {
  Stack.MostRecentProperty = nullptr;
  Stack.MostRecentPropertyAddress = nullptr;
  Stack.StepCompiledIn<FStructProperty>(nullptr);
  const FStructProperty *Property =
    CastField<FStructProperty>(Stack.MostRecentProperty);
  const void *Data = Stack.MostRecentPropertyAddress;
  P_GET_UBOOL(bOmitDefaults);
  P_FINISH;

  USIOJsonValue *Value = nullptr;
  P_NATIVE_BEGIN;
  TSharedPtr<FJsonValue> Json = Property
    ? FRedwoodPluginJson::FromStruct(Property->Struct, Data, bOmitDefaults)
    : nullptr;
  if (Json.IsValid()) {
    Value = NewObject<USIOJsonValue>();
    Value->SetRootValue(Json);
  }
  P_NATIVE_END;
  *static_cast<USIOJsonValue **>(RESULT_PARAM) = Value;
}

DEFINE_FUNCTION(URedwoodPluginLibrary::execPluginResultToStruct) {
  P_GET_OBJECT(USIOJsonValue, Value);
  Stack.MostRecentProperty = nullptr;
  Stack.MostRecentPropertyAddress = nullptr;
  Stack.StepCompiledIn<FStructProperty>(nullptr);
  const FStructProperty *Property =
    CastField<FStructProperty>(Stack.MostRecentProperty);
  void *Data = Stack.MostRecentPropertyAddress;
  P_FINISH;

  bool bConverted = false;
  P_NATIVE_BEGIN;
  if (Property && Data && IsValid(Value)) {
    bConverted = FRedwoodPluginJson::ToStruct(
      Value->GetRootValue(), Property->Struct, Data
    );
  }
  P_NATIVE_END;
  *static_cast<bool *>(RESULT_PARAM) = bConverted;
}
