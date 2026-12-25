// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Types/RedwoodTypesSagas.h"

/**
 * Remembers which sagas are pending and which have settled, so that each
 * outcome counts once, however often and in whatever order it is reported.
 */
class REDWOOD_API FRedwoodSagaTracker {
public:
  // How many settled sagas are remembered, and for how many seconds.
  static constexpr int32 SettledLimit = 1000;
  static constexpr double SettledSeconds = 60 * 60;

  // True when this is the first report that the saga settled. `Now` is in
  // seconds, on any clock.
  bool Observe(const FRedwoodSaga &Saga, double Now);

  // Null when the saga is pending, unknown, or forgotten.
  const FRedwoodSaga *FindSettled(const FString &SagaId) const;

  const TMap<FString, FRedwoodSaga> &GetPending() const {
    return Pending;
  }

  void Reset();

private:
  struct FSettled {
    FString Id;
    double At;
  };

  TMap<FString, FRedwoodSaga> Pending;
  TMap<FString, FRedwoodSaga> Settled;
  // Oldest first.
  TArray<FSettled> SettledOrder;
};
