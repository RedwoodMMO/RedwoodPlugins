// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodClientPlugins.h"
#include "Plugins/RedwoodClientSagas.h"
#include "RedwoodClientInterface.h"

#include "Dom/JsonObject.h"
#include "SocketIONative.h"

void URedwoodClientPlugins::Initialize(URedwoodClientInterface *InClient) {
  Client = InClient;
}

void URedwoodClientPlugins::Shutdown() {
  Client = nullptr;
  Listeners.Reset();
}

FRedwoodRequests *URedwoodClientPlugins::GetRequests() const {
  return Client.IsValid() ? &Client->GetRequests() : nullptr;
}

TSharedPtr<FSocketIONative> URedwoodClientPlugins::GetReadySocket(
  ERedwoodPluginHost Host
) const {
  URedwoodClientInterface *Interface = Client.Get();
  if (!Interface) {
    return nullptr;
  }
  const bool bRealm = Host == ERedwoodPluginHost::Realm;
  const TSharedPtr<FSocketIONative> Socket = bRealm
    ? Interface->GetRealmConnection()
    : Interface->GetDirectorConnection();
  // A request made before the login is sent anyway, and refused.
  const bool bLoggedIn =
    bRealm ? Interface->IsRealmAuthenticated() : Interface->IsLoggedIn();
  return Socket.IsValid() && Socket->bIsConnected && bLoggedIn ? Socket
                                                               : nullptr;
}

FString URedwoodClientPlugins::GetNotReadyReason(ERedwoodPluginHost Host
) const {
  return Host == ERedwoodPluginHost::Realm
    ? TEXT("Not connected to a realm")
    : TEXT("Not connected to the director, or not logged in");
}

FString URedwoodClientPlugins::GetCaller() const {
  return Client.IsValid() ? Client->GetPlayerId() : FString();
}

void URedwoodClientPlugins::HandleSaga(const FRedwoodSaga &Saga) {
  if (Client.IsValid()) {
    Client->GetSagas()->Track(Saga);
  }
}

bool URedwoodClientPlugins::ShouldHold(ERedwoodPluginHost Host) const {
  return Host == ERedwoodPluginHost::Realm && Client.IsValid() &&
    Client->IsSelectingCharacter();
}

void URedwoodClientPlugins::List(
  ERedwoodPluginHost Host, FRedwoodListPluginsOutputDelegate OnOutput
) {
  Request(
    TEXT("plugin:list"),
    MakeShared<FJsonObject>(),
    Host,
    FRedwoodPluginCallOptions().TimeoutSeconds,
    TEXT("plugins"),
    nullptr,
    [OnOutput](const FRedwoodPluginResult &Result) {
      TArray<FRedwoodPluginSummary> Plugins;
      const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
      if (Result.bSuccess && Result.Value.IsValid() &&
          Result.Value->TryGetArray(Values) && Values) {
        for (const TSharedPtr<FJsonValue> &Value : *Values) {
          FRedwoodPluginJson::To(Value, Plugins.AddDefaulted_GetRef());
        }
      }
      OnOutput.ExecuteIfBound(Result.Error, Plugins);
    }
  );
}

FDelegateHandle URedwoodClientPlugins::Listen(
  const FString &Plugin,
  const FString &Event,
  const FRedwoodPluginEventDelegate &OnEvent
) {
  const FString Key = ListenerKey(Plugin, Event);
  if (!Listeners.Contains(Key)) {
    Listeners.Add(Key, MakeShared<FEventListeners>());
  }
  return Listeners[Key]->Add(OnEvent);
}

void URedwoodClientPlugins::StopListening(FDelegateHandle Handle) {
  for (const TPair<FString, TSharedRef<FEventListeners>> &Pair : Listeners) {
    if (Pair.Value->Remove(Handle)) {
      return;
    }
  }
}

void URedwoodClientPlugins::BindEvents(ERedwoodPluginHost Host) {
  if (!Client.IsValid()) {
    return;
  }
  TWeakObjectPtr<URedwoodClientPlugins> WeakThis(this);
  Client->ListenTo(
    Host == ERedwoodPluginHost::Realm ? ERedwoodConnection::Realm
                                      : ERedwoodConnection::Director,
    TEXT("plugin:event"),
    [WeakThis, Host](const TSharedPtr<FJsonValue> &Message) {
      if (URedwoodClientPlugins *This = WeakThis.Get()) {
        This->HandleEvent(Message, Host);
      }
    }
  );
}

void URedwoodClientPlugins::HandleEvent(
  const TSharedPtr<FJsonValue> &Message, ERedwoodPluginHost Host
) {
  FString Plugin;
  FString Event;
  TSharedPtr<FJsonValue> Payload;
  if (!ReadEvent(Message, Plugin, Event, Payload)) {
    return;
  }

  if (OnPluginEvent.IsBound()) {
    USIOJsonValue *Value = NewObject<USIOJsonValue>(this);
    Value->SetRootValue(Payload);
    OnPluginEvent.Broadcast(Plugin, Event, Value, Host);
  }
  if (const TSharedRef<FEventListeners> *Found =
        Listeners.Find(ListenerKey(Plugin, Event))) {
    const TSharedRef<FEventListeners> Listening = *Found;
    Listening->Broadcast(Payload, Host);
  }
}
