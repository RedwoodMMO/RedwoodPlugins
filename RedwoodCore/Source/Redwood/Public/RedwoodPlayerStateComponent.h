// Copyright Incanta LLC. All rights reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"

#include "Types/RedwoodTypes.h"

#include "RedwoodPlayerStateComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnRedwoodPlayerStateUpdated);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnRedwoodPlayerTransferring);

UCLASS(
  BlueprintType,
  Blueprintable,
  ClassGroup = (Redwood),
  meta = (BlueprintSpawnableComponent)
)
class REDWOOD_API URedwoodPlayerStateComponent : public UActorComponent {
  GENERATED_BODY()

public:
  URedwoodPlayerStateComponent(const FObjectInitializer &ObjectInitializer);

  // NOT AVAILABLE ON CLIENTS
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FRedwoodPlayerData RedwoodPlayer;
  // NOT AVAILABLE ON CLIENTS
  UPROPERTY(BlueprintReadWrite, Category = "Redwood")
  FRedwoodCharacterBackend RedwoodCharacter;

  // This server's hold on the character, from the player auth response; sent
  // with every save and with player-left. 0 when the backend didn't provide
  // one (older backends). NOT AVAILABLE ON CLIENTS
  int32 RedwoodHolderEpoch = 0;

  // Character op outcomes not yet saved; each save sends them with the
  // character's columns, and a save the backend accepted removes them.
  // NOT AVAILABLE ON CLIENTS
  TArray<TSharedPtr<FJsonObject>> PendingOpOutcomes;

  // Ops being applied by the game or waiting for their save, so a repeated
  // claim doesn't hand them out twice. NOT AVAILABLE ON CLIENTS
  TSet<FString> OpsInFlight;

  UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Redwood")
  void MarkCharacterDataDirty() {
    bCharacterDataDirty = true;
  }

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  bool IsCharacterDataDirty() const {
    return bCharacterDataDirty;
  }

  //~ Begin UActorComponent Interface
  virtual void BeginPlay() override;
  virtual void TickComponent(
    float DeltaTime,
    enum ELevelTick TickType,
    FActorComponentTickFunction *ThisTickFunction
  ) override;
  virtual void GetLifetimeReplicatedProps(
    TArray<FLifetimeProperty> &OutLifetimeProps
  ) const override;
  //~ End UActorComponent Interface

  UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Redwood")
  bool bFollowPawn = false;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  bool bClientReady = false;

  UPROPERTY(BlueprintReadOnly, Category = "Redwood")
  bool bServerReady = false;

  UFUNCTION(
    BlueprintCallable,
    Server,
    Reliable,
    WithValidation,
    Category = "Redwood|PlayerState"
  )
  void SetClientReady();

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void SetServerReady();

  UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Redwood")
  void SetRedwoodPlayer(FRedwoodPlayerData InRedwoodPlayer);

  UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Redwood")
  void SetRedwoodCharacter(FRedwoodCharacterBackend InRedwoodCharacter);

  // The id of the party this player is in; empty if not in a party.
  // Set on the server when the player logs in and replicated to all
  // clients. It does NOT automatically update if the player's party
  // changes while they're in this server; the server can refresh it
  // via URedwoodServerGameSubsystem::GetPartyByPlayerId + SetPartyId.
  UPROPERTY(
    BlueprintReadOnly, ReplicatedUsing = OnRep_PartyId, Category = "Redwood"
  )
  FString PartyId;

  UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Redwood")
  void SetPartyId(const FString &InPartyId);

  /**
   * Returns the URedwoodPlayerStateComponents of all players in this
   * player's party, based on matching replicated PartyId values; usable
   * on both the server and clients. This component is always included
   * when bExcludeSelf is false, even if the player isn't in a party.
   */
  UFUNCTION(BlueprintCallable, Category = "Redwood")
  TArray<URedwoodPlayerStateComponent *> GetPartyMemberPlayerStateComponents(
    bool bExcludeSelf = false
  ) const;

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  bool GetSpawnData(FTransform &Transform, FRotator &ControlRotation);

  UPROPERTY(BlueprintAssignable, Category = "Events")
  FOnRedwoodPlayerStateUpdated OnRedwoodCharacterUpdated;

  UPROPERTY(BlueprintAssignable, Category = "Events")
  FOnRedwoodPlayerStateUpdated OnRedwoodPlayerUpdated;

  // Broadcast on the server and on all clients when PartyId changes.
  UPROPERTY(BlueprintAssignable, Category = "Events")
  FOnRedwoodPlayerStateUpdated OnPartyIdChanged;

  bool bTransferring = false;

  /**
   * Server-only entry point that begins a zone transfer for this player.
   * Marks the component as transferring and notifies the owning client
   * via Client_OnTransferring, which broadcasts OnTransferring locally.
   * Called from URedwoodServerGameSubsystem's TravelPlayerToZone* paths
   * in place of setting bTransferring directly.
   */
  void InitTransferring();

  /**
   * Reliable RPC delivered only to this PlayerState's owning client.
   * Broadcasts OnTransferring so C++/Blueprint listeners on the owning
   * client can react (e.g. show a loading screen) before the travel.
   */
  UFUNCTION(Client, Reliable, Category = "Redwood|PlayerState")
  void Client_OnTransferring();

  // Broadcast on the owning client when a zone transfer begins. Bind in
  // C++ or Blueprints. Only fires on the owning client (see
  // Client_OnTransferring); it does not fire on the server or other
  // clients.
  UPROPERTY(BlueprintAssignable, Category = "Events")
  FOnRedwoodPlayerTransferring OnTransferring;

  void ClearDirtyFlags() {
    bCharacterDataDirty = false;
  }

  bool bRanPostLogin = false;

  // The last save failed, so the next one has everything.
  bool bSaveEverything = false;

  // What a pawn had to save when it or the player's controller was being
  // destroyed. The engine removes the pawn of a player who leaves before the
  // game mode's logout, so the last save takes the pawn's part from here. A
  // pawn that died has one too, until SettleLastPawnSave drops it.
  // NOT AVAILABLE ON CLIENTS
  TSharedPtr<FJsonObject> LastPawnSave;

  // The part of it that the game's own persistence components wrote
  TSharedPtr<FJsonObject> LastPawnCustomSave;

  // RedwoodCharacter with what that pawn had, until it is settled
  UPROPERTY()
  FRedwoodCharacterBackend LastPawnCharacter;

  // Keeps LastPawnSave if the player is leaving, and drops it if the pawn just
  // died. It runs at the end of the frame, or earlier when something needs to
  // know. A kick destroys the pawn and marks the connection in one call, but the
  // logout comes later, when the client has answered or the connection timed
  // out.
  void SettleLastPawnSave(bool bLeft = false);

private:
  UFUNCTION()
  void OnRep_PartyId();

  UFUNCTION()
  void HandlePawnSet(APlayerState *Player, APawn *NewPawn, APawn *OldPawn);

  void HandleEndFrame();
  void DropLastPawnSave();
  bool IsConnectionClosing() const;
  FDelegateHandle EndFrameHandle;

  TWeakObjectPtr<APlayerState> OwnerPlayerState = nullptr;

  bool bCharacterDataDirty = false;
};
