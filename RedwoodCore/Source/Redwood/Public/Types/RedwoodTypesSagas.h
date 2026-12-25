// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

#include "Plugins/RedwoodPluginJson.h"

#include "RedwoodTypesSagas.generated.h"

UENUM(BlueprintType)
enum class ERedwoodSagaStatus : uint8 {
  // Running, being undone, or waiting for an operator
  Pending,
  Completed,
  // Every step that was done has been undone
  Failed
};

/**
 * A change that spans the backend's director and realms, such as a purchase, as
 * the player who started it sees it.
 */
USTRUCT(BlueprintType)
struct REDWOOD_API FRedwoodSaga {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Id;

  // `plugin:<name>`, or `core`
  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Owner;

  // The name of the kind of saga, such as `buy-cosmetic`
  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Type;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  ERedwoodSagaStatus Status = ERedwoodSagaStatus::Pending;

  // Why it failed, for code; empty unless it did
  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString FailureCode;

  // Why it failed, for people; empty unless it did
  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString FailureMessage;

  // What the saga reports when it completes; null when that is nothing.
  // Blueprints use Get Saga Output.
  TSharedPtr<FJsonValue> Output;

  bool IsPending() const {
    return Status == ERedwoodSagaStatus::Pending;
  }

  // Fills a struct from Output. False when a field has the wrong type.
  template <typename T> bool GetOutput(T &OutData) const {
    return FRedwoodPluginJson::To(Output, OutData);
  }

  // Reads a saga, or the one in a plugin's `{ saga }`. False when there is none.
  static bool FromJson(
    const TSharedPtr<FJsonValue> &Value, FRedwoodSaga &OutSaga
  );
};

typedef TDelegate<void(const FRedwoodSaga &)> FRedwoodSagaDelegate;

typedef TDelegate<void(const FString &Error, const TArray<FRedwoodSaga> &)>
  FRedwoodGetSagasOutputDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodSagaDynamicDelegate, FRedwoodSaga, Saga
);
