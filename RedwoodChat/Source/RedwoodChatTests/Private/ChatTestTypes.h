// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "RedwoodChatClientSubsystem.h"

#include "ChatTestTypes.generated.h"

// Keeps the messages that a client received.
UCLASS()
class UChatTestEvents : public UObject {
  GENERATED_BODY()

public:
  TArray<FString> Messages;

  UFUNCTION()
  void HandleRoomChat(
    const FRedwoodChatRoomIdentity &Room,
    const FRedwoodChatIdentity &Sender,
    const FDateTime &Timestamp,
    const FString &Message,
    const FVector &Location
  ) {
    Messages.Add(Message);
  }
};
