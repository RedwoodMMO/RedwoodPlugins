// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintAsyncActionBase.h"

#include "RedwoodAsyncCommon.h"
#include "RedwoodClientGameSubsystem.h"
#include "Types/RedwoodTypesSagas.h"

#include "RedwoodSagasAsync.generated.h"

UCLASS()
class REDWOOD_API URedwoodWaitForSagaAsync : public UBlueprintAsyncActionBase {
  GENERATED_BODY()

public:
  virtual void Activate() override;

  // Waits until a saga (a purchase, say) completes or fails, also across a lost
  // connection. Get the id from a plugin's result with Get Saga From Plugin
  // Result.
  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       DisplayName = "Wait For Saga",
       Category = "Redwood|Sagas",
       WorldContext = "WorldContextObject")
  )
  static URedwoodWaitForSagaAsync *WaitForSaga(
    URedwoodClientGameSubsystem *Target,
    UObject *WorldContextObject,
    FString SagaId
  );

  UPROPERTY(BlueprintAssignable)
  FRedwoodSagaDynamicDelegate OnCompleted;

  UPROPERTY(BlueprintAssignable)
  FRedwoodSagaDynamicDelegate OnFailed;

private:
  UPROPERTY()
  URedwoodClientGameSubsystem *Target;

  FString SagaId;
};
