// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

class USIOJsonObject;

/**
 * Converts between structs and the JSON that plugins speak. Plugins are written
 * in TypeScript, so names follow its habits: `MailId` is `mailId`, and
 * `bUnreadOnly` is `unreadOnly` (when reading, `bUnreadOnly` works too). That
 * last rule is only for plugins; character data keeps the `b`.
 */
struct REDWOOD_API FRedwoodPluginJson {
  // Works for C++ and Blueprint structs. Null when the struct can't be
  // converted.
  static TSharedPtr<FJsonValue> FromStruct(
    const UStruct *Struct, const void *Data, bool bOmitDefaults = false
  );

  // Fields the JSON doesn't have, or has as null, keep their value. False when
  // a field has the wrong type, or `Value` isn't an object; a missing or null
  // `Value` changes nothing.
  static bool ToStruct(
    const TSharedPtr<FJsonValue> &Value, const UStruct *Struct, void *OutData
  );

  // The same for the object that a character op's payload is; null changes
  // nothing.
  static bool ToStruct(
    USIOJsonObject *Object, const UStruct *Struct, void *OutData
  );

  template <typename T>
  static TSharedPtr<FJsonValue> From(
    const T &Data, bool bOmitDefaults = false
  ) {
    return FromStruct(T::StaticStruct(), &Data, bOmitDefaults);
  }

  template <typename T>
  static bool To(const TSharedPtr<FJsonValue> &Value, T &OutData) {
    return ToStruct(Value, T::StaticStruct(), &OutData);
  }
};
