// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "Plugins/RedwoodPendingRequests.h"
#include "Plugins/RedwoodPluginJson.h"
#include "Types/RedwoodTypesPlugins.h"

#include "RedwoodPluginsBase.generated.h"

class FSocketIONative;

/**
 * Calls to backend plugins, for clients (URedwoodClientPlugins) and game servers
 * (URedwoodServerPlugins). Every call ends, on the game thread, unless the
 * object it reports to is gone.
 */
UCLASS(Abstract)
class REDWOOD_API URedwoodPluginsBase : public UObject {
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

  virtual void BeginDestroy() override;

protected:
  // Starts and stops watching the requests.
  void Start();
  virtual void Stop();

  // The name of the message that calls a plugin.
  virtual const TCHAR *GetCallEvent() const
    PURE_VIRTUAL(URedwoodPluginsBase::GetCallEvent, return TEXT(""););

  // The connection to a host, if requests on it would be answered now.
  virtual TSharedPtr<FSocketIONative> GetReadySocket(ERedwoodPluginHost Host
  ) const PURE_VIRTUAL(URedwoodPluginsBase::GetReadySocket, return nullptr;);

  // Why there is no ready socket, for people.
  virtual FString GetNotReadyReason(ERedwoodPluginHost Host) const
    PURE_VIRTUAL(URedwoodPluginsBase::GetNotReadyReason, return FString(););

  // Whom requests are made for. An answer that comes when this has changed isn't
  // looked at, except to end its request.
  virtual FString GetCaller() const {
    return FString();
  }

  // Sends a request, now or later.
  virtual void Send(
    uint64 Id, ERedwoodPluginHost Host, TFunction<void()> DoSend
  ) {
    DoSend();
  }

  // Every saga in an answer, also in one that comes too late.
  virtual void HandleSaga(const FRedwoodSaga &Saga) {}

  // `ResultField` is where the answer has its value. `OnAnswer` runs for every
  // answer to this caller, also one that comes too late for `Callback`.
  void Request(
    const TCHAR *Event,
    const TSharedPtr<FJsonObject> &Message,
    ERedwoodPluginHost Host,
    float TimeoutSeconds,
    const TCHAR *ResultField,
    TFunction<void(FRedwoodPluginResult &)> OnAnswer,
    FRedwoodPendingRequests::FCallback Callback
  );

  static FString ListenerKey(const FString &Plugin, const FString &Event) {
    return Plugin + TEXT("\n") + Event;
  }

  // Reads the parts of an event that clients and game servers share.
  static bool ReadEvent(
    const TSharedPtr<FJsonValue> &Message,
    FString &OutPlugin,
    FString &OutEvent,
    TSharedPtr<FJsonValue> &OutPayload
  );

  FRedwoodPendingRequests Pending;

private:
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

  bool HandleTick(float DeltaTime);

  // The core ticker, so that calls also end while the game is paused.
  FTSTicker::FDelegateHandle TickerHandle;
};
