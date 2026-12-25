// Copyright Incanta Games. All rights reserved.

#pragma once

#include "CoreMinimal.h"

#include "PluginTestTypes.generated.h"

UENUM()
enum class EPluginTestState : uint8 { Available, Taken };

USTRUCT()
struct FPluginTestItem {
  GENERATED_BODY()

  UPROPERTY()
  FString ItemID;

  UPROPERTY()
  bool bEquipped = false;
};

USTRUCT()
struct FPluginTestPayload {
  GENERATED_BODY()

  UPROPERTY()
  FString MailId;

  UPROPERTY()
  int32 Count = 1;

  UPROPERTY()
  bool bUnreadOnly = false;

  // Not a prefix: the next letter is small.
  UPROPERTY()
  bool blocked = false;

  UPROPERTY()
  EPluginTestState State = EPluginTestState::Available;

  UPROPERTY()
  FPluginTestItem Item;

  UPROPERTY()
  TArray<FPluginTestItem> Items;

  UPROPERTY()
  TMap<FString, FPluginTestItem> BySlot;

  UPROPERTY()
  TMap<FString, int32> Currency;
};

USTRUCT()
struct FPluginTestText {
  GENERATED_BODY()

  UPROPERTY()
  FString Text;
};

USTRUCT()
struct FPluginTestEcho {
  GENERATED_BODY()

  UPROPERTY()
  FString Text;

  UPROPERTY()
  FString Side;
};

USTRUCT()
struct FPluginTestPinged {
  GENERATED_BODY()

  UPROPERTY()
  FString Side;

  UPROPERTY()
  FPluginTestText Echo;
};

USTRUCT()
struct FPluginTestPurchase {
  GENERATED_BODY()

  UPROPERTY()
  FString CosmeticId;
};
