// Copyright Incanta Games. All Rights Reserved.

#include "RedwoodCharacterComponent.h"
#include "RedwoodCommonGameSubsystem.h"
#include "RedwoodModule.h"
#include "RedwoodPlayerStateComponent.h"

#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameSession.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "SIOJConvert.h"
#include "SIOJsonObject.h"

URedwoodCharacterComponent::URedwoodCharacterComponent(
  const FObjectInitializer &ObjectInitializer
) :
  Super(ObjectInitializer) {
  SetIsReplicatedByDefault(true);
}

void URedwoodCharacterComponent::GetLifetimeReplicatedProps(
  TArray<FLifetimeProperty> &OutLifetimeProps
) const {
  Super::GetLifetimeReplicatedProps(OutLifetimeProps);

#if WITH_PUSH_MODEL
  if (IS_PUSH_MODEL_ENABLED()) {
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;

    DOREPLIFETIME_WITH_PARAMS_FAST(
      URedwoodCharacterComponent, RedwoodPlayerId, Params
    );
    DOREPLIFETIME_WITH_PARAMS_FAST(
      URedwoodCharacterComponent, RedwoodPlayerNickname, Params
    );
    DOREPLIFETIME_WITH_PARAMS_FAST(
      URedwoodCharacterComponent, RedwoodNameTag, Params
    );

    FDoRepLifetimeParams OwnerOnlyParams;
    OwnerOnlyParams.bIsPushBased = true;
    OwnerOnlyParams.Condition = COND_OwnerOnly;
    DOREPLIFETIME_WITH_PARAMS_FAST(
      URedwoodCharacterComponent, bSelectedGuildValid, OwnerOnlyParams
    );
    DOREPLIFETIME_WITH_PARAMS_FAST(
      URedwoodCharacterComponent, SelectedGuild, OwnerOnlyParams
    );

    DOREPLIFETIME_WITH_PARAMS_FAST(
      URedwoodCharacterComponent, RedwoodCharacterId, Params
    );
    DOREPLIFETIME_WITH_PARAMS_FAST(
      URedwoodCharacterComponent, RedwoodCharacterName, Params
    );
    DOREPLIFETIME_WITH_PARAMS_FAST(
      URedwoodCharacterComponent, RedwoodPlayerUpdateCount, Params
    );
    DOREPLIFETIME_WITH_PARAMS_FAST(
      URedwoodCharacterComponent, RedwoodCharacterUpdateCount, Params
    );
  } else
#endif
  {
    DOREPLIFETIME(URedwoodCharacterComponent, RedwoodPlayerId);
    DOREPLIFETIME(URedwoodCharacterComponent, RedwoodPlayerNickname);
    DOREPLIFETIME(URedwoodCharacterComponent, RedwoodNameTag);
    DOREPLIFETIME_CONDITION(
      URedwoodCharacterComponent, bSelectedGuildValid, COND_OwnerOnly
    );
    DOREPLIFETIME_CONDITION(
      URedwoodCharacterComponent, SelectedGuild, COND_OwnerOnly
    );
    DOREPLIFETIME(URedwoodCharacterComponent, RedwoodCharacterId);
    DOREPLIFETIME(URedwoodCharacterComponent, RedwoodCharacterName);
    DOREPLIFETIME(URedwoodCharacterComponent, RedwoodPlayerUpdateCount);
    DOREPLIFETIME(URedwoodCharacterComponent, RedwoodCharacterUpdateCount);
  }
}

void URedwoodCharacterComponent::BeginPlay() {
  Super::BeginPlay();

  APawn *Pawn = Cast<APawn>(GetOwner());

  if (Pawn) {
    Pawn->ReceiveControllerChangedDelegate.AddUniqueDynamic(
      this, &URedwoodCharacterComponent::OnControllerChanged
    );
    AController *Controller = Pawn->GetController();
    if (IsValid(Controller) && IsValid(Controller->PlayerState)) {
      OnControllerChanged(Pawn, nullptr, Controller);
    }
  } else {
    APlayerState *PlayerState = Cast<APlayerState>(GetOwner());

    if (IsValid(PlayerState)) {
      URedwoodPlayerStateComponent *PlayerStateComponent =
        PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>();

      if (IsValid(PlayerStateComponent)) {
        PlayerStateComponent->OnRedwoodPlayerUpdated.AddUniqueDynamic(
          this, &URedwoodCharacterComponent::RedwoodPlayerStatePlayerUpdated
        );
        RedwoodPlayerStatePlayerUpdated();

        PlayerStateComponent->OnRedwoodCharacterUpdated.AddUniqueDynamic(
          this, &URedwoodCharacterComponent::RedwoodPlayerStateCharacterUpdated
        );
        RedwoodPlayerStateCharacterUpdated();
      } else {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT(
            "URedwoodCharacterComponent requires the owning APlayerState to have an attached URedwoodPlayerStateComponent"
          )
        );
      }
    } else {
      UE_LOG(
        LogRedwood,
        Error,
        TEXT(
          "URedwoodCharacterComponent must be used with APawn or APlayerState"
        )
      );
    }
  }
}

void URedwoodCharacterComponent::OnControllerChanged(
  APawn *Pawn, AController *OldController, AController *NewController
) {
  if (IsValid(NewController)) {
    URedwoodPlayerStateComponent *PlayerStateComponent =
      NewController->PlayerState
        ->FindComponentByClass<URedwoodPlayerStateComponent>();
    if (IsValid(PlayerStateComponent)) {
      PlayerStateComponent->OnRedwoodPlayerUpdated.AddUniqueDynamic(
        this, &URedwoodCharacterComponent::RedwoodPlayerStatePlayerUpdated
      );
      RedwoodPlayerStatePlayerUpdated();

      PlayerStateComponent->OnRedwoodCharacterUpdated.AddUniqueDynamic(
        this, &URedwoodCharacterComponent::RedwoodPlayerStateCharacterUpdated
      );
      RedwoodPlayerStateCharacterUpdated();
    }
  }
}

void URedwoodCharacterComponent::RedwoodPlayerStatePlayerUpdated() {
  // The source PlayerStateComponent->RedwoodPlayer struct is server-only and is
  // empty on clients. This function copies it into the replicated fields below,
  // so it must only run on the authority; clients receive the values via
  // replication and learn about the update via OnRep_RedwoodPlayerUpdated.
  // Running it on a client would overwrite the replicated fields with blanks.
  if (GetOwnerRole() != ROLE_Authority) {
    return;
  }

  APawn *Pawn = Cast<APawn>(GetOwner());
  AController *Controller = IsValid(Pawn) ? Pawn->GetController() : nullptr;
  APlayerState *PlayerState = IsValid(Controller)
    ? Cast<APlayerState>(Controller->PlayerState)
    : Cast<APlayerState>(GetOwner());

  URedwoodPlayerStateComponent *PlayerStateComponent = IsValid(PlayerState)
    ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
    : nullptr;

  if (IsValid(PlayerStateComponent)) {
    FRedwoodPlayerData PlayerData = PlayerStateComponent->RedwoodPlayer;

    RedwoodPlayerNickname = PlayerData.Nickname;
    RedwoodNameTag = PlayerData.bSelectedGuildValid
      ? PlayerData.SelectedGuild.Guild.Tag
      : FString();

    bSelectedGuildValid = PlayerData.bSelectedGuildValid;
    SelectedGuild = PlayerData.SelectedGuild;

    MARK_PROPERTY_DIRTY_FROM_NAME(
      URedwoodCharacterComponent, RedwoodPlayerNickname, this
    );
    MARK_PROPERTY_DIRTY_FROM_NAME(
      URedwoodCharacterComponent, RedwoodNameTag, this
    );
    MARK_PROPERTY_DIRTY_FROM_NAME(
      URedwoodCharacterComponent, bSelectedGuildValid, this
    );
    MARK_PROPERTY_DIRTY_FROM_NAME(
      URedwoodCharacterComponent, SelectedGuild, this
    );

    if (bUsePlayerData) {
      bool bErrored = false;
      bool bDirty = URedwoodCommonGameSubsystem::DeserializeBackendData(
        bStoreDataInActor ? (UObject *)Pawn : (UObject *)this,
        PlayerData.Data,
        *PlayerDataVariableName,
        LatestPlayerDataSchemaVersion,
        bErrored
      );

      if (bErrored) {
        // kick the player as they're not compatible with the server
        APlayerController *PlayerController =
          PlayerState->GetPlayerController();

        if (IsValid(PlayerController)) {
          AGameModeBase *GameMode = UGameplayStatics::GetGameMode(PlayerState);
          if (IsValid(GameMode) && GameMode->GameSession) {
            GameMode->GameSession->KickPlayer(
              PlayerController,
              FText::FromString(TEXT("Could not load player character data"))
            );
          }
        }
      }

      if (bDirty) {
        MarkPlayerDataDirty();
      }
    }

    FString FormatPlayerNameFunctionName = TEXT("FormatPlayerName");
    UFunction *FormatPlayerNameFunction =
      GetOwner()->GetClass()->FindFunctionByName(*FormatPlayerNameFunctionName);
    FString *CustomPlayerName = nullptr;

    if (FormatPlayerNameFunction) {
      // Ensure the function is valid and has the correct signature
      if (
        !FormatPlayerNameFunction->IsValidLowLevel() ||
        FormatPlayerNameFunction->NumParms != 1 ||
        !FormatPlayerNameFunction->ReturnValueOffset
      ) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT(
            "Function %s in %s has an invalid signature, using default player name."
          ),
          *FormatPlayerNameFunctionName,
          *GetOwner()->GetName()
        );
      } else {
        // Allocate memory for the parameters
        void *Params = FMemory::Malloc(FormatPlayerNameFunction->ParmsSize);
        FMemory::Memzero(Params, FormatPlayerNameFunction->ParmsSize);

        FProperty *FunctionStructProp = FormatPlayerNameFunction->PropertyLink;
        FProperty *FunctionObjectProp = FunctionStructProp->PropertyLinkNext;

        // Call the function
        GetOwner()->ProcessEvent(FormatPlayerNameFunction, Params);

        // Retrieve the return value
        void *ReturnValue =
          (void
             *)((SIZE_T)Params + FormatPlayerNameFunction->ReturnValueOffset);

        // Copy the return value to CustomPlayerName
        CustomPlayerName = (FString *)ReturnValue;

        // Clean up
        FMemory::Free(Params);
      }
    }

    FString DefaultPlayerName = RedwoodNameTag.IsEmpty()
      ? PlayerData.Nickname
      : FString::Printf(TEXT("[%s] %s"), *RedwoodNameTag, *PlayerData.Nickname);

    PlayerState->SetPlayerName(
      CustomPlayerName == nullptr ? DefaultPlayerName : *CustomPlayerName
    );

    // Broadcast locally on the server, then bump the replicated counter so the
    // notify fires on clients once the updated fields have been applied.
    OnRedwoodPlayerUpdated.Broadcast();
    RedwoodPlayerUpdateCount++;
    MARK_PROPERTY_DIRTY_FROM_NAME(
      URedwoodCharacterComponent, RedwoodPlayerUpdateCount, this
    );
  }
}

void URedwoodCharacterComponent::OnRep_RedwoodPlayerUpdated() {
  OnRedwoodPlayerUpdated.Broadcast();
}

void URedwoodCharacterComponent::RedwoodPlayerStateCharacterUpdated() {
  // The source PlayerStateComponent->RedwoodCharacter struct is server-only and
  // is empty on clients. This function copies it into the replicated fields
  // below, so it must only run on the authority; clients receive the values via
  // replication and learn about the update via OnRep_RedwoodCharacterUpdated.
  // Running it on a client would overwrite the replicated fields (including
  // RedwoodCharacterId) with blanks.
  if (GetOwnerRole() != ROLE_Authority) {
    return;
  }

  APawn *Pawn = Cast<APawn>(GetOwner());
  AController *Controller = IsValid(Pawn) ? Pawn->GetController() : nullptr;
  APlayerState *PlayerState = IsValid(Controller)
    ? Cast<APlayerState>(Controller->PlayerState)
    : Cast<APlayerState>(GetOwner());

  URedwoodPlayerStateComponent *PlayerStateComponent = IsValid(PlayerState)
    ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
    : nullptr;

  if (IsValid(PlayerStateComponent)) {
    FRedwoodCharacterBackend RedwoodCharacterBackend =
      PlayerStateComponent->RedwoodCharacter;

    RedwoodPlayerId = RedwoodCharacterBackend.PlayerId;
    RedwoodCharacterId = RedwoodCharacterBackend.Id;
    RedwoodCharacterName = RedwoodCharacterBackend.Name;

    // Until everything is loaded, because a failure kicks the player right away
    bCharacterLoaded = false;
    bool bFailed = false;

    MARK_PROPERTY_DIRTY_FROM_NAME(
      URedwoodCharacterComponent, RedwoodPlayerId, this
    );
    MARK_PROPERTY_DIRTY_FROM_NAME(
      URedwoodCharacterComponent, RedwoodCharacterId, this
    );
    MARK_PROPERTY_DIRTY_FROM_NAME(
      URedwoodCharacterComponent, RedwoodCharacterName, this
    );

    if (bUseCharacterCreatorData) {
      bool bErrored = false;
      bool bDirty = URedwoodCommonGameSubsystem::DeserializeBackendData(
        bStoreDataInActor ? (UObject *)Pawn : (UObject *)this,
        RedwoodCharacterBackend.CharacterCreatorData,
        *CharacterCreatorDataVariableName,
        LatestCharacterCreatorDataSchemaVersion,
        bErrored
      );

      if (bErrored) {
        bFailed = true;

        // kick the player as they're not compatible with the server
        APlayerController *PlayerController =
          PlayerState->GetPlayerController();

        if (IsValid(PlayerController)) {
          AGameModeBase *GameMode = UGameplayStatics::GetGameMode(PlayerState);
          if (IsValid(GameMode) && GameMode->GameSession) {
            GameMode->GameSession->KickPlayer(
              PlayerController,
              FText::FromString(TEXT("Could not load player character data"))
            );
          }
        }
      }

      if (bDirty) {
        MarkCharacterCreatorDataDirty();
      }
    }

    if (bUseMetadata) {
      bool bErrored = false;
      bool bDirty = URedwoodCommonGameSubsystem::DeserializeBackendData(
        bStoreDataInActor ? (UObject *)Pawn : (UObject *)this,
        RedwoodCharacterBackend.Metadata,
        *MetadataVariableName,
        LatestMetadataSchemaVersion,
        bErrored
      );

      if (bErrored) {
        bFailed = true;

        // kick the player as they're not compatible with the server
        APlayerController *PlayerController =
          PlayerState->GetPlayerController();

        if (IsValid(PlayerController)) {
          AGameModeBase *GameMode = UGameplayStatics::GetGameMode(PlayerState);
          if (IsValid(GameMode) && GameMode->GameSession) {
            GameMode->GameSession->KickPlayer(
              PlayerController,
              FText::FromString(TEXT("Could not load player character data"))
            );
          }
        }
      }

      if (bDirty) {
        MarkMetadataDirty();
      }
    }

    if (bUseEquippedInventory) {
      bool bErrored = false;
      bool bDirty = URedwoodCommonGameSubsystem::DeserializeBackendData(
        bStoreDataInActor ? (UObject *)Pawn : (UObject *)this,
        RedwoodCharacterBackend.EquippedInventory,
        *EquippedInventoryVariableName,
        LatestEquippedInventorySchemaVersion,
        bErrored
      );

      if (bErrored) {
        bFailed = true;

        // kick the player as they're not compatible with the server
        APlayerController *PlayerController =
          PlayerState->GetPlayerController();

        if (IsValid(PlayerController)) {
          AGameModeBase *GameMode = UGameplayStatics::GetGameMode(PlayerState);
          if (IsValid(GameMode) && GameMode->GameSession) {
            GameMode->GameSession->KickPlayer(
              PlayerController,
              FText::FromString(TEXT("Could not load player character data"))
            );
          }
        }
      }

      if (bDirty) {
        MarkEquippedInventoryDirty();
      }
    }

    if (bUseNonequippedInventory) {
      bool bErrored = false;
      bool bDirty = URedwoodCommonGameSubsystem::DeserializeBackendData(
        bStoreDataInActor ? (UObject *)Pawn : (UObject *)this,
        RedwoodCharacterBackend.NonequippedInventory,
        *NonequippedInventoryVariableName,
        LatestNonequippedInventorySchemaVersion,
        bErrored
      );

      if (bErrored) {
        bFailed = true;

        // kick the player as they're not compatible with the server
        APlayerController *PlayerController =
          PlayerState->GetPlayerController();

        if (IsValid(PlayerController)) {
          AGameModeBase *GameMode = UGameplayStatics::GetGameMode(PlayerState);
          if (IsValid(GameMode) && GameMode->GameSession) {
            GameMode->GameSession->KickPlayer(
              PlayerController,
              FText::FromString(TEXT("Could not load player character data"))
            );
          }
        }
      }

      if (bDirty) {
        MarkNonequippedInventoryDirty();
      }
    }

    if (bUseProgress) {
      bool bErrored = false;
      bool bDirty = URedwoodCommonGameSubsystem::DeserializeBackendData(
        bStoreDataInActor ? (UObject *)Pawn : (UObject *)this,
        RedwoodCharacterBackend.Progress,
        *ProgressVariableName,
        LatestProgressSchemaVersion,
        bErrored
      );

      if (bErrored) {
        bFailed = true;

        // kick the player as they're not compatible with the server
        APlayerController *PlayerController =
          PlayerState->GetPlayerController();

        if (IsValid(PlayerController)) {
          AGameModeBase *GameMode = UGameplayStatics::GetGameMode(PlayerState);
          if (IsValid(GameMode) && GameMode->GameSession) {
            GameMode->GameSession->KickPlayer(
              PlayerController,
              FText::FromString(TEXT("Could not load player character data"))
            );
          }
        }
      }

      if (bDirty) {
        MarkProgressDirty();
      }
    }

    if (bUseData) {
      bool bErrored = false;
      bool bDirty = URedwoodCommonGameSubsystem::DeserializeBackendData(
        bStoreDataInActor ? (UObject *)Pawn : (UObject *)this,
        RedwoodCharacterBackend.Data,
        *DataVariableName,
        LatestDataSchemaVersion,
        bErrored
      );

      if (bErrored) {
        bFailed = true;

        // kick the player as they're not compatible with the server
        APlayerController *PlayerController =
          PlayerState->GetPlayerController();

        if (IsValid(PlayerController)) {
          AGameModeBase *GameMode = UGameplayStatics::GetGameMode(PlayerState);
          if (IsValid(GameMode) && GameMode->GameSession) {
            GameMode->GameSession->KickPlayer(
              PlayerController,
              FText::FromString(TEXT("Could not load player character data"))
            );
          }
        }
      }

      if (bDirty) {
        MarkDataDirty();
      }
    }

    if (bUseAbilitySystem) {
      bool bErrored = false;
      bool bDirty = URedwoodCommonGameSubsystem::DeserializeBackendData(
        bStoreDataInActor ? (UObject *)Pawn : (UObject *)this,
        RedwoodCharacterBackend.AbilitySystem,
        *AbilitySystemVariableName,
        LatestAbilitySystemSchemaVersion,
        bErrored
      );

      if (bErrored) {
        bFailed = true;

        // kick the player as they're not compatible with the server
        APlayerController *PlayerController =
          PlayerState->GetPlayerController();

        if (IsValid(PlayerController)) {
          AGameModeBase *GameMode = UGameplayStatics::GetGameMode(PlayerState);
          if (IsValid(GameMode) && GameMode->GameSession) {
            GameMode->GameSession->KickPlayer(
              PlayerController,
              FText::FromString(TEXT("Could not load player character data"))
            );
          }
        }
      }

      if (bDirty) {
        MarkAbilitySystemDirty();
      }
    }

    bCharacterLoaded = !bFailed;

    // Broadcast locally on the server, then bump the replicated counter so the
    // notify fires on clients once the updated fields have been applied.
    OnRedwoodCharacterUpdated.Broadcast();
    RedwoodCharacterUpdateCount++;
    MARK_PROPERTY_DIRTY_FROM_NAME(
      URedwoodCharacterComponent, RedwoodCharacterUpdateCount, this
    );
  }
}

void URedwoodCharacterComponent::OnRep_RedwoodCharacterUpdated() {
  OnRedwoodCharacterUpdated.Broadcast();
}

bool URedwoodCharacterComponent::ReloadCharacterColumn(const FString &Section) {
  if (GetOwnerRole() != ROLE_Authority) {
    return false;
  }

  APawn *Pawn = Cast<APawn>(GetOwner());
  AController *Controller = IsValid(Pawn) ? Pawn->GetController() : nullptr;
  APlayerState *PlayerState = IsValid(Controller)
    ? Cast<APlayerState>(Controller->PlayerState)
    : Cast<APlayerState>(GetOwner());
  URedwoodPlayerStateComponent *PlayerStateComponent = IsValid(PlayerState)
    ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
    : nullptr;
  if (!IsValid(PlayerStateComponent)) {
    return false;
  }

  const FRedwoodCharacterBackend &Character =
    PlayerStateComponent->RedwoodCharacter;

  bool bUse = false;
  USIOJsonObject *Value = nullptr;
  const FString *VariableName = nullptr;
  int32 Version = 0;
  TFunction<void()> MarkDirty;

  if (Section == TEXT("metadata")) {
    bUse = bUseMetadata;
    Value = Character.Metadata;
    VariableName = &MetadataVariableName;
    Version = LatestMetadataSchemaVersion;
    MarkDirty = [this]() { MarkMetadataDirty(); };
  } else if (Section == TEXT("equippedInventory")) {
    bUse = bUseEquippedInventory;
    Value = Character.EquippedInventory;
    VariableName = &EquippedInventoryVariableName;
    Version = LatestEquippedInventorySchemaVersion;
    MarkDirty = [this]() { MarkEquippedInventoryDirty(); };
  } else if (Section == TEXT("nonequippedInventory")) {
    bUse = bUseNonequippedInventory;
    Value = Character.NonequippedInventory;
    VariableName = &NonequippedInventoryVariableName;
    Version = LatestNonequippedInventorySchemaVersion;
    MarkDirty = [this]() { MarkNonequippedInventoryDirty(); };
  } else if (Section == TEXT("progress")) {
    bUse = bUseProgress;
    Value = Character.Progress;
    VariableName = &ProgressVariableName;
    Version = LatestProgressSchemaVersion;
    MarkDirty = [this]() { MarkProgressDirty(); };
  } else if (Section == TEXT("data")) {
    bUse = bUseData;
    Value = Character.Data;
    VariableName = &DataVariableName;
    Version = LatestDataSchemaVersion;
    MarkDirty = [this]() { MarkDataDirty(); };
  }

  if (!bUse || VariableName == nullptr) {
    return false;
  }

  bool bErrored = false;
  URedwoodCommonGameSubsystem::DeserializeBackendData(
    bStoreDataInActor ? (UObject *)Pawn : (UObject *)this,
    Value,
    **VariableName,
    Version,
    bErrored
  );
  if (bErrored) {
    return false;
  }

  // Saved with the op's acknowledgement.
  MarkDirty();
  return true;
}
