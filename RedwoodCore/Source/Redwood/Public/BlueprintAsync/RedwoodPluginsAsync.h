// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Engine/CancellableAsyncAction.h"
#include "Kismet/BlueprintAsyncActionBase.h"

#include "RedwoodAsyncCommon.h"
#include "RedwoodClientGameSubsystem.h"
#include "RedwoodServerGameSubsystem.h"
#include "Types/RedwoodTypesPlugins.h"

#include "RedwoodPluginsAsync.generated.h"

class URedwoodPluginsBase;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(
  FRedwoodCallPluginDynamicDelegate,
  USIOJsonValue *,
  Result,
  FString,
  ErrorCode,
  FString,
  Error
);

UCLASS()
class REDWOOD_API URedwoodCallPluginAsync : public UBlueprintAsyncActionBase {
  GENERATED_BODY()

public:
  virtual void Activate() override;

  // Calls a method of a plugin on the backend. Make the payload with Struct To
  // Plugin Payload, and read the result with Plugin Result To Struct. The error
  // code `timeout` means the plugin may have done it anyway: try again with the
  // same Idempotency Key.
  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       DisplayName = "Call Plugin",
       Category = "Redwood|Plugins",
       WorldContext = "WorldContextObject",
       AutoCreateRefTerm = "IdempotencyKey",
       AdvancedDisplay = "IdempotencyKey,TimeoutSeconds")
  )
  static URedwoodCallPluginAsync *CallPlugin(
    URedwoodClientGameSubsystem *Target,
    UObject *WorldContextObject,
    FString Plugin,
    FString Method,
    USIOJsonValue *Payload,
    ERedwoodPluginHost Host,
    const FString &IdempotencyKey,
    float TimeoutSeconds = 15.f
  );

  // The same from a game server, to the plugin's side on this server's realm.
  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       DisplayName = "Call Plugin From Server",
       Category = "Redwood|Plugins",
       WorldContext = "WorldContextObject",
       AutoCreateRefTerm = "IdempotencyKey",
       AdvancedDisplay = "IdempotencyKey,TimeoutSeconds")
  )
  static URedwoodCallPluginAsync *CallPluginFromServer(
    URedwoodServerGameSubsystem *Target,
    UObject *WorldContextObject,
    FString Plugin,
    FString Method,
    USIOJsonValue *Payload,
    const FString &IdempotencyKey,
    float TimeoutSeconds = 15.f
  );

  UPROPERTY(BlueprintAssignable)
  FRedwoodCallPluginDynamicDelegate OnSuccess;

  // Result has the details, if the plugin gave any.
  UPROPERTY(BlueprintAssignable)
  FRedwoodCallPluginDynamicDelegate OnFailure;

private:
  UPROPERTY()
  URedwoodPluginsBase *Plugins;

  FString Plugin;
  FString Method;
  TSharedPtr<FJsonValue> Payload;
  FRedwoodPluginCallOptions Options;
};

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
  FRedwoodListenForPluginEventDynamicDelegate,
  USIOJsonValue *,
  Payload,
  ERedwoodPluginHost,
  Host
);

UCLASS()
class REDWOOD_API URedwoodListenForPluginEventAsync
  : public UCancellableAsyncAction {
  GENERATED_BODY()

public:
  virtual void Activate() override;
  virtual void Cancel() override;

  // Fires On Event for each event of this name from the plugin, until Cancel is
  // called on it or the object that started it is destroyed.
  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       DisplayName = "Listen For Plugin Event",
       Category = "Redwood|Plugins",
       WorldContext = "WorldContextObject")
  )
  static URedwoodListenForPluginEventAsync *ListenForPluginEvent(
    URedwoodClientGameSubsystem *Target,
    UObject *WorldContextObject,
    FString Plugin,
    FString Event
  );

  UPROPERTY(BlueprintAssignable)
  FRedwoodListenForPluginEventDynamicDelegate OnEvent;

private:
  UPROPERTY()
  URedwoodClientGameSubsystem *Target;

  TWeakObjectPtr<UObject> Listener;
  FString Plugin;
  FString Event;
  FDelegateHandle Handle;
};
