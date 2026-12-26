// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodPluginsBase.h"
#include "RedwoodModule.h"
#include "RedwoodRequests.h"

#include "Dom/JsonObject.h"
#include "SocketIONative.h"

namespace {

  FRedwoodPluginResult ToPluginResult(
    const FRedwoodAnswer &Answer, const FString &ResultField
  ) {
    switch (Answer.Status) {
      case ERedwoodAnswerStatus::NotSent:
        return FRedwoodPluginResult::Failure(
          RedwoodPluginErrors::NotConnected, Answer.Error
        );
      case ERedwoodAnswerStatus::Unanswered:
        return FRedwoodPluginResult::Failure(
          RedwoodPluginErrors::Timeout, Answer.Error
        );
      case ERedwoodAnswerStatus::Invalid:
        return FRedwoodPluginResult::Failure(
          RedwoodPluginErrors::InvalidResponse, Answer.Error
        );
      default:
        break;
    }
    FRedwoodPluginResult Result;
    Result.Error = Answer.Error;
    Answer.Object->TryGetStringField(TEXT("errorCode"), Result.ErrorCode);
    Result.bSuccess = Result.Error.IsEmpty() && Result.ErrorCode.IsEmpty();
    Result.Value = Answer.Object->TryGetField(ResultField);
    if (Result.Value.IsValid() && Result.Value->IsNull()) {
      Result.Value = nullptr;
    }
    return Result;
  }

} // namespace

void URedwoodPluginsBase::Request(
  const TCHAR *Event,
  const TSharedPtr<FJsonObject> &Message,
  ERedwoodPluginHost Host,
  float TimeoutSeconds,
  const TCHAR *ResultField,
  TFunction<void(FRedwoodPluginResult &)> OnAnswer,
  TFunction<void(const FRedwoodPluginResult &)> Callback
) {
  FRedwoodRequests *Requests = GetRequests();
  const TSharedPtr<FSocketIONative> Socket = GetReadySocket(Host);
  if (!Requests || !Socket.IsValid()) {
    Callback(FRedwoodPluginResult::Failure(
      RedwoodPluginErrors::NotConnected, GetNotReadyReason(Host)
    ));
    return;
  }

  FRedwoodRequest Request;
  Request.Event = Event;
  Request.Message = Message;
  Request.TimeoutSeconds = TimeoutSeconds;
  Request.bHold = ShouldHold(Host);

  // What `OnAnswer` made of the answer, for `Callback`
  const TSharedRef<TOptional<FRedwoodPluginResult>> Seen =
    MakeShared<TOptional<FRedwoodPluginResult>>();
  if (OnAnswer) {
    TWeakObjectPtr<URedwoodPluginsBase> WeakThis(this);
    Request.OnAnswer = [WeakThis,
                        Seen,
                        Caller = GetCaller(),
                        Field = FString(ResultField),
                        OnAnswer =
                          MoveTemp(OnAnswer)](const FRedwoodAnswer &Answer) {
      const URedwoodPluginsBase *This = WeakThis.Get();
      if (This && This->GetCaller() == Caller) {
        FRedwoodPluginResult Result = ToPluginResult(Answer, Field);
        OnAnswer(Result);
        *Seen = MoveTemp(Result);
      }
    };
  }
  Requests->Send(
    Socket,
    MoveTemp(Request),
    [Seen,
     Field = FString(ResultField),
     Callback = MoveTemp(Callback)](const FRedwoodAnswer &Answer) {
      Callback(
        Seen->IsSet() ? Seen->GetValue() : ToPluginResult(Answer, Field)
      );
    }
  );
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
