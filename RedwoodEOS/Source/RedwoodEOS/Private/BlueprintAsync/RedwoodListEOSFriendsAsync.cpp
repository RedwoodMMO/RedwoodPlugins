// Copyright Incanta Games. All Rights Reserved.

#include "BlueprintAsync/RedwoodListEOSFriendsAsync.h"

#include "RedwoodEOSClientInterface.h"

URedwoodListEOSFriendsAsync *URedwoodListEOSFriendsAsync::ListEOSFriends(
  URedwoodClientGameSubsystem *Target, UObject *WorldContextObject
) {
  URedwoodListEOSFriendsAsync *Action =
    NewObject<URedwoodListEOSFriendsAsync>();
  Action->Target = Target;
  Action->RegisterWithGameInstance(WorldContextObject);

  return Action;
}

void URedwoodListEOSFriendsAsync::Activate() {
  URedwoodEOSClientInterface::ListEOSFriends(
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
