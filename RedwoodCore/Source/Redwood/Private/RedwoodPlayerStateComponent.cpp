// Copyright Incanta LLC. All rights reserved.

#include "RedwoodPlayerStateComponent.h"
#include "RedwoodModule.h"
#include "RedwoodServerGameSubsystem.h"
#include "RedwoodZoneSpawn.h"

#include "Engine/ChildConnection.h"
#include "Engine/NetConnection.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CoreDelegates.h"
#include "Net/OnlineEngineInterface.h"
#include "Net/UnrealNetwork.h"

URedwoodPlayerStateComponent::URedwoodPlayerStateComponent(
  const FObjectInitializer &ObjectInitializer
) :
  Super(ObjectInitializer) {

  PrimaryComponentTick.bCanEverTick = true;
  SetIsReplicatedByDefault(true);

  OwnerPlayerState = Cast<APlayerState>(GetOwner());
  if (!OwnerPlayerState.IsValid()) {
    if (IsValid(GetOwner())) {
      UE_LOG(
        LogRedwood,
        Error,
        TEXT(
          "RedwoodPlayerStateComponent requires a PlayerState owner, but attached to %s."
        ),
        *GetOwner()->GetName()
      );
    }

    return;
  }

  OwnerPlayerState->PrimaryActorTick.bCanEverTick = true;
}

void URedwoodPlayerStateComponent::GetLifetimeReplicatedProps(
  TArray<FLifetimeProperty> &OutLifetimeProps
) const {
  Super::GetLifetimeReplicatedProps(OutLifetimeProps);

  DOREPLIFETIME(URedwoodPlayerStateComponent, PartyId);
}

void URedwoodPlayerStateComponent::BeginPlay() {
  Super::BeginPlay();

  APlayerState *PlayerState = Cast<APlayerState>(GetOwner());
  if (IsValid(PlayerState) && PlayerState->HasAuthority()) {
    PlayerState->OnPawnSet.AddUniqueDynamic(
      this, &URedwoodPlayerStateComponent::HandlePawnSet
    );
  }
}

void URedwoodPlayerStateComponent::HandlePawnSet(
  APlayerState *Player, APawn *NewPawn, APawn *OldPawn
) {
  DropLastPawnSave();

  UWorld *World = GetWorld();
  if (!IsValid(World) || !IsValid(OldPawn) || NewPawn != nullptr) {
    return;
  }

  // The engine tells us before it takes the controller from the pawn. A kick
  // destroys the pawn first, and a closed connection destroys the controller
  // first. A pawn that is only swapped (a vehicle, for example) is neither.
  AController *Controller = OldPawn->GetController();
  if (
    !OldPawn->IsActorBeingDestroyed() &&
    !(IsValid(Controller) && Controller->IsActorBeingDestroyed())
  ) {
    return;
  }

  UGameInstance *GameInstance = World->GetGameInstance();
  URedwoodServerGameSubsystem *ServerSubsystem = IsValid(GameInstance)
    ? GameInstance->GetSubsystem<URedwoodServerGameSubsystem>()
    : nullptr;
  if (IsValid(ServerSubsystem)) {
    ServerSubsystem->CreateLastPawnSave(Player, OldPawn);
  }
  if (LastPawnSave.IsValid()) {
    EndFrameHandle = FCoreDelegates::OnEndFrame.AddUObject(
      this, &URedwoodPlayerStateComponent::HandleEndFrame
    );
  }
}

void URedwoodPlayerStateComponent::HandleEndFrame() {
  SettleLastPawnSave();
}

void URedwoodPlayerStateComponent::DropLastPawnSave() {
  LastPawnSave.Reset();
  LastPawnCustomSave.Reset();
  LastPawnCharacter = FRedwoodCharacterBackend();
  if (EndFrameHandle.IsValid()) {
    FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
    EndFrameHandle.Reset();
  }
}

void URedwoodPlayerStateComponent::SettleLastPawnSave(bool bLeft) {
  if (!EndFrameHandle.IsValid()) {
    // There is none, or it is settled
    return;
  }
  if (!bLeft && !IsConnectionClosing()) {
    DropLastPawnSave();
    return;
  }

  FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
  EndFrameHandle.Reset();

  // Until the logout, changes to the character (a character op, for example)
  // are made on top of what the pawn had. A dirty player state wins, as it does
  // with a pawn.
  if (!IsCharacterDataDirty()) {
    RedwoodCharacter = LastPawnCharacter;
  }
  LastPawnCharacter = FRedwoodCharacterBackend();
}

bool URedwoodPlayerStateComponent::IsConnectionClosing() const {
  const APlayerState *PlayerState = Cast<APlayerState>(GetOwner());
  const APlayerController *PlayerController = IsValid(PlayerState)
    ? Cast<APlayerController>(PlayerState->GetOwner())
    : nullptr;
  if (!IsValid(PlayerController)) {
    return false;
  }
  if (PlayerController->IsActorBeingDestroyed()) {
    return true;
  }

  const auto IsClosing = [](const UNetConnection *Connection) {
    return Connection &&
      (Connection->bPendingDestroy ||
       Connection->GetConnectionState() == USOCK_Closed);
  };
  UNetConnection *Connection = Cast<UNetConnection>(PlayerController->Player);
  // Split screen: the other players of a client close with its connection
  const UChildConnection *Child = Cast<UChildConnection>(Connection);
  return IsClosing(Connection) || (Child && IsClosing(Child->Parent));
}

void URedwoodPlayerStateComponent::TickComponent(
  float DeltaTime,
  enum ELevelTick TickType,
  FActorComponentTickFunction *ThisTickFunction
) {
  Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

  if (bFollowPawn) {
    UWorld *World = GetWorld();

    if (
      IsValid(World) &&
      (
        World->GetNetMode() == ENetMode::NM_DedicatedServer ||
        World->GetNetMode() == ENetMode::NM_ListenServer ||
        World->GetNetMode() == ENetMode::NM_Standalone
      )
    ) {
      if (APlayerState *PlayerState = OwnerPlayerState.Get()) {
        APawn *Pawn = PlayerState->GetPawn();
        AActor *PlayerStateActor = Cast<AActor>(PlayerState);
        if (IsValid(Pawn)) {
          PlayerStateActor->SetActorLocation(Pawn->GetActorLocation());
          PlayerStateActor->SetActorRotation(Pawn->GetActorRotation());
        }
      }
    }
  }
}

void URedwoodPlayerStateComponent::SetClientReady_Implementation() {
  if (AActor *Owner = GetOwner()) {
    if (Owner->GetLocalRole() == ROLE_Authority) {
      bClientReady = true;
    }
  }
}

bool URedwoodPlayerStateComponent::SetClientReady_Validate() {
  return true;
}

void URedwoodPlayerStateComponent::SetServerReady() {
  if (AActor *Owner = GetOwner()) {
    if (Owner->GetLocalRole() == ROLE_Authority) {
      bServerReady = true;
    }
  }
}

void URedwoodPlayerStateComponent::InitTransferring() {
  bTransferring = true;

  // Notify the owning client. The Client RPC routes through the
  // PlayerState's owning controller's net connection, so only the
  // player being transferred receives it. On a standalone/listen host
  // the implementation runs locally and broadcasts directly.
  Client_OnTransferring();
}

void URedwoodPlayerStateComponent::Client_OnTransferring_Implementation() {
  OnTransferring.Broadcast();
}

void URedwoodPlayerStateComponent::SetRedwoodPlayer(
  FRedwoodPlayerData InRedwoodPlayer
) {
  RedwoodPlayer = InRedwoodPlayer;

  OnRedwoodPlayerUpdated.Broadcast();
}

void URedwoodPlayerStateComponent::SetRedwoodCharacter(
  FRedwoodCharacterBackend InRedwoodCharacter
) {
  RedwoodCharacter = InRedwoodCharacter;

  if (APlayerState *PlayerState = OwnerPlayerState.Get()) {
    FUniqueNetIdWrapper UniqueNetIdWrapper =
      UOnlineEngineInterface::Get()->CreateUniquePlayerIdWrapper(
        RedwoodCharacter.PlayerId + TEXT(":") + RedwoodCharacter.Id,
        FName(TEXT("RedwoodMMO"))
      );
    FUniqueNetIdRepl NetUniqueId(UniqueNetIdWrapper.GetUniqueNetId());

    PlayerState->SetUniqueId(NetUniqueId);
  }

  OnRedwoodCharacterUpdated.Broadcast();
}

void URedwoodPlayerStateComponent::SetPartyId(const FString &InPartyId) {
  if (AActor *Owner = GetOwner()) {
    if (Owner->GetLocalRole() == ROLE_Authority && PartyId != InPartyId) {
      PartyId = InPartyId;
      OnPartyIdChanged.Broadcast();
    }
  }
}

void URedwoodPlayerStateComponent::OnRep_PartyId() {
  OnPartyIdChanged.Broadcast();
}

TArray<URedwoodPlayerStateComponent *>
URedwoodPlayerStateComponent::GetPartyMemberPlayerStateComponents(
  bool bExcludeSelf
) const {
  TArray<URedwoodPlayerStateComponent *> Result;

  UWorld *World = GetWorld();
  AGameStateBase *GameState =
    IsValid(World) ? World->GetGameState() : nullptr;

  if (!IsValid(GameState)) {
    return Result;
  }

  for (APlayerState *PlayerState : GameState->PlayerArray) {
    if (!IsValid(PlayerState)) {
      continue;
    }

    URedwoodPlayerStateComponent *PlayerStateComponent =
      PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>();

    if (!IsValid(PlayerStateComponent)) {
      continue;
    }

    if (PlayerStateComponent == this) {
      if (!bExcludeSelf) {
        Result.Add(PlayerStateComponent);
      }
      continue;
    }

    if (!PartyId.IsEmpty() && PlayerStateComponent->PartyId == PartyId) {
      Result.Add(PlayerStateComponent);
    }
  }

  return Result;
}

bool URedwoodPlayerStateComponent::GetSpawnData(
  FTransform &Transform, FRotator &ControlRotation
) {
  if (RedwoodCharacter.RedwoodData != nullptr && RedwoodCharacter.RedwoodData->IsValid()) {
    URedwoodServerGameSubsystem *RedwoodServerGameSubsystem =
      GetWorld()->GetGameInstance()->GetSubsystem<URedwoodServerGameSubsystem>(
      );

    if (!RedwoodServerGameSubsystem) {
      return false;
    }

    USIOJsonObject *LastLocation;
    if (RedwoodCharacter.RedwoodData->TryGetObjectField(
          TEXT("lastLocation"), LastLocation
        )) {
      FString LastZoneName = LastLocation->GetStringField(TEXT("zoneName"));

      if (LastZoneName != RedwoodServerGameSubsystem->ZoneName) {
        return false;
      }

      FString LastSpawnName;
      if (LastLocation->TryGetStringField(TEXT("spawnName"), LastSpawnName)) {
        TArray<AActor *> ZoneSpawns;
        UGameplayStatics::GetAllActorsOfClass(
          GetWorld(), ARedwoodZoneSpawn::StaticClass(), ZoneSpawns
        );

        TArray<ARedwoodZoneSpawn *> RedwoodZoneSpawns;
        for (AActor *ZoneSpawn : ZoneSpawns) {
          ARedwoodZoneSpawn *RedwoodZoneSpawn =
            Cast<ARedwoodZoneSpawn>(ZoneSpawn);
          if (IsValid(RedwoodZoneSpawn)) {
            if (RedwoodZoneSpawn->ZoneName == RedwoodServerGameSubsystem->ZoneName && RedwoodZoneSpawn->SpawnName == LastSpawnName) {
              FTransform SpawnTransform = RedwoodZoneSpawn->GetSpawnTransform();
              Transform.SetLocation(SpawnTransform.GetLocation());
              Transform.SetRotation(SpawnTransform.GetRotation());
              Transform.SetScale3D(SpawnTransform.GetScale3D());

              FRotator SpawnRotation = SpawnTransform.GetRotation().Rotator();
              ControlRotation.SetComponentForAxis(
                EAxis::X, SpawnRotation.GetComponentForAxis(EAxis::X)
              );
              ControlRotation.SetComponentForAxis(
                EAxis::Y, SpawnRotation.GetComponentForAxis(EAxis::Y)
              );
              ControlRotation.SetComponentForAxis(
                EAxis::Z, SpawnRotation.GetComponentForAxis(EAxis::Z)
              );
              return true;
            }
          }
        }

        FString NotificationText = FString::Printf(
          TEXT(
            "Player had a lastLocation with spawnName %s, but no matching ARedwoodZoneSpawn could be found."
          ),
          *LastSpawnName
        );

        FRedwoodModule::ShowNotification(NotificationText);

        return false;
      }

      USIOJsonObject *LastTransform;

      if (LastLocation->TryGetObjectField(TEXT("transform"), LastTransform)) {
        USIOJsonObject *Location;
        if (!LastTransform->TryGetObjectField(TEXT("location"), Location)) {
          UE_LOG(
            LogRedwood,
            Error,
            TEXT("Invalid lastTransform (no location object field)")
          );

          FString NotificationText = FString::Printf(TEXT(
            "Player had a lastLocation with transform but with no location object field"
          ));

          FRedwoodModule::ShowNotification(NotificationText);

          return false;
        }

        USIOJsonObject *Rotation;
        if (!LastTransform->TryGetObjectField(TEXT("rotation"), Rotation)) {
          UE_LOG(
            LogRedwood,
            Error,
            TEXT("Invalid lastTransform (no rotation object field)")
          );

          FString NotificationText = FString::Printf(TEXT(
            "Player had a lastLocation with transform but with no rotation object field"
          ));

          FRedwoodModule::ShowNotification(NotificationText);

          return false;
        }

        float LocX = Location->GetNumberField(TEXT("x"));
        float LocY = Location->GetNumberField(TEXT("y"));
        float LocZ = Location->GetNumberField(TEXT("z"));

        float RotX = Rotation->GetNumberField(TEXT("x"));
        float RotY = Rotation->GetNumberField(TEXT("y"));
        float RotZ = Rotation->GetNumberField(TEXT("z"));

        Transform =
          FTransform(FRotator(RotY, RotZ, RotX), FVector(LocX, LocY, LocZ));

        USIOJsonObject *ControlRotationObject;
        if (!LastTransform->TryGetObjectField(
              TEXT("controlRotation"), ControlRotationObject
            )) {
          UE_LOG(
            LogRedwood,
            Error,
            TEXT("Invalid lastTransform (no controlRotation object field)")
          );

          FString NotificationText = FString::Printf(TEXT(
            "Player had a lastLocation with transform but with no controlRotation object field"
          ));

          FRedwoodModule::ShowNotification(NotificationText);

          return false;
        }

        float Roll = ControlRotationObject->GetNumberField(TEXT("x"));
        float Pitch = ControlRotationObject->GetNumberField(TEXT("y"));
        float Yaw = ControlRotationObject->GetNumberField(TEXT("z"));

        ControlRotation = FRotator(Pitch, Yaw, Roll);

        return true;
      }
    }
  }

  return false;
}
