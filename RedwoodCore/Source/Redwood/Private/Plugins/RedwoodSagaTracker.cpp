// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodSagaTracker.h"

#include "Dom/JsonObject.h"

bool FRedwoodSaga::FromJson(
  const TSharedPtr<FJsonValue> &Value, FRedwoodSaga &OutSaga
) {
  const TSharedPtr<FJsonObject> *Object = nullptr;
  if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object) {
    return false;
  }
  const TSharedPtr<FJsonObject> *Inner = nullptr;
  if ((*Object)->TryGetObjectField(TEXT("saga"), Inner) && Inner) {
    Object = Inner;
  }

  FRedwoodSaga Saga;
  FString Status;
  if (!(*Object)->TryGetStringField(TEXT("id"), Saga.Id) ||
      !(*Object)->TryGetStringField(TEXT("owner"), Saga.Owner) ||
      !(*Object)->TryGetStringField(TEXT("type"), Saga.Type) ||
      !(*Object)->TryGetStringField(TEXT("status"), Status)) {
    return false;
  }
  if (Status == TEXT("pending")) {
    Saga.Status = ERedwoodSagaStatus::Pending;
  } else if (Status == TEXT("completed")) {
    Saga.Status = ERedwoodSagaStatus::Completed;
  } else if (Status == TEXT("failed")) {
    Saga.Status = ERedwoodSagaStatus::Failed;
  } else {
    return false;
  }

  const TSharedPtr<FJsonObject> *Failure = nullptr;
  if ((*Object)->TryGetObjectField(TEXT("failure"), Failure) && Failure) {
    (*Failure)->TryGetStringField(TEXT("code"), Saga.FailureCode);
    (*Failure)->TryGetStringField(TEXT("message"), Saga.FailureMessage);
  }
  Saga.Output = (*Object)->TryGetField(TEXT("output"));
  if (Saga.Output.IsValid() && Saga.Output->IsNull()) {
    Saga.Output = nullptr;
  }
  OutSaga = MoveTemp(Saga);
  return true;
}

bool FRedwoodSagaTracker::Observe(const FRedwoodSaga &Saga, double Now) {
  if (Settled.Contains(Saga.Id)) {
    return false;
  }
  if (Saga.IsPending()) {
    Pending.Add(Saga.Id, Saga);
    return false;
  }
  Pending.Remove(Saga.Id);
  Settled.Add(Saga.Id, Saga);
  SettledOrder.Add({Saga.Id, Now});

  int32 Forget = FMath::Max(0, SettledOrder.Num() - SettledLimit);
  while (Now - SettledOrder[Forget].At > SettledSeconds) {
    Forget++;
  }
  for (int32 Index = 0; Index < Forget; Index++) {
    Settled.Remove(SettledOrder[Index].Id);
  }
  SettledOrder.RemoveAt(0, Forget);
  return true;
}

const FRedwoodSaga *FRedwoodSagaTracker::FindSettled(const FString &SagaId
) const {
  return Settled.Find(SagaId);
}

void FRedwoodSagaTracker::Reset() {
  Pending.Reset();
  Settled.Reset();
  SettledOrder.Reset();
}
