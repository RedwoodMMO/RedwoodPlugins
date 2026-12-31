// Copyright Incanta Games. All Rights Reserved.

#include "RedwoodServerGameSubsystem.h"
#include "Plugins/RedwoodServerPlugins.h"
#include "RedwoodCharacterComponent.h"
#include "RedwoodClientExecCommand.h"
#include "RedwoodCommonGameSubsystem.h"
#include "RedwoodGameModeAsset.h"
#include "RedwoodGameplayTags.h"
#include "RedwoodMapAsset.h"
#include "RedwoodPersistenceComponentInterface.h"
#include "RedwoodPlayerStateComponent.h"
#include "RedwoodSettings.h"
#include "RedwoodSyncComponent.h"
#include "RedwoodSyncItemAsset.h"
#include "Types/RedwoodTypesSync.h"

#if WITH_EDITOR
  #include "RedwoodEditorSettings.h"
#endif

#include "Engine/AssetManager.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameSession.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/GameplayMessageSubsystem.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "JsonObjectConverter.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetStringLibrary.h"

#include "SIOJsonValue.h"
#include "SocketIOClient.h"

void URedwoodServerGameSubsystem::Initialize(
  FSubsystemCollectionBase &Collection
) {
  Super::Initialize(Collection);

  UWorld *World = GetWorld();

  if (IsValid(World) &&
      (World->GetNetMode() == ENetMode::NM_DedicatedServer ||
       World->GetNetMode() == ENetMode::NM_ListenServer)) {
    UE_LOG(
      LogRedwood,
      Log,
      TEXT("Initializing RedwoodServerGameSubsystem for server")
    );

    FPrimaryAssetType GameModeAssetType =
      URedwoodGameModeAsset::StaticClass()->GetFName();
    FPrimaryAssetType MapAssetType =
      URedwoodMapAsset::StaticClass()->GetFName();

    UAssetManager &AssetManager = UAssetManager::Get();

    UE_LOG(
      LogRedwood,
      Log,
      TEXT("Waiting for RedwoodGameModeAsset amd RedwoodMapAsset to load")
    );

    // Load Redwood GameMode and Map assets so we can know which underlying GameMode and Map to load later
    TSharedPtr<FStreamableHandle> HandleModes =
      AssetManager.LoadPrimaryAssetsWithType(GameModeAssetType);
    TSharedPtr<FStreamableHandle> HandleMaps =
      AssetManager.LoadPrimaryAssetsWithType(MapAssetType);

    if (!HandleModes.IsValid() || !HandleMaps.IsValid()) {
      UE_LOG(
        LogRedwood,
        Error,
        TEXT(
          "Failed to load RedwoodGameModeAsset or RedwoodMapAsset asset types; not initializing RedwoodServerGameSubsystem"
        )
      );
      return;
    }

    HandleModes->WaitUntilComplete();
    HandleMaps->WaitUntilComplete();

    TArray<UObject *> GameModesAssets;
    TArray<UObject *> MapsAssets;

    AssetManager.GetPrimaryAssetObjectList(GameModeAssetType, GameModesAssets);
    AssetManager.GetPrimaryAssetObjectList(MapAssetType, MapsAssets);

    for (UObject *Object : GameModesAssets) {
      URedwoodGameModeAsset *RedwoodGameMode =
        Cast<URedwoodGameModeAsset>(Object);
      if (ensure(RedwoodGameMode)) {
        if (!RedwoodGameMode->RedwoodId.IsEmpty()) {
          if (RedwoodGameMode->GameModeType == ERedwoodGameModeType::GameModeBase) {
            GameModeClasses.Add(
              RedwoodGameMode->RedwoodId, RedwoodGameMode->GameModeBaseClass
            );
          } else {
            GameModeClasses.Add(
              RedwoodGameMode->RedwoodId, RedwoodGameMode->GameModeClass
            );
          }
        }
      }
    }

    for (UObject *Object : MapsAssets) {
      URedwoodMapAsset *RedwoodMap = Cast<URedwoodMapAsset>(Object);
      if (ensure(RedwoodMap)) {
        if (!RedwoodMap->RedwoodId.IsEmpty()) {
          Maps.Add(RedwoodMap->RedwoodId, RedwoodMap->MapId);
        }
      }
    }

    UE_LOG(
      LogRedwood,
      Log,
      TEXT("Loaded %d GameMode assets and %d Map assets"),
      GameModeClasses.Num(),
      Maps.Num()
    );

    FPrimaryAssetType SyncItemAssetType =
      URedwoodSyncItemAsset::StaticClass()->GetFName();
    TSharedPtr<FStreamableHandle> HandleSyncItems =
      AssetManager.LoadPrimaryAssetsWithType(SyncItemAssetType);

    if (HandleSyncItems.IsValid()) {
      UE_LOG(LogRedwood, Log, TEXT("Waiting for RedwoodSyncItemAsset to load"));

      HandleSyncItems->WaitUntilComplete();
      TArray<UObject *> SyncItemAssets;
      AssetManager.GetPrimaryAssetObjectList(SyncItemAssetType, SyncItemAssets);

      for (UObject *Object : SyncItemAssets) {
        URedwoodSyncItemAsset *RedwoodSyncItem =
          Cast<URedwoodSyncItemAsset>(Object);
        if (ensure(RedwoodSyncItem)) {
          if (!RedwoodSyncItem->RedwoodTypeId.IsEmpty()) {
            SyncItemTypesByTypeId.Add(
              RedwoodSyncItem->RedwoodTypeId, RedwoodSyncItem
            );
            SyncItemTypesByPrimaryAssetId.Add(
              RedwoodSyncItem->GetPrimaryAssetId().ToString(), RedwoodSyncItem
            );
          }
        }
      }

      UE_LOG(
        LogRedwood, Log, TEXT("Loaded %d SyncItem assets"), SyncItemAssets.Num()
      );
    } else {
      UE_LOG(
        LogRedwood,
        Warning,
        TEXT(
          "No RedwoodSyncItemAsset asset type in the Asset Manager; continuing without loading"
        )
      );
    }

    URedwoodSettings *RedwoodSettings = GetMutableDefault<URedwoodSettings>();
    if (RedwoodSettings->bServersAutoConnectToSidecar) {
      if (URedwoodCommonGameSubsystem::ShouldUseBackend(World)) {
        InitializeSidecar();
      }
    }

    UGameplayMessageSubsystem &MessageSubsystem =
      UGameplayMessageSubsystem::Get(this);
    ListenerHandle = MessageSubsystem.RegisterListener(
      TAG_Redwood_Shutdown_Instance,
      this,
      &URedwoodServerGameSubsystem::OnShutdownMessage
    );

    UE_LOG(
      LogRedwood, Log, TEXT("Finished initializing RedwoodServerGameSubsystem")
    );
  }
}

void URedwoodServerGameSubsystem::OnShutdownMessage(
  FGameplayTag InChannel, const FRedwoodReason &Message
) {
  UE_LOG(
    LogRedwood,
    Log,
    TEXT("Received shutdown message, reason: %s"),
    *Message.Reason
  );
  bIsShuttingDown = true;
}

void URedwoodServerGameSubsystem::Deinitialize() {
  Super::Deinitialize();

  if (TimerHandle_UpdateSidecar.IsValid()) {
    GetGameInstance()->GetTimerManager().ClearTimer(TimerHandle_UpdateSidecar);
  }

  if (TimerHandle_UpdateSidecarLoading.IsValid()) {
    GetGameInstance()->GetTimerManager().ClearTimer(
      TimerHandle_UpdateSidecarLoading
    );
  }

  GetGameInstance()->GetTimerManager().ClearTimer(DeparturesTimer);
  GetGameInstance()->GetTimerManager().ClearTimer(InitialDataTimer);

  if (Requests.IsValid()) {
    Requests->Stop();
  }

  if (Plugins) {
    Plugins->Shutdown();
  }

  if (Sidecar.IsValid()) {
    // The release closes the connection in the background, and until that ends
    // events could still call back into this subsystem.
    const TSharedPtr<FSocketIONative> Closing = MoveTemp(Sidecar);
    Sidecar = nullptr;
    // ClearAllCallbacks leaves the socket's event listeners in place.
    const TMap<FString, FSIOBoundEvent> Events = Closing->EventFunctionMap;
    for (const TPair<FString, FSIOBoundEvent> &Pair : Events) {
      Closing->UnbindEvent(Pair.Key, Pair.Value.Namespace);
    }
    Closing->ClearAllCallbacks();
    ISocketIOClientModule::Get().ReleaseNativePointer(Closing);
  }
}

FRedwoodRequests &URedwoodServerGameSubsystem::GetRequests() {
  if (!Requests.IsValid()) {
    Requests = MakeShared<FRedwoodRequests>();
  }
  return *Requests;
}

URedwoodServerPlugins *URedwoodServerGameSubsystem::GetPlugins() {
  if (!Plugins) {
    Plugins = NewObject<URedwoodServerPlugins>(this);
    Plugins->Initialize(this);
  }
  return Plugins;
}

bool URedwoodServerGameSubsystem::IsSidecarConnected() const {
  return Sidecar.IsValid() && Sidecar->bIsConnected;
}

void URedwoodServerGameSubsystem::SendToSidecar(
  const FString &Event,
  const TSharedPtr<FJsonObject> &Payload,
  FRedwoodPendingRequests::FCallback Callback
) {
  if (!IsSidecarConnected()) {
    Callback(FRedwoodAnswer::Failure(
      ERedwoodAnswerStatus::NotSent, TEXT("Sidecar is not connected")
    ));
    return;
  }
  FRedwoodRequest Request;
  Request.Event = Event;
  Request.Message = Payload;
  Request.TimeoutSeconds = GetDefault<URedwoodSettings>()->ServerRequestTimeout;
  GetRequests().Send(Sidecar, MoveTemp(Request), MoveTemp(Callback));
}

void URedwoodServerGameSubsystem::KickPlayer(
  APlayerController *PlayerController, const FString &Reason
) {
  UWorld *World =
    IsValid(PlayerController) ? PlayerController->GetWorld() : nullptr;
  AGameModeBase *GameMode = IsValid(World) ? World->GetAuthGameMode() : nullptr;
  if (IsValid(GameMode) && IsValid(GameMode->GameSession)) {
    GameMode->GameSession->KickPlayer(
      PlayerController, FText::FromString(Reason)
    );
  }
}

void URedwoodServerGameSubsystem::HandleSidecarReconnected() {
  UE_LOG(LogRedwood, Log, TEXT("Reestablished connection to the sidecar"));

  // First, in case one of these players is about to join again
  SendDepartures();

  if (GetGameInstance()->GetTimerManager().IsTimerActive(InitialDataTimer)) {
    RequestInitialData();
  }

  UWorld *World = GetWorld();
  AGameStateBase *GameState = IsValid(World) ? World->GetGameState() : nullptr;
  if (!IsValid(GameState)) {
    return;
  }

  // Ops that were claimed or announced while there was no connection
  const TArray<TObjectPtr<APlayerState>> PlayerStates = GameState->PlayerArray;
  for (APlayerState *PlayerState : PlayerStates) {
    ClaimCharacterOps(PlayerState);
  }

  // Zone saves aren't answered, so the last one may be lost. Only what this
  // server alone changes: its copy of the rest may be old.
  if (bInitialDataLoaded) {
    SendNewSyncForPersistentItemsToSidecar();

    TArray<URedwoodSyncComponent *> Components;
    GameState->GetComponents<URedwoodSyncComponent>(Components);
    Components.RemoveAll([](const URedwoodSyncComponent *Component) {
      return Component->RedwoodId != TEXT("zone");
    });
    for (const auto &Pair : SyncItemComponentsById) {
      URedwoodSyncComponent *Component = Pair.Value.Get();
      if (Component && Component->ZoneName == ZoneName &&
          Component->RedwoodId != TEXT("proxy")) {
        Components.AddUnique(Component);
      }
    }
    for (URedwoodSyncComponent *Component : Components) {
      Component->MarkAllDirty();
    }
  }
}

void URedwoodServerGameSubsystem::InitializeSidecar() {
  Sidecar = ISocketIOClientModule::Get().NewValidNativePointer();

  GetPlugins()->BindEvents(Sidecar);

  Sidecar->OnEvent(
    TEXT("realm:servers:session:load-map"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      UE_LOG(LogRedwood, Log, TEXT("Received message to load a map"));
      const TSharedPtr<FJsonObject> *Object;

      TSharedPtr<FJsonObject> Response = MakeShareable(new FJsonObject);

      if (Message->TryGetObject(Object) && Object) {
        UE_LOG(LogRedwood, Log, TEXT("LoadMap message is valid object"));
        TSharedPtr<FJsonObject> ActualObject = *Object;
        RequestId = ActualObject->GetStringField(TEXT("requestId"));
        RealmName = ActualObject->GetStringField(TEXT("realmName"));
        ProxyId = ActualObject->GetStringField(TEXT("proxyId"));
        InstanceId = ActualObject->GetStringField(TEXT("instanceId"));
        Name = ActualObject->GetStringField(TEXT("name"));
        MapId = ActualObject->GetStringField(TEXT("mapId"));
        ModeId = ActualObject->GetStringField(TEXT("modeId"));
        bContinuousPlay = ActualObject->GetBoolField(TEXT("continuousPlay"));
        ActualObject->TryGetStringField(TEXT("password"), Password);
        ActualObject->TryGetStringField(TEXT("shortCode"), ShortCode);
        MaxPlayers = ActualObject->GetIntegerField(TEXT("maxPlayers"));
        ActualObject->TryGetStringField(TEXT("ownerPlayerId"), OwnerPlayerId);
        Channel = ActualObject->GetStringField(TEXT("channel"));
        ActualObject->TryGetStringField(TEXT("parentProxyId"), ParentProxyId);

        UE_LOG(
          LogRedwood,
          Log,
          TEXT("LoadMap message has map (%s), mode (%s), and channel (%s)"),
          *MapId,
          *ModeId,
          *Channel
        );

        if (Channel.Contains(":")) {
          TArray<FString> ChannelParts;
          Channel.ParseIntoArray(ChannelParts, TEXT(":"), true);

          if (ChannelParts.Num() > 0) {
            ZoneName = ChannelParts[0];
          }

          if (ChannelParts.Num() > 1) {
            ShardName = ChannelParts[1];
          }
        }

        TSubclassOf<AGameModeBase> *GameModeToLoad =
          GameModeClasses.Find(ModeId);
        FPrimaryAssetId *MapToLoad = Maps.Find(MapId);

        if (GameModeToLoad == nullptr || MapToLoad == nullptr) {
          UE_LOG(
            LogRedwood, Error, TEXT("Failed to find GameMode or Map to load")
          );
          Response->SetStringField(
            TEXT("error"), TEXT("Invalid ModeId or MapId")
          );
          Sidecar->Emit(
            TEXT("realm:servers:session:load-map:response"), Response
          );
          return;
        }

        FString Error;
        FURL Url;
        Url.Protocol = "unreal";
        Url.Map = MapToLoad->PrimaryAssetName.ToString();

        // The preferred method to retrieve these variables is via this subsystem public
        // member variables, but we add them to the URL for convenience if needed
        Url.AddOption(*FString("requestId=" + RequestId));
        Url.AddOption(*FString("name=" + Name));
        Url.AddOption(*FString("mapId=" + MapId));
        Url.AddOption(*FString("modeId=" + ModeId));
        Url.AddOption(
          *FString("continuousPlay=" + FString::FromInt(bContinuousPlay))
        );
        Url.AddOption(*FString("password=" + Password));
        Url.AddOption(*FString("shortCode=" + ShortCode));
        Url.AddOption(*FString("maxPlayers=" + FString::FromInt(MaxPlayers)));
        Url.AddOption(*FString("ownerPlayerId=" + OwnerPlayerId));
        Url.AddOption(*FString("game=" + (*GameModeToLoad)->GetPathName()));

        const TSharedPtr<FJsonObject> *DataObj;
        if (ActualObject->TryGetObjectField(TEXT("data"), DataObj)) {
          // Iterate the JSON object directly; deref of the key works whether it
          // is stored as FString or UE::FSharedString (5.8 FStringView keys).
          for (const auto &Pair : (*DataObj)->Values) {
            const FString Key = *Pair.Key;
            FString Value;
            if ((*DataObj)->TryGetStringField(Key, Value)) {
              Url.AddOption(*FString(Key + "=" + Value));
            }
          }
        }

        FString Command = FString::Printf(TEXT("open %s"), *Url.ToString());
        GetGameInstance()->GetEngine()->DeferredCommands.Add(Command);

        Response->SetStringField(TEXT("error"), TEXT(""));
      } else {
        UE_LOG(LogRedwood, Error, TEXT("LoadMap message is not valid object"));
        Response->SetStringField(TEXT("error"), TEXT("Invalid request"));
      }

      Sidecar->Emit(TEXT("realm:servers:session:load-map:response"), Response);
    }
  );

  Sidecar->OnEvent(
    TEXT("realm:parties:update:bulk"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      const TSharedPtr<FJsonObject> *Object;

      if (Message->TryGetObject(Object) && Object) {
        const TSharedPtr<FJsonObject> *PartiesObj;
        if (!(*Object)->TryGetObjectField(TEXT("parties"), PartiesObj)) {
          UE_LOG(
            LogRedwood,
            Error,
            TEXT("Party bulk update message has no parties object")
          );
          return;
        }

        TrackedParties.Empty();

        for (const auto &Pair : (*PartiesObj)->Values) {
          const TSharedPtr<FJsonObject> *PartyObj;
          if (Pair.Value->TryGetObject(PartyObj) && PartyObj) {
            TrackedParties.Add(
              FString(*Pair.Key),
              URedwoodCommonGameSubsystem::ParseParty(*PartyObj)
            );
          }
        }

        UpdatePlayerStateComponentPartyIds();

        OnTrackedPartiesUpdated.Broadcast();
      }
    }
  );

  Sidecar->OnEvent(
    TEXT("realm:parties:update:single"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      const TSharedPtr<FJsonObject> *Object;

      if (!Message->TryGetObject(Object) || !Object) {
        return;
      }

      FString PartyId;
      if (!(*Object)->TryGetStringField(TEXT("partyId"), PartyId)) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("Party single update message has no partyId")
        );
        return;
      }

      // `party` is null when the party disbanded or this server no
      // longer hosts any of its members; otherwise we track it only if
      // we host a current member (the backend also sends single updates
      // to the servers of members who just left, so they can drop it).
      const TSharedPtr<FJsonObject> *PartyObj;
      FRedwoodParty Party;
      bool bHasParty = false;
      if ((*Object)->TryGetObjectField(TEXT("party"), PartyObj) && PartyObj) {
        Party = URedwoodCommonGameSubsystem::ParseParty(*PartyObj);
        bHasParty = Party.bValid;
      }

      if (bHasParty && DoesServerHostPartyMember(Party)) {
        TrackedParties.Add(PartyId, Party);
      } else {
        TrackedParties.Remove(PartyId);
      }

      UpdatePlayerStateComponentPartyIds();

      OnTrackedPartiesUpdated.Broadcast();
    }
  );

  Sidecar->OnEvent(
    TEXT("realm:characters:ops-available"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      const TSharedPtr<FJsonObject> *Object = nullptr;
      const TArray<TSharedPtr<FJsonValue>> *CharacterIds = nullptr;
      if (
        Message->TryGetObject(Object) && Object &&
        (*Object)->TryGetArrayField(TEXT("characterIds"), CharacterIds)
      ) {
        for (const TSharedPtr<FJsonValue> &Id : *CharacterIds) {
          if (APlayerState *PlayerState =
                FindPlayerStateByCharacterId(Id->AsString())) {
            ClaimCharacterOps(PlayerState);
          }
        }
      }
    }
  );

  Sidecar->OnEvent(
    TEXT("realm:servers:session:sync:new"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      const TSharedPtr<FJsonObject> *Object;

      if (Message->TryGetObject(Object) && Object) {
        TSharedPtr<FJsonObject> ActualObject = *Object;
        FRedwoodSyncItem SyncItem =
          URedwoodCommonGameSubsystem::ParseSyncItem(ActualObject);
        UpdateSyncItem(SyncItem);
      }
    }
  );

  Sidecar->OnEvent(
    TEXT("realm:servers:session:sync:state"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      const TSharedPtr<FJsonObject> *Object;

      if (Message->TryGetObject(Object) && Object) {
        TSharedPtr<FJsonObject> ActualObject = *Object;
        FString ItemId = ActualObject->GetStringField(TEXT("id"));

        bool bCleanupEntry = true;
        if (TWeakObjectPtr<URedwoodSyncComponent>* WeakPtr = SyncItemComponentsById.Find(ItemId))
        {
          if (URedwoodSyncComponent *SyncItemComponent = WeakPtr->Get()) {
            bCleanupEntry = false;

            FRedwoodSyncItemState SyncItemState =
              URedwoodCommonGameSubsystem::ParseSyncItemState(ActualObject);

            UpdateSyncItemState(SyncItemComponent, SyncItemState);
          }
        }

        if (bCleanupEntry) {
          // Clean up dead entry
          SyncItemComponentsById.Remove(ItemId);
        }
      }
    }
  );

  Sidecar->OnEvent(
    TEXT("realm:servers:session:sync:movement"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      const TSharedPtr<FJsonObject> *Object;

      if (Message->TryGetObject(Object) && Object) {
        TSharedPtr<FJsonObject> ActualObject = *Object;
        FString ItemId = ActualObject->GetStringField(TEXT("id"));

        bool bCleanupEntry = true;
        if (TWeakObjectPtr<URedwoodSyncComponent>* WeakPtr = SyncItemComponentsById.Find(ItemId))
        {
          if (URedwoodSyncComponent *SyncItemComponent = WeakPtr->Get()) {
            bCleanupEntry = false;

            TSharedPtr<FJsonObject> MovementObj =
              ActualObject->GetObjectField(TEXT("movement"));
            FRedwoodSyncItemMovement SyncItemMovement =
              URedwoodCommonGameSubsystem::ParseSyncItemMovement(MovementObj);

            UpdateSyncItemMovement(SyncItemComponent, SyncItemMovement);
          }
        }

        if (bCleanupEntry) {
          // Clean up dead entry
          SyncItemComponentsById.Remove(ItemId);
        }
      }
    }
  );

  Sidecar->OnEvent(
    TEXT("realm:servers:session:sync:data"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      const TSharedPtr<FJsonObject> *Object;

      if (Message->TryGetObject(Object) && Object) {
        TSharedPtr<FJsonObject> ActualObject = *Object;
        FString ItemId = ActualObject->GetStringField(TEXT("id"));

        bool bCleanupEntry = true;
        if (TWeakObjectPtr<URedwoodSyncComponent>* WeakPtr = SyncItemComponentsById.Find(ItemId))
        {
          if (URedwoodSyncComponent *SyncItemComponent = WeakPtr->Get()) {
            bCleanupEntry = false;

            TSharedPtr<FJsonObject> DataObj =
              ActualObject->GetObjectField(TEXT("data"));
            USIOJsonObject *SyncItemData =
              URedwoodCommonGameSubsystem::ParseSyncItemData(DataObj);

            UpdateSyncItemData(SyncItemComponent, SyncItemData);
          }
        }

        if (bCleanupEntry) {
          // Clean up dead entry
          SyncItemComponentsById.Remove(ItemId);
        }
      }
    }
  );

  Sidecar->OnEvent(
    TEXT("realm:players:data-changed"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      const TSharedPtr<FJsonObject> *Object;

      if (Message->TryGetObject(Object) && Object) {
        TSharedPtr<FJsonObject> ActualObject = *Object;
        FString PlayerId = ActualObject->GetStringField(TEXT("playerId"));

        // find the player state with this PlayerId
        UWorld *World = GetWorld();
        if (IsValid(World)) {
          for (APlayerState *PlayerState : World->GetGameState()->PlayerArray) {
            URedwoodPlayerStateComponent *PlayerStateComponent =
              PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>();
            if (!IsValid(PlayerStateComponent)) {
              continue;
            }

            if (PlayerStateComponent->RedwoodPlayer.Id == PlayerId) {
              // Found the player state
              TSharedPtr<FJsonObject> PlayerData =
                ActualObject->GetObjectField(TEXT("data"));
              PlayerStateComponent->SetRedwoodPlayer(
                URedwoodCommonGameSubsystem::ParsePlayerData(PlayerData)
              );
              break;
            }
          }
        }
      }
    }
  );

  Sidecar->OnReconnectionCallback = [this](unsigned, unsigned) {
    if (bSidecarWasConnected && !bSidecarLost) {
      bSidecarLost = true;
      UE_LOG(
        LogRedwood,
        Error,
        TEXT(
          "Lost connection to the sidecar; will continue to try to reestablish it"
        )
      );
      GetRequests().ConnectionLost(Sidecar);
    }
  };

  Sidecar->OnConnectedCallback =
    [this](const FString &InSocketId, const FString &InSessionId) {
      if (Sidecar.IsValid()) {
        bSidecarLost = false;
        if (bSidecarWasConnected) {
          HandleSidecarReconnected();
        }
        bSidecarWasConnected = true;

        GetGameInstance()->GetTimerManager().SetTimer(
          TimerHandle_UpdateSidecarLoading,
          this,
          &URedwoodServerGameSubsystem::SendUpdateToSidecar,
          UpdateSidecarLoadingRate,
          true // loop
        );

        GetGameInstance()->GetTimerManager().SetTimer(
          TimerHandle_UpdateSidecar,
          this,
          &URedwoodServerGameSubsystem::SendUpdateToSidecar,
          UpdateSidecarRate,
          true, // loop
          0.f // immediately trigger first one
        );
      }
    };

  FString SidecarPort = TEXT("3020"); // default port
  FParse::Value(FCommandLine::Get(), TEXT("SidecarPort="), SidecarPort);

  SidecarUri = TEXT("ws://127.0.0.1:") + SidecarPort;
  UE_LOG(LogRedwood, Log, TEXT("Connecting to Sidecar at %s"), *SidecarUri);

  // Sidecar will always be on the same host
  Sidecar->Connect(SidecarUri);
}

void URedwoodServerGameSubsystem::SendUpdateToSidecar() {
  if (IsSidecarConnected()) {
    TSharedPtr<FJsonObject> JsonObject = MakeShareable(new FJsonObject);

    UWorld *World = GetWorld();

    if (IsValid(World)) {
      AGameModeBase *GameMode = World->GetAuthGameMode();
      if (IsValid(GameMode)) {
        bool bWorldStarted = World->GetRealTimeSeconds() > 0;
        if (bWorldStarted) {
          if (TimerHandle_UpdateSidecarLoading.IsValid()) {
            GetGameInstance()->GetTimerManager().ClearTimer(
              TimerHandle_UpdateSidecarLoading
            );
          }

          if (bIsShuttingDown) {
            JsonObject->SetStringField(TEXT("state"), TEXT("Stopping"));
          } else {
            ARedwoodGameModeBase *RedwoodGameModeBase =
              Cast<ARedwoodGameModeBase>(GameMode);

            if (RedwoodGameModeBase) {
              // We're not inheriting from AGameMode so we're not match based (theoretically)
              // so we just assume we're in a started state
              JsonObject->SetStringField(TEXT("state"), TEXT("Started"));
            } else {
              if (GameMode->HasMatchStarted()) {
                if (GameMode->HasMatchEnded()) {
                  JsonObject->SetStringField(TEXT("state"), TEXT("Ended"));
                } else {
                  JsonObject->SetStringField(TEXT("state"), TEXT("Started"));
                }
              } else {
                JsonObject->SetStringField(
                  TEXT("state"), TEXT("WaitingForPlayers")
                );
              }
            }
          }
        }
      } else {
        JsonObject->SetStringField(TEXT("state"), TEXT("LoadingMap"));
      }

      JsonObject->SetNumberField(
        TEXT("numPlayers"), IsValid(GameMode) ? GameMode->GetNumPlayers() : 0
      );
    } else {
      JsonObject->SetStringField(TEXT("state"), TEXT("LoadingMap"));

      JsonObject->SetNumberField(TEXT("numPlayers"), 0);
    }

    // We get these options from the URL instead of the member variables to
    // ensure the map got loaded

#if WITH_EDITOR
    if (World->WorldType == EWorldType::PIE) {
      // we skip loading the level in PIE, so we just use the options
      // that got set earlier and assuming we're already in the correct
      // level
      JsonObject->SetStringField(TEXT("id"), RequestId);
      JsonObject->SetStringField(TEXT("mapId"), MapId);
      JsonObject->SetStringField(TEXT("modeId"), ModeId);
    } else
#endif
    {
      JsonObject->SetStringField(
        TEXT("id"), World->URL.GetOption(TEXT("requestId="), TEXT(""))
      );

      JsonObject->SetStringField(
        TEXT("mapId"), World->URL.GetOption(TEXT("mapId="), TEXT(""))
      );

      JsonObject->SetStringField(
        TEXT("modeId"), World->URL.GetOption(TEXT("modeId="), TEXT(""))
      );
    }

    Sidecar->Emit(TEXT("realm:servers:update-instance-state"), JsonObject);
  }
}

void URedwoodServerGameSubsystem::CallExecCommandOnAllClients(
  const FString &Command
) {
  // spawn ARedwoodClientExecCommand
  UWorld *World = GetWorld();
  if (IsValid(World)) {
    // spawn actor
    ARedwoodClientExecCommand *ExecCommand = Cast<ARedwoodClientExecCommand>(
      UGameplayStatics::BeginDeferredActorSpawnFromClass(
        this, ARedwoodClientExecCommand::StaticClass(), FTransform()
      )
    );
    if (ExecCommand) {
      ExecCommand->Command = Command;
      UGameplayStatics::FinishSpawningActor(ExecCommand, FTransform());
    }
  }
}

void URedwoodServerGameSubsystem::TravelPlayerToZoneTransform(
  APlayerController *PlayerController,
  const FString &InZoneName,
  const FTransform &InTransform,
  const FString &OptionalProxyId,
  bool bShouldStitch
) {
  FString UniqueId = PlayerController->PlayerState->GetUniqueId().ToString();

  URedwoodPlayerStateComponent *PlayerStateComponent =
    PlayerController->PlayerState
      ->FindComponentByClass<URedwoodPlayerStateComponent>();

  if (PlayerStateComponent) {
    PlayerStateComponent->InitTransferring();
  }

  FString PlayerId = UniqueId.Left(UniqueId.Find(TEXT(":")));
  FString CharacterId = UniqueId.RightChop(UniqueId.Find(TEXT(":")) + 1);

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);

  TArray<TSharedPtr<FJsonValue>> PlayersArray;
  TSharedPtr<FJsonObject> PlayerObject = MakeShareable(new FJsonObject);

  PlayerObject->SetStringField(TEXT("characterId"), CharacterId);

  TSharedPtr<FJsonObject> TransformOffset = MakeShareable(new FJsonObject);
  TSharedPtr<FJsonObject> VectorOffset = MakeShareable(new FJsonObject);
  VectorOffset->SetNumberField(TEXT("x"), 0);
  VectorOffset->SetNumberField(TEXT("y"), 0);
  VectorOffset->SetNumberField(TEXT("z"), 0);
  TransformOffset->SetObjectField(TEXT("location"), VectorOffset);
  TransformOffset->SetObjectField(TEXT("rotation"), VectorOffset);
  TSharedPtr<FJsonObject> ControlRotation = MakeShareable(new FJsonObject);
  ControlRotation->SetNumberField(
    TEXT("x"), PlayerController->GetControlRotation().Roll
  );
  ControlRotation->SetNumberField(
    TEXT("y"), PlayerController->GetControlRotation().Pitch
  );
  ControlRotation->SetNumberField(
    TEXT("z"), PlayerController->GetControlRotation().Yaw
  );
  TransformOffset->SetObjectField(TEXT("controlRotation"), ControlRotation);
  PlayerObject->SetObjectField(TEXT("transformOffset"), TransformOffset);

  PlayersArray.Add(MakeShareable(new FJsonValueObject(PlayerObject)));

  Payload->SetArrayField(TEXT("players"), PlayersArray);

  TArray<TSharedPtr<FJsonValue>> ItemsArray;

  Payload->SetArrayField(TEXT("items"), ItemsArray);

  Payload->SetStringField(TEXT("priorZoneName"), ZoneName);
  Payload->SetStringField(TEXT("zoneName"), InZoneName);

  TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());

  if (!OptionalProxyId.IsEmpty()) {
    Payload->SetStringField(TEXT("proxyId"), OptionalProxyId);
  } else {
    Payload->SetField(TEXT("proxyId"), NullValue);
  }

  Payload->SetBoolField(TEXT("shouldStitch"), bShouldStitch);

  Payload->SetField(TEXT("spawnName"), NullValue);

  TSharedPtr<FJsonObject> Transform = MakeShareable(new FJsonObject);

  TSharedPtr<FJsonObject> Location = MakeShareable(new FJsonObject);
  Location->SetNumberField(TEXT("x"), InTransform.GetLocation().X);
  Location->SetNumberField(TEXT("y"), InTransform.GetLocation().Y);
  Location->SetNumberField(TEXT("z"), InTransform.GetLocation().Z);
  Transform->SetObjectField(TEXT("location"), Location);

  TSharedPtr<FJsonObject> Rotation = MakeShareable(new FJsonObject);
  auto RotationEuler = InTransform.GetRotation().Euler();
  Rotation->SetNumberField(TEXT("x"), RotationEuler.X);
  Rotation->SetNumberField(TEXT("y"), RotationEuler.Y);
  Rotation->SetNumberField(TEXT("z"), RotationEuler.Z);
  Transform->SetObjectField(TEXT("rotation"), Rotation);

  TSharedPtr<FJsonObject> Scale = MakeShareable(new FJsonObject);
  Scale->SetNumberField(TEXT("x"), 0);
  Scale->SetNumberField(TEXT("y"), 0);
  Scale->SetNumberField(TEXT("z"), 0);
  Transform->SetObjectField(TEXT("scale"), Scale);

  Payload->SetObjectField(TEXT("transform"), Transform);

  UE_LOG(
    LogRedwood,
    Log,
    TEXT("Traveling player %s to zone %s"),
    *PlayerId,
    *InZoneName
  );

  SendTransfer(PlayerController, Payload);
}

void URedwoodServerGameSubsystem::SendTransfer(
  APlayerController *PlayerController, const TSharedPtr<FJsonObject> &Payload
) {
  // Save everything before asking for the transfer: once the destination
  // server holds the character, saves from this server are refused, so the
  // save at logout would be too late. The sidecar relays the transfer only
  // after this save is answered.
  FlushPlayerCharacterData({PlayerController->PlayerState}, true);

  TWeakObjectPtr<APlayerController> WeakPlayerController(PlayerController);
  SendToSidecar(
    TEXT("realm:servers:transfer-zone:game-server-to-sidecar"),
    Payload,
    [WeakPlayerController](const FRedwoodAnswer &Answer) {
      if (!Answer.Error.IsEmpty()) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("Failed to transfer player to new zone, kicking them now: %s"),
          *Answer.Error
        );
        // They rejoin where the backend has them.
        KickPlayer(WeakPlayerController.Get(), Answer.Error);
      }
    }
  );
}

void URedwoodServerGameSubsystem::TravelPlayerToZoneSpawnName(
  APlayerController *PlayerController,
  const FString &InZoneName,
  const FString &InSpawnName,
  const FString &OptionalProxyId
) {
  if (InSpawnName.IsEmpty()) {
    UE_LOG(
      LogRedwood,
      Error,
      TEXT("Cannot travel player to zone %s; provide a non-empty SpawnName"),
      *InZoneName
    );
    return;
  }

  FString UniqueId = PlayerController->PlayerState->GetUniqueId().ToString();

  URedwoodPlayerStateComponent *PlayerStateComponent =
    PlayerController->PlayerState
      ->FindComponentByClass<URedwoodPlayerStateComponent>();

  if (PlayerStateComponent) {
    PlayerStateComponent->InitTransferring();
  }

  FString PlayerId = UniqueId.Left(UniqueId.Find(TEXT(":")));
  FString CharacterId = UniqueId.RightChop(UniqueId.Find(TEXT(":")) + 1);

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);

  TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());

  TArray<TSharedPtr<FJsonValue>> PlayersArray;
  TSharedPtr<FJsonObject> PlayerObject = MakeShareable(new FJsonObject);

  PlayerObject->SetStringField(TEXT("characterId"), CharacterId);

  TSharedPtr<FJsonObject> TransformOffset = MakeShareable(new FJsonObject);
  TSharedPtr<FJsonObject> VectorOffset = MakeShareable(new FJsonObject);
  VectorOffset->SetNumberField(TEXT("x"), 0);
  VectorOffset->SetNumberField(TEXT("y"), 0);
  VectorOffset->SetNumberField(TEXT("z"), 0);
  TransformOffset->SetObjectField(TEXT("location"), VectorOffset);
  TransformOffset->SetObjectField(TEXT("rotation"), VectorOffset);
  TransformOffset->SetObjectField(TEXT("controlRotation"), VectorOffset);
  PlayerObject->SetObjectField(TEXT("transformOffset"), TransformOffset);

  PlayersArray.Add(MakeShareable(new FJsonValueObject(PlayerObject)));

  Payload->SetArrayField(TEXT("players"), PlayersArray);

  TArray<TSharedPtr<FJsonValue>> ItemsArray;

  Payload->SetArrayField(TEXT("items"), ItemsArray);

  Payload->SetStringField(TEXT("priorZoneName"), ZoneName);
  Payload->SetStringField(TEXT("zoneName"), InZoneName);

  if (!OptionalProxyId.IsEmpty()) {
    Payload->SetStringField(TEXT("proxyId"), OptionalProxyId);
  } else {
    Payload->SetField(TEXT("proxyId"), NullValue);
  }

  Payload->SetStringField(TEXT("spawnName"), InSpawnName);
  Payload->SetField(TEXT("transform"), NullValue);

  UE_LOG(
    LogRedwood,
    Log,
    TEXT("Traveling player %s to zone %s"),
    *PlayerId,
    *InZoneName
  );

  SendTransfer(PlayerController, Payload);
}

void URedwoodServerGameSubsystem::FlushSync() {
  if (!IsSidecarConnected()) {
    // What changed stays marked until there is a connection.
    return;
  }

  double CurrentTime = FPlatformTime::Seconds();

  TArray<TSharedPtr<FJsonValue>> ItemsArray;
  for (auto It = SyncItemComponentsById.CreateIterator(); It; ++It) {
    TWeakObjectPtr<URedwoodSyncComponent> &WeakComp = It.Value();

    bool bCleanupEntry = false;
    URedwoodSyncComponent *SyncItemComponent = WeakComp.Get();

    if (SyncItemComponent == nullptr) {
      // item was destroyed
      TSharedPtr<FJsonObject> ItemObject = MakeShareable(new FJsonObject);
      ItemObject->SetStringField(TEXT("id"), It.Key());
      ItemObject->SetBoolField(TEXT("destroyed"), true);
      ItemsArray.Add(MakeShareable(new FJsonValueObject(ItemObject)));

      It.RemoveCurrent(); // remove the current pair safely

      continue;
    }

    if (SyncItemComponent->ZoneName != ZoneName && SyncItemComponent->RedwoodId != TEXT("proxy")) {
      // don't flush items that this server isn't responsible for controlling at all
      continue;
    }

    bool bSyncMovement = false;
    bool bSyncData = SyncItemComponent->IsDataDirty(false);

    if (SyncItemComponent->IsMovementDirty(false) || SyncItemComponent->MovementSyncIntervalSeconds == 0) {
      bSyncMovement = true;
    } else {
      if (SyncItemComponent->MovementSyncIntervalSeconds > 0) {
        // sync once the interval has passed since the last movement sync
        if (CurrentTime - SyncItemComponent->GetLastMovementSyncTime() >=
            SyncItemComponent->MovementSyncIntervalSeconds) {
          bSyncMovement = true;
        }
      }
    }

    if (bSyncMovement || bSyncData) {
      TSharedPtr<FJsonObject> ItemObject = MakeShareable(new FJsonObject);
      ItemObject->SetStringField(TEXT("id"), SyncItemComponent->RedwoodId);

      if (bSyncMovement) {
        TSharedPtr<FJsonObject> MovementObject = MakeShareable(new FJsonObject);

        FTransform Transform = SyncItemComponent->GetOwner()->GetTransform();
        FVector Location = Transform.GetLocation();
        FVector Rotation = Transform.GetRotation().Euler();
        FVector Scale = Transform.GetScale3D();

        TSharedPtr<FJsonObject> TransformObject =
          MakeShareable(new FJsonObject());
        TSharedPtr<FJsonObject> LocationObject =
          MakeShareable(new FJsonObject());
        TSharedPtr<FJsonObject> RotationObject =
          MakeShareable(new FJsonObject());
        TSharedPtr<FJsonObject> ScaleObject = MakeShareable(new FJsonObject());
        LocationObject->SetNumberField(TEXT("x"), Location.X);
        LocationObject->SetNumberField(TEXT("y"), Location.Y);
        LocationObject->SetNumberField(TEXT("z"), Location.Z);
        RotationObject->SetNumberField(TEXT("x"), Rotation.X);
        RotationObject->SetNumberField(TEXT("y"), Rotation.Y);
        RotationObject->SetNumberField(TEXT("z"), Rotation.Z);
        ScaleObject->SetNumberField(TEXT("x"), Scale.X);
        ScaleObject->SetNumberField(TEXT("y"), Scale.Y);
        ScaleObject->SetNumberField(TEXT("z"), Scale.Z);
        TransformObject->SetObjectField(TEXT("location"), LocationObject);
        TransformObject->SetObjectField(TEXT("rotation"), RotationObject);
        TransformObject->SetObjectField(TEXT("scale"), ScaleObject);
        MovementObject->SetObjectField(TEXT("transform"), TransformObject);

        ItemObject->SetObjectField(TEXT("movement"), MovementObject);

        SyncItemComponent->SetLastMovementSyncTime(CurrentTime);
      }

      if (bSyncData) {
        USIOJsonObject *DataObject =
          URedwoodCommonGameSubsystem::SerializeBackendData(
            SyncItemComponent->bStoreDataInActor
              ? (UObject *)SyncItemComponent->GetOwner()
              : (UObject *)SyncItemComponent,
            SyncItemComponent->DataVariableName
          );
        ItemObject->SetObjectField(TEXT("data"), DataObject->GetRootObject());
      }

      ItemsArray.Add(MakeShareable(new FJsonValueObject(ItemObject)));

      SyncItemComponent->ClearDirtyFlags(false);
    }
  }

  if (ItemsArray.Num() > 0) {
    TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);

    Payload->SetArrayField(TEXT("items"), ItemsArray);

    Sidecar->Emit(TEXT("realm:servers:session:sync:batch"), Payload);
  }
}

void URedwoodServerGameSubsystem::FlushPersistence() {
  UWorld *World = GetWorld();
  if (!IsValid(World)) {
    UE_LOG(
      LogRedwood, Error, TEXT("Can't FlushPersistence: World is not valid")
    );
    return;
  }

  AGameStateBase *GameState = World->GetGameState();
  if (!IsValid(GameState)) {
    UE_LOG(
      LogRedwood,
      Error,
      TEXT("Can't FlushPlayerCharacterData: GameState is not valid")
    );
  } else {
    FlushPlayerCharacterData(GameState->PlayerArray, false);
  }

  FlushZoneData();
}

static void SaveCharacterObjectToDisk(const TSharedPtr<FJsonObject> &Save) {
  FString SavePath =
    FPaths::ProjectSavedDir() / TEXT("Persistence") / TEXT("Characters");
  FPaths::NormalizeDirectoryName(SavePath);
  IFileManager::Get().MakeDirectory(*SavePath, true);

  Save->SetStringField(TEXT("id"), Save->GetStringField(TEXT("characterId")));
  URedwoodCommonGameSubsystem::SaveCharacterJsonToDisk(Save);
}

void URedwoodServerGameSubsystem::FlushPlayerCharacterData(
  TArray<APlayerState *> PlayerArray, bool bForce
) {
  UWorld *World = GetWorld();
  if (!IsValid(World)) {
    UE_LOG(
      LogRedwood,
      Error,
      TEXT("Can't FlushPlayerCharacterData: World is not valid")
    );
    return;
  }

  bool bUseBackend = URedwoodCommonGameSubsystem::ShouldUseBackend(World);

  if (bUseBackend && !IsSidecarConnected()) {
    // What changed stays marked until there is a connection.
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());

  TArray<TSharedPtr<FJsonValue>> CharactersArray;
  // Who is in this save, to mark them dirty again if it fails.
  TMap<FString, TWeakObjectPtr<APlayerState>> SentPlayerStates;
  // The hold each save was made under, to tell a lost hold from a newer one.
  TMap<FString, int32> SentEpochs;
  // The op outcomes each save carried, removed from the pending list once
  // the backend accepted the save.
  TMap<FString, TArray<FString>> SentOpIds;
  for (TObjectPtr<APlayerState> PlayerState : PlayerArray) {
    URedwoodPlayerStateComponent *StateComponent = IsValid(PlayerState)
      ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
      : nullptr;
    const bool bEverything =
      IsValid(StateComponent) && StateComponent->bSaveEverything;
    TSharedPtr<FJsonObject> CharacterObject =
      CreatePlayerCharacterDataObject(PlayerState, bForce || bEverything);
    if (bEverything) {
      StateComponent->bSaveEverything = false;
    }

    if (CharacterObject.IsValid()) {
      TSharedPtr<FJsonValueObject> Value =
        MakeShareable(new FJsonValueObject(CharacterObject));
      CharactersArray.Add(Value);
      const FString SentCharacterId =
        CharacterObject->GetStringField(TEXT("characterId"));
      SentPlayerStates.Add(SentCharacterId, PlayerState.Get());
      int32 SentEpoch = 0;
      CharacterObject->TryGetNumberField(TEXT("holderEpoch"), SentEpoch);
      SentEpochs.Add(SentCharacterId, SentEpoch);
      const TArray<TSharedPtr<FJsonValue>> *SentOps = nullptr;
      if (CharacterObject->TryGetArrayField(TEXT("ops"), SentOps)) {
        TArray<FString> &Ids = SentOpIds.Add(SentCharacterId);
        for (const TSharedPtr<FJsonValue> &Outcome : *SentOps) {
          Ids.Add(Outcome->AsObject()->GetStringField(TEXT("id")));
        }
      }

      if (!bUseBackend) {
        SaveCharacterObjectToDisk(CharacterObject);
      }
    }
  }

  Payload->SetArrayField(TEXT("characters"), CharactersArray);
  Payload->SetStringField(TEXT("id"), TEXT("game-server"));

  if (bUseBackend && CharactersArray.Num() > 0) {
    SendToSidecar(
      TEXT("realm:characters:set:server"),
      Payload,
      [SentPlayerStates, SentEpochs, SentOpIds](const FRedwoodAnswer &Answer) {
        const TSharedPtr<FJsonObject> &MessageStruct = Answer.Object;
        const FString &Error = Answer.Error;

        if (!Error.IsEmpty()) {
          // The whole save failed (for example the sidecar's relay timed
          // out), so nothing in it may have been written. The dirty flags
          // were already cleared; set them again so the next flush retries.
          UE_LOG(
            LogRedwood,
            Error,
            TEXT("Failed to save %d character(s), retrying on the next flush: %s"),
            SentPlayerStates.Num(),
            *Error
          );
          for (const auto &Entry : SentPlayerStates) {
            MarkCharacterSaveForRetry(Entry.Value.Get());
          }
          return;
        }

        // Characters the backend refused: not bound to this game server (the
        // player left or moved on), or their row failed to update. Resending
        // won't help a binding, so these are only reported.
        TSet<FString> RejectedIds;
        const TArray<TSharedPtr<FJsonValue>> *Rejected = nullptr;
        if (MessageStruct->TryGetArrayField(
              TEXT("rejectedCharacterIds"), Rejected
            )) {
          for (const TSharedPtr<FJsonValue> &Id : *Rejected) {
            RejectedIds.Add(Id->AsString());
            UE_LOG(
              LogRedwood,
              Error,
              TEXT("Backend rejected the save of character %s"),
              *Id->AsString()
            );
          }
        }

        // Op outcomes in an accepted save are settled; drop them.
        for (const auto &Entry : SentOpIds) {
          if (RejectedIds.Contains(Entry.Key)) {
            continue;
          }
          const TWeakObjectPtr<APlayerState> *Sent =
            SentPlayerStates.Find(Entry.Key);
          APlayerState *SentState = Sent ? Sent->Get() : nullptr;
          URedwoodPlayerStateComponent *Component = IsValid(SentState)
            ? SentState->FindComponentByClass<URedwoodPlayerStateComponent>()
            : nullptr;
          if (!IsValid(Component)) {
            continue;
          }
          Component->PendingOpOutcomes.RemoveAll(
            [&Entry](const TSharedPtr<FJsonObject> &Outcome) {
              return Entry.Value.Contains(
                Outcome->GetStringField(TEXT("id"))
              );
            }
          );
          for (const FString &OpId : Entry.Value) {
            Component->OpsInFlight.Remove(OpId);
          }
        }

        // Characters this server no longer holds (they joined another
        // server, or this one again, or were released). Nothing this server
        // has for them can be saved any more, so disconnect them.
        const TArray<TSharedPtr<FJsonValue>> *Stale = nullptr;
        if (MessageStruct->TryGetArrayField(TEXT("staleCharacterIds"), Stale)) {
          for (const TSharedPtr<FJsonValue> &Id : *Stale) {
            const TWeakObjectPtr<APlayerState> *Sent =
              SentPlayerStates.Find(Id->AsString());
            KickLostCharacter(
              Sent ? Sent->Get() : nullptr, SentEpochs.FindRef(Id->AsString())
            );
          }
        }
      }
    );
  }
}

void URedwoodServerGameSubsystem::KickLostCharacter(
  APlayerState *PlayerState, int32 SentEpoch
) {
  if (!IsValid(PlayerState)) {
    return;
  }

  URedwoodPlayerStateComponent *PlayerStateComponent =
    PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>();
  // Only the hold the save was made under; a newer one is still valid. A
  // transferring player loses the hold to the destination server by design,
  // and kicking them could interrupt their travel.
  if (
    !IsValid(PlayerStateComponent) ||
    PlayerStateComponent->RedwoodHolderEpoch != SentEpoch ||
    PlayerStateComponent->bTransferring
  ) {
    return;
  }

  UE_LOG(
    LogRedwood,
    Warning,
    TEXT("This server no longer holds character %s; disconnecting the player"),
    *PlayerStateComponent->RedwoodCharacter.Id
  );

  KickPlayer(
    Cast<APlayerController>(PlayerState->GetOwningController()),
    TEXT("Your character is no longer on this server")
  );
}

void URedwoodServerGameSubsystem::HandlePlayerLeft(APlayerState *PlayerState) {
  URedwoodPlayerStateComponent *Component = IsValid(PlayerState)
    ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
    : nullptr;
  if (!IsValid(Component) || Component->RedwoodCharacter.Id.IsEmpty()) {
    // They never got their character.
    return;
  }
  Component->SettleLastPawnSave(true);

  if (!URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld())) {
    const TSharedPtr<FJsonObject> Save =
      CreateCharacterDataObject(PlayerState, true, true);
    if (Save.IsValid()) {
      SaveCharacterObjectToDisk(Save);
    }
    return;
  }

  FDeparture &Departure = Departures.Add(++LastDeparture);
  Departure.Save = CreateCharacterDataObject(PlayerState, true, true);
  Departure.Left = MakeShared<FJsonObject>();
  Departure.Left->SetStringField(
    TEXT("playerId"), Component->RedwoodCharacter.PlayerId
  );
  Departure.Left->SetStringField(
    TEXT("characterId"), Component->RedwoodCharacter.Id
  );
  if (Component->RedwoodHolderEpoch > 0) {
    Departure.Left->SetNumberField(
      TEXT("holderEpoch"), Component->RedwoodHolderEpoch
    );
  }
  SendDeparture(LastDeparture);
}

void URedwoodServerGameSubsystem::SendDepartures() {
  TArray<int32> Ids;
  Departures.GetKeys(Ids);
  for (const int32 Id : Ids) {
    SendDeparture(Id);
  }
}

void URedwoodServerGameSubsystem::SendDeparture(int32 Id) {
  FDeparture *Departure = Departures.Find(Id);
  if (!Departure || Departure->bSent || !IsSidecarConnected()) {
    // Without a connection, the reconnect sends it.
    return;
  }

  const TSharedPtr<FJsonObject> Left = Departure->Left;
  if (Departure->Save.IsValid()) {
    Departure->bSent = true;
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("id"), TEXT("game-server"));
    Payload->SetArrayField(
      TEXT("characters"), {MakeShared<FJsonValueObject>(Departure->Save)}
    );
    SendToSidecar(
      TEXT("realm:characters:set:server"),
      Payload,
      [this, Id](const FRedwoodAnswer &Answer) {
        FDeparture *Sent = Departures.Find(Id);
        if (!Sent) {
          return;
        }
        const FString CharacterId =
          Sent->Left->GetStringField(TEXT("characterId"));
        if (Answer.Error.IsEmpty()) {
          // Saved, or refused because another server has the character by now
          const TArray<TSharedPtr<FJsonValue>> *Rejected = nullptr;
          if (Answer.Object->TryGetArrayField(
                TEXT("rejectedCharacterIds"), Rejected
              ) &&
              Rejected->Num() > 0) {
            UE_LOG(
              LogRedwood,
              Error,
              TEXT("Backend rejected the last save of character %s"),
              *CharacterId
            );
          }
          Departures.Remove(Id);
          return;
        }

        Sent->bSent = false;
        // An answer that stays the same for this long won't change.
        constexpr int32 MaxAttempts = 40;
        if (Answer.Status == ERedwoodAnswerStatus::Answered &&
            ++Sent->Attempts >= MaxAttempts) {
          UE_LOG(
            LogRedwood,
            Error,
            TEXT("Giving up on the last save of character %s: %s"),
            *CharacterId,
            *Answer.Error
          );
          Departures.Remove(Id);
          return;
        }
        UE_LOG(
          LogRedwood,
          Warning,
          TEXT("The last save of character %s failed, trying again: %s"),
          *CharacterId,
          *Answer.Error
        );
        FTimerManager &TimerManager = GetGameInstance()->GetTimerManager();
        if (!TimerManager.IsTimerActive(DeparturesTimer)) {
          TimerManager.SetTimer(
            DeparturesTimer,
            this,
            &URedwoodServerGameSubsystem::SendDepartures,
            FRedwoodRequests::GetRetrySeconds(Sent->Attempts),
            false
          );
        }
      }
    );
  } else {
    Departures.Remove(Id);
  }

  // After the save and on the same connection, because the backend releases the
  // character on this and refuses saves after it.
  Sidecar->Emit(TEXT("realm:servers:player-left:game-server-to-sidecar"), Left);
}

void URedwoodServerGameSubsystem::MarkCharacterSaveForRetry(
  APlayerState *PlayerState
) {
  if (!IsValid(PlayerState)) {
    return;
  }

  // The character components hold the latest state (a player-state save is
  // applied to them when it is sent), so retrying through them resends it
  // without broadcasting OnRedwoodCharacterUpdated again.
  TArray<URedwoodCharacterComponent *> CharacterComponents;
  PlayerState->GetComponents<URedwoodCharacterComponent>(CharacterComponents);
  if (APawn *Pawn = PlayerState->GetPawn()) {
    TArray<URedwoodCharacterComponent *> PawnCharacterComponents;
    Pawn->GetComponents<URedwoodCharacterComponent>(PawnCharacterComponents);
    CharacterComponents.Append(PawnCharacterComponents);
  }

  for (URedwoodCharacterComponent *CharacterComponent : CharacterComponents) {
    CharacterComponent->MarkAllDirty();
  }

  if (URedwoodPlayerStateComponent *StateComponent =
        PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()) {
    // Also what the game's own persistence components had in it
    StateComponent->bSaveEverything = true;
    if (CharacterComponents.Num() == 0) {
      StateComponent->MarkCharacterDataDirty();
    }
  }
}

TSharedPtr<FJsonObject>
URedwoodServerGameSubsystem::CreatePlayerCharacterDataObject(
  APlayerState *PlayerState, bool bForce
) {
  return CreateCharacterDataObject(PlayerState, bForce, false);
}

void URedwoodServerGameSubsystem::CreateLastPawnSave(
  APlayerState *PlayerState, APawn *Pawn
) {
  URedwoodPlayerStateComponent *PlayerStateComponent = IsValid(PlayerState)
    ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
    : nullptr;
  if (
    !IsValid(PlayerStateComponent) ||
    PlayerStateComponent->RedwoodCharacter.Id.IsEmpty() || !IsValid(Pawn)
  ) {
    return;
  }

  // A player can leave, or be kicked, while the pawn is loading the character.
  TArray<URedwoodCharacterComponent *> CharacterComponents;
  Pawn->GetComponents<URedwoodCharacterComponent>(CharacterComponents);
  for (const URedwoodCharacterComponent *CharacterComponent :
       CharacterComponents) {
    if (
      !CharacterComponent->IsCharacterLoaded() ||
      CharacterComponent->RedwoodCharacterId !=
        PlayerStateComponent->RedwoodCharacter.Id
    ) {
      return;
    }
  }

  // Creating a save also updates the player state's copy of the character.
  // Nobody knows yet if the player is leaving or if their pawn died. The next
  // pawn would load that copy, so it must stay as it was.
  const FRedwoodCharacterBackend Character =
    PlayerStateComponent->RedwoodCharacter;
  PlayerStateComponent->LastPawnSave = CreateCharacterDataObject(
    PlayerState, true, false, Pawn, &PlayerStateComponent->LastPawnCustomSave
  );
  PlayerStateComponent->LastPawnCharacter =
    PlayerStateComponent->RedwoodCharacter;
  PlayerStateComponent->RedwoodCharacter = Character;
}

// The player state's copy of a column, by its name in a save
static USIOJsonObject *FindCharacterColumn(
  const FRedwoodCharacterBackend &Character, const FString &Name
) {
  if (Name == TEXT("characterCreatorData")) {
    return Character.CharacterCreatorData;
  }
  if (Name == TEXT("metadata")) {
    return Character.Metadata;
  }
  if (Name == TEXT("equippedInventory")) {
    return Character.EquippedInventory;
  }
  if (Name == TEXT("nonequippedInventory")) {
    return Character.NonequippedInventory;
  }
  if (Name == TEXT("progress")) {
    return Character.Progress;
  }
  if (Name == TEXT("data")) {
    return Character.Data;
  }
  if (Name == TEXT("abilitySystem")) {
    return Character.AbilitySystem;
  }
  return nullptr;
}

TSharedPtr<FJsonObject> URedwoodServerGameSubsystem::CreateCharacterDataObject(
  APlayerState *PlayerState,
  bool bForce,
  bool bLastSave,
  APawn *OnlyPawn,
  TSharedPtr<FJsonObject> *OutCustom
) {
  UWorld *World = GetWorld();
  if (!IsValid(World)) {
    UE_LOG(
      LogRedwood,
      Error,
      TEXT("Can't CreateCharacterDataObject: World is not valid")
    );
    return TSharedPtr<FJsonObject>();
  }

  bool bUseBackend = URedwoodCommonGameSubsystem::ShouldUseBackend(World);

  URedwoodPlayerStateComponent *PlayerStateComponent =
    PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>();

  if (IsValid(PlayerStateComponent)) {
    TArray<URedwoodCharacterComponent *> CharacterComponents;
    if (!OnlyPawn) {
      PlayerState->GetComponents<URedwoodCharacterComponent>(CharacterComponents
      );
    }

    APawn *Pawn = OnlyPawn ? OnlyPawn : PlayerState->GetPawn();
    if (Pawn) {
      TArray<URedwoodCharacterComponent *> PawnCharacterComponents;
      Pawn->GetComponents<URedwoodCharacterComponent>(PawnCharacterComponents);
      CharacterComponents.Append(PawnCharacterComponents);
    }

    if (bForce) {
      for (const URedwoodCharacterComponent *CharacterComponent :
           CharacterComponents) {
        if (
          !CharacterComponent->RedwoodCharacterId.IsEmpty() &&
          !CharacterComponent->IsCharacterLoaded()
        ) {
          // Would replace what is saved with the defaults
          UE_LOG(
            LogRedwood,
            Error,
            TEXT("Not saving character %s, because it couldn't be loaded"),
            *PlayerStateComponent->RedwoodCharacter.Id
          );
          return nullptr;
        }
      }
    }

    TArray<TScriptInterface<IRedwoodPersistenceComponentInterface>>
      PersistenceComponents;

    TArray<UActorComponent *> AllComponents;
    if (!OnlyPawn) {
      PlayerState->GetComponents<UActorComponent>(AllComponents);
    }
    if (Pawn) {
      TArray<UActorComponent *> PawnComponents;
      Pawn->GetComponents<UActorComponent>(PawnComponents);
      AllComponents.Append(PawnComponents);
    }

    for (UActorComponent *Component : AllComponents) {
      if (Component->Implements<URedwoodPersistenceComponentInterface>()) {
        PersistenceComponents.Add(
          TScriptInterface<IRedwoodPersistenceComponentInterface>(Component)
        );
      }
    }

    UE_LOG(
      LogRedwood,
      VeryVerbose,
      TEXT("Flushing character %s"),
      *PlayerStateComponent->RedwoodCharacter.Name
    );

    // Which columns of a character component go into this save. A forced
    // save (logout) sends every column the component uses; otherwise only
    // dirty ones with a backend, and every used one when saving to disk.
    auto ShouldSaveColumn = [bForce, bUseBackend](bool bUse, bool bDirty) {
      if (bForce) {
        return bUse;
      }
      return bUseBackend ? bDirty : bUse;
    };

    bool bIsDirty = false;
    TSharedPtr<FJsonObject> CharacterObject = MakeShareable(new FJsonObject);
    CharacterObject->SetStringField(
      TEXT("playerId"), *PlayerStateComponent->RedwoodCharacter.PlayerId
    );
    CharacterObject->SetStringField(
      TEXT("characterId"), *PlayerStateComponent->RedwoodCharacter.Id
    );
    if (PlayerStateComponent->RedwoodHolderEpoch > 0) {
      CharacterObject->SetNumberField(
        TEXT("holderEpoch"), PlayerStateComponent->RedwoodHolderEpoch
      );
    }

    // Character op outcomes are settled in the same transaction as this
    // save's columns, so the ops' effects and acknowledgements commit
    // together (or neither does, and the outcomes are sent again).
    if (bUseBackend && !OnlyPawn &&
        PlayerStateComponent->PendingOpOutcomes.Num() > 0) {
      TArray<TSharedPtr<FJsonValue>> OpsArray;
      for (const TSharedPtr<FJsonObject> &Outcome :
           PlayerStateComponent->PendingOpOutcomes) {
        OpsArray.Add(MakeShareable(new FJsonValueObject(Outcome)));
      }
      CharacterObject->SetArrayField(TEXT("ops"), OpsArray);
    }

    if (!PlayerStateComponent->bTransferring && Pawn) {
      APlayerController *PlayerController =
        Pawn->GetController<APlayerController>();

      if (PlayerController) {
        TSharedPtr<FJsonObject> LastLocationObject =
          MakeShareable(new FJsonObject);

        LastLocationObject->SetStringField(TEXT("proxyId"), ProxyId);
        LastLocationObject->SetStringField(TEXT("zoneName"), ZoneName);

        TSharedPtr<FJsonObject> TransformObject =
          MakeShareable(new FJsonObject);
        TSharedPtr<FJsonObject> LocationObject = MakeShareable(new FJsonObject);
        FVector ActorLocation = Pawn->GetActorLocation();
        LocationObject->SetNumberField(TEXT("x"), ActorLocation.X);
        LocationObject->SetNumberField(TEXT("y"), ActorLocation.Y);
        LocationObject->SetNumberField(TEXT("z"), ActorLocation.Z);
        TransformObject->SetObjectField(TEXT("location"), LocationObject);

        TSharedPtr<FJsonObject> RotationObject = MakeShareable(new FJsonObject);
        FVector ActorRotation = Pawn->GetActorRotation().Euler();
        RotationObject->SetNumberField(TEXT("x"), ActorRotation.X);
        RotationObject->SetNumberField(TEXT("y"), ActorRotation.Y);
        RotationObject->SetNumberField(TEXT("z"), ActorRotation.Z);
        TransformObject->SetObjectField(TEXT("rotation"), RotationObject);

        TSharedPtr<FJsonObject> ControlRotationObject =
          MakeShareable(new FJsonObject);
        FRotator ControlRotation = PlayerController->GetControlRotation();
        ControlRotationObject->SetNumberField(TEXT("x"), ControlRotation.Roll);
        ControlRotationObject->SetNumberField(TEXT("y"), ControlRotation.Pitch);
        ControlRotationObject->SetNumberField(TEXT("z"), ControlRotation.Yaw);
        TransformObject->SetObjectField(
          TEXT("controlRotation"), ControlRotationObject
        );

        LastLocationObject->SetObjectField(TEXT("transform"), TransformObject);

        CharacterObject->SetObjectField(
          TEXT("lastLocation"), LastLocationObject
        );

        bIsDirty = true;
      }
    }

    const auto AddLastPawnSave = [&]() {
      if (!bLastSave || !PlayerStateComponent->LastPawnSave.IsValid()) {
        return;
      }
      for (const auto &Field : PlayerStateComponent->LastPawnSave->Values) {
        const FString Name(*Field.Key);
        // The player state's copy has what the pawn had, and what changed
        // between a kick and the logout.
        USIOJsonObject *Column =
          FindCharacterColumn(PlayerStateComponent->RedwoodCharacter, Name);
        if (IsValid(Column) && Column->GetRootObject().IsValid()) {
          CharacterObject->SetObjectField(Name, Column->GetRootObject());
        } else {
          CharacterObject->SetField(Name, Field.Value);
        }
      }
      bIsDirty = true;
    };

    // If the PlayerStateComponent's dirty flag is set, use that data
    // instead of the character component and broadcast the data changed
    // so character components will sync with the new data
    if (!OnlyPawn && PlayerStateComponent->IsCharacterDataDirty()) {
      // First, because the player state's data wins, as it does with a pawn
      AddLastPawnSave();

      if (
        PlayerStateComponent->RedwoodCharacter.CharacterCreatorData != nullptr &&
        PlayerStateComponent->RedwoodCharacter.CharacterCreatorData->IsValid()
      ) {
        CharacterObject->SetObjectField(
          TEXT("characterCreatorData"),
          PlayerStateComponent->RedwoodCharacter.CharacterCreatorData
            ->GetRootObject()
        );
      }

      if (
        PlayerStateComponent->RedwoodCharacter.Metadata != nullptr &&
        PlayerStateComponent->RedwoodCharacter.Metadata->IsValid()
      ) {
        CharacterObject->SetObjectField(
          TEXT("metadata"),
          PlayerStateComponent->RedwoodCharacter.Metadata->GetRootObject()
        );
      }

      if (
        PlayerStateComponent->RedwoodCharacter.EquippedInventory != nullptr &&
        PlayerStateComponent->RedwoodCharacter.EquippedInventory->IsValid()
      ) {
        CharacterObject->SetObjectField(
          TEXT("equippedInventory"),
          PlayerStateComponent->RedwoodCharacter.EquippedInventory
            ->GetRootObject()
        );
      }

      if (
        PlayerStateComponent->RedwoodCharacter.NonequippedInventory != nullptr &&
        PlayerStateComponent->RedwoodCharacter.NonequippedInventory->IsValid()
      ) {
        CharacterObject->SetObjectField(
          TEXT("nonequippedInventory"),
          PlayerStateComponent->RedwoodCharacter.NonequippedInventory
            ->GetRootObject()
        );
      }

      if (
        PlayerStateComponent->RedwoodCharacter.Progress != nullptr &&
        PlayerStateComponent->RedwoodCharacter.Progress->IsValid()
      ) {
        CharacterObject->SetObjectField(
          TEXT("progress"),
          PlayerStateComponent->RedwoodCharacter.Progress->GetRootObject()
        );
      }

      if (
        PlayerStateComponent->RedwoodCharacter.Data != nullptr &&
        PlayerStateComponent->RedwoodCharacter.Data->IsValid()
      ) {
        CharacterObject->SetObjectField(
          TEXT("data"),
          PlayerStateComponent->RedwoodCharacter.Data->GetRootObject()
        );
      }

      if (
        PlayerStateComponent->RedwoodCharacter.AbilitySystem != nullptr &&
        PlayerStateComponent->RedwoodCharacter.AbilitySystem->IsValid()
      ) {
        CharacterObject->SetObjectField(
          TEXT("abilitySystem"),
          PlayerStateComponent->RedwoodCharacter.AbilitySystem->GetRootObject()
        );
      }

      // Cleared before the broadcast, which runs every component's
      // deserialization (and may mark component columns dirty). Left set,
      // every later flush would resend these columns and broadcast again.
      PlayerStateComponent->ClearDirtyFlags();
      PlayerStateComponent->OnRedwoodCharacterUpdated.Broadcast();

      bIsDirty = true;
    } else {
      for (URedwoodCharacterComponent *CharacterComponent :
           CharacterComponents) {
        // always fill out if not using the backend, or on a forced save
        if (bUseBackend && !bForce &&
              !CharacterComponent->IsCharacterCreatorDataDirty() &&
              !CharacterComponent->IsMetadataDirty() &&
              !CharacterComponent->IsEquippedInventoryDirty() &&
              !CharacterComponent->IsNonequippedInventoryDirty() &&
              !CharacterComponent->IsProgressDirty() &&
              !CharacterComponent->IsDataDirty() &&
              !CharacterComponent->IsAbilitySystemDirty()) {
          continue;
        }

        // Safety rail: refuse to serialize a component whose character identity
        // doesn't match the PlayerState's authoritative character. This stops a
        // stale or un-hydrated pawn-owned URedwoodCharacterComponent from ever
        // contributing empty/default field values to the backend save (which is
        // how prior pawn-possession flows could wipe a character row).
        const FString& ComponentCharId = CharacterComponent->RedwoodCharacterId;
        const FString& AuthoritativeCharId = PlayerStateComponent->RedwoodCharacter.Id;
        if (ComponentCharId.IsEmpty() || ComponentCharId != AuthoritativeCharId) {
          UE_LOG(
            LogRedwood,
            Warning,
            TEXT("Skipping save for RedwoodCharacterComponent on %s: character id '%s' does not match PlayerState character id '%s' (pawn %s)"),
            CharacterComponent->GetOwner() ? *CharacterComponent->GetOwner()->GetName() : TEXT("<null>"),
            *ComponentCharId,
            *AuthoritativeCharId,
            Pawn ? *Pawn->GetName() : TEXT("<none>")
          );
          CharacterComponent->ClearDirtyFlags();
          continue;
        }

        bIsDirty = true;

        AActor *ComponentOwner = CharacterComponent->GetOwner();

        if (ShouldSaveColumn(
              CharacterComponent->bUseCharacterCreatorData,
              CharacterComponent->IsCharacterCreatorDataDirty()
            )) {
          USIOJsonObject *CharacterCreatorData =
            URedwoodCommonGameSubsystem::SerializeBackendData(
              CharacterComponent->bStoreDataInActor
                ? (UObject *)ComponentOwner
                : (UObject *)CharacterComponent,
              CharacterComponent->CharacterCreatorDataVariableName
            );
          if (CharacterCreatorData) {
            PlayerStateComponent->RedwoodCharacter.CharacterCreatorData =
              CharacterCreatorData;
            CharacterObject->SetObjectField(
              TEXT("characterCreatorData"),
              CharacterCreatorData->GetRootObject()
            );
          }
        }

        if (ShouldSaveColumn(
              CharacterComponent->bUseMetadata,
              CharacterComponent->IsMetadataDirty()
            )) {
          USIOJsonObject *Metadata =
            URedwoodCommonGameSubsystem::SerializeBackendData(
              CharacterComponent->bStoreDataInActor
                ? (UObject *)ComponentOwner
                : (UObject *)CharacterComponent,
              CharacterComponent->MetadataVariableName
            );
          if (Metadata) {
            PlayerStateComponent->RedwoodCharacter.Metadata = Metadata;
            CharacterObject->SetObjectField(
              TEXT("metadata"), Metadata->GetRootObject()
            );
          }
        }

        if (ShouldSaveColumn(
              CharacterComponent->bUseEquippedInventory,
              CharacterComponent->IsEquippedInventoryDirty()
            )) {
          USIOJsonObject *EquippedInventory =
            URedwoodCommonGameSubsystem::SerializeBackendData(
              CharacterComponent->bStoreDataInActor
                ? (UObject *)ComponentOwner
                : (UObject *)CharacterComponent,
              CharacterComponent->EquippedInventoryVariableName
            );
          if (EquippedInventory) {
            PlayerStateComponent->RedwoodCharacter.EquippedInventory =
              EquippedInventory;
            CharacterObject->SetObjectField(
              TEXT("equippedInventory"), EquippedInventory->GetRootObject()
            );
          }
        }

        if (ShouldSaveColumn(
              CharacterComponent->bUseNonequippedInventory,
              CharacterComponent->IsNonequippedInventoryDirty()
            )) {
          USIOJsonObject *NonequippedInventory =
            URedwoodCommonGameSubsystem::SerializeBackendData(
              CharacterComponent->bStoreDataInActor
                ? (UObject *)ComponentOwner
                : (UObject *)CharacterComponent,
              CharacterComponent->NonequippedInventoryVariableName
            );
          if (NonequippedInventory) {
            PlayerStateComponent->RedwoodCharacter.NonequippedInventory =
              NonequippedInventory;
            CharacterObject->SetObjectField(
              TEXT("nonequippedInventory"),
              NonequippedInventory->GetRootObject()
            );
          }
        }

        if (ShouldSaveColumn(
              CharacterComponent->bUseProgress,
              CharacterComponent->IsProgressDirty()
            )) {
          USIOJsonObject *Progress =
            URedwoodCommonGameSubsystem::SerializeBackendData(
              CharacterComponent->bStoreDataInActor
                ? (UObject *)ComponentOwner
                : (UObject *)CharacterComponent,
              CharacterComponent->ProgressVariableName
            );
          if (Progress) {
            PlayerStateComponent->RedwoodCharacter.Progress = Progress;
            CharacterObject->SetObjectField(
              TEXT("progress"), Progress->GetRootObject()
            );
          }
        }

        if (ShouldSaveColumn(
              CharacterComponent->bUseData,
              CharacterComponent->IsDataDirty()
            )) {
          USIOJsonObject *CharData =
            URedwoodCommonGameSubsystem::SerializeBackendData(
              CharacterComponent->bStoreDataInActor
                ? (UObject *)ComponentOwner
                : (UObject *)CharacterComponent,
              CharacterComponent->DataVariableName
            );
          if (CharData) {
            PlayerStateComponent->RedwoodCharacter.Data = CharData;
            CharacterObject->SetObjectField(
              TEXT("data"), CharData->GetRootObject()
            );
          }
        }

        if (ShouldSaveColumn(
              CharacterComponent->bUseAbilitySystem,
              CharacterComponent->IsAbilitySystemDirty()
            )) {
          USIOJsonObject *AbilitySystem =
            URedwoodCommonGameSubsystem::SerializeBackendData(
              CharacterComponent->bStoreDataInActor
                ? (UObject *)ComponentOwner
                : (UObject *)CharacterComponent,
              CharacterComponent->AbilitySystemVariableName
            );
          if (AbilitySystem) {
            PlayerStateComponent->RedwoodCharacter.AbilitySystem =
              AbilitySystem;
            CharacterObject->SetObjectField(
              TEXT("abilitySystem"), AbilitySystem->GetRootObject()
            );
          }
        }

        CharacterComponent->ClearDirtyFlags();
      }

      AddLastPawnSave();
    }

    const auto ValuesBefore = CharacterObject->Values;
    for (TScriptInterface<IRedwoodPersistenceComponentInterface>
           ComponentInterface : PersistenceComponents) {
      IRedwoodPersistenceComponentInterface *PersistenceComponent =
        ComponentInterface.GetInterface();
      if (
        PersistenceComponent &&
        (!OnlyPawn || PersistenceComponent->IsPersistedDataLoaded())
      ) {
        if (PersistenceComponent->AddPersistedData(CharacterObject, bForce)) {
          bIsDirty = true;
        }
      }
    }

    if (OutCustom) {
      *OutCustom = MakeShared<FJsonObject>();
      for (const auto &Field : CharacterObject->Values) {
        const TSharedPtr<FJsonValue> *Before = ValuesBefore.Find(Field.Key);
        if (!Before || *Before != Field.Value) {
          (*OutCustom)->SetField(FString(*Field.Key), Field.Value);
        }
      }
    }

    // Last, as the persistence components of a pawn are
    if (bLastSave && PlayerStateComponent->LastPawnCustomSave.IsValid()) {
      for (const auto &Field :
           PlayerStateComponent->LastPawnCustomSave->Values) {
        CharacterObject->SetField(FString(*Field.Key), Field.Value);
        bIsDirty = true;
      }
    }

    if (!bIsDirty) {
      return TSharedPtr<FJsonObject>();
    }

    return CharacterObject;
  } else {
    UE_LOG(
      LogRedwood,
      Error,
      TEXT("PlayerState does not have a URedwoodPlayerStateComponent")
    );
    return TSharedPtr<FJsonObject>();
  }
}

void URedwoodServerGameSubsystem::InitialDataLoad(FRedwoodDelegate OnComplete) {
  InitialDataLoadCompleteDelegate = OnComplete;

  if (URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld())) {
    InitialDataWorld = GetWorld();
    InitialDataAttempts = 0;
    RequestInitialData();
  } else {
    // load from disk
    FString SavePath =
      FPaths::ProjectSavedDir() / TEXT("Persistence") / TEXT("Maps");
    FPaths::NormalizeDirectoryName(SavePath);

    if (!FPaths::DirectoryExists(SavePath)) {
      IFileManager::Get().MakeDirectory(*SavePath, true);
    }

    UWorld *World = GetWorld();
    if (!IsValid(World)) {
      UE_LOG(
        LogRedwood, Error, TEXT("Can't InitialDataLoad: World is not valid")
      );
      return;
    }

    FString MapName = World->GetMapName();

    FString MapSavePath = SavePath / MapName + TEXT(".json");

    TSharedPtr<FJsonObject> MapJsonObject;
    if (FPaths::FileExists(MapSavePath)) {
      FString JsonString;
      FFileHelper::LoadFileToString(JsonString, *MapSavePath);

      TSharedRef<TJsonReader<>> Reader =
        TJsonReaderFactory<>::Create(JsonString);
      if (!FJsonSerializer::Deserialize(Reader, MapJsonObject)) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("Failed to deserialize JSON for map %s"),
          *MapName
        );
      }
    } else {
      UE_LOG(
        LogRedwood,
        Log,
        TEXT(
          "URedwoodServerGameSubsystem::InitialDataLoad: No saved data for map %s"
        ),
        *MapName
      );
      MapJsonObject = MakeShareable(new FJsonObject);
    }

    PostInitialDataLoad(MapJsonObject);
  }
}

void URedwoodServerGameSubsystem::RequestInitialData() {
  GetGameInstance()->GetTimerManager().ClearTimer(InitialDataTimer);
  const TWeakObjectPtr<UWorld> ForWorld = InitialDataWorld;
  if (!ForWorld.IsValid() || ForWorld.Get() != GetWorld()) {
    // The game mode of the next map asks for itself.
    return;
  }

  SendToSidecar(
    TEXT("realm:servers:session:persistence:initial-load"),
    MakeShared<FJsonObject>(),
    [this, ForWorld](const FRedwoodAnswer &Answer) {
      if (!ForWorld.IsValid() || ForWorld.Get() != GetWorld()) {
        return;
      }
      if (Answer.Error.IsEmpty()) {
        UE_LOG(LogRedwood, Log, TEXT("Loaded initial data"));
        PostInitialDataLoad(Answer.Object);
        return;
      }

      // Nothing is saved before this succeeds, so that an empty world never
      // overwrites the saved one.
      const float Seconds =
        FRedwoodRequests::GetRetrySeconds(InitialDataAttempts++);
      UE_LOG(
        LogRedwood,
        Error,
        TEXT("Failed to load initial data, trying again in %.0f seconds: %s"),
        Seconds,
        *Answer.Error
      );
      GetGameInstance()->GetTimerManager().SetTimer(
        InitialDataTimer,
        this,
        &URedwoodServerGameSubsystem::RequestInitialData,
        Seconds,
        false
      );
    }
  );
}

void URedwoodServerGameSubsystem::PostInitialDataLoad(
  TSharedPtr<FJsonObject> InitialLoadJsonObject
) {
  FRedwoodInitialLoadData InitialLoad =
    URedwoodCommonGameSubsystem::ParseInitialLoadData(InitialLoadJsonObject);

  UWorld *World = GetWorld();
  if (!IsValid(World)) {
    UE_LOG(
      LogRedwood, Error, TEXT("Can't PostInitialDataLoad: World is not valid")
    );
    return;
  }

  AGameStateBase *GameState = World->GetGameState();
  if (!IsValid(GameState)) {
    UE_LOG(
      LogRedwood,
      Error,
      TEXT("Can't PostInitialDataLoad: GameState is not valid")
    );
    return;
  }

  TArray<URedwoodSyncComponent *> GameStateSyncComponents;
  GameState->GetComponents<URedwoodSyncComponent>(GameStateSyncComponents);
  for (URedwoodSyncComponent *GameStateSync : GameStateSyncComponents) {
    if (GameStateSync->RedwoodId == TEXT("proxy") || (GameStateSyncComponents.Num() == 1 && GameStateSync->RedwoodId.IsEmpty())) {
      UpdateSyncItemData(GameStateSync, InitialLoad.Data);
    } else if (GameStateSync->RedwoodId == TEXT("zone")) {
      UpdateSyncItemData(GameStateSync, InitialLoad.ZoneData);
    }
  }

  for (FRedwoodSyncItem &Item : InitialLoad.Items) {
    UpdateSyncItem(Item);
  }

  bInitialDataLoaded = true;
  InitialDataLoadCompleteDelegate.ExecuteIfBound();
  SendNewSyncForPersistentItemsToSidecar();
}

void URedwoodServerGameSubsystem::UpdateSyncItem(FRedwoodSyncItem &Item) {
  UWorld *World = GetWorld();
  if (!IsValid(World)) {
    UE_LOG(LogRedwood, Error, TEXT("Can't UpdateSyncItem: World is not valid"));
    return;
  }

  URedwoodSyncComponent *SyncItemComponent = nullptr;
  bool bGameStateComponent =
    Item.State.Id == TEXT("proxy") || Item.State.Id == TEXT("zone");

  if (bGameStateComponent) {
    AGameStateBase *GameState = World->GetGameState();
    if (!IsValid(GameState)) {
      UE_LOG(
        LogRedwood, Error, TEXT("Can't UpdateSyncItem: GameState is not valid")
      );
      return;
    }

    TArray<URedwoodSyncComponent *> GameStateSyncComponents;
    GameState->GetComponents<URedwoodSyncComponent>(GameStateSyncComponents);
    for (URedwoodSyncComponent *GameStateSync : GameStateSyncComponents) {
      if (GameStateSync->RedwoodId == Item.State.Id) {
        SyncItemComponent = GameStateSync;
        break;
      }
    }

    if (SyncItemComponent == nullptr) {
      UE_LOG(
        LogRedwood,
        Error,
        TEXT(
          "Can't UpdateSyncItem: GameState has no RedwoodSyncComponent with id %s"
        ),
        *Item.State.Id
      );
      return;
    }
  } else {
    if (TWeakObjectPtr<URedwoodSyncComponent> *WeakPtr = SyncItemComponentsById.Find(Item.State.Id)) {
      SyncItemComponent = WeakPtr->Get();
      if (SyncItemComponent == nullptr) {
        // entry was GC'd; drop it and respawn below
        SyncItemComponentsById.Remove(Item.State.Id);
      }
    }

    if (SyncItemComponent == nullptr) {
      // spawn it
      URedwoodSyncItemAsset *ItemType = nullptr;
      AActor *Actor = nullptr;
      if (TWeakObjectPtr<URedwoodSyncItemAsset> *WeakItemType =
      SyncItemTypesByTypeId.Find(Item.State.TypeId)) {
        ItemType = WeakItemType->Get();
      }

      if (!IsValid(ItemType)) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT(
            "Can't spawn SyncItemComponent of type %s because it's not registered"
          ),
          *Item.State.TypeId
        );
        return;
      }

      TSoftClassPtr<AActor> ActorClass = ItemType->ActorClass;
      if (ActorClass.IsNull()) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT(
            "Can't spawn SyncItemComponent of type %s because it has no ActorClass"
          ),
          *Item.State.TypeId
        );
        return;
      }

      Actor = World->SpawnActor<AActor>(ActorClass.Get());

      if (Actor == nullptr) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("Failed to spawn SyncItemComponent of type %s"),
          *Item.State.TypeId
        );
        return;
      }

      SyncItemComponent = Actor->GetComponentByClass<URedwoodSyncComponent>();

      if (SyncItemComponent == nullptr) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT(
            "Spawned actor for SyncItemComponent of type %s, but the actor has no RedwoodSyncComponent"
          ),
          *Item.State.TypeId
        );
        return;
      }

      SyncItemComponent->RedwoodId = Item.State.Id;
      SyncItemComponent->SkipInitialSave();

      SyncItemComponentsById.Add(Item.State.Id, SyncItemComponent);
    }
  }

  if (!bGameStateComponent) {
    UpdateSyncItemState(SyncItemComponent, Item.State);
  }

  UpdateSyncItemData(SyncItemComponent, Item.Data);

  if (!bGameStateComponent) {
    UpdateSyncItemMovement(SyncItemComponent, Item.Movement);
  }
}

void URedwoodServerGameSubsystem::UpdateSyncItemState(
  URedwoodSyncComponent *SyncItemComponent, FRedwoodSyncItemState &ItemState
) {
  if (IsValid(SyncItemComponent)) {
    SyncItemComponent->ZoneName = ItemState.ZoneName;
  }
}

void URedwoodServerGameSubsystem::UpdateSyncItemMovement(
  URedwoodSyncComponent *SyncItemComponent,
  FRedwoodSyncItemMovement &ItemMovement
) {
  if (IsValid(SyncItemComponent)) {
    AActor *Actor = SyncItemComponent->GetOwner();
    USceneComponent *ActorRootComponent = Actor->GetRootComponent();

    if (ActorRootComponent == nullptr) {
      UE_LOG(
        LogRedwood,
        Error,
        TEXT(
          "SyncItemComponent %s has no root component; can't update transform"
        ),
        *SyncItemComponent->RedwoodId
      );
      return;
    }

    ActorRootComponent->SetWorldTransform(ItemMovement.Transform);
  }
}

void URedwoodServerGameSubsystem::UpdateSyncItemData(
  URedwoodSyncComponent *SyncItemComponent, USIOJsonObject *InData
) {
  if (IsValid(SyncItemComponent) && IsValid(InData)) {
    AActor *Actor = SyncItemComponent->GetOwner();
    bool bErrored = false;
    bool bDirty = URedwoodCommonGameSubsystem::DeserializeBackendData(
      SyncItemComponent->bStoreDataInActor ? (UObject *)Actor
                                           : (UObject *)SyncItemComponent,
      InData,
      SyncItemComponent->DataVariableName,
      SyncItemComponent->LatestDataSchemaVersion,
      bErrored
    );

    if (bDirty) {
      SyncItemComponent->MarkDataDirty();
    }

    SyncItemComponent->DataUpdated.Broadcast();
  }
}

void URedwoodServerGameSubsystem::FlushZoneData() {
  if (URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld()) &&
      !IsSidecarConnected()) {
    // What changed stays marked until there is a connection.
    return;
  }

  TSharedPtr<FJsonObject> ZoneData = MakeShareable(new FJsonObject);

  bool bZoneDataDirty = false;

  UWorld *World = GetWorld();
  if (!IsValid(World)) {
    UE_LOG(LogRedwood, Error, TEXT("Can't FlushZoneData: World is not valid"));
    return;
  }

  AGameStateBase *GameState = World->GetGameState();
  if (!IsValid(GameState)) {
    UE_LOG(
      LogRedwood, Error, TEXT("Can't FlushZoneData: GameState is not valid")
    );
    return;
  }

  TArray<URedwoodSyncComponent *> GameStateSyncComponents;
  GameState->GetComponents<URedwoodSyncComponent>(GameStateSyncComponents);
  for (URedwoodSyncComponent *GameStateSync : GameStateSyncComponents) {
    if (!URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld()) ||
        GameStateSync->IsDataDirty(true) ||
        GameStateSync->ShouldDoInitialSave()) {
      // always add the data if we're not using the backend

      if (GameStateSync->IsDataDirty(true)) {
        bZoneDataDirty = true;
        GameStateSync->ClearDirtyFlags(true);
      }

      if (GameStateSync->ShouldDoInitialSave() && GameStateSync->bPersistChanges) {
        bZoneDataDirty = true;
        GameStateSync->SkipInitialSave();
      }

      USIOJsonObject *DataObject =
        URedwoodCommonGameSubsystem::SerializeBackendData(
          GameStateSync->bStoreDataInActor ? (UObject *)GameState
                                           : (UObject *)GameStateSync,
          GameStateSync->DataVariableName
        );

      if (GameStateSync->RedwoodId == TEXT("proxy") || (GameStateSyncComponents.Num() == 1 && GameStateSync->RedwoodId.IsEmpty())) {
        ZoneData->SetObjectField(TEXT("data"), DataObject->GetRootObject());
      } else if (GameStateSync->RedwoodId == TEXT("zone")) {
        ZoneData->SetObjectField(TEXT("zoneData"), DataObject->GetRootObject());
      }
    }
  }

  // get data from SyncItemComponentsById
  TArray<TSharedPtr<FJsonValue>> PersistentItemsArray;
  for (auto It = SyncItemComponentsById.CreateIterator(); It; ++It) {
    TWeakObjectPtr<URedwoodSyncComponent> &WeakComp = It.Value();

    URedwoodSyncComponent *SyncItemComponent = WeakComp.Get();

    if (SyncItemComponent == nullptr) {
      It.RemoveCurrent(); // remove dead entry safely
      continue;
    }

    if (SyncItemComponent->RedwoodId == TEXT("proxy") || SyncItemComponent->RedwoodId == TEXT("zone")) {
      // don't save the proxy/world data here
      continue;
    }

    bool bUpdateItem = (SyncItemComponent->IsMovementDirty(true) ||
                        SyncItemComponent->IsDataDirty(true) ||
                        SyncItemComponent->ShouldDoInitialSave()) &&
      SyncItemComponent->bPersistChanges;

    if (!URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld()) || bUpdateItem) {
      // always add the data if we're not using the backend

      if (bUpdateItem) {
        bZoneDataDirty = true;
      }

      TSharedPtr<FJsonObject> ItemObject = MakeShareable(new FJsonObject());

      ItemObject->SetStringField(TEXT("id"), SyncItemComponent->RedwoodId);
      ItemObject->SetStringField(
        TEXT("typeId"), SyncItemComponent->RedwoodTypeId
      );

      // This flag should be redundant as we already checked the bools above
      // but we'll keep it just for now.
      bool bItemShouldBeSaved = false;

      if (!URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld()) ||
          SyncItemComponent->IsMovementDirty(true) ||
          SyncItemComponent->ShouldDoInitialSave()) {
        bItemShouldBeSaved = true;

        ItemObject->SetObjectField(
          TEXT("transform"),
          URedwoodCommonGameSubsystem::SerializeWorldTransform(
            SyncItemComponent->GetOwner()->GetTransform()
          )
        );
      }

      if (!URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld()) ||
          SyncItemComponent->IsDataDirty(true) ||
          SyncItemComponent->ShouldDoInitialSave()) {
        bItemShouldBeSaved = true;

        USIOJsonObject *DataObject =
          URedwoodCommonGameSubsystem::SerializeBackendData(
            SyncItemComponent->bStoreDataInActor
              ? (UObject *)SyncItemComponent->GetOwner()
              : (UObject *)SyncItemComponent,
            SyncItemComponent->DataVariableName
          );
        ItemObject->SetObjectField(TEXT("data"), DataObject->GetRootObject());
      }

      if (SyncItemComponent->ShouldDoInitialSave()) {
        SyncItemComponent->SkipInitialSave();
      }

      SyncItemComponent->ClearDirtyFlags(true);

      if (bItemShouldBeSaved) {
        TSharedPtr<FJsonValueObject> Value =
          MakeShareable(new FJsonValueObject(ItemObject));
        PersistentItemsArray.Add(Value);
      }
    }
  }

  ZoneData->SetArrayField(TEXT("persistentItems"), PersistentItemsArray);

  if (bZoneDataDirty) {
    if (URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld())) {
      Sidecar->Emit(
        TEXT("realm:servers:session:persistence:update-zone"), ZoneData
      );
    } else {
      // save to disk

      UE_LOG(LogRedwood, Log, TEXT("Saving zone data to disk"));

      FString SavePath =
        FPaths::ProjectSavedDir() / TEXT("Persistence") / TEXT("Maps");
      FPaths::NormalizeDirectoryName(SavePath);

      if (!FPaths::DirectoryExists(SavePath)) {
        IFileManager::Get().MakeDirectory(*SavePath, true);
      }

      FString MapName = World->GetMapName();
      FString MapSavePath = SavePath / MapName + TEXT(".json");

      FString JsonString;
      TSharedRef<TJsonWriter<>> Writer =
        TJsonWriterFactory<>::Create(&JsonString);
      FJsonSerializer::Serialize(ZoneData.ToSharedRef(), Writer);

      FFileHelper::SaveStringToFile(JsonString, *MapSavePath);
    }
  }
}

void URedwoodServerGameSubsystem::RegisterSyncComponent(
  URedwoodSyncComponent *InComponent, bool bDelayNewSync
) {
  if (InComponent == nullptr) {
    UE_LOG(
      LogRedwood, Error, TEXT("Can't register null URedwoodSyncComponent")
    );
    return;
  }

  if (SyncItemComponentsById.FindRef(InComponent->RedwoodId) != nullptr) {
    return;
  }

  // this should be a newly spawned item that didn't get synced in externally,
  // register it as a new sync item

  if (InComponent->RedwoodId.IsEmpty()) {
    InComponent->RedwoodId = FGuid::NewGuid().ToString();
  }

  InComponent->ZoneName = ZoneName;

  SyncItemComponentsById.Add(InComponent->RedwoodId, InComponent);

  UClass *ActorClass = InComponent->GetOwner()->GetClass();
  for (auto It = SyncItemTypesByTypeId.CreateIterator(); It; ++It) {
    TWeakObjectPtr<URedwoodSyncItemAsset> WeakSyncItemType = It.Value();

    if (URedwoodSyncItemAsset *SyncItemType = WeakSyncItemType.Get()) {
      if (SyncItemType->ActorClass.Get() == ActorClass) {
        InComponent->RedwoodTypeId = It.Key();
        break;
      }
    } else {
      It.RemoveCurrent(); // remove dead entry safely
    }
  }

  if (InComponent->RedwoodTypeId.IsEmpty()) {
    UE_LOG(
      LogRedwood,
      Error,
      TEXT(
        "Failed to find a SyncItemAsset with an ActorClass of %s for SyncItemComponent %s"
      ),
      *ActorClass->GetName(),
      *InComponent->RedwoodId
    );
  }

  if (!bDelayNewSync || bInitialDataLoaded) {
    SendNewSyncItemToSidecar(InComponent);
  } else {
    DelayedNewSyncItems.Add(InComponent);
  }
}

void URedwoodServerGameSubsystem::SendNewSyncItemToSidecar(
  URedwoodSyncComponent *InComponent
) {
  if (URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld())) {
    if (!IsSidecarConnected()) {
      // The reconnect sends it.
      DelayedNewSyncItems.Add(InComponent);
      return;
    }

    TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);

    TSharedPtr<FJsonObject> StateObject = MakeShareable(new FJsonObject);
    StateObject->SetStringField(TEXT("id"), InComponent->RedwoodId);
    StateObject->SetStringField(TEXT("typeId"), InComponent->RedwoodTypeId);
    StateObject->SetBoolField(TEXT("destroyed"), false);
    StateObject->SetStringField(TEXT("zoneName"), InComponent->ZoneName);

    Payload->SetObjectField(TEXT("state"), StateObject);

    TSharedPtr<FJsonObject> MovementObject = MakeShareable(new FJsonObject);
    MovementObject->SetObjectField(
      TEXT("transform"),
      URedwoodCommonGameSubsystem::SerializeWorldTransform(
        InComponent->GetOwner()->GetTransform()
      )
    );

    Payload->SetObjectField(TEXT("movement"), MovementObject);

    USIOJsonObject *DataObject =
      URedwoodCommonGameSubsystem::SerializeBackendData(
        InComponent->bStoreDataInActor ? (UObject *)InComponent->GetOwner()
                                       : (UObject *)InComponent,
        InComponent->DataVariableName
      );
    Payload->SetObjectField(TEXT("data"), DataObject->GetRootObject());

    UE_LOG(
      LogRedwood,
      Log,
      TEXT("Sending new sync item %s (type %s) to backend"),
      *InComponent->RedwoodId,
      *InComponent->RedwoodTypeId
    );

    Sidecar->Emit(TEXT("realm:servers:session:sync:new"), Payload);
  }
}

void URedwoodServerGameSubsystem::SendNewSyncForPersistentItemsToSidecar() {
  const TSet<TWeakObjectPtr<URedwoodSyncComponent>> NewItems =
    MoveTemp(DelayedNewSyncItems);
  DelayedNewSyncItems.Reset();
  for (const TWeakObjectPtr<URedwoodSyncComponent> &NewItem : NewItems) {
    if (URedwoodSyncComponent *SyncItemComponent = NewItem.Get()) {
      SendNewSyncItemToSidecar(SyncItemComponent);
    }
  }
}

void URedwoodServerGameSubsystem::PutBlob(
  const FString &Key,
  const TArray<uint8> &Value,
  FRedwoodErrorOutputDelegate OnComplete
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);

  Payload->SetStringField(TEXT("id"), "game-server");
  Payload->SetStringField(TEXT("key"), Key);

  TSharedPtr<FJsonValueBinary> BinaryValue =
    MakeShareable(new FJsonValueBinary(Value));
  Payload->SetField(TEXT("blob"), BinaryValue);

  SendToSidecar(
    TEXT("realm:blobs:put"),
    Payload,
    [OnComplete](const FRedwoodAnswer &Answer) {
      OnComplete.ExecuteIfBound(Answer.Error);
    }
  );
}

void URedwoodServerGameSubsystem::GetBlob(
  const FString &Key, FRedwoodGetBlobOutputDelegate OnComplete
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);

  Payload->SetStringField(TEXT("id"), "game-server");
  Payload->SetStringField(TEXT("key"), Key);

  SendToSidecar(
    TEXT("realm:blobs:get"),
    Payload,
    [OnComplete](const FRedwoodAnswer &Answer) {
      FRedwoodGetBlobOutput Output;
      Output.Error = Answer.Error;
      if (Output.Error.IsEmpty()) {
        const TSharedPtr<FJsonValue> Value =
          Answer.Object->TryGetField(TEXT("blob"));
        if (Value.IsValid() && FJsonValueBinary::IsBinary(Value)) {
          Output.Blob = FJsonValueBinary::AsBinary(Value);
        } else {
          Output.Error = TEXT("Failed to parse blob");
        }
      }
      OnComplete.ExecuteIfBound(Output);
    }
  );
}

void URedwoodServerGameSubsystem::PutSaveGame(
  const FString &Key, USaveGame *Value, FRedwoodErrorOutputDelegate OnComplete
) {
  TSharedRef<TArray<uint8>> ObjectBytes(new TArray<uint8>());

  if (UGameplayStatics::SaveGameToMemory(Value, *ObjectBytes) && (ObjectBytes->Num() > 0)) {
    PutBlob(Key, *ObjectBytes, OnComplete);
  } else {
    OnComplete.ExecuteIfBound(TEXT("Failed to serialize SaveGame"));
  }
}

void URedwoodServerGameSubsystem::GetSaveGame(
  const FString &Key, FRedwoodGetSaveGameOutputDelegate OnComplete
) {
  GetBlob(
    Key,
    FRedwoodGetBlobOutputDelegate::CreateLambda(
      [this, OnComplete](FRedwoodGetBlobOutput Response) {
        FRedwoodGetSaveGameOutput Output;

        if (!Response.Error.IsEmpty()) {
          Output.Error = Response.Error;
          Output.SaveGame = nullptr;
          OnComplete.ExecuteIfBound(Output);
          return;
        }

        if (Response.Blob.Num() > 0) {
          Output.SaveGame = UGameplayStatics::LoadGameFromMemory(Response.Blob);
        }

        OnComplete.ExecuteIfBound(Output);
      }
    )
  );
}

static TArray<TSharedPtr<FJsonValue>> RedwoodMakeJsonStringArray(
  const TArray<FString> &Values
) {
  TArray<TSharedPtr<FJsonValue>> JsonValues;
  for (const FString &Value : Values) {
    JsonValues.Add(MakeShareable(new FJsonValueString(Value)));
  }
  return JsonValues;
}

void URedwoodServerGameSubsystem::EmitPersistentItemsRequest(
  const FString &EventName,
  TSharedPtr<FJsonObject> Payload,
  FRedwoodPersistentItemsOutputDelegate OnOutput
) {
  SendToSidecar(EventName, Payload, [OnOutput](const FRedwoodAnswer &Answer) {
    FRedwoodPersistentItemsOutput Output;
    if (Answer.Object.IsValid()) {
      Output =
        URedwoodCommonGameSubsystem::ParsePersistentItemsOutput(Answer.Object);
    }
    Output.Error = Answer.Error;
    OnOutput.ExecuteIfBound(Output);
  });
}

void URedwoodServerGameSubsystem::EmitPersistentItemsTreeRequest(
  const FString &EventName,
  TSharedPtr<FJsonObject> Payload,
  FRedwoodPersistentItemsTreeOutputDelegate OnOutput
) {
  // The parsed nodes are UObjects, so they need an owner that outlives
  // the parse; the subsystem is the longest-lived thing in reach here.
  // Callers that hold onto the result past the callback should keep it
  // in a UPROPERTY, as the async Blueprint nodes do.
  TWeakObjectPtr<URedwoodServerGameSubsystem> WeakThis(this);

  SendToSidecar(
    EventName,
    Payload,
    [OnOutput, WeakThis](const FRedwoodAnswer &Answer) {
      FRedwoodPersistentItemsTreeOutput Output;
      if (Answer.Object.IsValid()) {
        Output = URedwoodCommonGameSubsystem::ParsePersistentItemsTreeOutput(
          Answer.Object, WeakThis.Get()
        );
      }
      Output.Error = Answer.Error;
      OnOutput.ExecuteIfBound(Output);
    }
  );
}

void URedwoodServerGameSubsystem::FetchPersistentItems(
  const FRedwoodPersistentItemsFilter &Filter,
  FRedwoodPersistentItemsTreeOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);

  if (Filter.ItemIds.Num() > 0) {
    Payload->SetArrayField(
      TEXT("itemIds"), RedwoodMakeJsonStringArray(Filter.ItemIds)
    );
  }
  if (Filter.OwnerCharacterIds.Num() > 0) {
    Payload->SetArrayField(
      TEXT("ownerCharacterIds"),
      RedwoodMakeJsonStringArray(Filter.OwnerCharacterIds)
    );
  }
  if (Filter.ParentIds.Num() > 0) {
    Payload->SetArrayField(
      TEXT("parentIds"), RedwoodMakeJsonStringArray(Filter.ParentIds)
    );
  }

  Payload->SetBoolField(
    TEXT("includeDescendants"), Filter.bIncludeDescendants
  );

  if (Filter.MaxDepth > 0) {
    Payload->SetNumberField(TEXT("maxDepth"), Filter.MaxDepth);
  }

  EmitPersistentItemsTreeRequest(
    TEXT("realm:servers:session:items:fetch"), Payload, OnOutput
  );
}

void URedwoodServerGameSubsystem::FetchCharacterPersistentItems(
  const FString &CharacterId, FRedwoodPersistentItemsTreeOutputDelegate OnOutput
) {
  FRedwoodPersistentItemsFilter Filter;
  Filter.OwnerCharacterIds.Add(CharacterId);
  Filter.bIncludeDescendants = true;

  FetchPersistentItems(Filter, OnOutput);
}

void URedwoodServerGameSubsystem::SendNearbyChatMessage(
  const FString &SenderCharacterId,
  const FString &Message,
  const FVector &Location,
  const TArray<FString> &RecipientCharacterIds
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("id"), InstanceId);
  Payload->SetStringField(TEXT("senderCharacterId"), SenderCharacterId);
  Payload->SetStringField(TEXT("body"), Message);
  Payload->SetNumberField(TEXT("x"), Location.X);
  Payload->SetNumberField(TEXT("y"), Location.Y);
  Payload->SetNumberField(TEXT("z"), Location.Z);

  TArray<TSharedPtr<FJsonValue>> Recipients;
  for (const FString &RecipientId : RecipientCharacterIds) {
    Recipients.Add(MakeShareable(new FJsonValueString(RecipientId)));
  }
  Payload->SetArrayField(TEXT("recipientCharacterIds"), Recipients);

  SendToSidecar(
    TEXT("realm:chat:nearby:send"),
    Payload,
    [](const FRedwoodAnswer &Answer) {
      if (!Answer.Error.IsEmpty()) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("Failed to send nearby chat message: %s"),
          *Answer.Error
        );
      }
    }
  );
}

void URedwoodServerGameSubsystem::SendTeamChatMessage(
  const FString &SenderCharacterId,
  const FString &Message,
  const TArray<FString> &RecipientCharacterIds,
  const FString &TeamId
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("id"), InstanceId);
  Payload->SetStringField(TEXT("senderCharacterId"), SenderCharacterId);
  Payload->SetStringField(TEXT("body"), Message);
  if (!TeamId.IsEmpty()) {
    Payload->SetStringField(TEXT("teamId"), TeamId);
  }

  TArray<TSharedPtr<FJsonValue>> Recipients;
  for (const FString &RecipientId : RecipientCharacterIds) {
    Recipients.Add(MakeShareable(new FJsonValueString(RecipientId)));
  }
  Payload->SetArrayField(TEXT("recipientCharacterIds"), Recipients);

  SendToSidecar(
    TEXT("realm:chat:team:send"),
    Payload,
    [](const FRedwoodAnswer &Answer) {
      if (!Answer.Error.IsEmpty()) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("Failed to send team chat message: %s"),
          *Answer.Error
        );
      }
    }
  );
}

void URedwoodServerGameSubsystem::SavePersistentItems(
  const TArray<FRedwoodSavePersistentItem> &Items,
  FRedwoodPersistentItemsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);

  TArray<TSharedPtr<FJsonValue>> ItemsArray;
  for (const FRedwoodSavePersistentItem &Item : Items) {
    TSharedPtr<FJsonObject> ItemObj = MakeShareable(new FJsonObject);

    ItemObj->SetStringField(TEXT("typeId"), Item.TypeId);

    if (!Item.Id.IsEmpty()) {
      ItemObj->SetStringField(TEXT("id"), Item.Id);
    }
    if (!Item.ParentId.IsEmpty()) {
      ItemObj->SetStringField(TEXT("parentId"), Item.ParentId);
    }
    if (!Item.OwnerCharacterId.IsEmpty()) {
      ItemObj->SetStringField(
        TEXT("ownerCharacterId"), Item.OwnerCharacterId
      );
    }
    if (Item.bOwnedByProxy) {
      ItemObj->SetBoolField(TEXT("ownedByProxy"), true);

      if (!Item.ProxyZoneName.IsEmpty()) {
        ItemObj->SetStringField(TEXT("proxyZoneName"), Item.ProxyZoneName);
      }
      if (Item.bHasProxyTransform) {
        ItemObj->SetObjectField(
          TEXT("proxyTransform"),
          URedwoodCommonGameSubsystem::SerializeWorldTransform(
            Item.ProxyTransform
          )
        );
      }
    }
    if (IsValid(Item.Data)) {
      ItemObj->SetObjectField(TEXT("data"), Item.Data->GetRootObject());
    }

    ItemsArray.Add(MakeShareable(new FJsonValueObject(ItemObj)));
  }

  Payload->SetArrayField(TEXT("items"), ItemsArray);

  EmitPersistentItemsRequest(
    TEXT("realm:servers:session:items:save"), Payload, OnOutput
  );
}

void URedwoodServerGameSubsystem::MovePersistentItemsToParent(
  const TArray<FString> &ItemIds,
  const FString &NewParentId,
  FRedwoodPersistentItemsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetArrayField(
    TEXT("itemIds"), RedwoodMakeJsonStringArray(ItemIds)
  );
  Payload->SetStringField(TEXT("newParentId"), NewParentId);

  EmitPersistentItemsRequest(
    TEXT("realm:servers:session:items:move"), Payload, OnOutput
  );
}

void URedwoodServerGameSubsystem::MovePersistentItemsToCharacter(
  const TArray<FString> &ItemIds,
  const FString &NewOwnerCharacterId,
  FRedwoodPersistentItemsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetArrayField(
    TEXT("itemIds"), RedwoodMakeJsonStringArray(ItemIds)
  );
  Payload->SetStringField(
    TEXT("newOwnerCharacterId"), NewOwnerCharacterId
  );

  EmitPersistentItemsRequest(
    TEXT("realm:servers:session:items:move"), Payload, OnOutput
  );
}

void URedwoodServerGameSubsystem::MovePersistentItemsToWorld(
  const TArray<FString> &ItemIds,
  const FTransform &Transform,
  FRedwoodPersistentItemsOutputDelegate OnOutput,
  const FString &InZoneName
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetArrayField(
    TEXT("itemIds"), RedwoodMakeJsonStringArray(ItemIds)
  );

  TSharedPtr<FJsonObject> NewOwnerProxy = MakeShareable(new FJsonObject);
  if (!InZoneName.IsEmpty()) {
    NewOwnerProxy->SetStringField(TEXT("zoneName"), InZoneName);
  }
  NewOwnerProxy->SetObjectField(
    TEXT("transform"),
    URedwoodCommonGameSubsystem::SerializeWorldTransform(Transform)
  );
  Payload->SetObjectField(TEXT("newOwnerProxy"), NewOwnerProxy);

  EmitPersistentItemsRequest(
    TEXT("realm:servers:session:items:move"), Payload, OnOutput
  );
}

void URedwoodServerGameSubsystem::DeletePersistentItems(
  const TArray<FString> &ItemIds, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetArrayField(
    TEXT("itemIds"), RedwoodMakeJsonStringArray(ItemIds)
  );

  SendToSidecar(
    TEXT("realm:servers:session:items:delete"),
    Payload,
    [OnOutput](const FRedwoodAnswer &Answer) {
      OnOutput.ExecuteIfBound(Answer.Error);
    }
  );
}

void URedwoodServerGameSubsystem::GetPartyById(
  const FString &PartyId, FRedwoodGetPartyOutputDelegate OnOutput
) {
  GetParty(PartyId, TEXT(""), OnOutput);
}

void URedwoodServerGameSubsystem::GetPartyByPlayerId(
  const FString &PlayerId, FRedwoodGetPartyOutputDelegate OnOutput
) {
  GetParty(TEXT(""), PlayerId, OnOutput);
}

void URedwoodServerGameSubsystem::GetParty(
  const FString &PartyId,
  const FString &PlayerId,
  FRedwoodGetPartyOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("id"), TEXT("game-server"));

  TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());

  if (PartyId.IsEmpty()) {
    Payload->SetField(TEXT("partyId"), NullValue);
  } else {
    Payload->SetStringField(TEXT("partyId"), PartyId);
  }

  if (PlayerId.IsEmpty()) {
    Payload->SetField(TEXT("playerId"), NullValue);
  } else {
    Payload->SetStringField(TEXT("playerId"), PlayerId);
  }

  SendToSidecar(
    TEXT("realm:parties:get:backend"),
    Payload,
    [OnOutput](const FRedwoodAnswer &Answer) {
      FRedwoodGetPartyOutput Output;
      Output.Error = Answer.Error;

      const TSharedPtr<FJsonObject> *PartyObj = nullptr;
      if (Answer.Object.IsValid() &&
          Answer.Object->TryGetObjectField(TEXT("party"), PartyObj)) {
        Output.Party = URedwoodCommonGameSubsystem::ParseParty(*PartyObj);
      }

      OnOutput.ExecuteIfBound(Output);
    }
  );
}

FRedwoodParty URedwoodServerGameSubsystem::GetTrackedPartyById(
  const FString &InPartyId
) const {
  if (const FRedwoodParty *Party = TrackedParties.Find(InPartyId)) {
    return *Party;
  }

  return FRedwoodParty();
}

FRedwoodParty URedwoodServerGameSubsystem::GetTrackedPartyByPlayerId(
  const FString &InPlayerId
) const {
  if (InPlayerId.IsEmpty()) {
    return FRedwoodParty();
  }

  for (const auto &Pair : TrackedParties) {
    for (const FRedwoodPartyMember &Member : Pair.Value.Members) {
      if (Member.PlayerId == InPlayerId) {
        return Pair.Value;
      }
    }
  }

  return FRedwoodParty();
}

bool URedwoodServerGameSubsystem::DoesServerHostPartyMember(
  const FRedwoodParty &Party
) const {
  if (!Party.bValid || Party.Members.Num() == 0) {
    return false;
  }

  UWorld *World = GetWorld();
  AGameStateBase *GameState = IsValid(World) ? World->GetGameState() : nullptr;

  if (!IsValid(GameState)) {
    return false;
  }

  TSet<FString> MemberPlayerIds;
  for (const FRedwoodPartyMember &Member : Party.Members) {
    MemberPlayerIds.Add(Member.PlayerId);
  }

  for (APlayerState *PlayerState : GameState->PlayerArray) {
    if (!IsValid(PlayerState)) {
      continue;
    }

    URedwoodPlayerStateComponent *PlayerStateComponent =
      PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>();

    if (
      IsValid(PlayerStateComponent) &&
      MemberPlayerIds.Contains(PlayerStateComponent->RedwoodPlayer.Id)
    ) {
      return true;
    }
  }

  return false;
}

void URedwoodServerGameSubsystem::UpdatePlayerStateComponentPartyIds() {
  UWorld *World = GetWorld();
  AGameStateBase *GameState = IsValid(World) ? World->GetGameState() : nullptr;

  if (!IsValid(GameState)) {
    return;
  }

  TMap<FString, FString> PartyIdsByPlayerId;
  for (const auto &Pair : TrackedParties) {
    for (const FRedwoodPartyMember &Member : Pair.Value.Members) {
      PartyIdsByPlayerId.Add(Member.PlayerId, Pair.Key);
    }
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

    const FString &PlayerId = PlayerStateComponent->RedwoodPlayer.Id;

    if (PlayerId.IsEmpty()) {
      // The player hasn't finished authenticating yet; their PartyId
      // gets synced once their RedwoodPlayer data is set.
      continue;
    }

    if (const FString *PartyId = PartyIdsByPlayerId.Find(PlayerId)) {
      PlayerStateComponent->SetPartyId(*PartyId);
    } else {
      PlayerStateComponent->SetPartyId(TEXT(""));
    }
  }
}

void URedwoodServerGameSubsystem::RequestEngineExit(bool bForce) {
  FGenericPlatformMisc::RequestExit(bForce);
}

// ---------------------------------------------------------------------------
// Character ops

APlayerState *URedwoodServerGameSubsystem::FindPlayerStateByCharacterId(
  const FString &CharacterId
) const {
  UWorld *World = GetWorld();
  AGameStateBase *GameState = IsValid(World) ? World->GetGameState() : nullptr;
  if (!IsValid(GameState)) {
    return nullptr;
  }
  for (APlayerState *PlayerState : GameState->PlayerArray) {
    URedwoodPlayerStateComponent *Component = IsValid(PlayerState)
      ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
      : nullptr;
    if (IsValid(Component) && Component->RedwoodCharacter.Id == CharacterId) {
      return PlayerState;
    }
  }
  return nullptr;
}

void URedwoodServerGameSubsystem::ClaimCharacterOps(APlayerState *PlayerState) {
  URedwoodPlayerStateComponent *Component = IsValid(PlayerState)
    ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
    : nullptr;
  if (!IsValid(Component) || Component->RedwoodCharacter.Id.IsEmpty() ||
      // The reconnect claims them.
      !IsSidecarConnected() ||
      !URedwoodCommonGameSubsystem::ShouldUseBackend(GetWorld())) {
    return;
  }

  TSharedPtr<FJsonObject> Character = MakeShareable(new FJsonObject);
  Character->SetStringField(TEXT("characterId"), Component->RedwoodCharacter.Id);
  if (Component->RedwoodHolderEpoch > 0) {
    Character->SetNumberField(TEXT("holderEpoch"), Component->RedwoodHolderEpoch);
  }
  TArray<TSharedPtr<FJsonValue>> Characters;
  Characters.Add(MakeShareable(new FJsonValueObject(Character)));

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("id"), TEXT("game-server"));
  Payload->SetArrayField(TEXT("characters"), Characters);

  TWeakObjectPtr<APlayerState> WeakPlayerState(PlayerState);
  SendToSidecar(
    TEXT("realm:characters:ops:claim"),
    Payload,
    [this, WeakPlayerState](const FRedwoodAnswer &Answer) {
      APlayerState *PlayerState = WeakPlayerState.Get();
      if (!IsValid(PlayerState)) {
        return;
      }
      if (!Answer.Error.IsEmpty()) {
        UE_LOG(
          LogRedwood,
          Warning,
          TEXT("Failed to claim character ops: %s"),
          *Answer.Error
        );
        if (Answer.Error == RedwoodRequestErrors::NoAnswer) {
          ClaimCharacterOps(PlayerState);
        }
        return;
      }
      const TSharedPtr<FJsonObject> &Message = Answer.Object;
      const TArray<TSharedPtr<FJsonValue>> *Ops = nullptr;
      if (!Message->TryGetArrayField(TEXT("ops"), Ops)) {
        return;
      }
      for (const TSharedPtr<FJsonValue> &Value : *Ops) {
        TSharedPtr<FJsonObject> Object = Value->AsObject();
        if (!Object.IsValid()) {
          continue;
        }
        FRedwoodCharacterOp Op;
        Op.Id = Object->GetStringField(TEXT("id"));
        Op.CharacterId = Object->GetStringField(TEXT("characterId"));
        Object->TryGetNumberField(TEXT("seq"), Op.Seq);
        Op.Type = Object->GetStringField(TEXT("type"));
        Object->TryGetNumberField(TEXT("attempts"), Op.Attempts);
        Op.Payload = NewObject<USIOJsonObject>();
        const TSharedPtr<FJsonObject> *PayloadObject = nullptr;
        if (Object->TryGetObjectField(TEXT("payload"), PayloadObject)) {
          Op.Payload->SetRootObject(*PayloadObject);
        }
        ApplyCharacterOp(PlayerState, Op);
      }
    }
  );
}

/** RFC 7396 JSON merge patch. */
static TSharedPtr<FJsonObject> RedwoodMergePatch(
  const TSharedPtr<FJsonObject> &Target, const TSharedPtr<FJsonObject> &Patch
) {
  TSharedPtr<FJsonObject> Out = MakeShareable(new FJsonObject);
  if (Target.IsValid()) {
    Out->Values = Target->Values;
  }
  if (!Patch.IsValid()) {
    return Out;
  }
  for (const auto &Entry : Patch->Values) {
    if (!Entry.Value.IsValid() || Entry.Value->IsNull()) {
      Out->RemoveField(Entry.Key);
      continue;
    }
    const TSharedPtr<FJsonObject> *PatchObject = nullptr;
    if (Entry.Value->TryGetObject(PatchObject)) {
      const TSharedPtr<FJsonObject> *Existing = nullptr;
      TSharedPtr<FJsonObject> Base;
      if (Out->TryGetObjectField(Entry.Key, Existing)) {
        Base = *Existing;
      }
      Out->SetObjectField(Entry.Key, RedwoodMergePatch(Base, *PatchObject));
    } else {
      Out->SetField(Entry.Key, Entry.Value);
    }
  }
  return Out;
}

void URedwoodServerGameSubsystem::ApplyCharacterOp(
  APlayerState *PlayerState, const FRedwoodCharacterOp &Op
) {
  URedwoodPlayerStateComponent *Component =
    PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>();
  if (!IsValid(Component) || Component->OpsInFlight.Contains(Op.Id)) {
    return;
  }
  Component->OpsInFlight.Add(Op.Id);

  // The op changes the player state's copy of the character
  Component->SettleLastPawnSave();

  TSharedPtr<FJsonObject> Payload = IsValid(Op.Payload)
    ? Op.Payload->GetRootObject()
    : MakeShareable(new FJsonObject);

  if (
    Op.Type == TEXT("redwood.section.replace") ||
    Op.Type == TEXT("redwood.section.patch")
  ) {
    FString Section = Payload->GetStringField(TEXT("section"));
    FRedwoodCharacterBackend &Character = Component->RedwoodCharacter;
    USIOJsonObject **Column = nullptr;
    if (Section == TEXT("metadata")) {
      Column = &Character.Metadata;
    } else if (Section == TEXT("equippedInventory")) {
      Column = &Character.EquippedInventory;
    } else if (Section == TEXT("nonequippedInventory")) {
      Column = &Character.NonequippedInventory;
    } else if (Section == TEXT("progress")) {
      Column = &Character.Progress;
    } else if (Section == TEXT("data")) {
      Column = &Character.Data;
    }
    if (Column == nullptr) {
      CompleteCharacterOp(
        PlayerState, Op.Id, ERedwoodCharacterOpOutcome::Rejected, nullptr,
        FString::Printf(TEXT("Unknown section %s"), *Section), 0
      );
      return;
    }

    TSharedPtr<FJsonObject> Current;
    if (IsValid(*Column)) {
      Current = (*Column)->GetRootObject();
    }
    TSharedPtr<FJsonObject> Next;
    const TSharedPtr<FJsonObject> *Body = nullptr;
    if (Op.Type == TEXT("redwood.section.replace")) {
      Next = Payload->TryGetObjectField(TEXT("value"), Body) ? *Body : nullptr;
    } else {
      Next = RedwoodMergePatch(
        Current,
        Payload->TryGetObjectField(TEXT("mergePatch"), Body) ? *Body : nullptr
      );
    }
    if (!IsValid(*Column)) {
      *Column = NewObject<USIOJsonObject>();
    }
    (*Column)->SetRootObject(Next.IsValid() ? Next : MakeShareable(new FJsonObject));

    // Load the new value into every component that maps the column, so its
    // struct (what the save sends) holds the op's effect.
    TArray<URedwoodCharacterComponent *> CharacterComponents;
    PlayerState->GetComponents<URedwoodCharacterComponent>(CharacterComponents);
    if (APawn *Pawn = PlayerState->GetPawn()) {
      TArray<URedwoodCharacterComponent *> PawnComponents;
      Pawn->GetComponents<URedwoodCharacterComponent>(PawnComponents);
      CharacterComponents.Append(PawnComponents);
    }
    for (URedwoodCharacterComponent *CharacterComponent : CharacterComponents) {
      CharacterComponent->ReloadCharacterColumn(Section);
    }
    OnCharacterSectionReloaded.Broadcast(PlayerState, Section);

    CompleteCharacterOp(
      PlayerState, Op.Id, ERedwoodCharacterOpOutcome::Applied, nullptr, TEXT(""), 0
    );
    return;
  }

  if (Op.Type == TEXT("redwood.kick")) {
    FString Reason = Payload->HasField(TEXT("reason"))
      ? Payload->GetStringField(TEXT("reason"))
      : TEXT("Disconnected by the server");
    // Recorded first: the logout save carries the acknowledgement.
    TSharedPtr<FJsonObject> Outcome = MakeShareable(new FJsonObject);
    Outcome->SetStringField(TEXT("id"), Op.Id);
    Outcome->SetStringField(TEXT("outcome"), TEXT("applied"));
    Component->PendingOpOutcomes.Add(Outcome);

    KickPlayer(
      Cast<APlayerController>(PlayerState->GetOwningController()), Reason
    );
    return;
  }

  // Plugin and game types: the game applies them, then calls
  // CompleteCharacterOp. Without a handler or a listener, the op stays pending.
  if (const FRedwoodCharacterOpDelegate *Found =
        CharacterOpHandlers.Find(Op.Type)) {
    // A copy, because the handler can bind others
    const FRedwoodCharacterOpDelegate Handler = *Found;
    if (Handler.ExecuteIfBound(PlayerState, Op)) {
      return;
    }
  }
  if (!OnCharacterOp.IsBound()) {
    Component->OpsInFlight.Remove(Op.Id);
    return;
  }
  OnCharacterOp.Broadcast(PlayerState, Op);
}

void URedwoodServerGameSubsystem::BindCharacterOp(
  const FString &Type, const FRedwoodCharacterOpDelegate &Handler
) {
  CharacterOpHandlers.Add(Type, Handler);
}

void URedwoodServerGameSubsystem::UnbindCharacterOp(const FString &Type) {
  CharacterOpHandlers.Remove(Type);
}

void URedwoodServerGameSubsystem::CompleteCharacterOp(
  APlayerState *PlayerState,
  const FString &OpId,
  ERedwoodCharacterOpOutcome Outcome,
  USIOJsonObject *Result,
  const FString &Reason,
  float RetryAfterSeconds
) {
  URedwoodPlayerStateComponent *Component = IsValid(PlayerState)
    ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
    : nullptr;
  if (!IsValid(Component)) {
    return;
  }

  TSharedPtr<FJsonObject> Entry = MakeShareable(new FJsonObject);
  Entry->SetStringField(TEXT("id"), OpId);
  switch (Outcome) {
    case ERedwoodCharacterOpOutcome::Applied:
      Entry->SetStringField(TEXT("outcome"), TEXT("applied"));
      if (IsValid(Result) && Result->GetRootObject().IsValid()) {
        Entry->SetObjectField(TEXT("result"), Result->GetRootObject());
      }
      break;
    case ERedwoodCharacterOpOutcome::Rejected:
      Entry->SetStringField(TEXT("outcome"), TEXT("rejected"));
      Entry->SetStringField(TEXT("reason"), Reason.IsEmpty() ? TEXT("rejected") : Reason);
      break;
    case ERedwoodCharacterOpOutcome::Retry:
      Entry->SetStringField(TEXT("outcome"), TEXT("retry"));
      Entry->SetNumberField(
        TEXT("retryAfterMs"), FMath::Max(RetryAfterSeconds, 0.f) * 1000.0
      );
      break;
  }
  Component->PendingOpOutcomes.Add(Entry);
  Component->OpsInFlight.Add(OpId);

  // Save now, with every column, so the op's effect is in the same save as
  // its acknowledgement.
  TArray<APlayerState *> FlushArray;
  FlushArray.Add(PlayerState);
  FlushPlayerCharacterData(FlushArray, true);
}
