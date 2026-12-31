// Copyright Incanta LLC. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Types/RedwoodTypes.h"

#include "RedwoodSteamClientInterface.generated.h"

class URedwoodClientInterface;

UCLASS() class REDWOODSTEAM_API URedwoodSteamClientInterface : public UObject {
  GENERATED_BODY()

public:
  static void LoginWithSteam(
    URedwoodClientInterface *ClientInterface,
    FRedwoodAuthUpdateDelegate OnUpdate
  );

  // Reads the player's Steam friends and finds out which of them are Redwood
  // players. The player must have logged in with LoginWithSteam. If only
  // finding the players fails, the output has the friends and an error.
  static void ListSteamFriends(
    URedwoodClientInterface *ClientInterface,
    FRedwoodListExternalFriendsOutputDelegate OnOutput
  );
};
