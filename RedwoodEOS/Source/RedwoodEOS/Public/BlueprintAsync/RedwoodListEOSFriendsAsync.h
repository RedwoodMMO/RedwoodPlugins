// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintAsyncActionBase.h"

#include "RedwoodClientGameSubsystem.h"
#include "Types/RedwoodTypes.h"

#include "RedwoodListEOSFriendsAsync.generated.h"

UCLASS()
class REDWOODEOS_API URedwoodListEOSFriendsAsync
  : public UBlueprintAsyncActionBase {
  GENERATED_BODY()

public:
  virtual void Activate() override;

  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       DisplayName = "List EOS Friends",
       Category = "Redwood|EOS",
       WorldContext = "WorldContextObject")
  )
  static URedwoodListEOSFriendsAsync *ListEOSFriends(
    URedwoodClientGameSubsystem *Target, UObject *WorldContextObject
  );

  UPROPERTY(BlueprintAssignable)
  FRedwoodListExternalFriendsOutputDynamicDelegate OnOutput;

  UPROPERTY()
  URedwoodClientGameSubsystem *Target;
};
