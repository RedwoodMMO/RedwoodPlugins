// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "RedwoodGameplayTags.h"
#include "RedwoodModule.h"
#include "RedwoodRequests.h"
#include "Types/RedwoodTypes.h"

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "GameFramework/GameplayMessageSubsystem.h"
#include "SocketIOFunctionLibrary.h"
#include "SocketIONative.h"

#include "RedwoodServerGameSubsystem.generated.h"

class AGameModeBase;
class URedwoodServerPlugins;
class URedwoodSyncItemAsset;
class URedwoodSyncComponent;

UCLASS(BlueprintType)
class REDWOOD_API URedwoodServerGameSubsystem : public UGameInstanceSubsystem {
  GENERATED_BODY()

public:
  // Begin USubsystem
  virtual void Initialize(FSubsystemCollectionBase &Collection) override;
  virtual void Deinitialize() override;
  // End USubsystem

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void CallExecCommandOnAllClients(const FString &Command);

  // Calls backend plugins, and receives the events they send to this server.
  // Never null; without a sidecar, its calls fail with `not_connected`.
  UFUNCTION(BlueprintPure, Category = "Redwood")
  URedwoodServerPlugins *GetPlugins();

  TSharedPtr<FSocketIONative> GetSidecar() const {
    return Sidecar;
  }

  // Sends requests to the sidecar, and makes sure that they end
  FRedwoodRequests &GetRequests();

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString RequestId;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString RealmName;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString ProxyId;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString InstanceId;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Name;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString MapId;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString ModeId;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  bool bContinuousPlay = false;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Password;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString ShortCode;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  int32 MaxPlayers = 0;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString OwnerPlayerId;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString Channel;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString ZoneName;

  // 1-based index of which instance of the zone this server is running
  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString ShardName;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString ParentProxyId;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  FString SidecarUri;

  // Connects to the sidecar. It happens by itself, unless
  // URedwoodSettings::bServersAutoConnectToSidecar is off.
  void InitializeSidecar();

  // Sends a request to the sidecar. `Callback` runs once: with the answer, or
  // with an error when there is none.
  void SendToSidecar(
    const FString &Event,
    const TSharedPtr<FJsonObject> &Payload,
    FRedwoodPendingRequests::FCallback Callback
  );

  // Saves a player who leaves, and tells the backend that they left. Both are
  // repeated until the backend has the save or refuses it.
  void HandlePlayerLeft(APlayerState *PlayerState);

  static void KickPlayer(
    APlayerController *PlayerController, const FString &Reason
  );

  /**
   * Travel the specified player to a new zone transform.
   * @param bShouldStitch This is a WIP feature that you likely
   * don't have access to; leave it set to false.
   */
  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void TravelPlayerToZoneTransform(
    APlayerController *PlayerController,
    const FString &InZoneName,
    const FTransform &InTransform,
    const FString &OptionalProxyId = TEXT(""),
    bool bShouldStitch = false
  );

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void TravelPlayerToZoneSpawnName(
    APlayerController *PlayerController,
    const FString &InZoneName,
    const FString &InSpawnName = TEXT("default"),
    const FString &OptionalProxyId = TEXT("")
  );

  void FlushSync();
  void FlushPersistence();
  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void FlushPlayerCharacterData(
    TArray<APlayerState *> PlayerArray, bool bForce
  );
  TSharedPtr<FJsonObject> CreatePlayerCharacterDataObject(
    APlayerState *PlayerState, bool bForce
  );
  // Puts what the last save needs from a pawn that is about to be gone (its
  // position, and everything its components save) into the player state
  // component. Does nothing when the pawn hasn't loaded the character.
  void CreateLastPawnSave(APlayerState *PlayerState, APawn *Pawn);
  // Marks a character's columns dirty again after a save the backend
  // didn't accept, so the next flush sends them.
  static void MarkCharacterSaveForRetry(APlayerState *PlayerState);

  // Disconnects a player whose save was refused as stale, if the player
  // still has the hold the save was made under.
  static void KickLostCharacter(APlayerState *PlayerState, int32 SentEpoch);

  // Character ops: changes the backend queued for characters this server
  // holds. They are claimed when a player joins and when the backend says
  // more are waiting. Built-in section ops and kicks are applied by the
  // plugin; every other type that has no handler (BindCharacterOp) is
  // broadcast here. Apply it with your game's
  // rules, then call CompleteCharacterOp (an op nobody completes stays
  // pending and is delivered again on the next claim).
  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodCharacterOpDynamicDelegate OnCharacterOp;

  // Handles one type of character op, instead of OnCharacterOp. The handler
  // takes the player and the op, and settles it with CompleteCharacterOp, now
  // or later. A type has one handler, so that an op is applied once: a new one
  // replaces the one before. Bind before players join, because ops that
  // arrived without a handler wait for the player's next claim.
  template <typename TFunctor>
  void BindCharacterOp(
    const FString &Type, const UObject *Owner, TFunctor Handler
  ) {
    BindCharacterOp(
      Type,
      FRedwoodCharacterOpDelegate::CreateWeakLambda(Owner, MoveTemp(Handler))
    );
  }
  void BindCharacterOp(
    const FString &Type, const FRedwoodCharacterOpDelegate &Handler
  );
  void UnbindCharacterOp(const FString &Type);

  // A built-in op changed a column of a player's character; the character
  // components that map it were already reloaded. Refresh derived state.
  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodCharacterSectionReloadedDynamicDelegate OnCharacterSectionReloaded;

  // Settles an op from OnCharacterOp, after its effect is in the character's
  // state (the character component structs). Saves the character right
  // away, with the acknowledgement in the same save. Result (Applied) is
  // kept on the op for its source; Reason is for Rejected.
  UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Redwood")
  void CompleteCharacterOp(
    APlayerState *PlayerState,
    const FString &OpId,
    ERedwoodCharacterOpOutcome Outcome,
    USIOJsonObject *Result,
    const FString &Reason,
    float RetryAfterSeconds
  );

  // Fetches and applies the player's pending character ops.
  UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Redwood")
  void ClaimCharacterOps(APlayerState *PlayerState);

  APlayerState *FindPlayerStateByCharacterId(const FString &CharacterId) const;

private:
  void ApplyCharacterOp(APlayerState *PlayerState, const FRedwoodCharacterOp &Op);

  TMap<FString, FRedwoodCharacterOpDelegate> CharacterOpHandlers;

  UPROPERTY()
  URedwoodServerPlugins *Plugins = nullptr;

public:
  void FlushZoneData();

  // Loads what was saved for this server. It is repeated until it succeeds, and
  // then `OnComplete` runs.
  void InitialDataLoad(FRedwoodDelegate OnComplete);

  void RegisterSyncComponent(
    URedwoodSyncComponent *InComponent, bool bDelayNewSync
  );

  void PutBlob(
    const FString &Key,
    const TArray<uint8> &Value,
    FRedwoodErrorOutputDelegate OnComplete
  );
  void GetBlob(const FString &Key, FRedwoodGetBlobOutputDelegate OnComplete);

  void PutSaveGame(
    const FString &Key, USaveGame *Value, FRedwoodErrorOutputDelegate OnComplete
  );
  void GetSaveGame(
    const FString &Key, FRedwoodGetSaveGameOutputDelegate OnComplete
  );

  // Persistent item row operations (the opt-in inventory workflow).
  // These act on individual PersistentItem rows in the realm database:
  // items owned by characters (ownerCharacterId), items contained in
  // other items (parentId; e.g. a `character-equipped-inventory` item
  // whose children are the actual pieces of gear), or items owned by
  // this server's proxy (ownerProxyId; i.e. spawned in the world).
  // World items are still primarily written through the
  // URedwoodSyncComponent persistence flow; use these functions to
  // build inventory trees and to move items between the world and
  // inventories. They require the backend/sidecar connection.
  // Answers with the matched items as containment trees; see
  // FRedwoodPersistentItemsTreeOutput for how roots are chosen
  void FetchPersistentItems(
    const FRedwoodPersistentItemsFilter &Filter,
    FRedwoodPersistentItemsTreeOutputDelegate OnOutput
  );

  // Convenience wrapper: fetches every item owned by the character
  // along with all descendant items (the full inventory tree)
  void FetchCharacterPersistentItems(
    const FString &CharacterId,
    FRedwoodPersistentItemsTreeOutputDelegate OnOutput
  );

  /**
   * Send a nearby chat message on behalf of a character on this server.
   *
   * Like team chat, a client cannot send this: it needs a position the server
   * vouches for and an audience worked out from the world, and a client can
   * supply neither honestly. Call this from your Server RPC once the player has
   * typed something.
   *
   * `Location` is where they are, and `RecipientCharacterIds` is who is close
   * enough to hear it. You decide who that is, because you know what "close
   * enough" means in your game and the engine already tracks who can see whom.
   * The realm records the message and delivers it to those characters, minus
   * anyone who has turned nearby chat off.
   */
  void SendNearbyChatMessage(
    const FString &SenderCharacterId,
    const FString &Message,
    const FVector &Location,
    const TArray<FString> &RecipientCharacterIds
  );

  /**
   * Send a team chat message on behalf of a character on this server.
   *
   * A client cannot send this, because only your game server knows who is on
   * which team. Call it from your Server RPC once the player has typed
   * something.
   *
   * `RecipientCharacterIds` is the sender's teammates, listed on every message.
   * When a player changes teams there is nothing to report: list them with
   * their new team from then on. The realm records the message and delivers it
   * to those characters, as long as they are on this server and have joined its
   * team channel (`JoinRoom` with the `Team` type and this server's instance
   * id).
   *
   * `TeamId` is your own name for the team, up to 64 characters. It is optional
   * and doesn't affect who receives the message.
   */
  void SendTeamChatMessage(
    const FString &SenderCharacterId,
    const FString &Message,
    const TArray<FString> &RecipientCharacterIds,
    const FString &TeamId = TEXT("")
  );

  void SavePersistentItems(
    const TArray<FRedwoodSavePersistentItem> &Items,
    FRedwoodPersistentItemsOutputDelegate OnOutput
  );

  void MovePersistentItemsToParent(
    const TArray<FString> &ItemIds,
    const FString &NewParentId,
    FRedwoodPersistentItemsOutputDelegate OnOutput
  );

  void MovePersistentItemsToCharacter(
    const TArray<FString> &ItemIds,
    const FString &NewOwnerCharacterId,
    FRedwoodPersistentItemsOutputDelegate OnOutput
  );

  // Moves the items into the world of this server's proxy (e.g. a
  // character dropping an item on the ground). The caller is
  // responsible for spawning the actor afterwards; set the
  // URedwoodSyncComponent's RedwoodId to the item's id so the sync
  // flow updates the same row. InZoneName defaults to this server's
  // zone when empty.
  void MovePersistentItemsToWorld(
    const TArray<FString> &ItemIds,
    const FTransform &Transform,
    FRedwoodPersistentItemsOutputDelegate OnOutput,
    const FString &InZoneName = TEXT("")
  );

  // Soft-deletes the items and their entire containment trees
  void DeletePersistentItems(
    const TArray<FString> &ItemIds, FRedwoodErrorOutputDelegate OnOutput
  );

  void GetPartyById(
    const FString &PartyId, FRedwoodGetPartyOutputDelegate OnOutput
  );
  void GetPartyByPlayerId(
    const FString &PlayerId, FRedwoodGetPartyOutputDelegate OnOutput
  );

  // The latest party data for all parties that have at least one
  // member connected to this server, keyed by party id. The realm
  // backend pushes updates as parties change; each push fully replaces
  // this map.
  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  TMap<FString, FRedwoodParty> TrackedParties;

  // Broadcast after the realm backend pushes new party data into
  // TrackedParties (and the PlayerStateComponents' PartyIds have been
  // updated to match).
  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodDynamicDelegate OnTrackedPartiesUpdated;

  // Returns the tracked party with the given id; bValid is false if
  // this server doesn't currently track it.
  UFUNCTION(BlueprintPure, Category = "Redwood")
  FRedwoodParty GetTrackedPartyById(const FString &InPartyId) const;

  // Returns the tracked party that has a member with the given player
  // id; bValid is false if there isn't one.
  UFUNCTION(BlueprintPure, Category = "Redwood")
  FRedwoodParty GetTrackedPartyByPlayerId(const FString &InPlayerId) const;

  // Reapplies TrackedParties to the PartyId of every
  // URedwoodPlayerStateComponent in the current world. Called
  // automatically when the backend pushes party data and when a player
  // finishes authentication.
  void UpdatePlayerStateComponentPartyIds();

  // True if any player connected to this server is a member of the
  // given party. Used to decide whether a single-party update should
  // be tracked or dropped.
  bool DoesServerHostPartyMember(const FRedwoodParty &Party) const;

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void RequestEngineExit(bool bForce);

private:
  TMap<FString, TSubclassOf<AGameModeBase>> GameModeClasses;
  TMap<FString, FPrimaryAssetId> Maps;
  TMap<FString, TWeakObjectPtr<URedwoodSyncItemAsset>> SyncItemTypesByTypeId;
  TMap<FString, TWeakObjectPtr<URedwoodSyncItemAsset>>
    SyncItemTypesByPrimaryAssetId;
  TMap<FString, TWeakObjectPtr<URedwoodSyncComponent>> SyncItemComponentsById;

  void SendUpdateToSidecar();
  bool IsSidecarConnected() const;
  void HandleSidecarReconnected();
  bool bSidecarWasConnected = false;
  bool bSidecarLost = false;

  void SendTransfer(
    APlayerController *PlayerController, const TSharedPtr<FJsonObject> &Payload
  );

  // Players who left, until the backend has their last save
  struct FDeparture {
    TSharedPtr<FJsonObject> Save;
    TSharedPtr<FJsonObject> Left;
    int32 Attempts = 0;
    bool bSent = false;
  };
  TMap<int32, FDeparture> Departures;
  int32 LastDeparture = 0;
  FTimerHandle DeparturesTimer;
  void SendDepartures();
  void SendDeparture(int32 Id);

  // `bLastSave` adds what the player's last pawn had. With `OnlyPawn`, the save
  // has only that pawn's part, and `OutCustom` gets what the game's own
  // persistence components wrote.
  TSharedPtr<FJsonObject> CreateCharacterDataObject(
    APlayerState *PlayerState,
    bool bForce,
    bool bLastSave,
    APawn *OnlyPawn = nullptr,
    TSharedPtr<FJsonObject> *OutCustom = nullptr
  );

  void EmitPersistentItemsRequest(
    const FString &EventName,
    TSharedPtr<FJsonObject> Payload,
    FRedwoodPersistentItemsOutputDelegate OnOutput
  );

  void EmitPersistentItemsTreeRequest(
    const FString &EventName,
    TSharedPtr<FJsonObject> Payload,
    FRedwoodPersistentItemsTreeOutputDelegate OnOutput
  );

  void GetParty(
    const FString &PartyId,
    const FString &PlayerId,
    FRedwoodGetPartyOutputDelegate OnOutput
  );

  TSharedPtr<FSocketIONative> Sidecar;
  TSharedPtr<FRedwoodRequests> Requests;

  float UpdateSidecarRate = 3.f; // in seconds
  float UpdateSidecarLoadingRate = 0.2f; // in seconds
  FTimerHandle TimerHandle_UpdateSidecar;
  FTimerHandle TimerHandle_UpdateSidecarLoading;

  bool bIsShuttingDown = false;
  FGameplayMessageListenerHandle ListenerHandle;
  void OnShutdownMessage(FGameplayTag InChannel, const FRedwoodReason &Message);

  TSet<TWeakObjectPtr<URedwoodSyncComponent>> DelayedNewSyncItems;
  bool bInitialDataLoaded = false;
  FRedwoodDelegate InitialDataLoadCompleteDelegate;
  // Whose game mode asked for it
  TWeakObjectPtr<UWorld> InitialDataWorld;
  FTimerHandle InitialDataTimer;
  int32 InitialDataAttempts = 0;
  void RequestInitialData();
  void PostInitialDataLoad(TSharedPtr<FJsonObject> ZoneJsonObject);

  void UpdateSyncItem(FRedwoodSyncItem &Item);
  void UpdateSyncItemState(
    URedwoodSyncComponent *SyncItemComponent, FRedwoodSyncItemState &ItemState
  );
  void UpdateSyncItemMovement(
    URedwoodSyncComponent *SyncItemComponent,
    FRedwoodSyncItemMovement &ItemMovement
  );
  void UpdateSyncItemData(
    URedwoodSyncComponent *SyncItemComponent, USIOJsonObject *InData
  );

  void SendNewSyncItemToSidecar(URedwoodSyncComponent *InComponent);
  void SendNewSyncForPersistentItemsToSidecar();
};
