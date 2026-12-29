// Copyright Incanta LLC. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Types/RedwoodTypes.h"

#include "RedwoodEOSClientInterface.generated.h"

class URedwoodClientInterface;

UCLASS() class REDWOODEOS_API URedwoodEOSClientInterface : public UObject {
  GENERATED_BODY()

public:
  UFUNCTION(BlueprintCallable, Category = "Redwood|EOS")
  static bool LoginEOS_DevAuthTool(
    FString Endpoint = TEXT("localhost:6300"),
    FString CredentialName = TEXT("Context_1")
  );
  UFUNCTION(BlueprintCallable, Category = "Redwood|EOS")
  static bool LoginEOS_PromptAccountPortal();
  UFUNCTION(BlueprintCallable, Category = "Redwood|EOS")
  static bool LoginEOS_EpicGamesLauncher();

  static void LoginWithEOS(
    URedwoodClientInterface *ClientInterface,
    FRedwoodAuthUpdateDelegate OnUpdate
  );

  // Reads the player's Epic friends and finds out which of them are Redwood
  // players. The player must have logged in with LoginWithEOS. The EOS config
  // needs the FriendsList and Presence scopes. Right after the login to EOS,
  // friends can look offline until EOS has loaded their presence. If only
  // finding the players fails, the output has the friends and an error.
  static void ListEOSFriends(
    URedwoodClientInterface *ClientInterface,
    FRedwoodListExternalFriendsOutputDelegate OnOutput
  );
};
