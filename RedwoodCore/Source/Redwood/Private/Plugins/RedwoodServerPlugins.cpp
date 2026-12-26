// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodServerPlugins.h"
#include "RedwoodServerGameSubsystem.h"

#include "Dom/JsonObject.h"
#include "GameFramework/PlayerState.h"
#include "SocketIONative.h"

void URedwoodServerPlugins::Initialize(URedwoodServerGameSubsystem *InServer) {
  Server = InServer;
}

void URedwoodServerPlugins::Shutdown() {
  Server = nullptr;
  Listeners.Reset();
}

FRedwoodRequests *URedwoodServerPlugins::GetRequests() const {
  return Server.IsValid() ? &Server->GetRequests() : nullptr;
}

TSharedPtr<FSocketIONative> URedwoodServerPlugins::GetReadySocket(
  ERedwoodPluginHost Host
) const {
  const TSharedPtr<FSocketIONative> Sidecar =
    Server.IsValid() ? Server->GetSidecar() : nullptr;
  return Sidecar.IsValid() && Sidecar->bIsConnected ? Sidecar : nullptr;
}

FDelegateHandle URedwoodServerPlugins::Listen(
  const FString &Plugin,
  const FString &Event,
  const FRedwoodServerPluginEventDelegate &OnEvent
) {
  const FString Key = ListenerKey(Plugin, Event);
  if (!Listeners.Contains(Key)) {
    Listeners.Add(Key, MakeShared<FEventListeners>());
  }
  return Listeners[Key]->Add(OnEvent);
}

void URedwoodServerPlugins::StopListening(FDelegateHandle Handle) {
  for (const TPair<FString, TSharedRef<FEventListeners>> &Pair : Listeners) {
    if (Pair.Value->Remove(Handle)) {
      return;
    }
  }
}

void URedwoodServerPlugins::BindEvents(
  const TSharedPtr<FSocketIONative> &Sidecar
) {
  TWeakObjectPtr<URedwoodServerPlugins> WeakThis(this);
  Sidecar->OnEvent(
    TEXT("realm:plugin:event"),
    [WeakThis](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      if (URedwoodServerPlugins *This = WeakThis.Get()) {
        This->HandleEvent(Message);
      }
    },
    TEXT("/"),
    ESIOThreadOverrideOption::USE_GAME_THREAD
  );
}

void URedwoodServerPlugins::HandleEvent(const TSharedPtr<FJsonValue> &Message) {
  FRedwoodServerPluginEvent Received;
  if (!ReadEvent(Message, Received.Plugin, Received.Event, Received.Payload)) {
    return;
  }
  const TArray<TSharedPtr<FJsonValue>> *CharacterIds = nullptr;
  if (Message->AsObject()->TryGetArrayField(
        TEXT("characterIds"), CharacterIds
      )) {
    for (const TSharedPtr<FJsonValue> &Value : *CharacterIds) {
      const FString CharacterId = Value->AsString();
      Received.CharacterIds.Add(CharacterId);
      APlayerState *Player = Server.IsValid()
        ? Server->FindPlayerStateByCharacterId(CharacterId)
        : nullptr;
      if (Player) {
        Received.Players.Add(Player);
      }
    }
  }

  if (OnPluginEvent.IsBound()) {
    USIOJsonValue *Value = NewObject<USIOJsonValue>(this);
    Value->SetRootValue(Received.Payload);
    OnPluginEvent.Broadcast(
      Received.Plugin,
      Received.Event,
      Value,
      Received.CharacterIds,
      Received.Players
    );
  }
  if (const TSharedRef<FEventListeners> *Found =
        Listeners.Find(ListenerKey(Received.Plugin, Received.Event))) {
    const TSharedRef<FEventListeners> Listening = *Found;
    Listening->Broadcast(Received);
  }
}
