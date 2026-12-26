// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Plugins/RedwoodPluginsBase.h"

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
class REDWOOD_API URedwoodClientPlugins : public URedwoodPluginsBase {
  GENERATED_BODY()

public:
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
  void Shutdown() {
    Stop();
  }
  void BindEvents(
    const TSharedPtr<FSocketIONative> &Socket, ERedwoodPluginHost Host
  );
  void HandleConnectionLost(ERedwoodPluginHost Host);
  void HandleCharacterSelected();

protected:
  virtual void Stop() override;
  virtual const TCHAR *GetCallEvent() const override {
    return TEXT("plugin:call");
  }
  // Which connection serves a host is decided only here and in BindEvents'
  // callers.
  virtual TSharedPtr<FSocketIONative> GetReadySocket(ERedwoodPluginHost Host
  ) const override;
  virtual FString GetNotReadyReason(ERedwoodPluginHost Host) const override;
  virtual FString GetCaller() const override;
  virtual void Send(
    uint64 Id, ERedwoodPluginHost Host, TFunction<void()> DoSend
  ) override;
  virtual void HandleSaga(const FRedwoodSaga &Saga) override;

private:
  // It makes its requests here, so that they always end too.
  friend class URedwoodClientSagas;

  typedef TMulticastDelegate<
    void(const TSharedPtr<FJsonValue> &, ERedwoodPluginHost)>
    FEventListeners;

  void HandleEvent(
    const TSharedPtr<FJsonValue> &Message, ERedwoodPluginHost Host
  );

  TWeakObjectPtr<URedwoodClientInterface> Client;
  // Requests to the realm that wait until it knows the selected character, so
  // that they don't run as the one before, or as none.
  struct FHeldRequest {
    uint64 Id;
    TFunction<void()> Send;
  };
  TArray<FHeldRequest> Held;
  // Shared, because a listener can add another while one is called.
  TMap<FString, TSharedRef<FEventListeners>> Listeners;
};
