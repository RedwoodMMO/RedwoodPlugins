// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Plugins/RedwoodPluginJson.h"
#include "RedwoodTypesCommon.h"

#include "RedwoodTypesCharacters.generated.h"

class APlayerState;

USTRUCT(BlueprintType)
struct FRedwoodCharacterBackend {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Id;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FDateTime CreatedAt;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FDateTime UpdatedAt;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  bool bArchived = false;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FDateTime ArchivedAt;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString PlayerId;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Name;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  USIOJsonObject *CharacterCreatorData = nullptr;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  USIOJsonObject *Metadata = nullptr;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  USIOJsonObject *EquippedInventory = nullptr;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  USIOJsonObject *NonequippedInventory = nullptr;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  USIOJsonObject *Progress = nullptr;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  USIOJsonObject *Data = nullptr;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  USIOJsonObject *AbilitySystem = nullptr;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  USIOJsonObject *RedwoodData = nullptr;
};

USTRUCT(BlueprintType)
struct FRedwoodListCharactersOutput {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Error;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  TArray<FRedwoodCharacterBackend> Characters;
};

typedef TDelegate<void(const FRedwoodListCharactersOutput &)>
  FRedwoodListCharactersOutputDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodListCharactersOutputDynamicDelegate,
  FRedwoodListCharactersOutput,
  Data
);

USTRUCT(BlueprintType)
struct FRedwoodGetCharacterOutput {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Error;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FRedwoodCharacterBackend Character;
};

typedef TDelegate<void(const FRedwoodGetCharacterOutput &)>
  FRedwoodGetCharacterOutputDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodGetCharacterOutputDynamicDelegate, FRedwoodGetCharacterOutput, Data
);

USTRUCT(BlueprintType)
struct FRedwoodRealmContact {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString CharacterId;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString CharacterName;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Description;
};

USTRUCT(BlueprintType)
struct FRedwoodListRealmContactsOutput {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Error;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  TArray<FRedwoodRealmContact> Contacts;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  TArray<FRedwoodRealmContact> BlockedContacts;
};

typedef TDelegate<void(const FRedwoodListRealmContactsOutput &)>
  FRedwoodListRealmContactsOutputDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodListRealmContactsOutputDynamicDelegate,
  FRedwoodListRealmContactsOutput,
  Data
);

// How a game server settles a character op (see
// URedwoodServerGameSubsystem::CompleteCharacterOp).
UENUM(BlueprintType)
enum class ERedwoodCharacterOpOutcome : uint8 {
  // The op's effect is in the character's state; it is saved together with
  // the acknowledgement.
  Applied,
  // Refused for good (with a reason).
  Rejected,
  // Deliver it again later (for example the inventory is full).
  Retry
};

// A change the backend queued for a character this server holds: a
// plugin's (marketplace.delivery, ...), a game type (game.*), or a
// built-in, which the plugin applies itself.
USTRUCT(BlueprintType)
struct FRedwoodCharacterOp {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Id;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString CharacterId;

  // Delivery order within the character.
  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  int32 Seq = 0;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Type;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  USIOJsonObject *Payload = nullptr;

  // Times this op was delivered (or tried offline), including this one.
  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  int32 Attempts = 0;

  // Fills a struct from Payload (see FRedwoodPluginJson for the names). False
  // when a field has the wrong type.
  template <typename T>
  bool GetPayload(T &OutData) const {
    const TSharedPtr<FJsonObject> Object =
      Payload ? Payload->GetRootObject() : nullptr;
    return FRedwoodPluginJson::To(
      Object.IsValid() ? MakeShared<FJsonValueObject>(Object)
                       : TSharedPtr<FJsonValue>(),
      OutData
    );
  }
};

typedef TDelegate<void(APlayerState *, const FRedwoodCharacterOp &)>
  FRedwoodCharacterOpDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
  FRedwoodCharacterOpDynamicDelegate,
  APlayerState *,
  PlayerState,
  FRedwoodCharacterOp,
  Op
);

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
  FRedwoodCharacterSectionReloadedDynamicDelegate,
  APlayerState *,
  PlayerState,
  FString,
  Section
);
