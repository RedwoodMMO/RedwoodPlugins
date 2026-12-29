// Copyright Incanta Games. All Rights Reserved.

#include "BlueprintAsync/RedwoodListSteamFriendsAsync.h"

#include "RedwoodSteamClientInterface.h"

URedwoodListSteamFriendsAsync *URedwoodListSteamFriendsAsync::ListSteamFriends(
  URedwoodClientGameSubsystem *Target, UObject *WorldContextObject
) {
  URedwoodListSteamFriendsAsync *Action =
    NewObject<URedwoodListSteamFriendsAsync>();
  Action->Target = Target;
  Action->RegisterWithGameInstance(WorldContextObject);

  return Action;
}

void URedwoodListSteamFriendsAsync::Activate() {
  URedwoodSteamClientInterface::ListSteamFriends(
    Target->GetClientInterface(),
    FRedwoodListExternalFriendsOutputDelegate::CreateWeakLambda(
      this,
      [this](const FRedwoodListExternalFriendsOutput &Output) {
        OnOutput.Broadcast(Output);
        SetReadyToDestroy();
      }
    )
  );
}
