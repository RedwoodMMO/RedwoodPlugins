// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodClientPlugins.h"
#include "Plugins/RedwoodClientSagas.h"
#include "RedwoodClientInterface.h"
#include "RedwoodModule.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "SocketIONative.h"

void URedwoodClientPlugins::Initialize(URedwoodClientInterface *InClient) {
  Client = InClient;
  TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
    FTickerDelegate::CreateUObject(this, &URedwoodClientPlugins::HandleTick)
  );
}

void URedwoodClientPlugins::Shutdown() {
  if (TickerHandle.IsValid()) {
    FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
    TickerHandle.Reset();
  }
  Client = nullptr;
  Pending.Reset();
  Held.Reset();
  Listeners.Reset();
}

void URedwoodClientPlugins::BeginDestroy() {
  Shutdown();
  Super::BeginDestroy();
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

void URedwoodClientPlugins::Request(
  const TCHAR *Event,
  const TSharedPtr<FJsonObject> &Message,
  ERedwoodPluginHost Host,
  float TimeoutSeconds,
  const TCHAR *ResultField,
  TFunction<void(FRedwoodPluginResult &)> OnAnswer,
  FRedwoodPendingRequests::FCallback Callback
) {
  const TSharedPtr<FSocketIONative> Socket = GetReadySocket(Host);
  if (!Socket.IsValid()) {
    Callback(FRedwoodPluginResult::Failure(
      RedwoodPluginErrors::NotConnected,
      Host == ERedwoodPluginHost::Realm
        ? TEXT("Not connected to a realm")
        : TEXT("Not connected to the director, or not logged in")
    ));
    return;
  }

  const uint64 Id = Pending.Add(
    Host, FPlatformTime::Seconds() + TimeoutSeconds, MoveTemp(Callback)
  );
  TWeakObjectPtr<URedwoodClientPlugins> WeakThis(this);
  auto OnResponse = [WeakThis,
                     Id,
                     PlayerId = Client->GetPlayerId(),
                     ResultField = FString(ResultField),
                     OnAnswer = MoveTemp(OnAnswer
                     )](const TArray<TSharedPtr<FJsonValue>> &Response) {
    URedwoodClientPlugins *This = WeakThis.Get();
    if (!This) {
      return;
    }
    const TSharedPtr<FJsonObject> *Object = nullptr;
    FRedwoodPluginResult Result;
    if (Response.Num() > 0 && Response[0].IsValid() &&
        Response[0]->TryGetObject(Object) && Object) {
      (*Object)->TryGetStringField(TEXT("error"), Result.Error);
      (*Object)->TryGetStringField(TEXT("errorCode"), Result.ErrorCode);
      Result.bSuccess = Result.Error.IsEmpty() && Result.ErrorCode.IsEmpty();
      Result.Value = (*Object)->TryGetField(ResultField);
      if (Result.Value.IsValid() && Result.Value->IsNull()) {
        Result.Value = nullptr;
      }
    } else {
      Result = FRedwoodPluginResult::Failure(
        RedwoodPluginErrors::InvalidResponse,
        TEXT("The backend's answer isn't one to a plugin call")
      );
    }
    URedwoodClientInterface *Interface = This->Client.Get();
    if (OnAnswer && Interface && Interface->GetPlayerId() == PlayerId) {
      OnAnswer(Result);
    }
    This->Pending.Answer(Id, Result);
  };

  if (Host == ERedwoodPluginHost::Realm && Client->IsSelectingCharacter()) {
    Held.Add({Id, [Socket, Event = FString(Event), Message, OnResponse]() {
                Socket->Emit(Event, Message, OnResponse);
              }});
    return;
  }
  Socket->Emit(Event, Message, OnResponse);
}

void URedwoodClientPlugins::HandleCharacterSelected() {
  const TArray<FHeldRequest> Requests = MoveTemp(Held);
  Held.Reset();
  for (const FHeldRequest &Request : Requests) {
    // Not the ones that ended meanwhile: the player was told they failed.
    if (Pending.Has(Request.Id)) {
      Request.Send();
    }
  }
}

void URedwoodClientPlugins::Call(
  const FString &Plugin,
  const FString &Method,
  const TSharedPtr<FJsonValue> &Payload,
  const FRedwoodPluginCallOptions &Options,
  FRedwoodPluginResultDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Message = MakeShared<FJsonObject>();
  Message->SetStringField(TEXT("plugin"), Plugin);
  Message->SetStringField(TEXT("method"), Method);
  Message->SetField(
    TEXT("payload"), Payload.IsValid() ? Payload : MakeShared<FJsonValueNull>()
  );
  if (!Options.IdempotencyKey.IsEmpty()) {
    Message->SetStringField(TEXT("idempotencyKey"), Options.IdempotencyKey);
  }
  Request(
    TEXT("plugin:call"),
    Message,
    Options.Host,
    Options.TimeoutSeconds,
    TEXT("result"),
    [WeakClient = Client](FRedwoodPluginResult &Result) {
      FRedwoodSaga Saga;
      if (Result.bSuccess && FRedwoodSaga::FromJson(Result.Value, Saga)) {
        Result.Saga = Saga;
        WeakClient->GetSagas()->Track(Saga);
      }
    },
    [OnOutput](const FRedwoodPluginResult &Result) {
      OnOutput.ExecuteIfBound(Result);
    }
  );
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

FString URedwoodClientPlugins::ListenerKey(
  const FString &Plugin, const FString &Event
) {
  return Plugin + TEXT("\n") + Event;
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

void URedwoodClientPlugins::BindEvents(
  const TSharedPtr<FSocketIONative> &Socket, ERedwoodPluginHost Host
) {
  TWeakObjectPtr<URedwoodClientPlugins> WeakThis(this);
  Socket->OnEvent(
    TEXT("plugin:event"),
    [WeakThis,
     Host](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      if (URedwoodClientPlugins *This = WeakThis.Get()) {
        This->HandleEvent(Message, Host);
      }
    },
    TEXT("/"),
    ESIOThreadOverrideOption::USE_GAME_THREAD
  );
}

void URedwoodClientPlugins::HandleEvent(
  const TSharedPtr<FJsonValue> &Message, ERedwoodPluginHost Host
) {
  const TSharedPtr<FJsonObject> *Object = nullptr;
  FString Plugin;
  FString Event;
  if (!Message.IsValid() || !Message->TryGetObject(Object) || !Object ||
      !(*Object)->TryGetStringField(TEXT("plugin"), Plugin) ||
      !(*Object)->TryGetStringField(TEXT("event"), Event)) {
    UE_LOG(LogRedwood, Warning, TEXT("Ignoring a malformed plugin event"));
    return;
  }
  TSharedPtr<FJsonValue> Payload = (*Object)->TryGetField(TEXT("payload"));
  if (!Payload.IsValid()) {
    Payload = MakeShared<FJsonValueNull>();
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

void URedwoodClientPlugins::HandleConnectionLost(ERedwoodPluginHost Host) {
  if (Host == ERedwoodPluginHost::Realm) {
    Held.Reset();
  }
  Pending.ConnectionLost(Host);
}

bool URedwoodClientPlugins::HandleTick(float DeltaTime) {
  // Not every way to lose a connection has a callback (logging out, or leaving
  // a realm), so look as well.
  for (const ERedwoodPluginHost Host :
       {ERedwoodPluginHost::Director, ERedwoodPluginHost::Realm}) {
    if (Pending.HasAny(Host) && !GetReadySocket(Host).IsValid()) {
      Pending.ConnectionLost(Host);
    }
  }
  Pending.Expire(FPlatformTime::Seconds());
  return true;
}
