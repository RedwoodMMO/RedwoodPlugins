// Copyright Incanta Games. All Rights Reserved.

#include "BlueprintAsync/RedwoodSagasAsync.h"
#include "Plugins/RedwoodClientSagas.h"

URedwoodWaitForSagaAsync *URedwoodWaitForSagaAsync::WaitForSaga(
  URedwoodClientGameSubsystem *Target,
  UObject *WorldContextObject,
  FString SagaId
) {
  URedwoodWaitForSagaAsync *Action = NewObject<URedwoodWaitForSagaAsync>();
  Action->Target = Target;
  Action->SagaId = SagaId;
  Action->RegisterWithGameInstance(WorldContextObject);

  return Action;
}

void URedwoodWaitForSagaAsync::Activate() {
  Target->GetSagas()->Wait(
    SagaId,
    FRedwoodSagaDelegate::CreateWeakLambda(
      this,
      [this](const FRedwoodSaga &Saga) {
        (Saga.Status == ERedwoodSagaStatus::Completed ? OnCompleted : OnFailed)
          .Broadcast(Saga);
        SetReadyToDestroy();
      }
    )
  );
}
