// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodPluginJson.h"
#include "RedwoodModule.h"

#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
#include "SIOJConvert.h"
#include "SIOJsonObject.h"
#include "UObject/PropertyOptional.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace {

  // By name, because the header of UUserDefinedStruct moved between engines.
  bool IsBlueprintStruct(const UStruct *Struct) {
    return Struct->GetClass()->GetName() == TEXT("UserDefinedStruct");
  }

  // The name the engine gives a property in JSON.
  FString EngineKey(const FProperty *Property) {
    return FJsonObjectConverter::StandardizeCase(Property->GetAuthoredName());
  }

  // `unreadOnly` for a boolean named `bUnreadOnly`; empty for everything else.
  FString PluginKeyOfBool(const FProperty *Property) {
    const FString Name = Property->GetAuthoredName();
    if (!Property->IsA<FBoolProperty>() || Name.Len() < 2 ||
        Name[0] != TEXT('b') || !FChar::IsUpper(Name[1])) {
      return FString();
    }
    return FJsonObjectConverter::StandardizeCase(Name.Mid(1));
  }

  TSharedPtr<FJsonObject> Rename(
    const TSharedPtr<FJsonObject> &Object, const UStruct *Struct, bool bToPlugin
  );

  // Renames inside a value of a property: a struct, or a container of them.
  TSharedPtr<FJsonValue> RenameValue(
    const TSharedPtr<FJsonValue> &Value,
    const FProperty *Property,
    bool bToPlugin
  ) {
    if (!Value.IsValid()) {
      return Value;
    }
    if (const FStructProperty *StructProperty =
          CastField<FStructProperty>(Property)) {
      // Some engine structs (a date, say) are strings in JSON.
      return Value->Type == EJson::Object
        ? MakeShared<FJsonValueObject>(
            Rename(Value->AsObject(), StructProperty->Struct, bToPlugin)
          )
        : Value;
    }
    if (const FOptionalProperty *Optional =
          CastField<FOptionalProperty>(Property)) {
      return RenameValue(Value, Optional->GetValueProperty(), bToPlugin);
    }
    if (const FMapProperty *Map = CastField<FMapProperty>(Property)) {
      if (Value->Type != EJson::Object) {
        return Value;
      }
      TSharedPtr<FJsonObject> Renamed = MakeShared<FJsonObject>();
      for (const auto &Pair : Value->AsObject()->Values) {
        Renamed->SetField(
          FString(Pair.Key), RenameValue(Pair.Value, Map->ValueProp, bToPlugin)
        );
      }
      return MakeShared<FJsonValueObject>(Renamed);
    }

    const FProperty *Element = nullptr;
    if (const FArrayProperty *Array = CastField<FArrayProperty>(Property)) {
      Element = Array->Inner;
    } else if (const FSetProperty *Set = CastField<FSetProperty>(Property)) {
      Element = Set->ElementProp;
    }
    if (!Element || Value->Type != EJson::Array) {
      return Value;
    }
    TArray<TSharedPtr<FJsonValue>> Renamed;
    for (const TSharedPtr<FJsonValue> &Item : Value->AsArray()) {
      Renamed.Add(RenameValue(Item, Element, bToPlugin));
    }
    return MakeShared<FJsonValueArray>(Renamed);
  }

  // A copy of a struct's JSON with its booleans named for the plugin, or back.
  TSharedPtr<FJsonObject> Rename(
    const TSharedPtr<FJsonObject> &Object, const UStruct *Struct, bool bToPlugin
  ) {
    TSharedPtr<FJsonObject> Renamed = MakeShared<FJsonObject>(*Object);
    for (TFieldIterator<FProperty> It(Struct); It; ++It) {
      const FProperty *Property = *It;
      const FString Engine = EngineKey(Property);
      const FString Plugin = PluginKeyOfBool(Property);
      if (!Plugin.IsEmpty()) {
        const FString &From = bToPlugin ? Engine : Plugin;
        const FString &To = bToPlugin ? Plugin : Engine;
        const TSharedPtr<FJsonValue> Value = Object->TryGetField(From);
        // A struct that has both `bOpen` and `Open` keeps both names.
        if (Value.IsValid() && !Object->HasField(To)) {
          Renamed->RemoveField(From);
          Renamed->SetField(To, Value);
        }
        continue;
      }
      const TSharedPtr<FJsonValue> Value = Object->TryGetField(Engine);
      if (Value.IsValid()) {
        Renamed->SetField(Engine, RenameValue(Value, Property, bToPlugin));
      }
    }
    return Renamed;
  }

} // namespace

TSharedPtr<FJsonValue> FRedwoodPluginJson::FromStruct(
  const UStruct *Struct, const void *Data, bool bOmitDefaults
) {
  if (!Struct || !Data) {
    return nullptr;
  }
  // The converter doesn't write to either, but isn't const.
  TSharedPtr<FJsonObject> Object = USIOJConvert::ToJsonObject(
    const_cast<UStruct *>(Struct),
    const_cast<void *>(Data),
    IsBlueprintStruct(Struct)
  );
  if (!Object.IsValid()) {
    return nullptr;
  }
  if (bOmitDefaults) {
    const FStructOnScope Defaults(Struct);
    for (TFieldIterator<FProperty> It(Struct); It; ++It) {
      if (It->Identical_InContainer(Data, Defaults.GetStructMemory())) {
        Object->RemoveField(EngineKey(*It));
      }
    }
  }
  return MakeShared<FJsonValueObject>(Rename(Object, Struct, true));
}

bool FRedwoodPluginJson::ToStruct(
  const TSharedPtr<FJsonValue> &Value, const UStruct *Struct, void *OutData
) {
  if (!Struct || !OutData) {
    return false;
  }
  if (!Value.IsValid() || Value->IsNull()) {
    return true;
  }
  if (Value->Type != EJson::Object) {
    UE_LOG(
      LogRedwood,
      Error,
      TEXT("A plugin's JSON for %s isn't an object"),
      *Struct->GetName()
    );
    return false;
  }
  return USIOJConvert::JsonObjectToUStruct(
    Rename(Value->AsObject(), Struct, false),
    const_cast<UStruct *>(Struct),
    OutData,
    IsBlueprintStruct(Struct)
  );
}

bool FRedwoodPluginJson::ToStruct(
  USIOJsonObject *Object, const UStruct *Struct, void *OutData
) {
  TSharedPtr<FJsonValue> Value;
  if (IsValid(Object) && Object->GetRootObject().IsValid()) {
    Value = MakeShared<FJsonValueObject>(Object->GetRootObject());
  }
  return ToStruct(Value, Struct, OutData);
}
