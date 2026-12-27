// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "RedwoodClientInterface.h"

#include "ClientReconnectTestTypes.generated.h"

// Counts the connection events of a client.
UCLASS()
class UReconnectTestEvents : public UObject {
  GENERATED_BODY()

public:
  void Bind(URedwoodClientInterface *Redwood) {
    Redwood->OnDirectorConnectionLost.AddDynamic(
      this, &UReconnectTestEvents::HandleDirectorLost
    );
    Redwood->OnDirectorConnectionReestablished.AddDynamic(
      this, &UReconnectTestEvents::HandleDirectorBack
    );
    Redwood->OnDirectorAuthFailed.AddDynamic(
      this, &UReconnectTestEvents::HandleRefused
    );
    Redwood->OnRealmConnectionReestablished.AddDynamic(
      this, &UReconnectTestEvents::HandleRealmBack
    );
    Redwood->OnRealmAuthFailed.AddDynamic(
      this, &UReconnectTestEvents::HandleRefused
    );
  }

  int32 DirectorLost = 0;
  int32 DirectorBack = 0;
  int32 RealmBack = 0;
  int32 Refused = 0;

  UFUNCTION()
  void HandleDirectorLost() {
    DirectorLost++;
  }
  UFUNCTION()
  void HandleDirectorBack() {
    DirectorBack++;
  }
  UFUNCTION()
  void HandleRealmBack() {
    RealmBack++;
  }
  UFUNCTION()
  void HandleRefused(FString Message) {
    Refused++;
  }
};
