// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Engine/NetConnection.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameSession.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"

#include "RedwoodCharacterComponent.h"
#include "RedwoodGameModeComponent.h"
#include "RedwoodPersistenceComponentInterface.h"
#include "RedwoodPlayerStateComponent.h"
#include "RedwoodSyncComponent.h"

#include "ServerFaultTestTypes.generated.h"

USTRUCT()
struct FServerTestZone {
  GENERATED_BODY()

  UPROPERTY()
  FString Text;
};

// A game's own component that saves something with the character.
UCLASS()
class UServerTestPersistence : public UActorComponent,
                               public IRedwoodPersistenceComponentInterface {
  GENERATED_BODY()

public:
  bool bDirty = false;
  FString Section = TEXT("progress");

  virtual bool AddPersistedData(TSharedPtr<FJsonObject> JsonObject, bool bForce)
    override {
    if (!bDirty && !bForce) {
      return false;
    }
    bDirty = false;
    const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("text"), TEXT("custom"));
    JsonObject->SetObjectField(Section, Data);
    return true;
  }
};

UCLASS()
class AServerTestPlayerState : public APlayerState {
  GENERATED_BODY()

public:
  AServerTestPlayerState(const FObjectInitializer &ObjectInitializer) :
    Super(ObjectInitializer) {
    Redwood =
      CreateDefaultSubobject<URedwoodPlayerStateComponent>(TEXT("Redwood"));
    Persistence =
      CreateDefaultSubobject<UServerTestPersistence>(TEXT("Persistence"));
  }

  UPROPERTY()
  URedwoodPlayerStateComponent *Redwood;

  UPROPERTY()
  UServerTestPersistence *Persistence;
};

USTRUCT()
struct FServerTestMetadata {
  GENERATED_BODY()

  UPROPERTY()
  int32 SchemaVersion = 0;

  UPROPERTY()
  FString Text;
};

// Keeps the character's data itself, as most games do.
UCLASS()
class AServerTestPawn : public APawn {
  GENERATED_BODY()

public:
  AServerTestPawn(const FObjectInitializer &ObjectInitializer) :
    Super(ObjectInitializer) {
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    Redwood =
      CreateDefaultSubobject<URedwoodCharacterComponent>(TEXT("Redwood"));
    Persistence =
      CreateDefaultSubobject<UServerTestPersistence>(TEXT("Persistence"));
    Persistence->Section = TEXT("abilitySystem");
  }

  UPROPERTY()
  URedwoodCharacterComponent *Redwood;

  UPROPERTY()
  UServerTestPersistence *Persistence;

  UPROPERTY()
  FServerTestMetadata Metadata;
};

// Sends nothing. It only has the state that the engine sets on a kick.
UCLASS(Transient)
class UServerTestConnection : public UNetConnection {
  GENERATED_BODY()

public:
  virtual void LowLevelSend(void *Data, int32 CountBits, FOutPacketTraits &Traits)
    override {}
};

UCLASS()
class AServerTestGameState : public AGameStateBase {
  GENERATED_BODY()

public:
  AServerTestGameState(const FObjectInitializer &ObjectInitializer) :
    Super(ObjectInitializer) {
    Zone = CreateDefaultSubobject<URedwoodSyncComponent>(TEXT("Zone"));
    Zone->RedwoodId = TEXT("zone");
    Zone->bPersistChanges = true;
  }

  UPROPERTY()
  URedwoodSyncComponent *Zone;

  UPROPERTY()
  FServerTestZone Data;
};

// Keeps who was kicked, because these players have no connection to close.
UCLASS()
class AServerTestSession : public AGameSession {
  GENERATED_BODY()

public:
  TArray<FString> Kicked;

  virtual bool KickPlayer(
    APlayerController *KickedPlayer, const FText &KickReason
  ) override {
    Kicked.Add(KickReason.ToString());
    return true;
  }
};

UCLASS()
class AServerTestGameMode : public AGameModeBase {
  GENERATED_BODY()

public:
  AServerTestGameMode(const FObjectInitializer &ObjectInitializer) :
    Super(ObjectInitializer) {
    Redwood =
      CreateDefaultSubobject<URedwoodGameModeComponent>(TEXT("Redwood"));
    Redwood->InitVariables(0.5f, 0.1f);
    PlayerStateClass = AServerTestPlayerState::StaticClass();
    GameStateClass = AServerTestGameState::StaticClass();
    GameSessionClass = AServerTestSession::StaticClass();
  }

  virtual void InitGame(
    const FString &MapName, const FString &Options, FString &ErrorMessage
  ) override {
    Super::InitGame(MapName, Options, ErrorMessage);
    Redwood->InitGame(MapName, Options, ErrorMessage);
  }

  UPROPERTY()
  URedwoodGameModeComponent *Redwood;
};
