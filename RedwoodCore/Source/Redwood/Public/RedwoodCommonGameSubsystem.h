// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "RedwoodModule.h"
#include "Types/RedwoodTypes.h"

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "RedwoodCommonGameSubsystem.generated.h"

class USIOJsonObject;

UCLASS(BlueprintType)
class REDWOOD_API URedwoodCommonGameSubsystem : public UGameInstanceSubsystem {
  GENERATED_BODY()

public:
  // Begin USubsystem
  virtual void Initialize(FSubsystemCollectionBase &Collection) override;
  virtual void Deinitialize() override;
  // End USubsystem

  static void SaveCharacterJsonToDisk(TSharedPtr<FJsonObject> JsonObject);
  static void SaveCharacterToDisk(FRedwoodCharacterBackend &Character);

  static TArray<FRedwoodCharacterBackend> LoadAllCharactersFromDisk();

  static TSharedPtr<FJsonObject> LoadCharacterJsonFromDisk(FString CharacterId);
  static FRedwoodCharacterBackend LoadCharacterFromDisk(FString CharacterId);

  static uint8 GetCharactersOnDiskCount();

  static FRedwoodCharacterBackend ParseCharacter(
    TSharedPtr<FJsonObject> CharacterObj
  );
  static FRedwoodGameServerProxy ParseServerProxy(
    TSharedPtr<FJsonObject> ServerProxy
  );
  static FRedwoodGameServerInstance ParseServerInstance(
    TSharedPtr<FJsonObject> ServerInstance
  );
  static FRedwoodInitialLoadData ParseInitialLoadData(
    TSharedPtr<FJsonObject> InitialLoadData
  );

  static FRedwoodSyncItem ParseSyncItem(TSharedPtr<FJsonObject> SyncItem);
  static FRedwoodSyncItemState ParseSyncItemState(
    TSharedPtr<FJsonObject> SyncItemState
  );
  static FRedwoodSyncItemMovement ParseSyncItemMovement(
    TSharedPtr<FJsonObject> SyncItemMovement
  );
  static USIOJsonObject *ParseSyncItemData(TSharedPtr<FJsonObject> SyncItemData
  );

  static FTransform ParseWorldTransform(TSharedPtr<FJsonObject> TransformObj);
  static TSharedPtr<FJsonObject> SerializeWorldTransform(
    const FTransform &Transform
  );

  static FRedwoodPersistentItem ParsePersistentItem(
    TSharedPtr<FJsonObject> ItemObj
  );
  static FRedwoodPersistentItemsOutput ParsePersistentItemsOutput(
    TSharedPtr<FJsonObject> OutputObj
  );

  // Builds the containment tree a fetch answers with, recursing into
  // each item's `children`. Outer owns the created nodes; pass the
  // object that will hold onto the result so they aren't collected out
  // from under it.
  static URedwoodPersistentItemNode *ParsePersistentItemNode(
    TSharedPtr<FJsonObject> ItemObj, UObject *Outer
  );
  static FRedwoodPersistentItemsTreeOutput ParsePersistentItemsTreeOutput(
    TSharedPtr<FJsonObject> OutputObj, UObject *Outer
  );

  static USIOJsonObject *SerializeBackendData(
    UObject *TargetObject, FString VariableName
  );

  static bool DeserializeBackendData(
    UObject *TargetObject,
    USIOJsonObject *SIOJsonObject,
    FString VariableName,
    int32 LatestSchemaVersion,
    bool &bErrored
  );

  // False only in PIE, unless the editor settings say to use the backend there.
  // World can be null, as it is while a map loads.
  UFUNCTION(BlueprintPure, Category = "Redwood")
  static bool ShouldUseBackend(UWorld *World);

  /**
   * Whether an error means that the backend didn't answer: the connection was
   * lost, or it took too long. What was asked for may have been done, so look
   * before you ask again.
   */
  UFUNCTION(BlueprintPure, Category = "Redwood")
  static bool IsUnansweredError(const FString &Error);

  static ERedwoodFriendListType ParseFriendListType(FString StringValue);

  static ERedwoodGuildInviteType ParseGuildInviteType(FString StringValue);
  static FString SerializeGuildInviteType(ERedwoodGuildInviteType InviteType);

  static ERedwoodGuildAndAllianceMemberState ParseGuildAndAllianceMemberState(
    FString StringValue
  );
  static FString SerializeGuildAndAllianceMemberState(
    ERedwoodGuildAndAllianceMemberState State
  );

  static FRedwoodGuild ParseGuild(TSharedPtr<FJsonObject> GuildObject);
  static FRedwoodGuildInfo ParseGuildInfo(
    TSharedPtr<FJsonObject> GuildInfoObject
  );

  static FRedwoodAlliance ParseAlliance(TSharedPtr<FJsonObject> AllianceObj);

  static FRedwoodPlayerData ParsePlayerData(
    TSharedPtr<FJsonObject> PlayerDataObj
  );

  static FRedwoodPartyInvite ParsePartyInvite(
    const TSharedPtr<FJsonObject> &InviteObject
  );
  static TArray<FRedwoodPartyInvite> ParsePartyInvites(
    const TArray<TSharedPtr<FJsonValue>> &InvitesArray
  );

  static FRedwoodParty ParseParty(const TSharedPtr<FJsonObject> &PartyObj);

private:
};
