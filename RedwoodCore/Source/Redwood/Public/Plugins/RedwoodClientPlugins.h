// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "Plugins/RedwoodPendingRequests.h"
#include "Plugins/RedwoodPluginJson.h"
#include "Types/RedwoodTypesPlugins.h"

#include "RedwoodClientPlugins.generated.h"

class FSocketIONative;
class URedwoodClientInterface;

/**
 * Calls the plugins installed on the backend, and receives their events. Get it
 * from URedwoodClientGameSubsystem::GetPlugins().
 *
 *   Plugins->Call<FTakeMailInput, FTakeMailOutput>(
 *     TEXT("mail"), TEXT("attachments.take"), Input,
 *     FRedwoodPluginCallOptions::Realm(),
 *     this, [this](const FRedwoodPluginResult &Result, const FTakeMailOutput &Output) {
 *       if (!Result.bSuccess) { ShowError(Result.ErrorCode, Result.Error); return; }
 *       Refresh(Output.Letters);
 *     }
 *   );
 *
 * Every call ends, on the game thread, unless the object it reports to is gone.
 * It fails at once with `not_connected` when it can't be sent, and with
 * `timeout` when no answer comes, which includes a connection that drops: then
 * the plugin may have done what was asked.
 */
UCLASS(BlueprintType)
class REDWOOD_API URedwoodClientPlugins : public UObject {
  GENERATED_BODY()

public:
  // Calls a plugin's method with any JSON value, or none.
  void Call(
    const FString &Plugin,
    const FString &Method,
    const TSharedPtr<FJsonValue> &Payload,
    const FRedwoodPluginCallOptions &Options,
    FRedwoodPluginResultDelegate OnOutput
  );

  // Calls a plugin's method with a struct, and gives its answer as another (see
  // FRedwoodPluginJson for the names). `OnOutput` takes the result and the
  // output, which has its defaults unless the call succeeded. It doesn't run
  // once `Owner` is destroyed.
  template <typename TInput, typename TOutput, typename TFunctor>
  void Call(
    const FString &Plugin,
    const FString &Method,
    const TInput &Input,
    const FRedwoodPluginCallOptions &Options,
    const UObject *Owner,
    TFunctor OnOutput
  ) {
    Call(
      Plugin,
      Method,
      FRedwoodPluginJson::From(Input, Options.bOmitDefaults),
      Options,
      TypedOutput<TOutput>(Owner, MoveTemp(OnOutput))
    );
  }

  // The same for a method without input.
  template <typename TOutput, typename TFunctor>
  void Call(
    const FString &Plugin,
    const FString &Method,
    const FRedwoodPluginCallOptions &Options,
    const UObject *Owner,
    TFunctor OnOutput
  ) {
    Call(
      Plugin,
      Method,
      nullptr,
      Options,
      TypedOutput<TOutput>(Owner, MoveTemp(OnOutput))
    );
  }

  // Listens for a plugin's event, from either side. It lasts across reconnects
  // and realm changes, until StopListening or until the object the delegate is
  // bound to is destroyed.
  FDelegateHandle Listen(
    const FString &Plugin,
    const FString &Event,
    const FRedwoodPluginEventDelegate &OnEvent
  );

  // The same, with the payload as a struct. An event that doesn't fit it is
  // logged and skipped.
  template <typename TPayload, typename TFunctor>
  FDelegateHandle Listen(
    const FString &Plugin,
    const FString &Event,
    const UObject *Owner,
    TFunctor OnEvent
  ) {
    return Listen(
      Plugin,
      Event,
      FRedwoodPluginEventDelegate::CreateWeakLambda(
        Owner,
        [OnEvent = MoveTemp(OnEvent)](
          const TSharedPtr<FJsonValue> &Value, ERedwoodPluginHost Host
        ) mutable {
          TPayload Payload;
          if (FRedwoodPluginJson::To(Value, Payload)) {
            OnEvent(Payload, Host);
          }
        }
      )
    );
  }

  void StopListening(FDelegateHandle Handle);

  // Every event of every plugin.
  UPROPERTY(BlueprintAssignable, Category = "Redwood|Plugins")
  FRedwoodPluginEventDynamicDelegate OnPluginEvent;

  // The plugins one of the connections serves, with their methods.
  void List(
    ERedwoodPluginHost Host, FRedwoodListPluginsOutputDelegate OnOutput
  );

  // For URedwoodClientInterface.
  void Initialize(URedwoodClientInterface *InClient);
  void Shutdown();
  void BindEvents(
    const TSharedPtr<FSocketIONative> &Socket, ERedwoodPluginHost Host
  );
  void HandleConnectionLost(ERedwoodPluginHost Host);
  void HandleCharacterSelected();

  virtual void BeginDestroy() override;

private:
  // It makes its requests here, so that they always end too.
  friend class URedwoodClientSagas;

  typedef TMulticastDelegate<
    void(const TSharedPtr<FJsonValue> &, ERedwoodPluginHost)>
    FEventListeners;

  template <typename TOutput, typename TFunctor>
  static FRedwoodPluginResultDelegate TypedOutput(
    const UObject *Owner, TFunctor OnOutput
  ) {
    return FRedwoodPluginResultDelegate::CreateWeakLambda(
      Owner,
      [OnOutput =
         MoveTemp(OnOutput)](const FRedwoodPluginResult &Result) mutable {
        TOutput Output;
        if (Result.bSuccess && !FRedwoodPluginJson::To(Result.Value, Output)) {
          FRedwoodPluginResult Invalid = FRedwoodPluginResult::Failure(
            RedwoodPluginErrors::InvalidResponse,
            TEXT("The plugin's answer doesn't have the expected form")
          );
          Invalid.Value = Result.Value;
          OnOutput(Invalid, TOutput());
          return;
        }
        OnOutput(Result, Output);
      }
    );
  }

  // The connection to a host, if requests on it would be answered now. Which
  // connection serves a host is decided only here and in BindEvents' callers.
  TSharedPtr<FSocketIONative> GetReadySocket(ERedwoodPluginHost Host) const;

  // `ResultField` is where the answer has its value. `OnAnswer` runs for every
  // answer to the player who asked, also one that comes too late for
  // `Callback`.
  void Request(
    const TCHAR *Event,
    const TSharedPtr<FJsonObject> &Message,
    ERedwoodPluginHost Host,
    float TimeoutSeconds,
    const TCHAR *ResultField,
    TFunction<void(FRedwoodPluginResult &)> OnAnswer,
    FRedwoodPendingRequests::FCallback Callback
  );

  void HandleEvent(
    const TSharedPtr<FJsonValue> &Message, ERedwoodPluginHost Host
  );

  bool HandleTick(float DeltaTime);

  static FString ListenerKey(const FString &Plugin, const FString &Event);

  TWeakObjectPtr<URedwoodClientInterface> Client;
  FRedwoodPendingRequests Pending;
  // Requests to the realm that wait until it knows the selected character, so
  // that they don't run as the one before, or as none.
  struct FHeldRequest {
    uint64 Id;
    TFunction<void()> Send;
  };
  TArray<FHeldRequest> Held;
  // Shared, because a listener can add another while one is called.
  TMap<FString, TSharedRef<FEventListeners>> Listeners;
  // The core ticker, so that calls also end while the game is paused.
  FTSTicker::FDelegateHandle TickerHandle;
};
