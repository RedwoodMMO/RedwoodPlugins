// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintAsyncActionBase.h"

#include "RedwoodClientGameSubsystem.h"
#include "Types/RedwoodTypes.h"

#include "RedwoodListSteamFriendsAsync.generated.h"

UCLASS()
class REDWOODSTEAM_API URedwoodListSteamFriendsAsync
  : public UBlueprintAsyncActionBase {
  GENERATED_BODY()

public:
  virtual void Activate() override;

  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       DisplayName = "List Steam Friends",
       Category = "Redwood",
       WorldContext = "WorldContextObject")
  )
  static URedwoodListSteamFriendsAsync *ListSteamFriends(
    URedwoodClientGameSubsystem *Target, UObject *WorldContextObject
  );

  UPROPERTY(BlueprintAssignable)
  FRedwoodListExternalFriendsOutputDynamicDelegate OnOutput;

  UPROPERTY()
  URedwoodClientGameSubsystem *Target;
};
