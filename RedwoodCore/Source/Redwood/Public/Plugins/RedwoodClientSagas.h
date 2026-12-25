// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "Plugins/RedwoodSagaTracker.h"
#include "Types/RedwoodTypesSagas.h"

#include "RedwoodClientSagas.generated.h"

class FSocketIONative;
class URedwoodClientInterface;

/**
 * Follows sagas (changes that span the backend's director and realms, such as a
 * purchase), so that each outcome reaches the game exactly once. Get it from
 * URedwoodClientGameSubsystem::GetSagas().
 *
 * A plugin method that starts a saga returns it. The backend waits briefly for
 * it to settle, so the answer usually has the outcome; when it is still
 * pending, the outcome arrives later. Either way OnSagaSettled fires once:
 *
 *   Sagas->OnSagaSettledNative.AddWeakLambda(this, [this](const FRedwoodSaga &Saga) {
 *     ShowPurchaseResult(Saga);
 *   });
 *   Plugins->Call(TEXT("shop"), TEXT("buy"), Payload, Options.WithNewKey(),
 *     FRedwoodPluginResultDelegate::CreateWeakLambda(this, [this](const FRedwoodPluginResult &Result) {
 *       if (!Result.bSuccess) { ShowError(Result.ErrorCode, Result.Error); }
 *       else if (Result.Saga && Result.Saga->IsPending()) { ShowSpinner(); }
 *     })
 *   );
 *
 * Outcomes that were sent while the player was disconnected are asked for after
 * the next login.
 */
UCLASS(BlueprintType)
class REDWOOD_API URedwoodClientSagas : public UObject {
  GENERATED_BODY()

public:
  // A saga of this player completed or failed. Fires before the callback of the
  // plugin call, when the outcome came in its answer.
  UPROPERTY(BlueprintAssignable, Category = "Redwood|Sagas")
  FRedwoodSagaDynamicDelegate OnSagaSettled;

  // The same, for C++.
  TMulticastDelegate<void(const FRedwoodSaga &)> OnSagaSettledNative;

  // Gives the saga once it settles, or at once if it already did. A saga that
  // isn't followed yet (from before a restart of the game, say) is asked for.
  // Forgotten when another player logs in.
  void Wait(const FString &SagaId, FRedwoodSagaDelegate OnSettled);

  // The sagas that haven't settled.
  UFUNCTION(BlueprintPure, Category = "Redwood|Sagas")
  TArray<FRedwoodSaga> GetPending() const;

  // Asks the backend about sagas of this player, and follows them. Ids it
  // doesn't know, or that belong to someone else, are left out.
  void Get(
    const TArray<FString> &SagaIds, FRedwoodGetSagasOutputDelegate OnOutput
  );

  // Follows a saga that reached the game in some other way than a plugin call's
  // answer, which is followed already.
  void Track(const FRedwoodSaga &Saga);

  // For URedwoodClientInterface.
  void Initialize(URedwoodClientInterface *InClient);
  void Shutdown();
  void BindEvents(const TSharedPtr<FSocketIONative> &Director);
  void HandleLoggedIn(const FString &InPlayerId);

private:
  TWeakObjectPtr<URedwoodClientInterface> Client;
  FString PlayerId;
  FRedwoodSagaTracker Tracker;
  TMap<FString, TArray<FRedwoodSagaDelegate>> Waiting;
};
