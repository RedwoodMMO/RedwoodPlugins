// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

#include "SIOJsonValue.h"

#include "Types/RedwoodTypesSagas.h"

#include "RedwoodTypesPlugins.generated.h"

// Which side of a plugin a player's client calls, or an event came from.
UENUM(BlueprintType)
enum class ERedwoodPluginHost : uint8 {
  // The plugin's director side, for the logged in player
  Director,
  // The plugin's side on the realm the player is connected to, for the
  // selected character
  Realm
};

// The error codes the SDK itself gives. Every other code comes from the plugin
// or from Redwood's plugin runtime.
namespace RedwoodPluginErrors {
  // Not connected, or not logged in (again) yet. Nothing was sent.
  inline const TCHAR *const NotConnected = TEXT("not_connected");
  // No answer came. The plugin may have done what was asked, so only try again
  // with the same idempotency key.
  inline const TCHAR *const Timeout = TEXT("timeout");
  // The answer doesn't fit the struct it was asked for as. The plugin did what
  // was asked.
  inline const TCHAR *const InvalidResponse = TEXT("invalid_response");
}

struct REDWOOD_API FRedwoodPluginCallOptions {
  ERedwoodPluginHost Host = ERedwoodPluginHost::Director;

  // Passed to the plugin. Use the same key when trying again after a timeout,
  // so that a plugin that supports it (a purchase, say) acts only once.
  FString IdempotencyKey;

  // The backend gives a plugin 10 seconds by default, and its own answer
  // should arrive before this gives up. 0 waits for as long as the connection
  // lasts.
  float TimeoutSeconds = 15.f;

  // For calls with a struct: leave out the fields that still have the struct's
  // default value, for a plugin with optional fields. A deliberate 0 or false
  // is left out too, if that is the default.
  bool bOmitDefaults = false;

  static FRedwoodPluginCallOptions Realm() {
    FRedwoodPluginCallOptions Options;
    Options.Host = ERedwoodPluginHost::Realm;
    return Options;
  }

  // The same options with a new idempotency key.
  FRedwoodPluginCallOptions WithNewKey() const {
    FRedwoodPluginCallOptions Options = *this;
    Options.IdempotencyKey =
      FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
    return Options;
  }
};

struct REDWOOD_API FRedwoodPluginResult {
  bool bSuccess = false;

  // Empty on success; for people
  FString Error;

  // Empty on success; for code (see RedwoodPluginErrors)
  FString ErrorCode;

  // What the plugin returned, or the details it gave with an error. Null when
  // it gave nothing.
  TSharedPtr<FJsonValue> Value;

  // The saga in the answer, for a method that started one. It is followed
  // already (see URedwoodClientSagas).
  TOptional<FRedwoodSaga> Saga;

  static FRedwoodPluginResult Failure(
    const FString &InErrorCode, const FString &InError
  ) {
    FRedwoodPluginResult Result;
    Result.ErrorCode = InErrorCode;
    Result.Error = InError;
    return Result;
  }
};

typedef TDelegate<void(const FRedwoodPluginResult &)>
  FRedwoodPluginResultDelegate;

typedef TDelegate<void(const TSharedPtr<FJsonValue> &, ERedwoodPluginHost)>
  FRedwoodPluginEventDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(
  FRedwoodPluginEventDynamicDelegate,
  FString,
  Plugin,
  FString,
  Event,
  USIOJsonValue *,
  Payload,
  ERedwoodPluginHost,
  Host
);

// A plugin that a connection serves
USTRUCT(BlueprintType)
struct FRedwoodPluginSummary {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Name;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Version;

  // The methods clients can call
  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  TArray<FString> Methods;
};

typedef TDelegate<
  void(const FString &Error, const TArray<FRedwoodPluginSummary> &)>
  FRedwoodListPluginsOutputDelegate;
