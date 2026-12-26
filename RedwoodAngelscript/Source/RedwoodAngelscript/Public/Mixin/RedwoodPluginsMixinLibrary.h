// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Plugins/RedwoodClientPlugins.h"
#include "Plugins/RedwoodClientSagas.h"
#include "Plugins/RedwoodServerPlugins.h"
#include "RedwoodAngelscriptForwarding.h"

#include "RedwoodPluginsMixinLibrary.generated.h"

/**
 * ScriptMixin libraries for backend plugins and sagas, on the objects that
 * URedwoodClientGameSubsystem's GetPlugins() and GetSagas(), and
 * URedwoodServerGameSubsystem's GetPlugins(), return.
 *
 * Payloads are USIOJsonValue. Script structs go in and out with
 * RedwoodPlugin::StructToPluginPayload and RedwoodPlugin::PluginResultToStruct
 * (RedwoodAngelscriptPlugins.cpp):
 *
 *   FTakeMailInput Input;
 *   Input.MailIds.Add(MailId);
 *   URedwoodClientGameSubsystem::Get().GetPlugins().Call(
 *     "mail", "attachments.take", RedwoodPlugin::StructToPluginPayload(Input),
 *     FRedwoodCallPluginDynamicCallback(this, n"HandleTaken"),
 *     ERedwoodPluginHost::Realm
 *   );
 *
 * Visible to script already, and not duplicated here: OnPluginEvent,
 * OnSagaSettled, GetPending, RedwoodPlugin::GetSagaFromPluginResult, and
 * RedwoodPlugin::GetSagaOutput.
 */
struct REDWOODANGELSCRIPT_API FRedwoodAngelscriptPlugins {
  // Never null, so that scripts can look at it without checking.
  static USIOJsonValue *Wrap(TSharedPtr<FJsonValue> Value);

  static void Call(
    URedwoodPluginsBase *Plugins,
    const FString &Plugin,
    const FString &Method,
    USIOJsonValue *Payload,
    const FRedwoodCallPluginDynamicCallback &OnOutput,
    const FRedwoodPluginCallOptions &Options
  );
};

UCLASS(Meta = (ScriptMixin = "URedwoodClientPlugins"))
class REDWOODANGELSCRIPT_API URedwoodClientPluginsScriptMixinLibrary
  : public UObject {
  GENERATED_BODY()

public:
  /**
   * Payload can be null. The error code `timeout` means the plugin may have done
   * it anyway: try again with the same IdempotencyKey.
   */
  UFUNCTION(ScriptCallable)
  static void Call(
    URedwoodClientPlugins *Plugins,
    const FString &Plugin,
    const FString &Method,
    USIOJsonValue *Payload,
    const FRedwoodCallPluginDynamicCallback &OnOutput,
    ERedwoodPluginHost Host = ERedwoodPluginHost::Director,
    const FString &IdempotencyKey = TEXT(""),
    float TimeoutSeconds = 15.f
  ) {
    FRedwoodPluginCallOptions Options;
    Options.Host = Host;
    Options.IdempotencyKey = IdempotencyKey;
    Options.TimeoutSeconds = TimeoutSeconds;
    FRedwoodAngelscriptPlugins::Call(
      Plugins, Plugin, Method, Payload, OnOutput, Options
    );
  }

  /** Lasts until the callback's object is destroyed. */
  UFUNCTION(ScriptCallable)
  static void Listen(
    URedwoodClientPlugins *Plugins,
    const FString &Plugin,
    const FString &Event,
    const FRedwoodListenForPluginEventDynamicCallback &OnEvent
  ) {
    Plugins->Listen(
      Plugin,
      Event,
      FRedwoodPluginEventDelegate::CreateWeakLambda(
        OnEvent.GetUObject(),
        [OnEvent](
          const TSharedPtr<FJsonValue> &Payload, ERedwoodPluginHost Host
        ) {
          OnEvent.ExecuteIfBound(
            FRedwoodAngelscriptPlugins::Wrap(Payload), Host
          );
        }
      )
    );
  }

  UFUNCTION(ScriptCallable)
  static void List(
    URedwoodClientPlugins *Plugins,
    ERedwoodPluginHost Host,
    const FRedwoodListPluginsOutputDynamicCallback &OnOutput
  ) {
    Plugins->List(
      Host,
      RW_FWD2(
        FRedwoodListPluginsOutputDelegate,
        FString,
        TArray<FRedwoodPluginSummary>,
        OnOutput
      )
    );
  }
};

UCLASS(Meta = (ScriptMixin = "URedwoodServerPlugins"))
class REDWOODANGELSCRIPT_API URedwoodServerPluginsScriptMixinLibrary
  : public UObject {
  GENERATED_BODY()

public:
  /** Payload can be null. */
  UFUNCTION(ScriptCallable)
  static void Call(
    URedwoodServerPlugins *Plugins,
    const FString &Plugin,
    const FString &Method,
    USIOJsonValue *Payload,
    const FRedwoodCallPluginDynamicCallback &OnOutput,
    const FString &IdempotencyKey = TEXT(""),
    float TimeoutSeconds = 15.f
  ) {
    FRedwoodPluginCallOptions Options;
    Options.IdempotencyKey = IdempotencyKey;
    Options.TimeoutSeconds = TimeoutSeconds;
    FRedwoodAngelscriptPlugins::Call(
      Plugins, Plugin, Method, Payload, OnOutput, Options
    );
  }

  /** Lasts until the callback's object is destroyed. */
  UFUNCTION(ScriptCallable)
  static void Listen(
    URedwoodServerPlugins *Plugins,
    const FString &Plugin,
    const FString &Event,
    const FRedwoodServerPluginEventDynamicCallback &OnEvent
  ) {
    Plugins->Listen(
      Plugin,
      Event,
      FRedwoodServerPluginEventDelegate::CreateWeakLambda(
        OnEvent.GetUObject(),
        [OnEvent](const FRedwoodServerPluginEvent &Received) {
          OnEvent.ExecuteIfBound(
            FRedwoodAngelscriptPlugins::Wrap(Received.Payload),
            Received.CharacterIds,
            Received.Players
          );
        }
      )
    );
  }
};

UCLASS(Meta = (ScriptMixin = "URedwoodClientSagas"))
class REDWOODANGELSCRIPT_API URedwoodClientSagasScriptMixinLibrary
  : public UObject {
  GENERATED_BODY()

public:
  UFUNCTION(ScriptCallable)
  static void Wait(
    URedwoodClientSagas *Sagas,
    const FString &SagaId,
    const FRedwoodSagaDynamicCallback &OnSettled
  ) {
    Sagas->Wait(SagaId, RW_FWD(FRedwoodSagaDelegate, FRedwoodSaga, OnSettled));
  }

  UFUNCTION(ScriptCallable)
  static void Get(
    URedwoodClientSagas *Sagas,
    const TArray<FString> &SagaIds,
    const FRedwoodGetSagasOutputDynamicCallback &OnOutput
  ) {
    Sagas->Get(
      SagaIds,
      RW_FWD2(
        FRedwoodGetSagasOutputDelegate, FString, TArray<FRedwoodSaga>, OnOutput
      )
    );
  }
};
