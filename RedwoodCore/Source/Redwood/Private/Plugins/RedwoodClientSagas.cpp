// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodClientSagas.h"
#include "Plugins/RedwoodClientPlugins.h"
#include "RedwoodClientInterface.h"
#include "RedwoodModule.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "SocketIONative.h"

namespace {

  // The most ids the backend takes in one request.
  constexpr int32 GetBatch = 100;

  TArray<FRedwoodSaga> ReadSagas(const FRedwoodPluginResult &Result) {
    TArray<FRedwoodSaga> Sagas;
    const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
    if (Result.bSuccess && Result.Value.IsValid() &&
        Result.Value->TryGetArray(Values) && Values) {
      for (const TSharedPtr<FJsonValue> &Value : *Values) {
        FRedwoodSaga Saga;
        if (FRedwoodSaga::FromJson(Value, Saga)) {
          Sagas.Add(MoveTemp(Saga));
        }
      }
    }
    return Sagas;
  }

} // namespace

void URedwoodClientSagas::Initialize(URedwoodClientInterface *InClient) {
  Client = InClient;
}

void URedwoodClientSagas::Shutdown() {
  Client = nullptr;
  Tracker.Reset();
  Waiting.Reset();
}

void URedwoodClientSagas::BindEvents(const TSharedPtr<FSocketIONative> &Director
) {
  TWeakObjectPtr<URedwoodClientSagas> WeakThis(this);
  Director->OnEvent(
    TEXT("saga:settled"),
    [WeakThis](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      URedwoodClientSagas *This = WeakThis.Get();
      FRedwoodSaga Saga;
      if (This && FRedwoodSaga::FromJson(Message, Saga)) {
        This->Track(Saga);
      }
    },
    TEXT("/"),
    ESIOThreadOverrideOption::USE_GAME_THREAD
  );
}

void URedwoodClientSagas::HandleLoggedIn(const FString &InPlayerId) {
  if (!PlayerId.IsEmpty() && PlayerId != InPlayerId) {
    // The backend only answers about a player's own sagas.
    Tracker.Reset();
    Waiting.Reset();
  }
  PlayerId = InPlayerId;

  // Outcomes that were sent while disconnected are lost, so ask.
  TArray<FString> Ids;
  Tracker.GetPending().GetKeys(Ids);
  for (const TPair<FString, TArray<FRedwoodSagaDelegate>> &Pair : Waiting) {
    Ids.AddUnique(Pair.Key);
  }
  if (Ids.Num() > 0) {
    Get(Ids, FRedwoodGetSagasOutputDelegate());
  }
}

void URedwoodClientSagas::Track(const FRedwoodSaga &Saga) {
  if (!Tracker.Observe(Saga, FPlatformTime::Seconds())) {
    return;
  }
  TArray<FRedwoodSagaDelegate> Waiters;
  Waiting.RemoveAndCopyValue(Saga.Id, Waiters);
  for (const FRedwoodSagaDelegate &Waiter : Waiters) {
    Waiter.ExecuteIfBound(Saga);
  }
  OnSagaSettledNative.Broadcast(Saga);
  OnSagaSettled.Broadcast(Saga);
}

void URedwoodClientSagas::Wait(
  const FString &SagaId, FRedwoodSagaDelegate OnSettled
) {
  if (SagaId.IsEmpty()) {
    UE_LOG(LogRedwood, Warning, TEXT("Can't wait for a saga without an id"));
    return;
  }
  if (const FRedwoodSaga *Settled = Tracker.FindSettled(SagaId)) {
    const FRedwoodSaga Saga = *Settled;
    OnSettled.ExecuteIfBound(Saga);
    return;
  }
  Waiting.FindOrAdd(SagaId).Add(MoveTemp(OnSettled));
  if (!Tracker.GetPending().Contains(SagaId)) {
    Get({SagaId}, FRedwoodGetSagasOutputDelegate());
  }
}

TArray<FRedwoodSaga> URedwoodClientSagas::GetPending() const {
  TArray<FRedwoodSaga> Sagas;
  Tracker.GetPending().GenerateValueArray(Sagas);
  return Sagas;
}

void URedwoodClientSagas::Get(
  const TArray<FString> &SagaIds, FRedwoodGetSagasOutputDelegate OnOutput
) {
  URedwoodClientInterface *Interface = Client.Get();
  if (!Interface) {
    OnOutput.ExecuteIfBound(TEXT("Not connected to the director"), {});
    return;
  }

  struct FAnswers {
    int32 Left = 0;
    FString Error;
    TArray<FRedwoodSaga> Sagas;
  };
  const TSharedRef<FAnswers> Answers = MakeShared<FAnswers>();
  Answers->Left = FMath::DivideAndRoundUp(SagaIds.Num(), GetBatch);
  if (Answers->Left == 0) {
    OnOutput.ExecuteIfBound(FString(), {});
    return;
  }

  TWeakObjectPtr<URedwoodClientSagas> WeakThis(this);
  for (int32 Start = 0; Start < SagaIds.Num(); Start += GetBatch) {
    TArray<TSharedPtr<FJsonValue>> Ids;
    for (int32 Index = Start;
         Index < FMath::Min(Start + GetBatch, SagaIds.Num());
         Index++) {
      Ids.Add(MakeShared<FJsonValueString>(SagaIds[Index]));
    }
    const TSharedPtr<FJsonObject> Message = MakeShared<FJsonObject>();
    Message->SetArrayField(TEXT("sagaIds"), Ids);

    Interface->GetPlugins()->Request(
      TEXT("saga:get"),
      Message,
      ERedwoodPluginHost::Director,
      FRedwoodPluginCallOptions().TimeoutSeconds,
      TEXT("sagas"),
      [WeakThis](FRedwoodPluginResult &Result) {
        for (const FRedwoodSaga &Saga : ReadSagas(Result)) {
          if (URedwoodClientSagas *This = WeakThis.Get()) {
            This->Track(Saga);
          }
        }
      },
      [Answers, OnOutput](const FRedwoodPluginResult &Result) {
        if (Result.bSuccess) {
          Answers->Sagas.Append(ReadSagas(Result));
        } else {
          UE_LOG(
            LogRedwood,
            Warning,
            TEXT("Could not ask about sagas: %s"),
            *Result.Error
          );
          Answers->Error = Result.Error;
        }
        if (--Answers->Left == 0) {
          OnOutput.ExecuteIfBound(Answers->Error, Answers->Sagas);
        }
      }
    );
  }
}
