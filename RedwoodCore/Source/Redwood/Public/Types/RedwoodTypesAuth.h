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

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodAuthUpdateDynamicDelegate, FRedwoodAuthUpdate, Data
);
