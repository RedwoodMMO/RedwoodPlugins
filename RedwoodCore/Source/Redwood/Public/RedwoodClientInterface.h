// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "RedwoodModule.h"
#include "RedwoodRequests.h"
#include "Types/RedwoodTypes.h"

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "TimerManager.h"

#include "SocketIOFunctionLibrary.h"
#include "SocketIONative.h"

#include "RedwoodClientInterface.generated.h"

class URedwoodClientPlugins;
class URedwoodClientSagas;

// The connections of a client
enum class ERedwoodConnection : uint8 { Director, Realm };

// How long a request may take
enum class ERedwoodRequestLimit : uint8 {
  // URedwoodSettings::RequestTimeout
  Default,
  // For as long as the connection lasts
  Connection
};

// This class is separated from URedwoodClientGameSubsystem
// so that we can use it in automated tests without instantiating
// a whole world.

UCLASS()
class REDWOOD_API URedwoodClientInterface : public UObject,
                                            public FTickableGameObject {
  GENERATED_BODY()

public:
  void Deinitialize();

  // FTickableGameObject begin
  virtual void Tick(float DeltaTime) override;
  virtual TStatId GetStatId() const override;
  virtual bool IsTickableInEditor() const override {
    return true;
  }
  // FTickableGameObject end

  void InitializeDirectorConnection(
    FRedwoodSocketConnectedDelegate OnDirectorConnected
  );

  bool IsDirectorConnected();

  TSharedPtr<FSocketIONative> GetDirectorConnection() const {
    return Director;
  }

  TSharedPtr<FSocketIONative> GetRealmConnection() const {
    return Realm;
  }

  TSharedPtr<FSocketIONative> GetConnection(ERedwoodConnection Connection
  ) const {
    return Connection == ERedwoodConnection::Director ? Director : Realm;
  }

  // A connection was replaced by a new one, which has no event handlers yet.
  // It happens each time the player goes to a realm, but not on a reconnect.
  TMulticastDelegate<void(ERedwoodConnection)> OnConnectionCreated;

  // Calls `Handler` on the game thread for each event of this name that comes on
  // the connection that is there now. Not any more once that is closed or
  // replaced, also for events that already came but weren't handled yet.
  void ListenTo(
    ERedwoodConnection Connection,
    const TCHAR *Event,
    TFunction<void(const TSharedPtr<FJsonValue> &)> Handler
  );

  // Sends requests on both connections, and makes sure that they end
  FRedwoodRequests &GetRequests();

  // Sends a request. `Callback` runs once: with the backend's answer, or with an
  // error when there is none.
  void SendRequest(
    ERedwoodConnection Connection,
    const TCHAR *Event,
    const TSharedPtr<FJsonObject> &Message,
    FRedwoodPendingRequests::FCallback Callback,
    ERedwoodRequestLimit Limit = ERedwoodRequestLimit::Default
  );

  // Calls backend plugins, and receives their events
  URedwoodClientPlugins *GetPlugins();

  // Follows purchases and other sagas until they settle
  URedwoodClientSagas *GetSagas();

  FRedwoodDynamicDelegate OnPingsReceived;

  FRedwoodConnectToServerDynamicDelegate OnRequestToJoinServer;
  FRedwoodStitchToServerDynamicDelegate OnRequestToStitchServer;

  FRedwoodDynamicDelegate OnDirectorConnectionLost;
  FRedwoodDynamicDelegate OnDirectorConnectionReestablished;
  // The backend refused to log the player in again
  FRedwoodConnectionAuthFailedDynamicDelegate OnDirectorAuthFailed;
  FRedwoodDynamicDelegate OnRealmConnectionLost;
  FRedwoodDynamicDelegate OnRealmConnectionReestablished;
  FRedwoodConnectionAuthFailedDynamicDelegate OnRealmAuthFailed;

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
    FRedwoodAuthUpdateDelegate OnUpdate,
    bool bBypassProviderCheck = false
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

  FString GetNickname();

  // Also ends a login that isn't through yet
  void Logout();

  bool IsLoggedIn();

  FString GetPlayerId();
  FString GetCharacterId();
  FString GetCharacterName();
  FString GetRealmId();

  void CancelWaitingForAccountVerification();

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
  // platform. Ids that match no player are left out, and only `Provider`,
  // `ProviderId`, `bIsRedwoodPlayer`, and `Player` are set. The player must
  // have logged in with that provider. A long list is looked up in parts: if one
  // fails, the output has the error and the friends found until then.
  void LookupExternalFriends(
    FString Provider,
    TArray<FString> ProviderIds,
    FRedwoodListExternalFriendsOutputDelegate OnOutput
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

  void SetSelectedGuild(FString GuildId, FRedwoodErrorOutputDelegate OnOutput);

  void GetSelectedGuild(FRedwoodGetGuildOutputDelegate OnOutput);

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
    FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
  );

  void BanPlayerFromGuild(
    FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
  );

  void UnbanPlayerFromGuild(
    FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
  );

  void PromotePlayerToGuildAdmin(
    FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
  );

  void DemotePlayerFromGuildAdmin(
    FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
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

  void InitializeConnectionForFirstRealm(
    FRedwoodSocketConnectedDelegate OnRealmConnected
  );
  void InitializeRealmConnection(
    FRedwoodRealm InRealm, FRedwoodSocketConnectedDelegate OnRealmConnected
  );

  // Closes the realm connection for good. The player stays logged in.
  void LeaveRealm();

  bool IsRealmConnected(FRedwoodRealm &OutRealm);
  bool IsRealmConnected();

  // Connected to a realm, and through with the handshake (also after a
  // reconnect), so that the realm answers this player's requests
  bool IsRealmAuthenticated() const;

  // The realm hasn't confirmed the selected character yet
  bool IsSelectingCharacter() const {
    return bSelectingCharacter;
  }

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

  FString GetConnectionConsoleCommand();
  FURL GetConnectionURL();

  FRedwoodPartyInvitedDynamicDelegate OnPartyInvited;
  FRedwoodPartyUpdatedDynamicDelegate OnPartyUpdated;
  FRedwoodDynamicDelegate OnPartyKicked;
  FRedwoodPartyEmoteReceivedDynamicDelegate OnPartyEmoteReceived;
  FRedwoodParty GetCachedParty() {
    return CurrentParty;
  }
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
  void SendEmoteToParty(FString Emote);

  void GetDirectorGlobalData(FRedwoodGetGlobalDataOutputDelegate OnOutput);
  void GetRealmGlobalData(FRedwoodGetGlobalDataOutputDelegate OnOutput);

private:
  bool bSentDirectorConnected;
  bool bDirectorDisconnected = true;
  bool bSentInitialDirectorConnectionFailureLog = false;
  bool bSentRealmConnected;
  bool bRealmDisconnected = true;
  bool bRealmAuthenticated = false;
  bool bSelectingCharacter = false;
  int32 LastCharacterSelection = 0;
  bool bSentInitialRealmConnectionFailureLog = false;
  TSharedPtr<FSocketIONative> Director;
  TSharedPtr<FSocketIONative> Realm;
  TSharedPtr<FRedwoodRequests> Requests;

  // For answers that only say whether it worked
  void SendForError(
    ERedwoodConnection Connection,
    const TCHAR *Event,
    const TSharedPtr<FJsonObject> &Message,
    FRedwoodErrorOutputDelegate OnOutput
  );

  // For the other answers, which `Read` puts into the output. The error is
  // already there.
  template <typename TOutput, typename TDelegate, typename TRead>
  void SendFor(
    ERedwoodConnection Connection,
    const TCHAR *Event,
    const TSharedPtr<FJsonObject> &Message,
    TDelegate OnOutput,
    TRead Read,
    ERedwoodRequestLimit Limit = ERedwoodRequestLimit::Default
  );

  // Looks up the ids from `Start` on, some at a time, and adds them to `Found`.
  void LookupExternalFriendsFrom(
    const FString &Provider,
    const TArray<FString> &ProviderIds,
    int32 Start,
    const TArray<FRedwoodExternalFriend> &Found,
    FRedwoodListExternalFriendsOutputDelegate OnOutput
  );

  // For the sockets' callbacks to call last: the game can open another
  // connection from here, which deletes the callback.
  void HandleDirectorLost();
  void HandleRealmLost();

  // Ends a connection for good, with the requests on it.
  void CloseConnection(TSharedPtr<FSocketIONative> &Socket);

  // A login that was started later, or a logout, takes the place of the ones
  // before it: their answers don't count any more.
  int32 LastLogin = 0;
  bool IsLatestLogin(
    int32 LoginId, const FRedwoodAuthUpdateDelegate &OnUpdate
  );
  void SendLogin(
    const TSharedPtr<FJsonObject> &Payload,
    const FString &Username,
    bool bRememberMe,
    TFunction<void(const FString &Error, bool bCanceled)> OnUnanswered,
    FRedwoodAuthUpdateDelegate OnUpdate
  );
  // For the providers where the player approves the login in a browser.
  // `Provider` is the name in the backend's events.
  void StartProviderLogin(
    const FString &Provider,
    bool bRememberMe,
    ERedwoodOAuthUrlMode UrlMode,
    FRedwoodAuthUpdateDelegate OnUpdate
  );
  void FinishProviderLogin(
    const FString &Event,
    const FString &State,
    bool bRememberMe,
    int32 LoginId,
    FRedwoodAuthUpdateDelegate OnUpdate
  );
  void SaveLogin(const FString &Username, const FString &Token);
  void LinkPlayerAuthInBrowser(
    const FString &Provider, FRedwoodPlayerAuthApprovalDelegate OnOutput
  );

  // Logs the player in again after a reconnect, until it is answered.
  UFUNCTION()
  void BeginDirectorReauthentication();
  FTimerHandle DirectorReauthenticationTimer;
  int32 DirectorReauthenticationAttempts = 0;
  bool bRememberLogin = false;

  // Forgets everything about the realm, before its connection is closed. The
  // selected character stays if the player goes on to the realm it belongs to.
  void ResetRealmState(const FString &NextRealmId = FString());
  // The realm of the selected character: the last one that the player tried to
  // connect to. Empty if there was none since they left, and then a character
  // that the game selects is kept on whichever realm comes next.
  FString CharacterRealmId;
  // Changes when the answer to an older list of realms must not connect
  int32 LastFirstRealmRequest = 0;

  void InitiateRealmHandshake(
    FRedwoodRealm InRealm, FRedwoodSocketConnectedDelegate OnRealmConnected
  );
  // For a token that lets the player log in to a realm.
  void RequestRealmToken(
    const FString &RealmId, FRedwoodPendingRequests::FCallback Callback
  );
  // Tells whoever asked for the realm connection how it went, once.
  void EndRealmHandshake(const FString &Error);
  // Bound until the first handshake with a realm is through
  FRedwoodSocketConnectedDelegate OnFirstRealmHandshake;
  int32 LastRealmHandshake = 0;
  int32 RealmReauthenticationAttempts = 0;
  void RetryRealmReauthentication();
  void HandleRealmRefused(const FString &Error);
  void BindRealmEvents();
  void SelectCharacterOnRealm(TFunction<void()> OnSelected = nullptr);
  void FinalizeRealmHandshake(const FString &Token);

  UFUNCTION()
  void BeginRealmReauthentication();
  FTimerHandle ReauthenticationAttemptTimer;

  void HandleRegionsChanged(const TSharedPtr<FJsonValue> &Message);

  void InitiatePings();
  UFUNCTION()
  void HandlePingResult(FString TargetAddress, float RTT);

  TMap<FString, TSharedPtr<FRedwoodRegionLatency>> Regions;
  TMap<FString, float> PingAverages;
  FTimerHandle PingTimer;
  int PingAttemptsLeft;

  void AttemptJoinMatchmaking();
  void AttemptJoinCustom();

  // A ticket is the queue or the matchmaking that the player joined. Only the
  // last one counts, and its updates go to OnTicketingUpdate until it is over.
  FRedwoodTicketingUpdateDelegate OnTicketingUpdate;
  // Changes when a ticket starts and when it is over
  int32 LastTicket = 0;
  // The one whose join wasn't answered
  int32 AbandonedTicket = 0;
  FTimerHandle TicketTimer;
  float TicketPingSeconds = 0;
  void StartTicket(const FRedwoodTicketingUpdateDelegate &OnUpdate);
  void EndTicket(ERedwoodTicketingUpdateType Type, const FString &Message);
  // Ends it without telling the game
  void ForgetTicket();
  void SendJoin(const TCHAR *Event, const TSharedPtr<FJsonObject> &Payload);
  // Whether to join later, when `Retry` is called, because there are no pings.
  bool WaitForPings(void (URedwoodClientInterface::*Retry)());
  TArray<TSharedPtr<FJsonValue>> MakeTicketRegions() const;

  FString TicketingProfileId;
  TArray<FString> TicketingRegions;
  bool bTicketingTransferWholeParty = false;

  FString ServerConnection;
  FString ServerToken;

  FRedwoodAuthUpdateDelegate OnAccountVerified;
  bool bAuthenticated = false;
  FString PlayerId;
  FString AuthToken;
  FString SelectedCharacterId;
  FString Nickname;
  FString CurrentRealmId;
  FRedwoodRealm CurrentRealm;

  TMap<FString, FString> CharacterNamesById;

  FTimerManager TimerManager;

  UPROPERTY()
  FRedwoodParty CurrentParty;

  UPROPERTY()
  URedwoodClientPlugins *Plugins = nullptr;

  UPROPERTY()
  URedwoodClientSagas *Sagas = nullptr;
};
