// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "RedwoodModule.h"
#include "Types/RedwoodTypes.h"

#include "CoreMinimal.h"
#include "Engine/WorldInitializationValues.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "RedwoodClientGameSubsystem.generated.h"

class URedwoodClientInterface;
class URedwoodClientPlugins;
class URedwoodClientSagas;

UCLASS(BlueprintType)
class REDWOOD_API URedwoodClientGameSubsystem : public UGameInstanceSubsystem {
  GENERATED_BODY()

public:
  // Begin USubsystem
  virtual void Initialize(FSubsystemCollectionBase &Collection) override;
  virtual void Deinitialize() override;
  // End USubsystem

  void InitializeDirectorConnection(
    FRedwoodSocketConnectedDelegate OnDirectorConnected
  );

  UFUNCTION(BlueprintPure, Category = "Redwood")
  bool IsDirectorConnected();

  // Calls the plugins installed on the backend, and receives their events.
  // Never null; without a backend, its calls fail with `not_connected`.
  UFUNCTION(BlueprintPure, Category = "Redwood")
  URedwoodClientPlugins *GetPlugins();

  // Follows purchases and other sagas until they settle. Never null.
  UFUNCTION(BlueprintPure, Category = "Redwood")
  URedwoodClientSagas *GetSagas();

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodDynamicDelegate OnPingsReceived;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodConnectToServerDynamicDelegate OnRequestToJoinServer;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodDynamicDelegate OnDirectorConnectionLost;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodDynamicDelegate OnDirectorConnectionReestablished;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodConnectionAuthFailedDynamicDelegate OnDirectorAuthFailed;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodDynamicDelegate OnRealmConnectionLost;

  // The player is logged in to the realm again, with the same character. That
  // happens by itself; there is no need to initialize the connection again.
  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodDynamicDelegate OnRealmConnectionReestablished;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodConnectionAuthFailedDynamicDelegate OnRealmAuthFailed;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodPartyInvitedDynamicDelegate OnPartyInvited;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodPartyUpdatedDynamicDelegate OnPartyUpdated;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodDynamicDelegate OnPartyKicked;

  UPROPERTY(BlueprintAssignable, Category = "Redwood")
  FRedwoodPartyEmoteReceivedDynamicDelegate OnPartyEmoteReceived;

  void Register(
    const FString &Username,
    const FString &Password,
    FRedwoodAuthUpdateDelegate OnUpdate
  );

  void AttemptAutoLogin(FRedwoodAuthUpdateDelegate OnUpdate);

  void Login(
    const FString &Username,
    const FString &PasswordOrToken,
    const FString &Provider,
    bool bRememberMe,
    FRedwoodAuthUpdateDelegate OnUpdate
  );

  void LoginWithDiscord(
    bool bRememberMe,
    FRedwoodAuthUpdateDelegate OnUpdate,
    ERedwoodOAuthUrlMode UrlMode = ERedwoodOAuthUrlMode::OpenBrowser
  );
  void LoginWithTwitch(
    bool bRememberMe,
    FRedwoodAuthUpdateDelegate OnUpdate,
    ERedwoodOAuthUrlMode UrlMode = ERedwoodOAuthUrlMode::OpenBrowser
  );

  // The logins of the player. Linking has to be enabled in the backend.
  void ListPlayerAuths(FRedwoodListPlayerAuthsOutputDelegate OnOutput);

  // Adds a login to the player, with what Login takes for the provider. For
  // "local", it is a new username and password. Answers with all logins.
  //
  // The player has to have logged in with a password or a provider on this
  // connection. After an automatic login or a reconnect, the error is "Recent
  // login required": let the player log in again first.
  void LinkPlayerAuth(
    const FString &Provider,
    const FString &Username,
    const FString &Secret,
    FRedwoodListPlayerAuthsOutputDelegate OnOutput
  );

  // The player approves an account in the browser. That doesn't link it yet:
  // show the player AccountName, and send their answer with
  // ConfirmPlayerAuthLink.
  void LinkPlayerAuthWithDiscord(FRedwoodPlayerAuthApprovalDelegate OnOutput);
  void LinkPlayerAuthWithTwitch(FRedwoodPlayerAuthApprovalDelegate OnOutput);

  // Links the approved account, or drops it if the player doesn't accept.
  // Answers with all logins. The token works once, within 2 minutes, and until
  // the player logs out or reconnects.
  void ConfirmPlayerAuthLink(
    const FString &LinkToken,
    bool bAccept,
    FRedwoodListPlayerAuthsOutputDelegate OnOutput
  );

  // Removes a login, except the last one that the player can use. Needs a
  // recent login, like LinkPlayerAuth.
  void UnlinkPlayerAuth(
    const FString &Provider, FRedwoodListPlayerAuthsOutputDelegate OnOutput
  );

  UFUNCTION(BlueprintPure, Category = "Redwood")
  FString GetNickname();

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void Logout();

  UFUNCTION(BlueprintPure, Category = "Redwood")
  bool IsLoggedIn();

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void CancelWaitingForAccountVerification();

  UFUNCTION(BlueprintPure, Category = "Redwood")
  FString GetPlayerId();

  void SearchForPlayers(
    FString UsernameOrNickname,
    bool bIncludePartialMatches,
    FRedwoodListPlayersOutputDelegate OnOutput
  );
  void SearchForPlayerById(
    FString TargetPlayerId, FRedwoodPlayerOutputDelegate OnOutput
  );

  void ListFriends(
    ERedwoodFriendListType Filter, FRedwoodListPlayersOutputDelegate OnOutput
  );

  // Finds the Redwood players behind the ids of the player's friends on a
  // platform, such as "steam". To read the friends list too, use the plugin of
  // that platform, such as URedwoodSteamClientInterface::ListSteamFriends.
  void LookupExternalFriends(
    FString Provider,
    TArray<FString> ProviderIds,
    FRedwoodListExternalFriendsOutputDelegate OnOutput
  );

  // Puts the friends from Redwood and from a platform in one list to show, with
  // everyone in it once: first who plays, then who is online, then by name.
  UFUNCTION(BlueprintPure, Category = "Redwood")
  static TArray<FRedwoodExternalFriend> CombineFriendLists(
    const TArray<FRedwoodPlayer> &RedwoodFriends,
    const TArray<FRedwoodExternalFriend> &ExternalFriends
  );

  void RequestFriend(
    FString OtherPlayerId, FRedwoodErrorOutputDelegate OnOutput
  );

  void RemoveFriend(
    FString OtherPlayerId, FRedwoodErrorOutputDelegate OnOutput
  );

  void RespondToFriendRequest(
    FString OtherPlayerId, bool bAccept, FRedwoodErrorOutputDelegate OnOutput
  );

  void SetPlayerBlocked(
    FString OtherPlayerId, bool bBlocked, FRedwoodErrorOutputDelegate OnOutput
  );

  void ListRealmContacts(FRedwoodListRealmContactsOutputDelegate OnOutput);

  void AddRealmContact(
    FString OtherCharacterId,
    bool bBlocked,
    FRedwoodErrorOutputDelegate OnOutput
  );

  void RemoveRealmContact(
    FString OtherCharacterId, FRedwoodErrorOutputDelegate OnOutput
  );

  void ListGuilds(
    bool bOnlyPlayersGuilds, FRedwoodListGuildsOutputDelegate OnOutput
  );

  void SearchForGuilds(
    FString SearchText,
    bool bIncludePartialMatches,
    FRedwoodListGuildsOutputDelegate OnOutput
  );

  void GetGuild(FString GuildId, FRedwoodGetGuildOutputDelegate OnOutput);

  void GetSelectedGuild(FRedwoodGetGuildOutputDelegate OnOutput);

  void SetSelectedGuild(FString GuildId, FRedwoodErrorOutputDelegate OnOutput);

  void JoinGuild(FString GuildId, FRedwoodErrorOutputDelegate OnOutput);

  void InviteToGuild(
    FString GuildId,
    FString TargetPlayerId,
    FRedwoodErrorOutputDelegate OnOutput
  );

  void LeaveGuild(FString GuildId, FRedwoodErrorOutputDelegate OnOutput);

  void ListGuildMembers(
    FString GuildId,
    ERedwoodGuildAndAllianceMemberState State,
    FRedwoodListGuildMembersOutputDelegate OnOutput
  );

  void CreateGuild(
    FString GuildName,
    FString GuildTag,
    ERedwoodGuildInviteType InviteType,
    bool bListed,
    bool bMembershipPublic,
    FRedwoodCreateGuildOutputDelegate OnOutput
  );

  void UpdateGuild(
    FString GuildId,
    FString GuildName,
    FString GuildTag,
    ERedwoodGuildInviteType InviteType,
    bool bListed,
    bool bMembershipPublic,
    FRedwoodErrorOutputDelegate OnOutput
  );

  void KickPlayerFromGuild(
    FString GuildId,
    FString TargetPlayerId,
    FRedwoodErrorOutputDelegate OnOutput
  );

  void BanPlayerFromGuild(
    FString GuildId,
    FString TargetPlayerId,
    FRedwoodErrorOutputDelegate OnOutput
  );

  void UnbanPlayerFromGuild(
    FString GuildId,
    FString TargetPlayerId,
    FRedwoodErrorOutputDelegate OnOutput
  );

  void PromotePlayerToGuildAdmin(
    FString GuildId,
    FString TargetPlayerId,
    FRedwoodErrorOutputDelegate OnOutput
  );

  void DemotePlayerFromGuildAdmin(
    FString GuildId,
    FString TargetPlayerId,
    FRedwoodErrorOutputDelegate OnOutput
  );

  void ListAlliances(
    FString GuildIdFilter, FRedwoodListAlliancesOutputDelegate OnOutput
  );

  void SearchForAlliances(
    FString SearchText,
    bool bIncludePartialMatches,
    FRedwoodListAlliancesOutputDelegate OnOutput
  );

  void CanAdminAlliance(
    FString AllianceId, FRedwoodErrorOutputDelegate OnOutput
  );

  void CreateAlliance(
    FString AllianceName,
    FString GuildId,
    bool bInviteOnly,
    FRedwoodCreateAllianceOutputDelegate OnOutput
  );

  void UpdateAlliance(
    FString AllianceId,
    FString AllianceName,
    bool bInviteOnly,
    FRedwoodErrorOutputDelegate OnOutput
  );

  void KickGuildFromAlliance(
    FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
  );

  void BanGuildFromAlliance(
    FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
  );

  void UnbanGuildFromAlliance(
    FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
  );

  void ListAllianceGuilds(
    FString AllianceId,
    ERedwoodGuildAndAllianceMemberState State,
    FRedwoodListAllianceGuildsOutputDelegate OnOutput
  );

  void JoinAlliance(
    FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
  );

  void LeaveAlliance(
    FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
  );

  void InviteGuildToAlliance(
    FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
  );

  void ListRealms(FRedwoodListRealmsOutputDelegate OnOutput);

  // The two functions below replace the realm connection if there is one, so
  // there is no need to call LeaveRealm before. The selected character is kept
  // only if it is the same realm.

  // This is a helper function for scenarios that only have a single realm
  // (i.e. games that only have one realm or during dev/testing environments).
  // It calls ListRealms and then InitializeRealmConnection for the first realm returned.
  void InitializeConnectionForFirstRealm(
    FRedwoodSocketConnectedDelegate OnRealmConnected
  );
  void InitializeRealmConnection(
    FRedwoodRealm InRealm, FRedwoodSocketConnectedDelegate OnRealmConnected
  );

  // Closes the realm connection for good, for example in the main menu. The
  // player stays logged in, but isn't in a queue any more and has no selected
  // character. OnRealmConnectionLost doesn't fire, because nothing reconnects.
  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void LeaveRealm();

  UFUNCTION(BlueprintPure, Category = "Redwood")
  bool IsRealmConnected(FRedwoodRealm &OutRealm);
  bool IsRealmConnected();

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  TMap<FString, float> GetRegions();

  void ListCharacters(FRedwoodListCharactersOutputDelegate OnOutput);
  void ListArchivedCharacters(FRedwoodListCharactersOutputDelegate OnOutput);

  void CreateCharacter(
    FString Name,
    USIOJsonObject *CharacterCreatorData,
    FRedwoodGetCharacterOutputDelegate OnOutput
  );

  void SetCharacterArchived(
    FString CharacterId, bool bArchived, FRedwoodErrorOutputDelegate OnOutput
  );

  void GetCharacterData(
    FString CharacterIdOrName, FRedwoodGetCharacterOutputDelegate OnOutput
  );

  void SetCharacterData(
    FString CharacterId,
    FString Name,
    USIOJsonObject *CharacterCreatorData,
    FRedwoodGetCharacterOutputDelegate OnOutput
  );

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void SetSelectedCharacter(FString CharacterId);

  void JoinMatchmaking(
    FString ProfileId,
    TArray<FString> InRegions,
    FRedwoodTicketingUpdateDelegate OnUpdate
  );

  void JoinQueue(
    FString ProxyId,
    FString ZoneName,
    bool bTransferWholeParty,
    bool bFavorLastZone,
    FRedwoodTicketingUpdateDelegate OnUpdate
  );

  void JoinCustom(
    bool bTransferWholeParty,
    TArray<FString> InRegions,
    FRedwoodTicketingUpdateDelegate OnUpdate
  );

  void LeaveTicketing(FRedwoodErrorOutputDelegate OnOutput);

  void ListProxies(
    TArray<FString> PrivateProxyReferences,
    FRedwoodListProxiesOutputDelegate OnOutput
  );
  void CreateProxy(
    bool bJoinSession,
    FRedwoodCreateProxyInput Parameters,
    FRedwoodCreateProxyOutputDelegate OnOutput
  );
  void JoinProxyWithSingleInstance(
    FString ProxyReference,
    FString Password,
    FRedwoodJoinServerOutputDelegate OnOutput
  );
  void StopProxy(FString ServerProxyId, FRedwoodErrorOutputDelegate OnOutput);

  UFUNCTION(BlueprintPure, Category = "Redwood")
  FRedwoodParty GetCachedParty();

  void GetOrCreateParty(
    bool bCreateIfNotInParty, FRedwoodGetPartyOutputDelegate OnOutput
  );
  void LeaveParty(FRedwoodErrorOutputDelegate OnOutput);
  void InviteToParty(
    FString TargetPlayerId, FRedwoodErrorOutputDelegate OnOutput
  );
  void ListPartyInvites(FRedwoodListPartyInvitesOutputDelegate OnOutput);
  void RespondToPartyInvite(
    FString PartyId, bool bAccept, FRedwoodGetPartyOutputDelegate OnOutput
  );
  void PromoteToPartyLeader(
    FString TargetPlayerId, FRedwoodErrorOutputDelegate OnOutput
  );
  void KickFromParty(
    FString TargetPlayerId, FRedwoodErrorOutputDelegate OnOutput
  );
  void SetPartyData(
    FString LootType,
    USIOJsonObject *PartyData,
    FRedwoodGetPartyOutputDelegate OnOutput
  );
  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void SendEmoteToParty(FString Emote);

  void GetDirectorGlobalData(FRedwoodGetGlobalDataOutputDelegate OnOutput);
  void GetRealmGlobalData(FRedwoodGetGlobalDataOutputDelegate OnOutput);

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  FString GetConnectionConsoleCommand();

  URedwoodClientInterface *GetClientInterface() {
    return ClientInterface;
  }

private:
  UPROPERTY()
  URedwoodClientInterface *ClientInterface;

  // Stands in when there is no backend
  UPROPERTY()
  URedwoodClientPlugins *OfflinePlugins = nullptr;

  UPROPERTY()
  URedwoodClientSagas *OfflineSagas = nullptr;

  UFUNCTION()
  void HandlePingsReceived();

  UFUNCTION()
  void HandleOnDirectorConnectionLost();

  UFUNCTION()
  void HandleOnDirectorConnectionReestablished();

  UFUNCTION()
  void HandleOnDirectorAuthFailed(FString Message);

  UFUNCTION()
  void HandleOnRealmConnectionLost();

  UFUNCTION()
  void HandleOnRealmConnectionReestablished();

  UFUNCTION()
  void HandleOnRealmAuthFailed(FString Message);

  UFUNCTION()
  void HandleRequestToJoinServer(FString ConsoleCommand);

  UFUNCTION()
  void HandleOnPartyInvited(FRedwoodPartyInvite Invite);

  UFUNCTION()
  void HandleOnPartyUpdated(FRedwoodParty Party);

  UFUNCTION()
  void HandleOnPartyKicked();

  UFUNCTION()
  void HandleOnPartyEmoteReceived(
    const FString &PlayerId, const FString &Emote
  );

  void HandleOnWorldAdded(UWorld *World, FWorldInitializationValues IVS);
  void HandleOnWorldBeginPlay(bool bBegunPlay);
};
