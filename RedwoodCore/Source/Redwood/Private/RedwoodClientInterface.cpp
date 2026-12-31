// Copyright Incanta Games. All Rights Reserved.

#include "RedwoodClientInterface.h"
#include "Plugins/RedwoodClientPlugins.h"
#include "Plugins/RedwoodClientSagas.h"
#include "RedwoodClientGameSubsystem.h"
#include "RedwoodCommonGameSubsystem.h"
#include "RedwoodGameplayTags.h"
#include "RedwoodSaveGame.h"
#include "RedwoodSettings.h"

#include "GameFramework/GameplayMessageSubsystem.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetStringLibrary.h"
#include "LatencyCheckerLibrary.h"
#include "Misc/DateTime.h"
#include "SocketIOClient.h"
#include "TimerManager.h"

namespace {

/**
 * Translate the configured director URI scheme (`ws://` / `wss://`)
 * into the equivalent HTTP scheme (`http://` / `https://`) and return
 * the resulting origin prefix unchanged otherwise. Used by the OAuth
 * paths to bind the backend-supplied `redirectUri` to the same origin
 * the client is currently connected to.
 *
 * Replacing only the scheme prefix — rather than `FString::Replace`
 * across the whole string — keeps hostnames or paths that happen to
 * contain the substring "ws" intact.
 */
static FString GetDirectorOriginAsHttp() {
  FString Uri = URedwoodSettings::GetDirectorUri();
  if (Uri.StartsWith(TEXT("wss://"), ESearchCase::IgnoreCase)) {
    return TEXT("https://") + Uri.Mid(6);
  }
  if (Uri.StartsWith(TEXT("ws://"), ESearchCase::IgnoreCase)) {
    return TEXT("http://") + Uri.Mid(5);
  }
  // Already an http(s) URI, or something unrecognized — return as-is
  // and let the StartsWith comparison decide.
  return Uri;
}

static void EndLogin(
  const FRedwoodAuthUpdateDelegate &OnUpdate,
  ERedwoodAuthUpdateType Type,
  const FString &Message
) {
  FRedwoodAuthUpdate Update;
  Update.Type = Type;
  Update.Message = Message;
  OnUpdate.ExecuteIfBound(Update);
}

static FString NotConnectedTo(ERedwoodConnection Connection) {
  return Connection == ERedwoodConnection::Director
    ? TEXT("Not connected to Director.")
    : TEXT("Not connected to Realm.");
}

/**
 * Reads the backend's answer to the start of a login (or a link) that the
 * player approves in a browser. Returns an error, or gives the page to open and
 * the state to finish with.
 */
static FString ReadAuthorization(
  const FRedwoodAnswer &Answer,
  const FString &Provider,
  bool bLink,
  FString &OutAuthorizationUrl,
  FString &OutState
) {
  if (!Answer.Error.IsEmpty()) {
    return Answer.Error;
  }

  const FString RedirectUri =
    Answer.Object->GetStringField(TEXT("redirectUri"));

  // Validate the backend-supplied redirectUri targets the
  // same origin as the director we're connected to. A
  // compromised/malicious director could otherwise send us off
  // to an attacker-controlled callback after the user grants
  // OAuth consent, leaking the auth code.
  const FString ExpectedRedirectPrefix = GetDirectorOriginAsHttp();
  if (!RedirectUri.StartsWith(
        ExpectedRedirectPrefix, ESearchCase::IgnoreCase
      )) {
    UE_LOG(
      LogRedwood,
      Error,
      TEXT(
        "Refusing %s OAuth: redirectUri %s does not match the connected director origin %s"
      ),
      *Provider,
      *RedirectUri,
      *ExpectedRedirectPrefix
    );
    return bLink
      ? TEXT("Link canceled: server returned an unexpected redirect URL.")
      : TEXT("Login canceled: server returned an unexpected redirect URL.");
  }

  OutState = Answer.Object->GetStringField(TEXT("state"));
  const FString Parameters = FString::Printf(
    TEXT("?response_type=code&client_id=%s&state=%s&redirect_uri=%s"),
    *FGenericPlatformHttp::UrlEncode(
      Answer.Object->GetStringField(TEXT("clientId"))
    ),
    *FGenericPlatformHttp::UrlEncode(OutState),
    *FGenericPlatformHttp::UrlEncode(RedirectUri)
  );

  // To link an account, the provider always asks the player, also if they
  // allowed the game before.
  if (Provider == TEXT("discord")) {
    OutAuthorizationUrl = TEXT("https://discord.com/oauth2/authorize") +
      Parameters + TEXT("&scope=identify&integration_type=1&prompt=") +
      (bLink ? TEXT("consent") : TEXT("none"));
  } else {
    OutAuthorizationUrl = TEXT("https://id.twitch.tv/oauth2/authorize") +
      Parameters + TEXT("&scope=") +
      (bLink ? TEXT("&force_verify=true") : TEXT(""));
  }
  return FString();
}

// The functions below read parts of the backend's answers. A part that is
// missing, as after an error, reads as empty.

static TArray<TSharedPtr<FJsonValue>> ReadArray(
  const FJsonObject &Object, const TCHAR *Field
) {
  const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
  return Object.TryGetArrayField(Field, Values)
    ? *Values
    : TArray<TSharedPtr<FJsonValue>>();
}

static FRedwoodPlayer ReadPlayer(const FJsonObject &Object) {
  FRedwoodPlayer Player;
  Player.PlayerId = Object.GetStringField(TEXT("playerId"));
  Player.Nickname = Object.GetStringField(TEXT("nickname"));
  Player.FriendshipState = URedwoodCommonGameSubsystem::ParseFriendListType(
    Object.GetStringField(TEXT("friendshipState"))
  );

  const TSharedPtr<FJsonObject> *OnlineState = nullptr;
  Player.bOnline = Object.TryGetObjectField(TEXT("onlineState"), OnlineState);
  const TSharedPtr<FJsonObject> *Realm = nullptr;
  // Set once the player has chosen a character
  if (
    Player.bOnline &&
    (*OnlineState)->TryGetObjectField(TEXT("realm"), Realm)
  ) {
    Player.OnlineStateRealm.RealmName =
      (*Realm)->GetStringField(TEXT("realmName"));
    Player.OnlineStateRealm.CharacterId =
      (*Realm)->GetStringField(TEXT("characterId"));

    // Set while the player is on a game server
    const TSharedPtr<FJsonObject> *Connection = nullptr;
    Player.bPlaying =
      (*Realm)->TryGetObjectField(TEXT("connection"), Connection);
    if (Player.bPlaying) {
      Player.OnlineStateRealm.ProxyId =
        (*Connection)->GetStringField(TEXT("proxyId"));
      Player.OnlineStateRealm.InstanceId =
        (*Connection)->GetStringField(TEXT("instanceId"));
      Player.OnlineStateRealm.ZoneName =
        (*Connection)->GetStringField(TEXT("zoneName"));
      Player.OnlineStateRealm.ShardName =
        (*Connection)->GetStringField(TEXT("shardName"));
    }
  }
  return Player;
}

static void ReadPlayers(
  const FJsonObject &Answer, FRedwoodListPlayersOutput &Output
) {
  for (const TSharedPtr<FJsonValue> &Player :
       ReadArray(Answer, TEXT("players"))) {
    Output.Players.Add(ReadPlayer(*Player->AsObject()));
  }
}

static void ReadPlayerAuths(
  const FJsonObject &Answer, FRedwoodListPlayerAuthsOutput &Output
) {
  for (const TSharedPtr<FJsonValue> &Value :
       ReadArray(Answer, TEXT("auths"))) {
    const TSharedPtr<FJsonObject> &Object = Value->AsObject();
    FRedwoodPlayerAuth &Auth = Output.Auths.AddDefaulted_GetRef();
    Object->TryGetStringField(TEXT("provider"), Auth.Provider);
    // Null for local
    Object->TryGetStringField(TEXT("providerId"), Auth.ProviderId);
    FString CreatedAt;
    if (Object->TryGetStringField(TEXT("createdAt"), CreatedAt)) {
      FDateTime::ParseIso8601(*CreatedAt, Auth.CreatedAt);
    }
  }
}

static void ReadPlayerAuthApproval(
  const FJsonObject &Answer, FRedwoodPlayerAuthApproval &Output
) {
  const TSharedPtr<FJsonObject> *Account = nullptr;
  if (Answer.TryGetObjectField(TEXT("account"), Account)) {
    (*Account)->TryGetStringField(TEXT("provider"), Output.Provider);
    (*Account)->TryGetStringField(TEXT("providerId"), Output.ProviderId);
    (*Account)->TryGetStringField(TEXT("name"), Output.AccountName);
  }
  Answer.TryGetStringField(TEXT("linkToken"), Output.LinkToken);
}

// The most ids the backend takes in one request
static constexpr int32 MaxExternalFriendsPerLookup = 100;

static TArray<FRedwoodRealmContact> ReadContacts(
  const FJsonObject &Answer, const TCHAR *Field
) {
  TArray<FRedwoodRealmContact> Contacts;
  for (const TSharedPtr<FJsonValue> &Value : ReadArray(Answer, Field)) {
    const TSharedPtr<FJsonObject> Object = Value->AsObject();
    FRedwoodRealmContact &Contact = Contacts.AddDefaulted_GetRef();
    Contact.CharacterId = Object->GetStringField(TEXT("characterId"));
    Contact.CharacterName = Object->GetStringField(TEXT("characterName"));
    Contact.Description = Object->GetStringField(TEXT("description"));
  }
  return Contacts;
}

static void ReadGuilds(
  const FJsonObject &Answer, FRedwoodListGuildsOutput &Output
) {
  for (const TSharedPtr<FJsonValue> &Guild :
       ReadArray(Answer, TEXT("guilds"))) {
    Output.Guilds.Add(
      URedwoodCommonGameSubsystem::ParseGuildInfo(Guild->AsObject())
    );
  }
}

static void ReadGuild(
  const FJsonObject &Answer, FRedwoodGetGuildOutput &Output
) {
  const TSharedPtr<FJsonObject> *Guild = nullptr;
  if (Answer.TryGetObjectField(TEXT("guild"), Guild)) {
    Output.Guild = URedwoodCommonGameSubsystem::ParseGuildInfo(*Guild);
  }
}

static void ReadAlliances(
  const FJsonObject &Answer, FRedwoodListAlliancesOutput &Output
) {
  for (const TSharedPtr<FJsonValue> &Alliance :
       ReadArray(Answer, TEXT("alliances"))) {
    Output.Alliances.Add(
      URedwoodCommonGameSubsystem::ParseAlliance(Alliance->AsObject())
    );
  }
  // Only when the list was asked for one guild
  for (const TSharedPtr<FJsonValue> &State :
       ReadArray(Answer, TEXT("guildStates"))) {
    Output.GuildStates.Add(
      URedwoodCommonGameSubsystem::ParseGuildAndAllianceMemberState(
        State->AsString()
      )
    );
  }
}

static TArray<FRedwoodCharacterBackend> ReadCharacters(const FJsonObject &Answer
) {
  TArray<FRedwoodCharacterBackend> Characters;
  for (const TSharedPtr<FJsonValue> &Character :
       ReadArray(Answer, TEXT("characters"))) {
    Characters.Add(
      URedwoodCommonGameSubsystem::ParseCharacter(Character->AsObject())
    );
  }
  return Characters;
}

static void ReadCharacter(
  const FJsonObject &Answer, FRedwoodGetCharacterOutput &Output
) {
  const TSharedPtr<FJsonObject> *Character = nullptr;
  if (Answer.TryGetObjectField(TEXT("character"), Character)) {
    Output.Character = URedwoodCommonGameSubsystem::ParseCharacter(*Character);
  }
}

static bool ReadParty(
  const FJsonObject &Answer, FRedwoodGetPartyOutput &Output
) {
  const TSharedPtr<FJsonObject> *Party = nullptr;
  if (!Output.Error.IsEmpty() ||
      !Answer.TryGetObjectField(TEXT("party"), Party)) {
    return false;
  }
  Output.Party = URedwoodCommonGameSubsystem::ParseParty(*Party);
  return true;
}

static void ReadGlobalData(
  const FJsonObject &Answer, FRedwoodGetGlobalDataOutput &Output
) {
  if (!Output.Error.IsEmpty()) {
    return;
  }
  // Null when no version has been published yet
  Answer.TryGetNumberField(TEXT("id"), Output.Id);

  const TSharedPtr<FJsonObject> *Data = nullptr;
  if (Answer.TryGetObjectField(TEXT("data"), Data)) {
    Output.Data = NewObject<USIOJsonObject>();
    Output.Data->SetRootObject(*Data);
  }
}

} // namespace

void URedwoodClientInterface::Deinitialize() {
  if (Requests.IsValid()) {
    Requests->Stop();
  }
  if (Plugins) {
    Plugins->Shutdown();
  }
  if (Sagas) {
    Sagas->Shutdown();
  }

  TimerManager.ClearTimer(DirectorReauthenticationTimer);
  TimerManager.ClearTimer(ReauthenticationAttemptTimer);
  OnFirstRealmHandshake.Unbind();
  ForgetTicket();

  CloseConnection(Director);
  CloseConnection(Realm);
}

void URedwoodClientInterface::CloseConnection(
  TSharedPtr<FSocketIONative> &Socket
) {
  if (!Socket.IsValid()) {
    return;
  }
  // Out of the way first, because a callback can open a new one.
  const TSharedPtr<FSocketIONative> Closing = MoveTemp(Socket);
  Socket = nullptr;
  Closing->ClearAllCallbacks();
  Closing->Disconnect();
  ISocketIOClientModule::Get().ReleaseNativePointer(Closing);
  GetRequests().ConnectionLost(Closing);
}

void URedwoodClientInterface::ListenTo(
  ERedwoodConnection Connection,
  const TCHAR *Event,
  TFunction<void(const TSharedPtr<FJsonValue> &)> Handler
) {
  const TSharedPtr<FSocketIONative> Socket = GetConnection(Connection);
  if (!Socket.IsValid()) {
    return;
  }
  TWeakObjectPtr<URedwoodClientInterface> WeakThis(this);
  TWeakPtr<FSocketIONative> WeakSocket(Socket);
  Socket->OnEvent(
    Event,
    [WeakThis, WeakSocket, Connection, Handler](
      const FString &, const TSharedPtr<FJsonValue> &Message
    ) {
      // It may have waited for the game thread since before the connection was
      // closed, which only removes the listeners.
      const URedwoodClientInterface *This = WeakThis.Get();
      const TSharedPtr<FSocketIONative> Sender = WeakSocket.Pin();
      if (This && Sender.IsValid() &&
          Sender == This->GetConnection(Connection)) {
        Handler(Message);
      }
    },
    TEXT("/"),
    ESIOThreadOverrideOption::USE_GAME_THREAD
  );
}

void URedwoodClientInterface::SendRequest(
  ERedwoodConnection Connection,
  const TCHAR *Event,
  const TSharedPtr<FJsonObject> &Message,
  FRedwoodPendingRequests::FCallback Callback,
  ERedwoodRequestLimit Limit
) {
  const TSharedPtr<FSocketIONative> Socket = GetConnection(Connection);
  if (!Socket.IsValid() || !Socket->bIsConnected) {
    if (Callback) {
      Callback(FRedwoodAnswer::Failure(
        ERedwoodAnswerStatus::NotSent, NotConnectedTo(Connection)
      ));
    }
    return;
  }

  FRedwoodRequest Request;
  Request.Event = Event;
  Request.Message = Message;
  Request.TimeoutSeconds = Limit == ERedwoodRequestLimit::Default
    ? GetDefault<URedwoodSettings>()->RequestTimeout
    : 0;
  GetRequests().Send(Socket, MoveTemp(Request), MoveTemp(Callback));
}

void URedwoodClientInterface::SendForError(
  ERedwoodConnection Connection,
  const TCHAR *Event,
  const TSharedPtr<FJsonObject> &Message,
  FRedwoodErrorOutputDelegate OnOutput
) {
  SendRequest(
    Connection,
    Event,
    Message,
    [OnOutput](const FRedwoodAnswer &Answer) {
      OnOutput.ExecuteIfBound(Answer.Error);
    }
  );
}

template <typename TOutput, typename TDelegate, typename TRead>
void URedwoodClientInterface::SendFor(
  ERedwoodConnection Connection,
  const TCHAR *Event,
  const TSharedPtr<FJsonObject> &Message,
  TDelegate OnOutput,
  TRead Read,
  ERedwoodRequestLimit Limit
) {
  SendRequest(
    Connection,
    Event,
    Message,
    [OnOutput, Read](const FRedwoodAnswer &Answer) {
      TOutput Output;
      Output.Error = Answer.Error;
      // Some answers have more to say than their error.
      if (Answer.Object.IsValid()) {
        Read(*Answer.Object, Output);
      }
      OnOutput.ExecuteIfBound(Output);
    },
    Limit
  );
}

FRedwoodRequests &URedwoodClientInterface::GetRequests() {
  if (!Requests.IsValid()) {
    Requests = MakeShared<FRedwoodRequests>();
  }
  return *Requests;
}

URedwoodClientPlugins *URedwoodClientInterface::GetPlugins() {
  if (!Plugins) {
    Plugins = NewObject<URedwoodClientPlugins>(this);
    Plugins->Initialize(this);
  }
  return Plugins;
}

URedwoodClientSagas *URedwoodClientInterface::GetSagas() {
  if (!Sagas) {
    Sagas = NewObject<URedwoodClientSagas>(this);
    Sagas->Initialize(this);
  }
  return Sagas;
}

void URedwoodClientInterface::Tick(float DeltaTime) {
  TimerManager.Tick(DeltaTime);
}

TStatId URedwoodClientInterface::GetStatId() const {
  RETURN_QUICK_DECLARE_CYCLE_STAT(URedwoodClientInterface, STATGROUP_Tickables);
}

void URedwoodClientInterface::InitializeDirectorConnection(
  FRedwoodSocketConnectedDelegate OnDirectorConnected
) {
  // The player isn't logged in on the new connection
  LastLogin++;
  bAuthenticated = false;
  TimerManager.ClearTimer(DirectorReauthenticationTimer);
  CloseConnection(Director);

  Director = ISocketIOClientModule::Get().NewValidNativePointer(
    false, GetDefault<URedwoodSettings>()->bVerifyTLSCertificate
  );
  bSentDirectorConnected = false;
  bDirectorDisconnected = true;

  GetPlugins()->BindEvents(ERedwoodPluginHost::Director);
  GetSagas()->BindEvents(Director);
  OnConnectionCreated.Broadcast(ERedwoodConnection::Director);

  Director->OnEvent(
    TEXT("player:account-verified"),
    [this](const FString &Event, const TSharedPtr<FJsonValue> &Message) {
      TSharedPtr<FJsonObject> MessageObject = Message->AsObject();
      FString InPlayerId = MessageObject->GetStringField(TEXT("playerId"));

      if (InPlayerId == PlayerId) {
        FRedwoodAuthUpdate Update;
        Update.Type = ERedwoodAuthUpdateType::Success;
        Update.Message = TEXT("");
        OnAccountVerified.ExecuteIfBound(Update);
      }
    },
    TEXT("/"),
    ESIOThreadOverrideOption::USE_GAME_THREAD
  );

  FString Uri = *URedwoodSettings::GetDirectorUri();

  Director->OnReconnectionCallback = [Uri, this](
                                       unsigned ReconnectionAttempt,
                                       unsigned AttemptDelay
                                     ) {
    if (!bSentDirectorConnected && !bSentInitialDirectorConnectionFailureLog) {
      bSentInitialDirectorConnectionFailureLog = true;
      UE_LOG(
        LogRedwood,
        Error,
        TEXT(
          "Unable to establish initial connection to Director at %s; will continue to try to establish connection. See SocketIO plugin logs for retry attempts."
        ),
        *Uri
      );
    } else if (!bDirectorDisconnected) {
      bDirectorDisconnected = true;
      UE_LOG(
        LogRedwood,
        Error,
        TEXT(
          "Lost connection to Director at %s; will continue to try to reestablish connection. See SocketIO plugin logs for retry attempts."
        ),
        *Uri
      );
      HandleDirectorLost();
    }
  };

  Director->OnConnectedCallback = [Uri, OnDirectorConnected, this](
                                    const FString &InSocketId,
                                    const FString &InSessionId
                                  ) {
    bDirectorDisconnected = false;

    if (!bSentDirectorConnected) {
      bSentDirectorConnected = true;
      FRedwoodSocketConnected Details;
      Details.Error = TEXT("");
      OnDirectorConnected.ExecuteIfBound(Details);
      UE_LOG(LogRedwood, Log, TEXT("Connected to Director at %s"), *Uri);
    } else {
      UE_LOG(
        LogRedwood, Log, TEXT("Reestablished connection to Director at %s"), *Uri
      );
      DirectorReauthenticationAttempts = 0;
      BeginDirectorReauthentication();
    }
  };

  UE_LOG(LogRedwood, Log, TEXT("Connecting to Director at %s"), *Uri);

  Director->Connect(*Uri);
}

void URedwoodClientInterface::HandleDirectorLost() {
  bAuthenticated = false;
  TimerManager.ClearTimer(DirectorReauthenticationTimer);
  GetRequests().ConnectionLost(Director);
  OnDirectorConnectionLost.Broadcast();
}

void URedwoodClientInterface::HandleRealmLost() {
  bRealmAuthenticated = false;
  bSelectingCharacter = false;
  TimerManager.ClearTimer(ReauthenticationAttemptTimer);
  GetRequests().ConnectionLost(Realm);
  // The backend takes the player out of the queue
  EndTicket(
    ERedwoodTicketingUpdateType::TicketError,
    RedwoodRequestErrors::ConnectionLost
  );
  OnRealmConnectionLost.Broadcast();
}

void URedwoodClientInterface::BeginDirectorReauthentication() {
  TimerManager.ClearTimer(DirectorReauthenticationTimer);
  if (!IsDirectorConnected() || IsLoggedIn()) {
    // The next reconnect starts it again, or the game was faster.
    return;
  }
  if (PlayerId.IsEmpty() || AuthToken.IsEmpty()) {
    // Nobody was logged in
    OnDirectorConnectionReestablished.Broadcast();
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("username"), PlayerId);
  Payload->SetStringField(TEXT("secret"), AuthToken);
  Payload->SetStringField(TEXT("provider"), TEXT("local"));
  Payload->SetBoolField(TEXT("bypassProviderCheck"), true);

  SendLogin(
    Payload,
    PlayerId,
    bRememberLogin,
    [this](const FString &Error, bool bCanceled) {
      if (bCanceled || !IsDirectorConnected()) {
        return;
      }
      const float Seconds =
        FRedwoodRequests::GetRetrySeconds(DirectorReauthenticationAttempts++);
      UE_LOG(
        LogRedwood,
        Warning,
        TEXT(
          "Could not reauthenticate connection with Director, trying again in %.0f seconds: %s"
        ),
        Seconds,
        *Error
      );
      TimerManager.SetTimer(
        DirectorReauthenticationTimer,
        this,
        &URedwoodClientInterface::BeginDirectorReauthentication,
        Seconds,
        false
      );
    },
    FRedwoodAuthUpdateDelegate::CreateLambda(
      [this](const FRedwoodAuthUpdate &Update) {
        if (Update.Type == ERedwoodAuthUpdateType::Success) {
          UE_LOG(
            LogRedwood,
            Log,
            TEXT(
              "Reauthenticated connection with Director, calling connection reestablished."
            )
          );
          OnDirectorConnectionReestablished.Broadcast();
        } else {
          UE_LOG(
            LogRedwood,
            Error,
            TEXT("Could not reauthenticate connection with Director: %s"),
            *Update.Message
          );
          OnDirectorAuthFailed.Broadcast(Update.Message);
        }
      }
    )
  );
}

bool URedwoodClientInterface::IsDirectorConnected() {
  return Director.IsValid() && Director->bIsConnected;
}

void URedwoodClientInterface::HandleRegionsChanged(
  const TSharedPtr<FJsonValue> &Message
) {
  FRedwoodRegionsChanged MessageStruct;
  USIOJConvert::JsonObjectToUStruct(
    Message->AsObject(),
    FRedwoodRegionsChanged::StaticStruct(),
    &MessageStruct,
    0,
    0
  );

  Regions.Empty();

  for (FRedwoodRegion Region : MessageStruct.Regions) {
    TSharedPtr<FRedwoodRegionLatency> RegionLatency =
      MakeShareable(new FRedwoodRegionLatency);
    RegionLatency->Id = Region.Name;
    RegionLatency->Url = Region.Ping;
    Regions.Add(RegionLatency->Id, RegionLatency);
  }
  for (auto It = PingAverages.CreateIterator(); It; ++It) {
    if (!Regions.Contains(It.Key())) {
      It.RemoveCurrent();
    }
  }

  TimerManager.ClearTimer(PingTimer);

  URedwoodSettings *RedwoodSettings = GetMutableDefault<URedwoodSettings>();

  PingAttemptsLeft = RedwoodSettings->PingAttempts;

  InitiatePings();
}

void URedwoodClientInterface::InitiatePings() {
  ULatencyCheckerLibrary::FPingResult Delegate;
  Delegate.BindUFunction(this, FName(TEXT("HandlePingResult")));

  URedwoodSettings *RedwoodSettings = GetMutableDefault<URedwoodSettings>();

  int PingAttempts = RedwoodSettings->PingAttempts;

  if (PingAttemptsLeft > 0) {
    for (auto Itr : Regions) {
      if (Itr.Value->Url.StartsWith("ws") && PingAttemptsLeft == PingAttempts) {
        // websockets only need to iterate once as they'll execute
        // multiple ping attempts internally
        PingAttemptsLeft = 1;
      }

      if (Itr.Value->Url.StartsWith("ws") || PingAttemptsLeft == PingAttempts) {
        // clear the last values
        Itr.Value->RTTs.Empty(PingAttempts);
      }

      if (Itr.Value->Url.StartsWith("ws")) {
        ULatencyCheckerLibrary::PingWebSockets(
          Itr.Value->Url, RedwoodSettings->PingTimeout, PingAttempts, Delegate
        );
      } else {
        ULatencyCheckerLibrary::PingIcmp(
          Itr.Value->Url, RedwoodSettings->PingTimeout, Delegate
        );
      }
    }

    PingAttemptsLeft--;
  } else {
    // we're done pinging, let's store the averages
    bool bHasWebsocketRegion = false;
    for (auto Itr : Regions) {
      if (Itr.Value->Url.StartsWith("ws")) {
        bHasWebsocketRegion = true;
      }

      float Minimum = -1;
      for (float RTT : Itr.Value->RTTs) {
        if (Minimum == -1 || RTT < Minimum) {
          Minimum = RTT;
        }
      }

      if (Minimum >= 0) {
        PingAverages.Add(Itr.Key, Minimum);
      }
    }

    OnPingsReceived.Broadcast();

    // queue the next set of pings
    PingAttemptsLeft = bHasWebsocketRegion ? 1 : PingAttempts;

    TimerManager.SetTimer(
      PingTimer,
      this,
      &URedwoodClientInterface::InitiatePings,
      RedwoodSettings->PingFrequency,
      false
    );
  }
}

void URedwoodClientInterface::HandlePingResult(
  FString TargetAddress, float RTT
) {
  URedwoodSettings *RedwoodSettings = GetMutableDefault<URedwoodSettings>();

  bool bIsCurrentRegion = false;
  for (auto Itr : Regions) {
    if (Itr.Value->Url == TargetAddress) {
      Itr.Value->RTTs.Add(RTT);
      bIsCurrentRegion = true;
      break;
    }
  }
  if (!bIsCurrentRegion) {
    // Sent before the regions changed or the player left the realm
    return;
  }

  for (auto Itr : Regions) {
    if (Itr.Value->Url.StartsWith("ws")) {
      // the LatencyChecker module handles averaging for us for websockets
      // and sends PingAttempts and provides a single number
      if (Itr.Value->RTTs.Num() == 0) {
        // we haven't finished receiving all of the pings for this round
        return;
      }
    } else {
      if (Itr.Value->RTTs.Num() + PingAttemptsLeft != RedwoodSettings->PingAttempts) {
        // we haven't finished receiving all of the pings for this round
        return;
      }
    }
  }

  // we've received pings from all Regions, ping again
  InitiatePings();
}

void URedwoodClientInterface::Register(
  const FString &Username,
  const FString &Password,
  FRedwoodAuthUpdateDelegate OnUpdate
) {
  if (!Director.IsValid() || !Director->bIsConnected) {
    FRedwoodAuthUpdate Update;
    Update.Type = ERedwoodAuthUpdateType::Error;
    Update.Message = TEXT("Not connected to Director.");
    OnUpdate.ExecuteIfBound(Update);
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("username"), Username);
  Payload->SetStringField(TEXT("password"), Password);

  SendRequest(
    ERedwoodConnection::Director,
    TEXT("player:register:username"),
    Payload,
    [this, OnUpdate](const FRedwoodAnswer &Answer) {
      if (!Answer.Object.IsValid()) {
        EndLogin(OnUpdate, ERedwoodAuthUpdateType::Error, Answer.Error);
        return;
      }
      PlayerId = Answer.Object->GetStringField(TEXT("playerId"));

      if (Answer.Error.IsEmpty()) {
        EndLogin(OnUpdate, ERedwoodAuthUpdateType::Success, FString());
      } else if (Answer.Error == TEXT("Must verify account")) {
        OnAccountVerified = OnUpdate;
        EndLogin(
          OnUpdate, ERedwoodAuthUpdateType::MustVerifyAccount, FString()
        );
      } else {
        EndLogin(OnUpdate, ERedwoodAuthUpdateType::Error, Answer.Error);
      }
    }
  );
}

void URedwoodClientInterface::Logout() {
  // Logins that aren't through don't count any more
  LastLogin++;
  TimerManager.ClearTimer(DirectorReauthenticationTimer);

  // Not only if IsLoggedIn(), which is false while reconnecting
  if (!PlayerId.IsEmpty() && !AuthToken.IsEmpty()) {
    TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
    Payload->SetStringField(TEXT("playerId"), PlayerId);

    if (IsDirectorConnected()) {
      Director->Emit(TEXT("player:logout"), Payload);
    }

    if (IsRealmConnected()) {
      Realm->Emit(TEXT("realm:auth:player:logout"), Payload);
    }

    PlayerId = TEXT("");
    AuthToken = TEXT("");
    bAuthenticated = false;

    SaveLogin(TEXT(""), TEXT(""));
  }

  ResetRealmState();
  CloseConnection(Realm);

  // They were made as the player who left
  GetRequests().EndAll();
  EndTicket(
    ERedwoodTicketingUpdateType::TicketError,
    RedwoodRequestErrors::ConnectionLost
  );
  EndRealmHandshake(TEXT("Logged out."));
}

void URedwoodClientInterface::SaveLogin(
  const FString &Username, const FString &Token
) {
  URedwoodSaveGame *SaveGame = Cast<URedwoodSaveGame>(
    UGameplayStatics::CreateSaveGameObject(URedwoodSaveGame::StaticClass())
  );
  SaveGame->Username = Username;
  SaveGame->AuthToken = Token;
  UGameplayStatics::SaveGameToSlot(SaveGame, TEXT("RedwoodSaveGame"), 0);
}

bool URedwoodClientInterface::IsLoggedIn() {
  return !PlayerId.IsEmpty() && !AuthToken.IsEmpty() && bAuthenticated;
}

FString URedwoodClientInterface::GetPlayerId() {
  return PlayerId;
}

FString URedwoodClientInterface::GetCharacterId() {
  return SelectedCharacterId;
}

FString URedwoodClientInterface::GetCharacterName() {
  if (!SelectedCharacterId.IsEmpty()) {
    FString *CharacterName = CharacterNamesById.Find(SelectedCharacterId);

    if (CharacterName != nullptr) {
      return *CharacterName;
    }
  }

  return FString();
}

FString URedwoodClientInterface::GetRealmId() {
  return CurrentRealmId;
}

void URedwoodClientInterface::AttemptAutoLogin(
  FRedwoodAuthUpdateDelegate OnUpdate
) {
  if (!Director.IsValid() || !Director->bIsConnected) {
    FRedwoodAuthUpdate Update;
    Update.Type = ERedwoodAuthUpdateType::Error;
    Update.Message = TEXT("Not connected to Director.");
    OnUpdate.ExecuteIfBound(Update);
    return;
  }

  URedwoodSaveGame *SaveGame = Cast<URedwoodSaveGame>(
    UGameplayStatics::LoadGameFromSlot(TEXT("RedwoodSaveGame"), 0)
  );

  if (SaveGame && !SaveGame->Username.IsEmpty() && !SaveGame->AuthToken.IsEmpty()) {
    Login(SaveGame->Username, SaveGame->AuthToken, "local", true, OnUpdate);
  } else {
    FRedwoodAuthUpdate Update;
    Update.Type = ERedwoodAuthUpdateType::Error;
    Update.Message = TEXT("No saved credentials found.");
    OnUpdate.ExecuteIfBound(Update);
  }
}

void URedwoodClientInterface::Login(
  const FString &Username,
  const FString &PasswordOrToken,
  const FString &Provider,
  bool bRememberMe,
  FRedwoodAuthUpdateDelegate OnUpdate,
  bool bBypassProviderCheck
) {
  if (!Director.IsValid() || !Director->bIsConnected) {
    FRedwoodAuthUpdate Update;
    Update.Type = ERedwoodAuthUpdateType::Error;
    Update.Message = TEXT("Not connected to Director.");
    OnUpdate.ExecuteIfBound(Update);
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("username"), Username);
  Payload->SetStringField(TEXT("secret"), PasswordOrToken);
  Payload->SetStringField(TEXT("provider"), Provider);

  if (bBypassProviderCheck) {
    Payload->SetBoolField(TEXT("bypassProviderCheck"), true);
  }

  SendLogin(
    Payload,
    Username,
    bRememberMe,
    [OnUpdate](const FString &Error, bool bCanceled) {
      EndLogin(OnUpdate, ERedwoodAuthUpdateType::Error, Error);
    },
    OnUpdate
  );
}

bool URedwoodClientInterface::IsLatestLogin(
  int32 LoginId, const FRedwoodAuthUpdateDelegate &OnUpdate
) {
  if (LoginId == LastLogin) {
    return true;
  }
  EndLogin(OnUpdate, ERedwoodAuthUpdateType::Error, TEXT("Login canceled."));
  return false;
}

void URedwoodClientInterface::SendLogin(
  const TSharedPtr<FJsonObject> &Payload,
  const FString &Username,
  bool bRememberMe,
  TFunction<void(const FString &Error, bool bCanceled)> OnUnanswered,
  FRedwoodAuthUpdateDelegate OnUpdate
) {
  const int32 LoginId = ++LastLogin;
  TimerManager.ClearTimer(DirectorReauthenticationTimer);

  FRedwoodRequest Request;
  Request.Event = TEXT("player:login:username");
  Request.Message = Payload;
  Request.TimeoutSeconds = GetDefault<URedwoodSettings>()->RequestTimeout;
  Request.OnAnswer = [this, LoginId](const FRedwoodAnswer &Answer) {
    // The player logged out before the login was through, so the backend has to
    // hear it now.
    if (LoginId != LastLogin && PlayerId.IsEmpty() && IsDirectorConnected() &&
        Answer.Object.IsValid() && Answer.Error.IsEmpty()) {
      TSharedPtr<FJsonObject> LogoutPayload = MakeShareable(new FJsonObject);
      LogoutPayload->SetStringField(
        TEXT("playerId"), Answer.Object->GetStringField(TEXT("playerId"))
      );
      Director->Emit(TEXT("player:logout"), LogoutPayload);
    }
  };

  GetRequests().Send(
    Director,
    MoveTemp(Request),
    [this, LoginId, Username, bRememberMe, OnUnanswered, OnUpdate](
      const FRedwoodAnswer &Answer
    ) {
      if (LoginId != LastLogin) {
        OnUnanswered(TEXT("Login canceled."), true);
        return;
      }
      if (!Answer.Object.IsValid()) {
        // Not a refusal, so the saved login stays
        OnUnanswered(Answer.Error, false);
        return;
      }
      PlayerId = Answer.Object->GetStringField(TEXT("playerId"));
      AuthToken = Answer.Object->GetStringField(TEXT("token"));
      Nickname = Answer.Object->GetStringField(TEXT("nickname"));

      if (Answer.Error.IsEmpty()) {
        bAuthenticated = true;
        bRememberLogin = bRememberMe;
        GetSagas()->HandleLoggedIn(PlayerId);
        SaveLogin(
          bRememberMe ? Username : FString(), bRememberMe ? AuthToken : FString()
        );
        EndLogin(OnUpdate, ERedwoodAuthUpdateType::Success, FString());
      } else if (Answer.Error == TEXT("Must verify account")) {
        OnAccountVerified = OnUpdate;
        EndLogin(
          OnUpdate, ERedwoodAuthUpdateType::MustVerifyAccount, FString()
        );
      } else {
        SaveLogin(TEXT(""), TEXT(""));
        EndLogin(OnUpdate, ERedwoodAuthUpdateType::Error, Answer.Error);
      }
    }
  );
}

void URedwoodClientInterface::FinishProviderLogin(
  const FString &Event,
  const FString &State,
  bool bRememberMe,
  int32 LoginId,
  FRedwoodAuthUpdateDelegate OnUpdate
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("state"), State);

  FRedwoodRequest Request;
  Request.Event = Event;
  Request.Message = Payload;
  // The player is in the browser; the backend gives up after some minutes.
  Request.TimeoutSeconds = 0;

  GetRequests().Send(
    Director,
    MoveTemp(Request),
    [this, bRememberMe, LoginId, OnUpdate](const FRedwoodAnswer &Answer) {
      if (!IsLatestLogin(LoginId, OnUpdate)) {
        return;
      }
      if (!Answer.Error.IsEmpty()) {
        EndLogin(OnUpdate, ERedwoodAuthUpdateType::Error, Answer.Error);
        return;
      }

      bAuthenticated = true;
      bRememberLogin = bRememberMe;
      PlayerId = Answer.Object->GetStringField(TEXT("playerId"));
      AuthToken = Answer.Object->GetStringField(TEXT("token"));
      Nickname = Answer.Object->GetStringField(TEXT("nickname"));
      GetSagas()->HandleLoggedIn(PlayerId);
      SaveLogin(
        bRememberMe ? Answer.Object->GetStringField(TEXT("username"))
                    : FString(),
        bRememberMe ? AuthToken : FString()
      );
      EndLogin(OnUpdate, ERedwoodAuthUpdateType::Success, FString());
    }
  );
}

void URedwoodClientInterface::StartProviderLogin(
  const FString &Provider,
  bool bRememberMe,
  ERedwoodOAuthUrlMode UrlMode,
  FRedwoodAuthUpdateDelegate OnUpdate
) {
  if (!Director.IsValid() || !Director->bIsConnected) {
    EndLogin(
      OnUpdate,
      ERedwoodAuthUpdateType::Error,
      TEXT("Not connected to Director.")
    );
    return;
  }

  const int32 LoginId = ++LastLogin;
  TimerManager.ClearTimer(DirectorReauthenticationTimer);
  const FString EventPrefix = TEXT("player:login:") + Provider;
  SendRequest(
    ERedwoodConnection::Director,
    *(EventPrefix + TEXT(":initialize")),
    MakeShareable(new FJsonObject),
    [this,
     Provider,
     EventPrefix,
     bRememberMe,
     UrlMode,
     LoginId,
     OnUpdate](const FRedwoodAnswer &Answer) {
      if (!IsLatestLogin(LoginId, OnUpdate)) {
        return;
      }
      FString AuthorizationUrl;
      FString State;
      const FString Error =
        ReadAuthorization(Answer, Provider, false, AuthorizationUrl, State);
      if (!Error.IsEmpty()) {
        EndLogin(OnUpdate, ERedwoodAuthUpdateType::Error, Error);
        return;
      }

      if (UrlMode != ERedwoodOAuthUrlMode::OpenBrowser) {
        FRedwoodAuthUpdate Update;
        Update.Type = ERedwoodAuthUpdateType::AuthorizationUrl;
        Update.Message = AuthorizationUrl;
        OnUpdate.ExecuteIfBound(Update);
        // The game can log out or start another login from there
        if (!IsLatestLogin(LoginId, OnUpdate)) {
          return;
        }
      }
      if (UrlMode != ERedwoodOAuthUrlMode::ProvideUrl) {
        FPlatformProcess::LaunchURL(*AuthorizationUrl, nullptr, nullptr);
      }

      FinishProviderLogin(
        EventPrefix + TEXT(":finalize"), State, bRememberMe, LoginId, OnUpdate
      );
    }
  );
}

void URedwoodClientInterface::LoginWithDiscord(
  bool bRememberMe,
  FRedwoodAuthUpdateDelegate OnUpdate,
  ERedwoodOAuthUrlMode UrlMode
) {
  StartProviderLogin(TEXT("discord"), bRememberMe, UrlMode, OnUpdate);
}

void URedwoodClientInterface::LoginWithTwitch(
  bool bRememberMe,
  FRedwoodAuthUpdateDelegate OnUpdate,
  ERedwoodOAuthUrlMode UrlMode
) {
  StartProviderLogin(TEXT("twitch"), bRememberMe, UrlMode, OnUpdate);
}

void URedwoodClientInterface::ListPlayerAuths(
  FRedwoodListPlayerAuthsOutputDelegate OnOutput
) {
  SendFor<FRedwoodListPlayerAuthsOutput>(
    ERedwoodConnection::Director,
    TEXT("player:auths:list"),
    MakeShareable(new FJsonObject),
    OnOutput,
    ReadPlayerAuths
  );
}

void URedwoodClientInterface::LinkPlayerAuth(
  const FString &Provider,
  const FString &Username,
  const FString &Secret,
  FRedwoodListPlayerAuthsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("provider"), Provider);
  Payload->SetStringField(TEXT("username"), Username);
  Payload->SetStringField(TEXT("secret"), Secret);

  const bool bLocal = Provider == TEXT("local");
  SendFor<FRedwoodListPlayerAuthsOutput>(
    ERedwoodConnection::Director,
    TEXT("player:auths:link"),
    Payload,
    OnOutput,
    [this, bLocal, Username, LinkingPlayerId = PlayerId](
      const FJsonObject &Answer, FRedwoodListPlayerAuthsOutput &Output
    ) {
      ReadPlayerAuths(Answer, Output);
      // It is the player's username now, so a saved login has to use it.
      if (bLocal && Output.Error.IsEmpty() && bRememberLogin && IsLoggedIn() &&
          PlayerId == LinkingPlayerId) {
        SaveLogin(Username, AuthToken);
      }
    }
  );
}

void URedwoodClientInterface::LinkPlayerAuthWithDiscord(
  FRedwoodPlayerAuthApprovalDelegate OnOutput
) {
  LinkPlayerAuthInBrowser(TEXT("discord"), OnOutput);
}

void URedwoodClientInterface::LinkPlayerAuthWithTwitch(
  FRedwoodPlayerAuthApprovalDelegate OnOutput
) {
  LinkPlayerAuthInBrowser(TEXT("twitch"), OnOutput);
}

void URedwoodClientInterface::LinkPlayerAuthInBrowser(
  const FString &Provider, FRedwoodPlayerAuthApprovalDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("provider"), Provider);

  SendRequest(
    ERedwoodConnection::Director,
    TEXT("player:auths:link:oauth:initialize"),
    Payload,
    [this, Provider, OnOutput](const FRedwoodAnswer &Answer) {
      FRedwoodPlayerAuthApproval Output;
      FString AuthorizationUrl;
      FString State;
      Output.Error =
        ReadAuthorization(Answer, Provider, true, AuthorizationUrl, State);
      if (!Output.Error.IsEmpty()) {
        OnOutput.ExecuteIfBound(Output);
        return;
      }

      FPlatformProcess::LaunchURL(*AuthorizationUrl, nullptr, nullptr);

      TSharedPtr<FJsonObject> FinalizePayload =
        MakeShareable(new FJsonObject);
      FinalizePayload->SetStringField(TEXT("provider"), Provider);
      FinalizePayload->SetStringField(TEXT("state"), State);
      SendFor<FRedwoodPlayerAuthApproval>(
        ERedwoodConnection::Director,
        TEXT("player:auths:link:oauth:finalize"),
        FinalizePayload,
        OnOutput,
        ReadPlayerAuthApproval,
        // The player is in the browser; the backend gives up after some
        // minutes.
        ERedwoodRequestLimit::Connection
      );
    }
  );
}

void URedwoodClientInterface::ConfirmPlayerAuthLink(
  const FString &LinkToken,
  bool bAccept,
  FRedwoodListPlayerAuthsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("linkToken"), LinkToken);
  Payload->SetBoolField(TEXT("accept"), bAccept);

  SendFor<FRedwoodListPlayerAuthsOutput>(
    ERedwoodConnection::Director,
    TEXT("player:auths:link:oauth:confirm"),
    Payload,
    OnOutput,
    ReadPlayerAuths
  );
}

void URedwoodClientInterface::UnlinkPlayerAuth(
  const FString &Provider, FRedwoodListPlayerAuthsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("provider"), Provider);

  SendFor<FRedwoodListPlayerAuthsOutput>(
    ERedwoodConnection::Director,
    TEXT("player:auths:unlink"),
    Payload,
    OnOutput,
    ReadPlayerAuths
  );
}

FString URedwoodClientInterface::GetNickname() {
  return Nickname;
}

void URedwoodClientInterface::CancelWaitingForAccountVerification() {
  if (OnAccountVerified.IsBound()) {
    OnAccountVerified.Unbind();
  }
}

void URedwoodClientInterface::SearchForPlayers(
  FString UsernameOrNickname,
  bool bIncludePartialMatches,
  FRedwoodListPlayersOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("searchText"), UsernameOrNickname);
  Payload->SetBoolField(TEXT("includePartial"), bIncludePartialMatches);

  SendFor<FRedwoodListPlayersOutput>(
    ERedwoodConnection::Director,
    TEXT("director:players:search:name"),
    Payload,
    OnOutput,
    ReadPlayers
  );
}

void URedwoodClientInterface::SearchForPlayerById(
  FString TargetPlayerId, FRedwoodPlayerOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("id"), PlayerId);
  Payload->SetStringField(TEXT("targetPlayerId"), TargetPlayerId);

  SendFor<FRedwoodPlayerOutput>(
    ERedwoodConnection::Director,
    TEXT("director:players:search:id"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodPlayerOutput &Output) {
      const TSharedPtr<FJsonObject> *Player = nullptr;
      if (Answer.TryGetObjectField(TEXT("player"), Player)) {
        Output.Player = ReadPlayer(**Player);
      }
    }
  );
}

void URedwoodClientInterface::ListFriends(
  ERedwoodFriendListType Filter, FRedwoodListPlayersOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  if (Filter == ERedwoodFriendListType::All || Filter == ERedwoodFriendListType::Unknown) {
    TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());
    Payload->SetField(TEXT("filter"), NullValue);
  } else {
    Payload->SetStringField(TEXT("filter"), RW_ENUM_TO_STRING(Filter));
  }

  SendFor<FRedwoodListPlayersOutput>(
    ERedwoodConnection::Director,
    TEXT("director:friends:list"),
    Payload,
    OnOutput,
    ReadPlayers
  );
}

void URedwoodClientInterface::LookupExternalFriends(
  FString Provider,
  TArray<FString> ProviderIds,
  FRedwoodListExternalFriendsOutputDelegate OnOutput
) {
  TSet<FString> UniqueIds(ProviderIds);
  UniqueIds.Remove(FString());

  LookupExternalFriendsFrom(Provider, UniqueIds.Array(), 0, {}, OnOutput);
}

void URedwoodClientInterface::LookupExternalFriendsFrom(
  const FString &Provider,
  const TArray<FString> &ProviderIds,
  int32 Start,
  const TArray<FRedwoodExternalFriend> &Found,
  FRedwoodListExternalFriendsOutputDelegate OnOutput
) {
  if (Start >= ProviderIds.Num()) {
    FRedwoodListExternalFriendsOutput Output;
    Output.Friends = Found;
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  const int32 End =
    FMath::Min(Start + MaxExternalFriendsPerLookup, ProviderIds.Num());
  TArray<TSharedPtr<FJsonValue>> Ids;
  for (int32 Index = Start; Index < End; Index++) {
    Ids.Add(MakeShared<FJsonValueString>(ProviderIds[Index]));
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("provider"), Provider);
  Payload->SetArrayField(TEXT("providerIds"), Ids);

  SendFor<FRedwoodListExternalFriendsOutput>(
    ERedwoodConnection::Director,
    TEXT("director:friends:lookup-external"),
    Payload,
    FRedwoodListExternalFriendsOutputDelegate::CreateWeakLambda(
      this,
      [this, Provider, ProviderIds, End, Found, OnOutput](
        const FRedwoodListExternalFriendsOutput &Part
      ) {
        TArray<FRedwoodExternalFriend> FoundSoFar = Found;
        FoundSoFar.Append(Part.Friends);
        if (!Part.Error.IsEmpty()) {
          FRedwoodListExternalFriendsOutput Output;
          Output.Error = Part.Error;
          Output.Friends = FoundSoFar;
          OnOutput.ExecuteIfBound(Output);
          return;
        }
        LookupExternalFriendsFrom(
          Provider, ProviderIds, End, FoundSoFar, OnOutput
        );
      }
    ),
    [Provider](
      const FJsonObject &Answer, FRedwoodListExternalFriendsOutput &Output
    ) {
      for (const TSharedPtr<FJsonValue> &Value :
           ReadArray(Answer, TEXT("players"))) {
        const TSharedPtr<FJsonObject> Object = Value->AsObject();
        const TSharedPtr<FJsonObject> *Player = nullptr;
        if (Object->TryGetObjectField(TEXT("player"), Player)) {
          FRedwoodExternalFriend &Friend =
            Output.Friends.AddDefaulted_GetRef();
          Friend.Provider = Provider;
          Friend.ProviderId = Object->GetStringField(TEXT("providerId"));
          Friend.bIsRedwoodPlayer = true;
          Friend.Player = ReadPlayer(**Player);
        }
      }
    }
  );
}

void URedwoodClientInterface::RequestFriend(
  FString OtherPlayerId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("friendId"), OtherPlayerId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:friends:add"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::RemoveFriend(
  FString OtherPlayerId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("friendId"), OtherPlayerId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:friends:remove"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::RespondToFriendRequest(
  FString OtherPlayerId, bool bAccept, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("friendId"), OtherPlayerId);
  Payload->SetBoolField(TEXT("accept"), bAccept);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:friends:respond-request"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::SetPlayerBlocked(
  FString OtherPlayerId, bool bBlocked, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("friendId"), OtherPlayerId);
  Payload->SetBoolField(TEXT("block"), bBlocked);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:friends:block"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::ListRealmContacts(
  FRedwoodListRealmContactsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);

  SendFor<FRedwoodListRealmContactsOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:contacts:list"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodListRealmContactsOutput &Output) {
      Output.Contacts = ReadContacts(Answer, TEXT("contacts"));
      Output.BlockedContacts = ReadContacts(Answer, TEXT("blockedContacts"));
    }
  );
}

void URedwoodClientInterface::AddRealmContact(
  FString OtherCharacterId, bool bBlocked, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);
  Payload->SetStringField(TEXT("targetCharacterId"), OtherCharacterId);
  Payload->SetBoolField(TEXT("blocked"), bBlocked);

  SendForError(
    ERedwoodConnection::Realm, TEXT("realm:contacts:add"), Payload, OnOutput
  );
}

void URedwoodClientInterface::RemoveRealmContact(
  FString OtherCharacterId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);
  Payload->SetStringField(TEXT("targetCharacterId"), OtherCharacterId);

  SendForError(
    ERedwoodConnection::Realm, TEXT("realm:contacts:remove"), Payload, OnOutput
  );
}

void URedwoodClientInterface::ListGuilds(
  bool bOnlyPlayersGuilds, FRedwoodListGuildsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetBoolField(TEXT("onlyPlayersGuilds"), bOnlyPlayersGuilds);

  SendFor<FRedwoodListGuildsOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:list"),
    Payload,
    OnOutput,
    ReadGuilds
  );
}

void URedwoodClientInterface::SearchForGuilds(
  FString SearchText,
  bool bIncludePartialMatches,
  FRedwoodListGuildsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("searchText"), SearchText);
  Payload->SetBoolField(TEXT("includePartial"), bIncludePartialMatches);

  SendFor<FRedwoodListGuildsOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:search"),
    Payload,
    OnOutput,
    ReadGuilds
  );
}

void URedwoodClientInterface::GetGuild(
  FString GuildId, FRedwoodGetGuildOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);

  SendFor<FRedwoodGetGuildOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:get"),
    Payload,
    OnOutput,
    ReadGuild
  );
}

void URedwoodClientInterface::GetSelectedGuild(
  FRedwoodGetGuildOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  SendFor<FRedwoodGetGuildOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:selected:get"),
    Payload,
    OnOutput,
    ReadGuild
  );
}

void URedwoodClientInterface::SetSelectedGuild(
  FString GuildId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:selected:set"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::JoinGuild(
  FString GuildId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:membership:join"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::InviteToGuild(
  FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);
  Payload->SetStringField(TEXT("targetId"), TargetId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:membership:invite"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::LeaveGuild(
  FString GuildId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:membership:leave"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::ListGuildMembers(
  FString GuildId,
  ERedwoodGuildAndAllianceMemberState State,
  FRedwoodListGuildMembersOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);
  Payload->SetStringField(
    TEXT("state"),
    URedwoodCommonGameSubsystem::SerializeGuildAndAllianceMemberState(State)
  );

  SendFor<FRedwoodListGuildMembersOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:membership:list"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodListGuildMembersOutput &Output) {
      for (const TSharedPtr<FJsonValue> &Value :
           ReadArray(Answer, TEXT("members"))) {
        const TSharedPtr<FJsonObject> Member = Value->AsObject();
        const TSharedPtr<FJsonObject> *Player = nullptr;
        if (!Member.IsValid() ||
            !Member->TryGetObjectField(TEXT("player"), Player)) {
          continue;
        }
        FRedwoodGuildPlayerMembership &OutMember =
          Output.Members.AddDefaulted_GetRef();
        OutMember.Player.Id = (*Player)->GetStringField(TEXT("id"));
        OutMember.Player.Name = (*Player)->GetStringField(TEXT("name"));
        OutMember.PlayerState =
          URedwoodCommonGameSubsystem::ParseGuildAndAllianceMemberState(
            Member->GetStringField(TEXT("playerState"))
          );
      }
    }
  );
}

void URedwoodClientInterface::CreateGuild(
  FString GuildName,
  FString GuildTag,
  ERedwoodGuildInviteType InviteType,
  bool bListed,
  bool bMembershipPublic,
  FRedwoodCreateGuildOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("name"), GuildName);
  Payload->SetStringField(TEXT("tag"), GuildTag);
  Payload->SetStringField(
    TEXT("inviteType"),
    URedwoodCommonGameSubsystem::SerializeGuildInviteType(InviteType)
  );
  Payload->SetBoolField(TEXT("listed"), bListed);
  Payload->SetBoolField(TEXT("membershipPublic"), bMembershipPublic);

  SendFor<FRedwoodCreateGuildOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:admin:create"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodCreateGuildOutput &Output) {
      Answer.TryGetStringField(TEXT("guildId"), Output.GuildId);
    }
  );
}

void URedwoodClientInterface::UpdateGuild(
  FString GuildId,
  FString GuildName,
  FString GuildTag,
  ERedwoodGuildInviteType InviteType,
  bool bListed,
  bool bMembershipPublic,
  FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);
  Payload->SetStringField(TEXT("name"), GuildName);
  Payload->SetStringField(TEXT("tag"), GuildTag);
  Payload->SetStringField(
    TEXT("inviteType"),
    URedwoodCommonGameSubsystem::SerializeGuildInviteType(InviteType)
  );
  Payload->SetBoolField(TEXT("listed"), bListed);
  Payload->SetBoolField(TEXT("membershipPublic"), bMembershipPublic);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:admin:update"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::KickPlayerFromGuild(
  FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);
  Payload->SetStringField(TEXT("targetId"), TargetId);
  Payload->SetBoolField(TEXT("ban"), false);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:admin:kick"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::BanPlayerFromGuild(
  FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);
  Payload->SetStringField(TEXT("targetId"), TargetId);
  Payload->SetBoolField(TEXT("ban"), true);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:admin:kick"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::UnbanPlayerFromGuild(
  FString GuildId, FString TargetPlayerId, FRedwoodErrorOutputDelegate OnOutput
) {
  KickPlayerFromGuild(GuildId, TargetPlayerId, OnOutput);
}

void URedwoodClientInterface::PromotePlayerToGuildAdmin(
  FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);
  Payload->SetStringField(TEXT("targetId"), TargetId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:admin:promote"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::DemotePlayerFromGuildAdmin(
  FString GuildId, FString TargetId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);
  Payload->SetStringField(TEXT("targetId"), TargetId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:admin:demote"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::ListAlliances(
  FString GuildIdFilter, FRedwoodListAlliancesOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildIdFilter"), GuildIdFilter);

  SendFor<FRedwoodListAlliancesOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:list"),
    Payload,
    OnOutput,
    ReadAlliances
  );
}

void URedwoodClientInterface::SearchForAlliances(
  FString SearchText,
  bool bIncludePartialMatches,
  FRedwoodListAlliancesOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("searchText"), SearchText);
  Payload->SetBoolField(TEXT("includePartial"), bIncludePartialMatches);

  SendFor<FRedwoodListAlliancesOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:search"),
    Payload,
    OnOutput,
    ReadAlliances
  );
}

void URedwoodClientInterface::CanAdminAlliance(
  FString AllianceId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("allianceId"), AllianceId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:admin:has-admin-privileges"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::CreateAlliance(
  FString AllianceName,
  FString GuildId,
  bool bInviteOnly,
  FRedwoodCreateAllianceOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("guildId"), GuildId);
  Payload->SetStringField(TEXT("name"), AllianceName);
  Payload->SetBoolField(TEXT("inviteOnly"), bInviteOnly);

  SendFor<FRedwoodCreateAllianceOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:admin:create"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodCreateAllianceOutput &Output) {
      Answer.TryGetStringField(TEXT("allianceId"), Output.AllianceId);
    }
  );
}

void URedwoodClientInterface::UpdateAlliance(
  FString AllianceId,
  FString AllianceName,
  bool bInviteOnly,
  FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("allianceId"), AllianceId);
  Payload->SetStringField(TEXT("name"), AllianceName);
  Payload->SetBoolField(TEXT("inviteOnly"), bInviteOnly);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:admin:update"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::KickGuildFromAlliance(
  FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("allianceId"), AllianceId);
  Payload->SetStringField(TEXT("targetGuildId"), GuildId);
  Payload->SetBoolField(TEXT("ban"), false);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:admin:kick"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::BanGuildFromAlliance(
  FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("allianceId"), AllianceId);
  Payload->SetStringField(TEXT("targetGuildId"), GuildId);
  Payload->SetBoolField(TEXT("ban"), true);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:admin:kick"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::UnbanGuildFromAlliance(
  FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
) {
  KickGuildFromAlliance(AllianceId, GuildId, OnOutput);
}

void URedwoodClientInterface::ListAllianceGuilds(
  FString AllianceId,
  ERedwoodGuildAndAllianceMemberState State,
  FRedwoodListAllianceGuildsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("allianceId"), AllianceId);
  Payload->SetStringField(
    TEXT("state"),
    URedwoodCommonGameSubsystem::SerializeGuildAndAllianceMemberState(State)
  );

  SendFor<FRedwoodListAllianceGuildsOutput>(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:membership:list"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodListAllianceGuildsOutput &Output) {
      for (const TSharedPtr<FJsonValue> &Value :
           ReadArray(Answer, TEXT("guilds"))) {
        const TSharedPtr<FJsonObject> Membership = Value->AsObject();
        const TSharedPtr<FJsonObject> *Guild = nullptr;
        if (!Membership.IsValid() ||
            !Membership->TryGetObjectField(TEXT("guild"), Guild)) {
          continue;
        }
        FRedwoodAllianceGuildMembership &OutGuild =
          Output.Guilds.AddDefaulted_GetRef();
        OutGuild.Guild = URedwoodCommonGameSubsystem::ParseGuild(*Guild);
        OutGuild.GuildState =
          URedwoodCommonGameSubsystem::ParseGuildAndAllianceMemberState(
            Membership->GetStringField(TEXT("guildState"))
          );
      }
    }
  );
}

void URedwoodClientInterface::JoinAlliance(
  FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("allianceId"), AllianceId);
  Payload->SetStringField(TEXT("guildId"), GuildId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:membership:join"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::LeaveAlliance(
  FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("allianceId"), AllianceId);
  Payload->SetStringField(TEXT("guildId"), GuildId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:membership:leave"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::InviteGuildToAlliance(
  FString AllianceId, FString GuildId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("allianceId"), AllianceId);
  Payload->SetStringField(TEXT("targetGuildId"), GuildId);

  SendForError(
    ERedwoodConnection::Director,
    TEXT("director:guilds:alliances:membership:invite"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::ListRealms(
  FRedwoodListRealmsOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  SendFor<FRedwoodListRealmsOutput>(
    ERedwoodConnection::Director,
    TEXT("realm:list"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodListRealmsOutput &Output) {
      for (const TSharedPtr<FJsonValue> &Value :
           ReadArray(Answer, TEXT("realms"))) {
        const TSharedPtr<FJsonObject> RealmObj = Value->AsObject();
        FRedwoodRealm &OutRealm = Output.Realms.AddDefaulted_GetRef();
        OutRealm.Id = RealmObj->GetStringField(TEXT("id"));
        FDateTime::ParseIso8601(
          *RealmObj->GetStringField(TEXT("createdAt")), OutRealm.CreatedAt
        );
        FDateTime::ParseIso8601(
          *RealmObj->GetStringField(TEXT("updatedAt")), OutRealm.UpdatedAt
        );
        OutRealm.Name = RealmObj->GetStringField(TEXT("name"));
        OutRealm.Uri = RealmObj->GetStringField(TEXT("uri"));
        OutRealm.bListed = RealmObj->GetBoolField(TEXT("listed"));
        OutRealm.Secret = RealmObj->GetStringField(TEXT("secret"));
      }
    }
  );
}

void URedwoodClientInterface::InitializeConnectionForFirstRealm(
  FRedwoodSocketConnectedDelegate OnRealmConnected
) {
  const int32 Request = ++LastFirstRealmRequest;
  ListRealms(FRedwoodListRealmsOutputDelegate::CreateLambda(
    [this, Request, OnRealmConnected](const FRedwoodListRealmsOutput &Output) {
      if (!Output.Error.IsEmpty()) {
        FRedwoodSocketConnected ConnectionResult;
        ConnectionResult.Error = Output.Error;
        OnRealmConnected.ExecuteIfBound(ConnectionResult);
        return;
      }

      if (Request != LastFirstRealmRequest) {
        FRedwoodSocketConnected ConnectionResult;
        ConnectionResult.Error =
          TEXT("The realm was left, or another realm connection was started.");
        OnRealmConnected.ExecuteIfBound(ConnectionResult);
        return;
      }

      if (Output.Realms.Num() == 0) {
        FRedwoodSocketConnected ConnectionResult;
        ConnectionResult.Error = TEXT("No realms found.");
        OnRealmConnected.ExecuteIfBound(ConnectionResult);
        return;
      }

      InitializeRealmConnection(
        Output.Realms[0],
        FRedwoodSocketConnectedDelegate::CreateLambda(
          [OnRealmConnected](const FRedwoodSocketConnected &ConnectionResult) {
            OnRealmConnected.ExecuteIfBound(ConnectionResult);
          }
        )
      );
    }
  ));
}

void URedwoodClientInterface::InitializeRealmConnection(
  FRedwoodRealm InRealm, FRedwoodSocketConnectedDelegate OnRealmConnected
) {
  InitiateRealmHandshake(InRealm, OnRealmConnected);
}

void URedwoodClientInterface::LeaveRealm() {
  ResetRealmState();
  const int32 Handshake = LastRealmHandshake;
  CloseConnection(Realm);
  // The callbacks can connect to a realm, which already ended the rest.
  if (Handshake != LastRealmHandshake) {
    return;
  }
  EndTicket(
    ERedwoodTicketingUpdateType::TicketError,
    RedwoodRequestErrors::ConnectionLost
  );
  if (Handshake != LastRealmHandshake) {
    return;
  }
  EndRealmHandshake(TEXT("Left the realm."));
}

void URedwoodClientInterface::ResetRealmState(const FString &NextRealmId) {
  // Answers of a handshake that isn't through don't count any more
  LastRealmHandshake++;
  LastFirstRealmRequest++;
  TimerManager.ClearTimer(ReauthenticationAttemptTimer);
  TimerManager.ClearTimer(PingTimer);

  CurrentRealm = FRedwoodRealm();
  CurrentRealmId.Empty();
  bSentRealmConnected = false;
  bRealmDisconnected = true;
  bRealmAuthenticated = false;
  bSelectingCharacter = false;
  LastCharacterSelection++;

  CurrentParty = FRedwoodParty();
  ServerConnection.Empty();
  ServerToken.Empty();
  Regions.Empty();
  PingAverages.Empty();

  const bool bMayKeepCharacter = !NextRealmId.IsEmpty() &&
    (CharacterRealmId.IsEmpty() || CharacterRealmId == NextRealmId);
  if (!bMayKeepCharacter) {
    SelectedCharacterId.Empty();
    CharacterNamesById.Empty();
  }
  CharacterRealmId = NextRealmId;
}

void URedwoodClientInterface::InitiateRealmHandshake(
  FRedwoodRealm InRealm, FRedwoodSocketConnectedDelegate OnRealmConnected
) {
  if (!Director.IsValid() || !Director->bIsConnected || !IsLoggedIn()) {
    FRedwoodSocketConnected Output;
    Output.Error = TEXT("Not connected or authenticated to Director.");
    OnRealmConnected.ExecuteIfBound(Output);
    return;
  }

  ResetRealmState(InRealm.Id);
  const FRedwoodSocketConnectedDelegate Previous = OnFirstRealmHandshake;
  OnFirstRealmHandshake = OnRealmConnected;
  const int32 Handshake = LastRealmHandshake;
  // Otherwise its events would still arrive
  CloseConnection(Realm);
  EndTicket(
    ERedwoodTicketingUpdateType::TicketError,
    RedwoodRequestErrors::ConnectionLost
  );

  FRedwoodSocketConnected Replaced;
  Replaced.Error = TEXT("Another realm connection was started.");
  Previous.ExecuteIfBound(Replaced);
  if (Handshake != LastRealmHandshake) {
    // One of these callbacks started another
    return;
  }

  RequestRealmToken(
    InRealm.Id,
    [this, InRealm, Handshake](const FRedwoodAnswer &Answer) {
      if (Handshake != LastRealmHandshake) {
        return;
      }
      if (!Answer.Error.IsEmpty()) {
        EndRealmHandshake(Answer.Error);
        return;
      }
      const FString Token = Answer.Object->GetStringField(TEXT("token"));

      CurrentRealmId = InRealm.Id;
      CurrentRealm = InRealm;
      Realm = ISocketIOClientModule::Get().NewValidNativePointer(
        false, GetDefault<URedwoodSettings>()->bVerifyTLSCertificate
      );
      BindRealmEvents();
      OnConnectionCreated.Broadcast(ERedwoodConnection::Realm);

      Realm->OnReconnectionCallback = [InRealm, this](
                                        unsigned ReconnectionAttempt,
                                        unsigned AttemptDelay
                                      ) {
        if (!bSentRealmConnected && !bSentInitialRealmConnectionFailureLog) {
          bSentInitialRealmConnectionFailureLog = true;
          UE_LOG(
            LogRedwood,
            Error,
            TEXT(
              "Unable to establish initial connection to Realm at %s; will continue to try to establish connection. See SocketIO plugin logs for retry attempts."
            ),
            *InRealm.Uri
          );
        } else if (!bRealmDisconnected) {
          bRealmDisconnected = true;
          UE_LOG(
            LogRedwood,
            Error,
            TEXT(
              "Lost connection to Realm at %s; will continue to try to reestablish connection. See SocketIO plugin logs for retry attempts."
            ),
            *InRealm.Uri
          );
          HandleRealmLost();
        }
      };

      Realm->OnConnectedCallback = [this, Token, InRealm](
                                     const FString &InSocketId,
                                     const FString &InSessionId
                                   ) {
        bRealmDisconnected = false;

        if (!bSentRealmConnected) {
          UE_LOG(
            LogRedwood, Log, TEXT("Connected to Realm at %s"), *InRealm.Uri
          );
          bSentRealmConnected = true;
          RealmReauthenticationAttempts = 0;
          FinalizeRealmHandshake(Token);
        } else {
          UE_LOG(
            LogRedwood,
            Log,
            TEXT(
              "Reestablished connection to Realm at %s, attempting to reauthenticate"
            ),
            *InRealm.Uri
          );
          RealmReauthenticationAttempts = 0;
          BeginRealmReauthentication();
        }
      };

      UE_LOG(LogRedwood, Log, TEXT("Connecting to Realm at %s"), *InRealm.Uri);
      Realm->Connect(*InRealm.Uri);
    }
  );
}

void URedwoodClientInterface::RequestRealmToken(
  const FString &RealmId, FRedwoodPendingRequests::FCallback Callback
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("realmId"), RealmId);
  SendRequest(
    ERedwoodConnection::Director,
    TEXT("realm:auth:player:connect:client-to-director"),
    Payload,
    MoveTemp(Callback)
  );
}

void URedwoodClientInterface::EndRealmHandshake(const FString &Error) {
  const FRedwoodSocketConnectedDelegate OnRealmConnected =
    MoveTemp(OnFirstRealmHandshake);
  OnFirstRealmHandshake.Unbind();
  FRedwoodSocketConnected Output;
  Output.Error = Error;
  OnRealmConnected.ExecuteIfBound(Output);
}

void URedwoodClientInterface::HandleRealmRefused(const FString &Error) {
  UE_LOG(
    LogRedwood,
    Error,
    TEXT("Could not authenticate connection with Realm: %s"),
    *Error
  );
  if (OnFirstRealmHandshake.IsBound()) {
    EndRealmHandshake(Error);
  } else {
    OnRealmAuthFailed.Broadcast(Error);
  }
}

void URedwoodClientInterface::RetryRealmReauthentication() {
  if (!IsRealmConnected()) {
    // The next reconnect starts it again.
    return;
  }
  const float Seconds =
    FRedwoodRequests::GetRetrySeconds(RealmReauthenticationAttempts++);
  UE_LOG(
    LogRedwood,
    Warning,
    TEXT("No answer while authenticating with Realm, trying again in %.0f seconds"
    ),
    Seconds
  );
  TimerManager.SetTimer(
    ReauthenticationAttemptTimer,
    this,
    &URedwoodClientInterface::BeginRealmReauthentication,
    Seconds,
    false
  );
}

void URedwoodClientInterface::BeginRealmReauthentication() {
  TimerManager.ClearTimer(ReauthenticationAttemptTimer);
  if (!IsRealmConnected() || bRealmAuthenticated) {
    // The next reconnect starts it again, or it is done.
    return;
  }
  if (!Director.IsValid() || !Director->bIsConnected || !IsLoggedIn()) {
    TimerManager.SetTimer(
      ReauthenticationAttemptTimer,
      this,
      &URedwoodClientInterface::BeginRealmReauthentication,
      0.5f,
      false
    );
    return;
  }

  // Its answer doesn't count if the realm reconnects meanwhile, because that
  // starts over.
  const FRedwoodConnectionId Connection{
    Realm.Get(), Realm->ConnectionNumber.load()
  };
  RequestRealmToken(
    CurrentRealmId,
    [this, Connection](const FRedwoodAnswer &Answer) {
      if (!Realm.IsValid() || Realm.Get() != Connection.Socket ||
          Realm->ConnectionNumber.load() != Connection.Number) {
        return;
      }
      if (!Answer.Object.IsValid()) {
        RetryRealmReauthentication();
      } else if (!Answer.Error.IsEmpty()) {
        HandleRealmRefused(Answer.Error);
      } else {
        FinalizeRealmHandshake(Answer.Object->GetStringField(TEXT("token")));
      }
    }
  );
}

void URedwoodClientInterface::FinalizeRealmHandshake(const FString &Token) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("token"), Token);

  const int32 Handshake = LastRealmHandshake;
  SendRequest(
    ERedwoodConnection::Realm,
    TEXT("realm:auth:player:connect:client-to-realm"),
    Payload,
    [this, Handshake](const FRedwoodAnswer &Answer) {
      if (Handshake != LastRealmHandshake) {
        return;
      }
      if (!Answer.Object.IsValid()) {
        RetryRealmReauthentication();
        return;
      }
      if (!Answer.Error.IsEmpty()) {
        HandleRealmRefused(Answer.Error);
        return;
      }

      bRealmAuthenticated = true;
      if (OnFirstRealmHandshake.IsBound()) {
        EndRealmHandshake(FString());
        return;
      }
      UE_LOG(
        LogRedwood,
        Log,
        TEXT(
          "Reauthenticated connection with Realm, calling connection reestablished."
        )
      );
      if (SelectedCharacterId.IsEmpty()) {
        OnRealmConnectionReestablished.Broadcast();
      } else {
        // The realm forgot it with the old connection
        SelectCharacterOnRealm([this]() {
          OnRealmConnectionReestablished.Broadcast();
        });
      }
    }
  );
}

void URedwoodClientInterface::BindRealmEvents() {
  GetPlugins()->BindEvents(ERedwoodPluginHost::Realm);

  ListenTo(
    ERedwoodConnection::Realm,
    TEXT("realm:regions"),
    [this](const TSharedPtr<FJsonValue> &Message) {
      HandleRegionsChanged(Message);
    }
  );

  ListenTo(
    ERedwoodConnection::Realm,
    TEXT("realm:ticketing:update"),
    [this](const TSharedPtr<FJsonValue> &Message) {
      FRedwoodTicketingUpdate Update;
      Update.Type = ERedwoodTicketingUpdateType::Update;
      Update.Message = Message->AsObject()->GetStringField(TEXT("message"));
      OnTicketingUpdate.ExecuteIfBound(Update);
    }
  );

  ListenTo(
    ERedwoodConnection::Realm,
    TEXT("realm:ticketing:ticket-error"),
    [this](const TSharedPtr<FJsonValue> &Message) {
      EndTicket(
        ERedwoodTicketingUpdateType::TicketError,
        Message->AsObject()->GetStringField(TEXT("error"))
      );
    }
  );

  ListenTo(
    ERedwoodConnection::Realm,
    TEXT("realm:servers:connect-to-instance"),
    [this](const TSharedPtr<FJsonValue> &Message) {
      TSharedPtr<FJsonObject> MessageObject = Message->AsObject();

      bool bShouldStitch = MessageObject->GetBoolField(TEXT("shouldStitch"));
      ServerConnection = MessageObject->GetStringField(TEXT("connection"));
      ServerToken = MessageObject->GetStringField(TEXT("token"));
      ForgetTicket();

      if (bShouldStitch) {
        FURL URL = GetConnectionURL();
        OnRequestToStitchServer.Broadcast(URL);
      } else {
        FString ConsoleCommand = GetConnectionConsoleCommand();
        OnRequestToJoinServer.Broadcast(ConsoleCommand);
      }
    }
  );

  ListenTo(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:invites:alert"),
    [this](const TSharedPtr<FJsonValue> &Message) {
      TSharedPtr<FJsonObject> MessageObject = Message->AsObject();

      TSharedPtr<FJsonObject> InviteObject =
        MessageObject->GetObjectField(TEXT("invite"));
      FRedwoodPartyInvite Invite =
        URedwoodCommonGameSubsystem::ParsePartyInvite(InviteObject);

      OnPartyInvited.Broadcast(Invite);
    }
  );

  ListenTo(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:changed"),
    [this](const TSharedPtr<FJsonValue> &Message) {
      TSharedPtr<FJsonObject> MessageObject = Message->AsObject();

      TSharedPtr<FJsonObject> PartyObject =
        MessageObject->GetObjectField(TEXT("party"));
      CurrentParty = URedwoodCommonGameSubsystem::ParseParty(PartyObject);
      OnPartyUpdated.Broadcast(CurrentParty);
    }
  );

  ListenTo(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:kick"),
    [this](const TSharedPtr<FJsonValue> &Message) {
      CurrentParty = FRedwoodParty();
      OnPartyKicked.Broadcast();
    }
  );

  ListenTo(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:emote"),
    [this](const TSharedPtr<FJsonValue> &Message) {
      TSharedPtr<FJsonObject> MessageObject = Message->AsObject();

      FString TargetPlayerId = MessageObject->GetStringField(TEXT("playerId"));
      FString Emote = MessageObject->GetStringField(TEXT("emote"));

      OnPartyEmoteReceived.Broadcast(TargetPlayerId, Emote);
    }
  );
}

bool URedwoodClientInterface::IsRealmConnected(FRedwoodRealm &OutRealm) {
  bool bIsConnected = IsRealmConnected();
  if (bIsConnected) {
    OutRealm = CurrentRealm;
  }
  return bIsConnected;
}

bool URedwoodClientInterface::IsRealmAuthenticated() const {
  return Realm.IsValid() && Realm->bIsConnected && bRealmAuthenticated;
}

bool URedwoodClientInterface::IsRealmConnected() {
  return Realm.IsValid() && Realm->bIsConnected;
}

TMap<FString, float> URedwoodClientInterface::GetRegions() {
  return PingAverages;
}

void URedwoodClientInterface::ListCharacters(
  FRedwoodListCharactersOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  SendFor<FRedwoodListCharactersOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:characters:list"),
    Payload,
    OnOutput,
    [this](const FJsonObject &Answer, FRedwoodListCharactersOutput &Output) {
      Output.Characters = ReadCharacters(Answer);
      if (Output.Error.IsEmpty()) {
        CharacterNamesById.Reset();
        for (const FRedwoodCharacterBackend &Character : Output.Characters) {
          CharacterNamesById.Add(Character.Id, Character.Name);
        }
      }
    }
  );
}

void URedwoodClientInterface::ListArchivedCharacters(
  FRedwoodListCharactersOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetBoolField(TEXT("includeArchived"), true);

  SendFor<FRedwoodListCharactersOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:characters:list"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodListCharactersOutput &Output) {
      Output.Characters = ReadCharacters(Answer);
      Output.Characters.RemoveAll([](const FRedwoodCharacterBackend &Character
                                  ) { return !Character.bArchived; });
    }
  );
}

void URedwoodClientInterface::CreateCharacter(
  FString Name,
  USIOJsonObject *CharacterCreatorData,
  FRedwoodGetCharacterOutputDelegate OnOutput
) {
  if (!Realm.IsValid() || !Realm->bIsConnected) {
    FRedwoodGetCharacterOutput Output;
    Output.Error = TEXT("Not connected to Realm.");
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  if (CharacterCreatorData == nullptr) {
    FRedwoodGetCharacterOutput Output;
    Output.Error = TEXT("Character creator data is required.");
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  Payload->SetStringField(TEXT("name"), Name);

  Payload->SetObjectField(
    TEXT("characterCreatorData"), CharacterCreatorData->GetRootObject()
  );

  SendFor<FRedwoodGetCharacterOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:characters:create"),
    Payload,
    OnOutput,
    ReadCharacter
  );
}

void URedwoodClientInterface::SetCharacterArchived(
  FString CharacterId, bool bArchived, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("id"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), CharacterId);
  Payload->SetBoolField(TEXT("archived"), bArchived);

  SendForError(
    ERedwoodConnection::Realm,
    TEXT("realm:characters:archive"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::GetCharacterData(
  FString CharacterIdOrName, FRedwoodGetCharacterOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("id"), PlayerId);
  Payload->SetStringField(TEXT("characterIdOrName"), CharacterIdOrName);

  SendFor<FRedwoodGetCharacterOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:characters:get"),
    Payload,
    OnOutput,
    ReadCharacter
  );
}

void URedwoodClientInterface::SetCharacterData(
  FString CharacterId,
  FString Name,
  USIOJsonObject *CharacterCreatorData,
  FRedwoodGetCharacterOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), CharacterId);

  if (!Name.IsEmpty()) {
    Payload->SetStringField(TEXT("name"), Name);
  }

  if (IsValid(CharacterCreatorData)) {
    Payload->SetObjectField(
      TEXT("characterCreatorData"), CharacterCreatorData->GetRootObject()
    );
  }

  SendFor<FRedwoodGetCharacterOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:characters:set:client"),
    Payload,
    OnOutput,
    ReadCharacter
  );
}

void URedwoodClientInterface::SelectCharacterOnRealm(
  TFunction<void()> OnSelected
) {
  const int32 Selection = ++LastCharacterSelection;
  bSelectingCharacter = true;

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);

  SendRequest(
    ERedwoodConnection::Realm,
    TEXT("realm:characters:select"),
    Payload,
    [this, Selection, OnSelected](const FRedwoodAnswer &Answer) {
      if (!Answer.Object.IsValid()) {
        // Without a connection, the next login to the realm selects it again.
        if (Selection == LastCharacterSelection && IsRealmAuthenticated() &&
            Answer.Error == RedwoodRequestErrors::NoAnswer) {
          SelectCharacterOnRealm(OnSelected);
        }
        return;
      }
      if (!Answer.Error.IsEmpty()) {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("The realm refused the selected character: %s"),
          *Answer.Error
        );
      }

      // Another character may have been selected meanwhile
      if (Selection == LastCharacterSelection) {
        bSelectingCharacter = false;
        GetRequests().SendHeld();
      }

      if (OnSelected) {
        OnSelected();
      }
    }
  );
}

void URedwoodClientInterface::SetSelectedCharacter(FString CharacterId) {
  SelectedCharacterId = CharacterId;

  // Both notifications used to sit behind a `CurrentParty.bValid` check, so the
  // servers only heard about a character selection when the player happened to
  // be in a party. The realm binds the connection to this character and
  // character-scoped features depend on that binding, so it has to be told
  // every time. Each connection is now guarded independently.
  if (IsRealmAuthenticated()) {
    SelectCharacterOnRealm();
  }

  if (Director.IsValid() && Director->bIsConnected &&
      !CurrentRealmId.IsEmpty()) {
    TSharedPtr<FJsonObject> DirectorPayload = MakeShareable(new FJsonObject);
    DirectorPayload->SetStringField(TEXT("playerId"), PlayerId);
    DirectorPayload->SetStringField(TEXT("characterId"), SelectedCharacterId);
    DirectorPayload->SetStringField(TEXT("realmId"), CurrentRealmId);

    Director->Emit(
      TEXT("director:players:online-state:set-character"), DirectorPayload
    );
  }
}

void URedwoodClientInterface::JoinMatchmaking(
  FString ProfileId,
  TArray<FString> InRegions,
  FRedwoodTicketingUpdateDelegate OnUpdate
) {
  if (SelectedCharacterId.IsEmpty()) {
    FRedwoodTicketingUpdate Update;
    Update.Type = ERedwoodTicketingUpdateType::JoinResponse;
    Update.Message =
      TEXT("Please select a character before joining matchmaking.");
    OnUpdate.ExecuteIfBound(Update);
    return;
  }

  StartTicket(OnUpdate);
  TicketingProfileId = ProfileId;
  TicketingRegions = InRegions;
  AttemptJoinMatchmaking();
}

void URedwoodClientInterface::JoinQueue(
  FString ProxyId,
  FString ZoneName,
  bool bTransferWholeParty,
  bool bFavorLastZone,
  FRedwoodTicketingUpdateDelegate OnUpdate
) {
  if (SelectedCharacterId.IsEmpty()) {
    FRedwoodTicketingUpdate Update;
    Update.Type = ERedwoodTicketingUpdateType::JoinResponse;
    Update.Message =
      TEXT("Please select a character before joining a server queue.");
    OnUpdate.ExecuteIfBound(Update);
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);

  TSharedPtr<FJsonObject> QueueData = MakeShareable(new FJsonObject);

  QueueData->SetStringField(TEXT("proxyId"), ProxyId);
  QueueData->SetStringField(TEXT("zoneName"), ZoneName);
  QueueData->SetBoolField(TEXT("transferWholeParty"), bTransferWholeParty);
  QueueData->SetBoolField(TEXT("favorLastZone"), bFavorLastZone);

  TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());
  QueueData->SetField(TEXT("priorZoneName"), NullValue);
  QueueData->SetField(TEXT("shardName"), NullValue);

  Payload->SetObjectField(TEXT("data"), QueueData);

  StartTicket(OnUpdate);
  SendJoin(TEXT("realm:ticketing:join:queue"), Payload);
}

void URedwoodClientInterface::JoinCustom(
  bool bTransferWholeParty,
  TArray<FString> InRegions,
  FRedwoodTicketingUpdateDelegate OnUpdate
) {
  if (SelectedCharacterId.IsEmpty()) {
    FRedwoodTicketingUpdate Update;
    Update.Type = ERedwoodTicketingUpdateType::JoinResponse;
    Update.Message = TEXT("Please select a character before joining.");
    OnUpdate.ExecuteIfBound(Update);
    return;
  }

  StartTicket(OnUpdate);
  TicketingRegions = InRegions;
  bTicketingTransferWholeParty = bTransferWholeParty;
  AttemptJoinCustom();
}

void URedwoodClientInterface::AttemptJoinCustom() {
  if (SelectedCharacterId.IsEmpty()) {
    EndTicket(
      ERedwoodTicketingUpdateType::JoinResponse,
      TEXT("Please select a character before joining.")
    );
    return;
  }

  if (WaitForPings(&URedwoodClientInterface::AttemptJoinCustom)) {
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);
  Payload->SetBoolField(
    TEXT("transferWholeParty"), bTicketingTransferWholeParty
  );

  Payload->SetArrayField(TEXT("regions"), MakeTicketRegions());

  SendJoin(TEXT("realm:ticketing:join:custom"), Payload);
}

void URedwoodClientInterface::LeaveTicketing(
  FRedwoodErrorOutputDelegate OnOutput
) {
  if (TimerManager.IsTimerActive(TicketTimer)) {
    // The backend hasn't heard of it yet
    ForgetTicket();
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  const int32 Ticket = LastTicket;
  SendRequest(
    ERedwoodConnection::Realm,
    TEXT("realm:ticketing:leave"),
    Payload,
    [this, Ticket, OnOutput](const FRedwoodAnswer &Answer) {
      if (Answer.Error.IsEmpty() && Ticket == LastTicket) {
        ForgetTicket();
      }
      OnOutput.ExecuteIfBound(Answer.Error);
    }
  );
}

void URedwoodClientInterface::StartTicket(
  const FRedwoodTicketingUpdateDelegate &OnUpdate
) {
  ForgetTicket();
  OnTicketingUpdate = OnUpdate;
  TicketPingSeconds = 0;
}

void URedwoodClientInterface::ForgetTicket() {
  LastTicket++;
  TimerManager.ClearTimer(TicketTimer);
  OnTicketingUpdate.Unbind();
}

void URedwoodClientInterface::EndTicket(
  ERedwoodTicketingUpdateType Type, const FString &Message
) {
  // Forgotten first, because the callback can join again.
  const FRedwoodTicketingUpdateDelegate OnUpdate = OnTicketingUpdate;
  ForgetTicket();
  FRedwoodTicketingUpdate Update;
  Update.Type = Type;
  Update.Message = Message;
  OnUpdate.ExecuteIfBound(Update);
}

void URedwoodClientInterface::SendJoin(
  const TCHAR *Event, const TSharedPtr<FJsonObject> &Payload
) {
  if (!IsRealmConnected()) {
    EndTicket(
      ERedwoodTicketingUpdateType::JoinResponse,
      NotConnectedTo(ERedwoodConnection::Realm)
    );
    return;
  }

  // The player must not end up in a match after hearing that joining failed.
  const auto Leave = [this]() {
    TSharedPtr<FJsonObject> LeavePayload = MakeShareable(new FJsonObject);
    LeavePayload->SetStringField(TEXT("playerId"), PlayerId);
    Realm->Emit(TEXT("realm:ticketing:leave"), LeavePayload);
  };

  const int32 Ticket = LastTicket;
  FRedwoodRequest Request;
  Request.Event = Event;
  Request.Message = Payload;
  Request.TimeoutSeconds = GetDefault<URedwoodSettings>()->RequestTimeout;
  Request.OnAnswer = [this, Ticket, Leave](const FRedwoodAnswer &Answer) {
    // Too late, and the player hasn't joined anything else since
    if (Ticket == AbandonedTicket && LastTicket == Ticket + 1 &&
        Answer.Object.IsValid() && Answer.Error.IsEmpty() &&
        IsRealmConnected()) {
      Leave();
    }
  };
  GetRequests().Send(
    Realm,
    MoveTemp(Request),
    [this, Ticket, Leave](const FRedwoodAnswer &Answer) {
      if (Ticket != LastTicket) {
        return;
      }
      if (Answer.Error.IsEmpty()) {
        // A copy, because the callback can join something else.
        const FRedwoodTicketingUpdateDelegate OnUpdate = OnTicketingUpdate;
        FRedwoodTicketingUpdate Update;
        Update.Type = ERedwoodTicketingUpdateType::JoinResponse;
        OnUpdate.ExecuteIfBound(Update);
        return;
      }
      if (Answer.Error == RedwoodRequestErrors::NoAnswer &&
          IsRealmConnected()) {
        AbandonedTicket = Ticket;
        Leave();
      }
      EndTicket(
        Answer.Error == RedwoodRequestErrors::ConnectionLost
          ? ERedwoodTicketingUpdateType::TicketError
          : ERedwoodTicketingUpdateType::JoinResponse,
        Answer.Error
      );
    }
  );
}

bool URedwoodClientInterface::WaitForPings(
  void (URedwoodClientInterface::*Retry)()
) {
  // A region that can't be reached must not keep the player from joining.
  if (!IsRealmConnected() ||
      TicketPingSeconds >= GetDefault<URedwoodSettings>()->RequestTimeout) {
    return false;
  }
  const bool bMeasured =
    !TicketingRegions.ContainsByPredicate([this](const FString &Name) {
      return Regions.Contains(Name) && !PingAverages.Contains(Name);
    });
  if (bMeasured) {
    return false;
  }

  if (TicketPingSeconds == 0) {
    UE_LOG(
      LogRedwood,
      Log,
      TEXT("Waiting for the pings to the regions before joining")
    );
  }
  // Not the timer of the pings, which would take the place of this one.
  TicketPingSeconds += 1;
  TimerManager.SetTimer(TicketTimer, this, Retry, 1.f, false);
  return true;
}

TArray<TSharedPtr<FJsonValue>> URedwoodClientInterface::MakeTicketRegions(
) const {
  TArray<TSharedPtr<FJsonValue>> Result;
  const auto Add = [&Result](const FString &Name, float Ping) {
    const TSharedPtr<FJsonObject> Region = MakeShared<FJsonObject>();
    Region->SetStringField(TEXT("name"), Name);
    Region->SetNumberField(TEXT("ping"), Ping);
    Result.Add(MakeShared<FJsonValueObject>(Region));
  };
  for (const FString &Name : TicketingRegions) {
    if (const float *Ping = PingAverages.Find(Name)) {
      Add(Name, *Ping);
    } else {
      UE_LOG(
        LogRedwood, Warning, TEXT("There is no ping for the region %s"), *Name
      );
    }
  }
  if (Result.Num() == 0) {
    // The backend can still choose one of them.
    for (const FString &Name : TicketingRegions) {
      Add(Name, 0);
    }
  }
  return Result;
}

void URedwoodClientInterface::ListProxies(
  TArray<FString> PrivateProxyReferences,
  FRedwoodListProxiesOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  TArray<TSharedPtr<FJsonValue>> PrivateProxyReferencesArray;
  for (FString Reference : PrivateProxyReferences) {
    TSharedPtr<FJsonValueString> Value =
      MakeShareable(new FJsonValueString(Reference));
    PrivateProxyReferencesArray.Add(Value);
  }
  Payload->SetArrayField(
    TEXT("privateProxyReferences"), PrivateProxyReferencesArray
  );

  SendFor<FRedwoodListProxiesOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:servers:list-proxies"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodListProxiesOutput &Output) {
      for (const TSharedPtr<FJsonValue> &Proxy :
           ReadArray(Answer, TEXT("proxies"))) {
        Output.Proxies.Add(
          URedwoodCommonGameSubsystem::ParseServerProxy(Proxy->AsObject())
        );
      }
    }
  );
}

void URedwoodClientInterface::CreateProxy(
  bool bJoinSession,
  FRedwoodCreateProxyInput Parameters,
  FRedwoodCreateProxyOutputDelegate OnOutput
) {
  if (!Realm.IsValid() || !Realm->bIsConnected) {
    FRedwoodCreateProxyOutput Output;
    Output.Error = TEXT("Not connected to Realm.");
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  if (bJoinSession) {
    if (SelectedCharacterId.IsEmpty()) {
      FRedwoodCreateProxyOutput Output;
      Output.Error =
        TEXT("Please select a character before joining a session.");
      OnOutput.ExecuteIfBound(Output);
      return;
    }

    Payload->SetStringField(TEXT("joinCharacterId"), SelectedCharacterId);
  } else {
    TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());
    Payload->SetField(TEXT("joinCharacterId"), NullValue);
  }

  Payload->SetStringField(TEXT("name"), Parameters.Name);

  Payload->SetStringField(TEXT("region"), Parameters.Region);

  Payload->SetStringField(TEXT("modeId"), Parameters.ModeId);

  if (!Parameters.MapId.IsEmpty()) {
    Payload->SetStringField(TEXT("mapId"), Parameters.MapId);
  } else {
    TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());
    Payload->SetField(TEXT("mapId"), NullValue);
  }

  Payload->SetBoolField(TEXT("public"), Parameters.bPublic);

  Payload->SetBoolField(
    TEXT("proxyEndsWhenCollectionEnds"), Parameters.bProxyEndsWhenCollectionEnds
  );

  Payload->SetBoolField(TEXT("continuousPlay"), Parameters.bContinuousPlay);

  if (!Parameters.Password.IsEmpty()) {
    Payload->SetStringField(TEXT("password"), Parameters.Password);
  } else {
    TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());
    Payload->SetField(TEXT("password"), NullValue);
  }

  if (!Parameters.ShortCode.IsEmpty()) {
    Payload->SetStringField(TEXT("shortCode"), Parameters.ShortCode);
  } else {
    TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());
    Payload->SetField(TEXT("shortCode"), NullValue);
  }

  if (Parameters.Data) {
    Payload->SetObjectField(TEXT("data"), Parameters.Data->GetRootObject());
  }

  Payload->SetBoolField(TEXT("startOnBoot"), Parameters.bStartOnBoot);

  SendFor<FRedwoodCreateProxyOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:servers:create-proxy"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodCreateProxyOutput &Output) {
      Answer.TryGetStringField(TEXT("proxyReference"), Output.ProxyReference);
    },
    // It can take minutes until the server is there, and the realm knows how
    // long that may take.
    ERedwoodRequestLimit::Connection
  );
}

void URedwoodClientInterface::JoinProxyWithSingleInstance(
  FString ProxyReference,
  FString Password,
  FRedwoodJoinServerOutputDelegate OnOutput
) {
  if (!Realm.IsValid() || !Realm->bIsConnected) {
    FRedwoodJoinServerOutput Output;
    Output.Error = TEXT("Not connected to Realm.");
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("id"), PlayerId);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  if (SelectedCharacterId.IsEmpty()) {
    FRedwoodJoinServerOutput Output;
    Output.Error = TEXT("Please select a character before joining a session.");
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);

  Payload->SetStringField(TEXT("proxyReference"), ProxyReference);

  if (!Password.IsEmpty()) {
    Payload->SetStringField(TEXT("password"), Password);
  } else {
    TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());
    Payload->SetField(TEXT("password"), NullValue);
  }

  SendFor<FRedwoodJoinServerOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:servers:join-proxy"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodJoinServerOutput &Output) {
      Answer.TryGetStringField(TEXT("connectionUri"), Output.ConnectionUri);
      Answer.TryGetStringField(TEXT("token"), Output.Token);
    },
    // The server may have to start first
    ERedwoodRequestLimit::Connection
  );
}

void URedwoodClientInterface::StopProxy(
  FString ServerProxyId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("id"), PlayerId);

  Payload->SetStringField(TEXT("proxyId"), ServerProxyId);

  SendForError(
    ERedwoodConnection::Realm,
    TEXT("realm:servers:stop-proxy"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::AttemptJoinMatchmaking() {
  if (WaitForPings(&URedwoodClientInterface::AttemptJoinMatchmaking)) {
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);

  TSharedPtr<FJsonObject> MatchmakingData = MakeShareable(new FJsonObject);

  MatchmakingData->SetStringField(TEXT("profileId"), TicketingProfileId);

  MatchmakingData->SetArrayField(TEXT("regions"), MakeTicketRegions());

  Payload->SetObjectField(TEXT("data"), MatchmakingData);

  SendJoin(TEXT("realm:ticketing:join:matchmaking"), Payload);
}

void URedwoodClientInterface::GetOrCreateParty(
  bool bCreateIfNotInParty, FRedwoodGetPartyOutputDelegate OnOutput
) {
  if (!Realm.IsValid() || !Realm->bIsConnected) {
    FRedwoodGetPartyOutput Output;
    Output.Error = TEXT("Not connected to Realm.");
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  if (SelectedCharacterId == TEXT("")) {
    FRedwoodGetPartyOutput Output;
    Output.Error = TEXT("Please select a character before joining a party.");
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);
  Payload->SetBoolField(TEXT("createIfNotInParty"), bCreateIfNotInParty);

  SendFor<FRedwoodGetPartyOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:get:frontend"),
    Payload,
    OnOutput,
    [this](const FJsonObject &Answer, FRedwoodGetPartyOutput &Output) {
      if (ReadParty(Answer, Output)) {
        CurrentParty = Output.Party;
      }
    }
  );
}

void URedwoodClientInterface::LeaveParty(FRedwoodErrorOutputDelegate OnOutput) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  SendRequest(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:leave"),
    Payload,
    [this, OnOutput](const FRedwoodAnswer &Answer) {
      if (Answer.Error.IsEmpty()) {
        CurrentParty = FRedwoodParty();
      }
      OnOutput.ExecuteIfBound(Answer.Error);
    }
  );
}

void URedwoodClientInterface::InviteToParty(
  FString TargetPlayerId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("targetPlayerId"), TargetPlayerId);

  SendForError(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:invites:initiate"),
    Payload,
    OnOutput
  );
}

void URedwoodClientInterface::ListPartyInvites(
  FRedwoodListPartyInvitesOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  SendFor<FRedwoodListPartyInvitesOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:invites:get"),
    Payload,
    OnOutput,
    [](const FJsonObject &Answer, FRedwoodListPartyInvitesOutput &Output) {
      Output.Invites = URedwoodCommonGameSubsystem::ParsePartyInvites(
        ReadArray(Answer, TEXT("invites"))
      );
    }
  );
}

void URedwoodClientInterface::RespondToPartyInvite(
  FString PartyId, bool bAccept, FRedwoodGetPartyOutputDelegate OnOutput
) {
  if (!Realm.IsValid() || !Realm->bIsConnected) {
    FRedwoodGetPartyOutput Output;
    Output.Error = TEXT("Not connected to Realm.");
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  if (SelectedCharacterId == TEXT("")) {
    FRedwoodGetPartyOutput Output;
    Output.Error =
      TEXT("Please select a character before responding to a party invite.");
    OnOutput.ExecuteIfBound(Output);
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("characterId"), SelectedCharacterId);
  Payload->SetStringField(TEXT("partyId"), PartyId);
  Payload->SetBoolField(TEXT("accept"), bAccept);

  SendFor<FRedwoodGetPartyOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:invites:respond"),
    Payload,
    OnOutput,
    ReadParty
  );
}

void URedwoodClientInterface::PromoteToPartyLeader(
  FString TargetPlayerId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("targetPlayerId"), TargetPlayerId);

  SendForError(
    ERedwoodConnection::Realm, TEXT("realm:parties:promote"), Payload, OnOutput
  );
}

void URedwoodClientInterface::KickFromParty(
  FString TargetPlayerId, FRedwoodErrorOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("targetPlayerId"), TargetPlayerId);

  SendForError(
    ERedwoodConnection::Realm, TEXT("realm:parties:kick"), Payload, OnOutput
  );
}

void URedwoodClientInterface::SetPartyData(
  FString LootType,
  USIOJsonObject *PartyData,
  FRedwoodGetPartyOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  if (!LootType.IsEmpty()) {
    Payload->SetStringField(TEXT("lootType"), LootType);
  }

  if (IsValid(PartyData)) {
    Payload->SetObjectField(TEXT("data"), PartyData->GetRootObject());
  }

  SendFor<FRedwoodGetPartyOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:parties:set"),
    Payload,
    OnOutput,
    ReadParty
  );
}

void URedwoodClientInterface::SendEmoteToParty(FString Emote) {
  if (!Realm.IsValid() || !Realm->bIsConnected || !CurrentParty.bValid) {
    UE_LOG(
      LogRedwood,
      Warning,
      TEXT(
        "Cannot send emote to party: not connected to Realm or not in a party."
      )
    );
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);
  Payload->SetStringField(TEXT("emote"), Emote);

  Realm->Emit(TEXT("realm:parties:emote"), Payload);
}

FString URedwoodClientInterface::GetConnectionConsoleCommand() {
  if (ServerConnection.IsEmpty() || ServerToken.IsEmpty()) {
    UE_LOG(LogRedwood, Error, TEXT("Server connection or token is empty."));
    return "";
  }

  if (SelectedCharacterId.IsEmpty()) {
    UE_LOG(LogRedwood, Error, TEXT("Selected character ID is empty."));
    return "";
  }

  TMap<FString, FString> Options;
  Options.Add("RedwoodAuth", "1");
  Options.Add("CharacterId", SelectedCharacterId);
  Options.Add("PlayerId", PlayerId);
  Options.Add("Token", ServerToken);

  TArray<FString> JoinedOptions;
  for (const TPair<FString, FString> &Option : Options) {
    JoinedOptions.Add(Option.Key + "=" + Option.Value);
  }

  FString OptionsString =
    UKismetStringLibrary::JoinStringArray(JoinedOptions, "?");
  FString ConnectionString =
    TEXT("open ") + ServerConnection + "?" + OptionsString;

  return ConnectionString;
}

FURL URedwoodClientInterface::GetConnectionURL() {
  FURL URL;
  URL.Valid = 0;
  if (ServerConnection.IsEmpty() || ServerToken.IsEmpty()) {
    UE_LOG(LogRedwood, Error, TEXT("Server connection or token is empty."));
    return URL;
  }

  if (SelectedCharacterId.IsEmpty()) {
    UE_LOG(LogRedwood, Error, TEXT("Selected character ID is empty."));
    return URL;
  }

  FString Host;
  FString Port;
  ServerConnection.Split(":", &Host, &Port);

  URL.Protocol = TEXT("unreal");
  URL.Host = Host;
  URL.Port = FCString::Atoi(*Port);
  URL.Valid = 1;

  TMap<FString, FString> Options;
  Options.Add("RedwoodAuth", "1");
  Options.Add("CharacterId", SelectedCharacterId);
  Options.Add("PlayerId", PlayerId);
  Options.Add("Token", ServerToken);
  for (const TPair<FString, FString> &Option : Options) {
    URL.AddOption(*(Option.Key + "=" + Option.Value));
  }

  return URL;
}

void URedwoodClientInterface::GetDirectorGlobalData(
  FRedwoodGetGlobalDataOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  SendFor<FRedwoodGetGlobalDataOutput>(
    ERedwoodConnection::Director,
    TEXT("director:global-data:get:latest"),
    Payload,
    OnOutput,
    ReadGlobalData
  );
}

void URedwoodClientInterface::GetRealmGlobalData(
  FRedwoodGetGlobalDataOutputDelegate OnOutput
) {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), PlayerId);

  SendFor<FRedwoodGetGlobalDataOutput>(
    ERedwoodConnection::Realm,
    TEXT("realm:global-data:get:latest"),
    Payload,
    OnOutput,
    ReadGlobalData
  );
}
