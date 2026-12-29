// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "RedwoodTypesCommon.h"
#include "RedwoodTypesServers.h"

#include "RedwoodTypesPlayers.generated.h"

USTRUCT(BlueprintType)
struct FRedwoodPlayerOnlineStateRealm : public FRedwoodServerDetails {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString CharacterId;
};

UENUM(BlueprintType)
enum class ERedwoodFriendListType : uint8 {
  All,
  Active,
  PendingAll,
  PendingReceived,
  PendingSent,
  Blocked,
  Inactive,
  Unknown
};

USTRUCT(BlueprintType)
struct FRedwoodPlayer {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString PlayerId;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Nickname;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  ERedwoodFriendListType FriendshipState = ERedwoodFriendListType::Unknown;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  bool bOnline = false;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  bool bPlaying = false;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FRedwoodPlayerOnlineStateRealm OnlineStateRealm;
};

USTRUCT(BlueprintType)
struct FRedwoodListPlayersOutput {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Error;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  TArray<FRedwoodPlayer> Players;
};

typedef TDelegate<void(const FRedwoodListPlayersOutput &)>
  FRedwoodListPlayersOutputDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodListPlayersOutputDynamicDelegate, FRedwoodListPlayersOutput, Data
);

USTRUCT(BlueprintType)
struct FRedwoodPlayerOutput {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Error;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FRedwoodPlayer Player;
};

typedef TDelegate<void(const FRedwoodPlayerOutput &)>
  FRedwoodPlayerOutputDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodPlayerOutputDynamicDelegate, FRedwoodPlayerOutput, Data
);

// A friend from the friends list of a platform, such as Steam or Epic.
USTRUCT(BlueprintType)
struct FRedwoodExternalFriend {
  GENERATED_BODY()

  // The platform's authentication provider in Redwood, such as "steam" or
  // "epic". Empty in a combined list for a friend from Redwood only.
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Provider;

  // The friend's id on the platform.
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString ProviderId;

  // The friend's name on the platform.
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString DisplayName;

  // Whether the platform says the friend is online.
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  bool bPlatformOnline = false;

  // Whether the platform says the friend is playing this game.
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  bool bPlatformPlayingThisGame = false;

  // Whether the friend has a Redwood account. `Player` is only set if so.
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  bool bIsRedwoodPlayer = false;

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FRedwoodPlayer Player;
};

USTRUCT(BlueprintType)
struct FRedwoodListExternalFriendsOutput {
  GENERATED_BODY()

  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FString Error;

  // There can be friends together with an error, when only a part of the work
  // failed. For a friend with bIsRedwoodPlayer false it's then not known whether
  // they are a player.
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  TArray<FRedwoodExternalFriend> Friends;
};

typedef TDelegate<void(const FRedwoodListExternalFriendsOutput &)>
  FRedwoodListExternalFriendsOutputDelegate;

UDELEGATE()
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
  FRedwoodListExternalFriendsOutputDynamicDelegate,
  FRedwoodListExternalFriendsOutput,
  Data
);
