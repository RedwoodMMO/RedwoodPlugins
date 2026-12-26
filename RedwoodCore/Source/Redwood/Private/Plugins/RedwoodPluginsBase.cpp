// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodPluginsBase.h"
#include "RedwoodModule.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "SocketIONative.h"

void URedwoodPluginsBase::Start() {
  TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
    FTickerDelegate::CreateUObject(this, &URedwoodPluginsBase::HandleTick)
  );
}

void URedwoodPluginsBase::Stop() {
  if (TickerHandle.IsValid()) {
    FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
    TickerHandle.Reset();
  }
  Pending.Reset();
}

void URedwoodPluginsBase::BeginDestroy() {
  Stop();
  Super::BeginDestroy();
}

void URedwoodPluginsBase::Request(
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
      RedwoodPluginErrors::NotConnected, GetNotReadyReason(Host)
    ));
    return;
  }

  const uint64 Id = Pending.Add(
    Host, FPlatformTime::Seconds() + TimeoutSeconds, MoveTemp(Callback)
  );
  TWeakObjectPtr<URedwoodPluginsBase> WeakThis(this);
  auto OnResponse = [WeakThis,
                     Id,
                     Caller = GetCaller(),
                     ResultField = FString(ResultField),
                     OnAnswer = MoveTemp(OnAnswer
                     )](const TArray<TSharedPtr<FJsonValue>> &Response) {
    URedwoodPluginsBase *This = WeakThis.Get();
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
    if (OnAnswer && This->GetCaller() == Caller) {
      OnAnswer(Result);
    }
    This->Pending.Answer(Id, Result);
  };

  Send(Id, Host, [Socket, Event = FString(Event), Message, OnResponse]() {
    Socket->Emit(Event, Message, OnResponse);
  });
}

void URedwoodPluginsBase::Call(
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
    GetCallEvent(),
    Message,
    Options.Host,
    Options.TimeoutSeconds,
    TEXT("result"),
    [this](FRedwoodPluginResult &Result) {
      FRedwoodSaga Saga;
      if (Result.bSuccess && FRedwoodSaga::FromJson(Result.Value, Saga)) {
        Result.Saga = Saga;
        HandleSaga(Saga);
      }
    },
    [OnOutput](const FRedwoodPluginResult &Result) {
      OnOutput.ExecuteIfBound(Result);
    }
  );
}

bool URedwoodPluginsBase::ReadEvent(
  const TSharedPtr<FJsonValue> &Message,
  FString &OutPlugin,
  FString &OutEvent,
  TSharedPtr<FJsonValue> &OutPayload
) {
  const TSharedPtr<FJsonObject> *Object = nullptr;
  if (!Message.IsValid() || !Message->TryGetObject(Object) || !Object ||
      !(*Object)->TryGetStringField(TEXT("plugin"), OutPlugin) ||
      !(*Object)->TryGetStringField(TEXT("event"), OutEvent)) {
    UE_LOG(LogRedwood, Warning, TEXT("Ignoring a malformed plugin event"));
    return false;
  }
  OutPayload = (*Object)->TryGetField(TEXT("payload"));
  if (!OutPayload.IsValid()) {
    OutPayload = MakeShared<FJsonValueNull>();
  }
  return true;
}

bool URedwoodPluginsBase::HandleTick(float DeltaTime) {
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
