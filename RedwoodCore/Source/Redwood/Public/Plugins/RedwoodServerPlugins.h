// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Plugins/RedwoodPluginsBase.h"

#include "RedwoodServerPlugins.generated.h"

class APlayerState;
class FSocketIONative;
class URedwoodServerGameSubsystem;

// An event that a plugin sent to this game server.
struct FRedwoodServerPluginEvent {
  FString Plugin;
  FString Event;

  // Never null, but it can hold a JSON null
  TSharedPtr<FJsonValue> Payload;

  // The characters it is about; empty when it isn't about specific ones
  TArray<FString> CharacterIds;

  // The players of those characters who are still on this server
  TArray<APlayerState *> Players;
};

typedef TDelegate<void(const FRedwoodServerPluginEvent &)>
  FRedwoodServerPluginEventDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FiveParams(
  FRedwoodServerPluginEventDynamicDelegate,
  FString,
  Plugin,
  FString,
  Event,
  USIOJsonValue *,
  Payload,
  const TArray<FString> &,
  CharacterIds,
  const TArray<APlayerState *> &,
  Players
);

/**
 * Calls backend plugins from a game server, and receives the events they send
 * to it. Get it from URedwoodServerGameSubsystem::GetPlugins().
 *
 *   Plugins->Call<FReportKillInput, FReportKillOutput>(
 *     TEXT("quests"), TEXT("kills.report"), Input, FRedwoodPluginCallOptions(),
 *     this, [this](const FRedwoodPluginResult &Result, const FReportKillOutput &Output) {
 *       if (Result.bSuccess) { ShowProgress(Output); }
 *     }
 *   );
 *
 * A game server only talks to the realm side of plugins, so the `Host` option
 * does nothing here. The backend knows which server is calling. Methods about a
 * character usually need that character to be playing on this server.
 *
 * Every call ends, as in URedwoodClientPlugins: with `not_connected` when there
 * is no sidecar, and with `timeout` when no answer comes.
 */
UCLASS(BlueprintType)
class REDWOOD_API URedwoodServerPlugins : public URedwoodPluginsBase {
  GENERATED_BODY()

public:
  // Listens for a plugin's event, until StopListening or until the object the
  // delegate is bound to is destroyed.
  FDelegateHandle Listen(
    const FString &Plugin,
    const FString &Event,
    const FRedwoodServerPluginEventDelegate &OnEvent
  );

  // The same, with the payload as a struct. `OnEvent` takes it and the event. An
  // event that doesn't fit the struct is logged and skipped.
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
      FRedwoodServerPluginEventDelegate::CreateWeakLambda(
        Owner,
        [OnEvent = MoveTemp(OnEvent)](const FRedwoodServerPluginEvent &Received
        ) mutable {
          TPayload Payload;
          if (FRedwoodPluginJson::To(Received.Payload, Payload)) {
            OnEvent(Payload, Received);
          }
        }
      )
    );
  }

  void StopListening(FDelegateHandle Handle);

  // Every event of every plugin.
  UPROPERTY(BlueprintAssignable, Category = "Redwood|Plugins")
  FRedwoodServerPluginEventDynamicDelegate OnPluginEvent;

  // For URedwoodServerGameSubsystem.
  void Initialize(URedwoodServerGameSubsystem *InServer);
  void Shutdown();
  void BindEvents(const TSharedPtr<FSocketIONative> &Sidecar);
  void HandleEvent(const TSharedPtr<FJsonValue> &Message);

protected:
  virtual const TCHAR *GetCallEvent() const override {
    return TEXT("realm:plugin:call");
  }
  virtual FRedwoodRequests *GetRequests() const override;
  virtual TSharedPtr<FSocketIONative> GetReadySocket(ERedwoodPluginHost Host
  ) const override;
  virtual FString GetNotReadyReason(ERedwoodPluginHost Host) const override {
    return TEXT("Not connected to the sidecar");
  }

private:
  typedef TMulticastDelegate<void(const FRedwoodServerPluginEvent &)>
    FEventListeners;

  TWeakObjectPtr<URedwoodServerGameSubsystem> Server;
  // Shared, because a listener can add another while one is called.
  TMap<FString, TSharedRef<FEventListeners>> Listeners;
};
