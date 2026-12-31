// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "RedwoodTypesCommon.h"

#include "RedwoodTypesAuth.generated.h"

UENUM(BlueprintType)
enum class ERedwoodAuthUpdateType : uint8 {
  Success,
  MustVerifyAccount,
  Error,
  Unknown,
  // Only for logins with a URL mode that provides the URL. The message is the
  // URL where the player approves the login, and another update follows with
  // the result.
  AuthorizationUrl
};

// What happens with the URL where the player approves an OAuth login
UENUM(BlueprintType)
enum class ERedwoodOAuthUrlMode : uint8 {
  // Open it in the browser of this device
  OpenBrowser,
  // Only give it to the game, for example to show it as a QR code
  ProvideUrl,
  OpenBrowserAndProvideUrl
};

USTRUCT(BlueprintType)
struct FRedwoodAuthUpdate {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  ERedwoodAuthUpdateType Type = ERedwoodAuthUpdateType::Unknown;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Message;
};

typedef TDelegate<void(const FRedwoodAuthUpdate &)> FRedwoodAuthUpdateDelegate;

// One of the logins of a player
USTRUCT(BlueprintType)
struct FRedwoodPlayerAuth {
  GENERATED_BODY()

  // local, steam, epic, jwt, discord, or twitch
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Provider;

  // The account's id at the provider; empty for local
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString ProviderId;

  // When the login was added
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FDateTime CreatedAt = FDateTime(0);
};

USTRUCT(BlueprintType)
struct FRedwoodListPlayerAuthsOutput {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Error;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  TArray<FRedwoodPlayerAuth> Auths;
};

typedef TDelegate<void(const FRedwoodListPlayerAuthsOutput &)>
  FRedwoodListPlayerAuthsOutputDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodListPlayerAuthsOutputDynamicDelegate,
  FRedwoodListPlayerAuthsOutput,
  Data
);

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodAuthUpdateDynamicDelegate, FRedwoodAuthUpdate, Data
);

// An account that was approved in the browser, but isn't linked yet
USTRUCT(BlueprintType)
struct FRedwoodPlayerAuthApproval {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Error;

  // discord or twitch
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Provider;

  // The account's id at the provider
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString ProviderId;

  // The account's name at the provider, to show to the player
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString AccountName;

  // For ConfirmPlayerAuthLink
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString LinkToken;
};

typedef TDelegate<void(const FRedwoodPlayerAuthApproval &)>
  FRedwoodPlayerAuthApprovalDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodPlayerAuthApprovalDynamicDelegate, FRedwoodPlayerAuthApproval, Data
);
