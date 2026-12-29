// Copyright Incanta Games. All Rights Reserved.

#include "RedwoodChatClientSubsystem.h"
#include "RedwoodClientGameSubsystem.h"
#include "RedwoodClientInterface.h"

namespace {

/** Pull an ISO timestamp out of a payload, falling back to now. */
FDateTime ParseTimestamp(const TSharedPtr<FJsonObject> &Object) {
  FString Raw;
  FDateTime Parsed;
  if (Object->TryGetStringField(TEXT("createdAt"), Raw) &&
      FDateTime::ParseIso8601(*Raw, Parsed)) {
    return Parsed;
  }
  return FDateTime::UtcNow();
}

/** For requests whose caller doesn't hear how they went. */
FRedwoodPendingRequests::FCallback LogError(const TCHAR *What) {
  return [What](const FRedwoodAnswer &Answer) {
    if (!Answer.Error.IsEmpty()) {
      UE_LOG(LogRedwoodChat, Error, TEXT("%s: %s"), What, *Answer.Error);
    }
  };
}

ERedwoodChatRoomJoinPolicy ParseJoinPolicy(const FString &Raw) {
  if (Raw == TEXT("code")) {
    return ERedwoodChatRoomJoinPolicy::Code;
  }
  if (Raw == TEXT("open")) {
    return ERedwoodChatRoomJoinPolicy::Open;
  }
  return ERedwoodChatRoomJoinPolicy::Invite;
}

/** Rooms come back the same shape from both the list and the invite list. */
TArray<FRedwoodChatRoom> ParseRooms(const TSharedPtr<FJsonObject> &Object) {
  TArray<FRedwoodChatRoom> Rooms;

  const TArray<TSharedPtr<FJsonValue>> *Values;
  if (!Object.IsValid() || !Object->TryGetArrayField(TEXT("rooms"), Values)) {
    return Rooms;
  }

  for (const TSharedPtr<FJsonValue> &Value : *Values) {
    const TSharedPtr<FJsonObject> Entry = Value->AsObject();
    if (!Entry.IsValid()) {
      continue;
    }

    FRedwoodChatRoom Room;
    Entry->TryGetStringField(TEXT("channelKey"), Room.RoomId);
    Entry->TryGetStringField(TEXT("name"), Room.Name);
    Entry->TryGetNumberField(TEXT("memberCount"), Room.MemberCount);
    Entry->TryGetNumberField(TEXT("role"), Room.Role);
    Entry->TryGetStringField(TEXT("joinCode"), Room.JoinCode);

    FString Policy;
    Entry->TryGetStringField(TEXT("joinPolicy"), Policy);
    Room.JoinPolicy = ParseJoinPolicy(Policy);

    Rooms.Add(Room);
  }

  return Rooms;
}

} // namespace

void URedwoodClientChatSubsystem::Initialize(
  FSubsystemCollectionBase &Collection
) {
  Super::Initialize(Collection);
}

void URedwoodClientChatSubsystem::Deinitialize() {
  if (Client.IsValid()) {
    Client->OnConnectionCreated.RemoveAll(this);
  }
  Client = nullptr;
  bInitialized = false;

  Super::Deinitialize();
}

void URedwoodClientChatSubsystem::InitializeChatConnection(
  FRedwoodErrorOutputDelegate OnOutput
) {
  if (bInitialized) {
    OnOutput.ExecuteIfBound(TEXT("Already initialized."));
    return;
  }

  URedwoodClientGameSubsystem *GameSubsystem =
    GetGameInstance()->GetSubsystem<URedwoodClientGameSubsystem>();
  if (!GameSubsystem) {
    OnOutput.ExecuteIfBound(TEXT("Redwood Client Game Subsystem not found."));
    return;
  }

  URedwoodClientInterface *ClientInterface =
    GameSubsystem->GetClientInterface();
  if (!ClientInterface) {
    OnOutput.ExecuteIfBound(TEXT("Redwood Client Interface not found."));
    return;
  }

  if (!ClientInterface->IsDirectorConnected()) {
    OnOutput.ExecuteIfBound(TEXT("Not connected to the Director."));
    return;
  }

  // No credentials to fetch and no second server to log into: chat listens on
  // the connections the player already has.
  //
  // The realm connection is optional here. A player sitting in the main menu
  // has no realm and no character, and correctly belongs to no character-space
  // channel; realm chat starts working once they are in one. They get a new
  // connection each time they go to a realm.
  Client = ClientInterface;
  BindReceive(ERedwoodConnection::Director);
  BindReceive(ERedwoodConnection::Realm);
  Client->OnConnectionCreated.AddUObject(
    this, &URedwoodClientChatSubsystem::BindReceive
  );

  bInitialized = true;
  OnOutput.ExecuteIfBound(TEXT(""));
}

bool URedwoodClientChatSubsystem::IsConnected() {
  return bInitialized && IsConnected(ERedwoodConnection::Director);
}

bool URedwoodClientChatSubsystem::IsConnected(ERedwoodConnection Connection
) const {
  if (!Client.IsValid()) {
    return false;
  }
  const TSharedPtr<FSocketIONative> Socket = Client->GetConnection(Connection);
  return Socket.IsValid() && Socket->bIsConnected;
}

bool URedwoodClientChatSubsystem::IsCharacterSpace(ERedwoodChatRoomType Type) {
  switch (Type) {
    case ERedwoodChatRoomType::Realm:
    case ERedwoodChatRoomType::Party:
    case ERedwoodChatRoomType::Proxy:
    case ERedwoodChatRoomType::Shard:
    case ERedwoodChatRoomType::Nearby:
    case ERedwoodChatRoomType::Team:
      return true;
    default:
      // Guild and account rooms are account space; Custom and Direct exist in
      // both and are decided by the caller.
      return false;
  }
}

ERedwoodConnection URedwoodClientChatSubsystem::ConnectionFor(
  ERedwoodChatRoomType Type, bool bCharacterSpace
) {
  return IsCharacterSpace(Type) || bCharacterSpace
    ? ERedwoodConnection::Realm
    : ERedwoodConnection::Director;
}

TSharedPtr<FJsonObject> URedwoodClientChatSubsystem::MakeRequest() const {
  TSharedPtr<FJsonObject> Payload = MakeShareable(new FJsonObject);
  Payload->SetStringField(TEXT("playerId"), Client->GetPlayerId());
  return Payload;
}

void URedwoodClientChatSubsystem::BindReceive(ERedwoodConnection Connection) {
  const TSharedPtr<FSocketIONative> Socket = Client->GetConnection(Connection);
  if (!Socket.IsValid()) {
    return;
  }

  const bool bCharacterSpace = Connection == ERedwoodConnection::Realm;
  TWeakObjectPtr<URedwoodClientChatSubsystem> WeakChat = this;
  Socket->OnEvent(
    TEXT("chat:received"),
    [WeakChat, bCharacterSpace](
      const FString &Event, const TSharedPtr<FJsonValue> &Message
    ) {
      const TSharedPtr<FJsonObject> Object = Message->AsObject();
      if (Object.IsValid() && WeakChat.IsValid()) {
        WeakChat->HandleReceived(Object, bCharacterSpace);
      }
    },
    TEXT("/"),
    ESIOThreadOverrideOption::USE_GAME_THREAD
  );
}

void URedwoodClientChatSubsystem::HandleReceived(
  const TSharedPtr<FJsonObject> &Message, bool bCharacterSpace
) {
  FString ChannelTypeString;
  Message->TryGetStringField(TEXT("channelType"), ChannelTypeString);
  const ERedwoodChatRoomType Type = ParseRoomType(ChannelTypeString);

  FRedwoodChatIdentity Sender;
  Message->TryGetStringField(TEXT("senderId"), Sender.PlayerId);
  Message->TryGetStringField(TEXT("senderName"), Sender.Nickname);

  FString Body;
  Message->TryGetStringField(TEXT("body"), Body);

  const FDateTime Timestamp = ParseTimestamp(Message);

  // A one-to-one message is reported by the space it arrived in, which is what
  // tells the game whether it came from an account or a character.
  if (Type == ERedwoodChatRoomType::Direct) {
    if (bCharacterSpace) {
      OnCharacterPrivateChatReceived.Broadcast(Sender, Timestamp, Body);
    } else {
      OnPlayerPrivateChatReceived.Broadcast(Sender, Timestamp, Body);
    }
    return;
  }

  FRedwoodChatRoomIdentity Room;
  Message->TryGetStringField(TEXT("channelKey"), Room.RedwoodId);
  Room.Type = Type;
  Room.CompleteRoomId =
    FString::Printf(TEXT("%s|%s"), *ChannelTypeString, *Room.RedwoodId);

  // Nearby carries where the sender was standing, stamped by the game server
  // rather than claimed by their client.
  FVector Location = FVector::ZeroVector;
  const TSharedPtr<FJsonObject> *Position;
  if (Message->TryGetObjectField(TEXT("position"), Position)) {
    (*Position)->TryGetNumberField(TEXT("x"), Location.X);
    (*Position)->TryGetNumberField(TEXT("y"), Location.Y);
    (*Position)->TryGetNumberField(TEXT("z"), Location.Z);
  }

  OnRoomChatReceived.Broadcast(Room, Sender, Timestamp, Body, Location);
}

void URedwoodClientChatSubsystem::JoinRoom(
  ERedwoodChatRoomType Type, FString Id
) {
  if (Type == ERedwoodChatRoomType::Custom) {
    UE_LOG(
      LogRedwoodChat,
      Error,
      TEXT("Use JoinCustomRoom for custom rooms; they are joined by name.")
    );
    return;
  }

  const ERedwoodConnection Connection = ConnectionFor(Type, false);
  if (!IsConnected(Connection)) {
    UE_LOG(LogRedwoodChat, Error, TEXT("Not connected for that channel."));
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("channelType"), SerializeRoomType(Type));
  Payload->SetStringField(TEXT("channelKey"), Id);

  // Subscribing is a no-op that succeeds on channels that are always
  // delivered, so a caller does not have to know which kind this is.
  Client->SendRequest(
    Connection,
    TEXT("chat:subscribe"),
    Payload,
    [this, Type, Id](const FRedwoodAnswer &Answer) {
      const FString &Error = Answer.Error;
      if (!Error.IsEmpty()) {
        UE_LOG(LogRedwoodChat, Error, TEXT("Failed to join: %s"), *Error);
        return;
      }

      FRedwoodChatRoomIdentity Room;
      Room.Type = Type;
      Room.RedwoodId = Id;
      Room.CompleteRoomId =
        FString::Printf(TEXT("%s|%s"), *SerializeRoomType(Type), *Id);

      OnJoinPrivateRoom.Broadcast(Room);
    }
  );
}

void URedwoodClientChatSubsystem::JoinCustomRoom(
  FString Id, FString Password, bool bJoinAsCharacter
) {
  const ERedwoodConnection Connection =
    ConnectionFor(ERedwoodChatRoomType::Custom, bJoinAsCharacter);
  if (!IsConnected(Connection)) {
    UE_LOG(LogRedwoodChat, Error, TEXT("Not connected for that channel."));
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("name"), Id);
  Payload->SetStringField(TEXT("joinCode"), Password);

  Client->SendRequest(
    Connection,
    TEXT("chat:room:join"),
    Payload,
    [this, Id, bJoinAsCharacter](const FRedwoodAnswer &Answer) {
      const FString &Error = Answer.Error;
      if (!Error.IsEmpty()) {
        UE_LOG(LogRedwoodChat, Error, TEXT("Failed to join room: %s"), *Error);
        return;
      }

      FString RoomId;
      Answer.Object->TryGetStringField(TEXT("channelKey"), RoomId);

      // Remembered so later sends and leaves go back to the same space; the
      // same name can exist as both an account room and a realm room.
      CustomRoomUsesCharacter.Add(RoomId, bJoinAsCharacter);

      FRedwoodChatRoomIdentity Room;
      Room.Type = ERedwoodChatRoomType::Custom;
      Room.RedwoodId = RoomId;
      Room.Name = Id;
      Room.CompleteRoomId = FString::Printf(TEXT("custom|%s"), *RoomId);

      OnJoinPrivateRoom.Broadcast(Room);
    }
  );
}

void URedwoodClientChatSubsystem::LeaveRoom(
  ERedwoodChatRoomType Type, FString Id
) {
  const bool bCharacterSpace = Type == ERedwoodChatRoomType::Custom
    ? CustomRoomUsesCharacter.FindRef(Id)
    : IsCharacterSpace(Type);

  const ERedwoodConnection Connection = ConnectionFor(Type, bCharacterSpace);
  if (!IsConnected(Connection)) {
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();

  if (Type == ERedwoodChatRoomType::Custom) {
    // Leaving a room is a membership change, not merely tuning out.
    Payload->SetStringField(TEXT("channelKey"), Id);
    Client->GetConnection(Connection)->Emit(TEXT("chat:room:leave"), Payload);
    CustomRoomUsesCharacter.Remove(Id);
    return;
  }

  Payload->SetStringField(TEXT("channelType"), SerializeRoomType(Type));
  Payload->SetStringField(TEXT("channelKey"), Id);
  Client->GetConnection(Connection)->Emit(TEXT("chat:unsubscribe"), Payload);
}

void URedwoodClientChatSubsystem::SendMessageToRoom(
  ERedwoodChatRoomType Type, FString Id, const FString &Message
) {
  if (Type == ERedwoodChatRoomType::Nearby) {
    UE_LOG(
      LogRedwoodChat,
      Error,
      TEXT("Nearby messages are sent by the game server, not the client. See "
           "URedwoodServerGameSubsystem::SendNearbyChatMessage.")
    );
    return;
  }

  if (Type == ERedwoodChatRoomType::Team) {
    UE_LOG(
      LogRedwoodChat,
      Error,
      TEXT("Team messages are sent by the game server, not the client. See "
           "URedwoodServerGameSubsystem::SendTeamChatMessage.")
    );
    return;
  }

  const bool bCharacterSpace = Type == ERedwoodChatRoomType::Custom
    ? CustomRoomUsesCharacter.FindRef(Id)
    : IsCharacterSpace(Type);

  const ERedwoodConnection Connection = ConnectionFor(Type, bCharacterSpace);
  if (!IsConnected(Connection)) {
    UE_LOG(LogRedwoodChat, Error, TEXT("Not connected for that channel."));
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("channelType"), SerializeRoomType(Type));
  Payload->SetStringField(TEXT("channelKey"), Id);
  Payload->SetStringField(TEXT("body"), Message);

  Client->SendRequest(
    Connection, TEXT("chat:send"), Payload, LogError(TEXT("Failed to send"))
  );
}

void URedwoodClientChatSubsystem::SendMessageToPlayer(
  const FString &TargetPlayerId, const FString &Message
) {
  if (!IsConnected(ERedwoodConnection::Director)) {
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("channelType"), TEXT("direct"));
  Payload->SetStringField(TEXT("recipientId"), TargetPlayerId);
  Payload->SetStringField(TEXT("body"), Message);

  Client->SendRequest(
    ERedwoodConnection::Director,
    TEXT("chat:send"),
    Payload,
    LogError(TEXT("Failed to send"))
  );
}

void URedwoodClientChatSubsystem::SendMessageToCharacter(
  const FString &TargetCharacterId, const FString &Message
) {
  if (!IsConnected(ERedwoodConnection::Realm)) {
    UE_LOG(LogRedwoodChat, Error, TEXT("Not connected to a realm."));
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("channelType"), TEXT("direct"));
  Payload->SetStringField(TEXT("recipientId"), TargetCharacterId);
  Payload->SetStringField(TEXT("body"), Message);

  Client->SendRequest(
    ERedwoodConnection::Realm,
    TEXT("chat:send"),
    Payload,
    LogError(TEXT("Failed to send"))
  );
}

void URedwoodClientChatSubsystem::CreateCustomRoom(
  FString Id,
  FString Password,
  bool bCreateAsCharacter,
  FRedwoodChatRoomCreatedOutputDelegate OnOutput
) {
  const ERedwoodConnection Connection =
    ConnectionFor(ERedwoodChatRoomType::Custom, bCreateAsCharacter);
  if (!IsConnected(Connection)) {
    OnOutput.ExecuteIfBound(TEXT("Not connected for that channel."), TEXT(""));
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("name"), Id);

  // A password means "anyone with the name and this code"; no password means
  // "anyone with the name", which is what the old system did.
  Payload->SetStringField(
    TEXT("joinPolicy"), Password.IsEmpty() ? TEXT("open") : TEXT("code")
  );
  if (!Password.IsEmpty()) {
    Payload->SetStringField(TEXT("joinCode"), Password);
  }

  Client->SendRequest(
    Connection,
    TEXT("chat:room:create"),
    Payload,
    [this, bCreateAsCharacter, OnOutput](const FRedwoodAnswer &Answer) {
      const FString &Error = Answer.Error;

      FString JoinCode;
      if (Error.IsEmpty()) {
        Answer.Object->TryGetStringField(TEXT("joinCode"), JoinCode);

        FString RoomId;
        Answer.Object->TryGetStringField(TEXT("channelKey"), RoomId);
        CustomRoomUsesCharacter.Add(RoomId, bCreateAsCharacter);
      }

      OnOutput.ExecuteIfBound(Error, JoinCode);
    }
  );
}

void URedwoodClientChatSubsystem::ListRooms(
  bool bAsCharacter, FRedwoodChatRoomListOutputDelegate OnOutput
) {
  const ERedwoodConnection Connection =
    ConnectionFor(ERedwoodChatRoomType::Custom, bAsCharacter);
  if (!IsConnected(Connection)) {
    OnOutput.ExecuteIfBound(TEXT("Not connected for that channel."), {});
    return;
  }

  Client->SendRequest(
    Connection,
    TEXT("chat:room:list"),
    MakeRequest(),
    [this, bAsCharacter, OnOutput](const FRedwoodAnswer &Answer) {
      const TArray<FRedwoodChatRoom> Rooms = ParseRooms(Answer.Object);

      for (const FRedwoodChatRoom &Room : Rooms) {
        CustomRoomUsesCharacter.Add(Room.RoomId, bAsCharacter);
      }

      OnOutput.ExecuteIfBound(Answer.Error, Rooms);
    }
  );
}

void URedwoodClientChatSubsystem::ListRoomInvites(
  bool bAsCharacter, FRedwoodChatRoomListOutputDelegate OnOutput
) {
  const ERedwoodConnection Connection =
    ConnectionFor(ERedwoodChatRoomType::Custom, bAsCharacter);
  if (!IsConnected(Connection)) {
    OnOutput.ExecuteIfBound(TEXT("Not connected for that channel."), {});
    return;
  }

  Client->SendRequest(
    Connection,
    TEXT("chat:room:list-invites"),
    MakeRequest(),
    [OnOutput](const FRedwoodAnswer &Answer) {
      OnOutput.ExecuteIfBound(Answer.Error, ParseRooms(Answer.Object));
    }
  );
}

void URedwoodClientChatSubsystem::RespondToRoomInvite(
  FString RoomId, bool bAsCharacter, bool bAccept
) {
  const ERedwoodConnection Connection =
    ConnectionFor(ERedwoodChatRoomType::Custom, bAsCharacter);
  if (!IsConnected(Connection)) {
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("channelKey"), RoomId);
  Payload->SetBoolField(TEXT("accept"), bAccept);

  Client->SendRequest(
    Connection,
    TEXT("chat:room:respond-to-invite"),
    Payload,
    [this, RoomId, bAsCharacter, bAccept](const FRedwoodAnswer &Answer) {
      if (!Answer.Error.IsEmpty()) {
        UE_LOG(
          LogRedwoodChat,
          Error,
          TEXT("Failed to respond to the invitation: %s"),
          *Answer.Error
        );
      } else if (bAccept) {
        CustomRoomUsesCharacter.Add(RoomId, bAsCharacter);
      }
    }
  );
}

void URedwoodClientChatSubsystem::InviteToRoom(
  FString RoomId, bool bAsCharacter, FString MemberId
) {
  const ERedwoodConnection Connection =
    ConnectionFor(ERedwoodChatRoomType::Custom, bAsCharacter);
  if (!IsConnected(Connection)) {
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("channelKey"), RoomId);
  Payload->SetStringField(TEXT("memberId"), MemberId);

  Client->SendRequest(
    Connection,
    TEXT("chat:room:invite"),
    Payload,
    LogError(TEXT("Failed to invite"))
  );
}

void URedwoodClientChatSubsystem::GetHistory(
  ERedwoodChatRoomType Type,
  FString Id,
  FString Before,
  FRedwoodChatHistoryOutputDelegate OnOutput
) {
  const bool bCharacterSpace = Type == ERedwoodChatRoomType::Custom
    ? CustomRoomUsesCharacter.FindRef(Id)
    : IsCharacterSpace(Type);

  const ERedwoodConnection Connection = ConnectionFor(Type, bCharacterSpace);
  if (!IsConnected(Connection)) {
    OnOutput.ExecuteIfBound(TEXT("Not connected for that channel."), {});
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("channelType"), SerializeRoomType(Type));
  Payload->SetStringField(TEXT("channelKey"), Id);
  if (!Before.IsEmpty()) {
    Payload->SetStringField(TEXT("before"), Before);
  }

  Client->SendRequest(
    Connection,
    TEXT("chat:history"),
    Payload,
    [OnOutput](const FRedwoodAnswer &Answer) {
      TArray<FRedwoodChatMessage> Messages;
      const TArray<TSharedPtr<FJsonValue>> *Values;
      if (Answer.Object.IsValid() &&
          Answer.Object->TryGetArrayField(TEXT("messages"), Values)) {
        for (const TSharedPtr<FJsonValue> &Value : *Values) {
          const TSharedPtr<FJsonObject> Entry = Value->AsObject();
          if (!Entry.IsValid()) {
            continue;
          }

          FRedwoodChatMessage Message;
          Entry->TryGetStringField(TEXT("messageId"), Message.MessageId);
          Entry->TryGetStringField(TEXT("senderId"), Message.Sender.PlayerId);
          Entry->TryGetStringField(TEXT("senderName"), Message.Sender.Nickname);
          Entry->TryGetStringField(TEXT("body"), Message.Message);
          Message.Timestamp = ParseTimestamp(Entry);

          FString ChannelTypeString;
          Entry->TryGetStringField(TEXT("channelType"), ChannelTypeString);
          Entry->TryGetStringField(TEXT("channelKey"), Message.Room.RedwoodId);
          Message.Room.Type = ParseRoomType(ChannelTypeString);
          Message.Room.CompleteRoomId = FString::Printf(
            TEXT("%s|%s"), *ChannelTypeString, *Message.Room.RedwoodId
          );

          Messages.Add(Message);
        }
      }

      OnOutput.ExecuteIfBound(Answer.Error, Messages);
    }
  );
}

void URedwoodClientChatSubsystem::GetUnreadSummary(
  FRedwoodChatUnreadOutputDelegate OnOutput
) {
  if (!IsConnected(ERedwoodConnection::Director)) {
    OnOutput.ExecuteIfBound(TEXT("Not connected to the Director."), {});
    return;
  }

  // Unread state lives on whichever connection owns the channel, so a full
  // picture means asking both and merging. The realm half is skipped when the
  // player is not in one, which is correct rather than an error: they have no
  // character, so nothing there is addressed to them.
  TSharedPtr<TArray<FRedwoodChatUnreadChannel>> Merged =
    MakeShared<TArray<FRedwoodChatUnreadChannel>>();

  const bool bAskRealm = IsConnected(ERedwoodConnection::Realm);

  auto Collect = [](const TSharedPtr<FJsonObject> &Object,
                    TArray<FRedwoodChatUnreadChannel> &Out) {
    const TArray<TSharedPtr<FJsonValue>> *Values;
    if (!Object.IsValid() ||
        !Object->TryGetArrayField(TEXT("channels"), Values)) {
      return;
    }

    for (const TSharedPtr<FJsonValue> &Value : *Values) {
      const TSharedPtr<FJsonObject> Entry = Value->AsObject();
      if (!Entry.IsValid()) {
        continue;
      }

      FRedwoodChatUnreadChannel Channel;
      FString ChannelTypeString;
      Entry->TryGetStringField(TEXT("channelType"), ChannelTypeString);
      Entry->TryGetStringField(TEXT("channelKey"), Channel.Room.RedwoodId);
      Channel.Room.Type = ParseRoomType(ChannelTypeString);
      Channel.Room.CompleteRoomId = FString::Printf(
        TEXT("%s|%s"), *ChannelTypeString, *Channel.Room.RedwoodId
      );

      Entry->TryGetStringField(TEXT("displayName"), Channel.DisplayName);
      Entry->TryGetNumberField(TEXT("unreadCount"), Channel.UnreadCount);

      const TSharedPtr<FJsonObject> *Oldest;
      if (Entry->TryGetObjectField(TEXT("oldestUnread"), Oldest)) {
        (*Oldest)->TryGetStringField(
          TEXT("messageId"), Channel.OldestUnreadMessageId
        );
        (*Oldest)->TryGetStringField(TEXT("body"), Channel.OldestUnreadBody);
      }

      Out.Add(Channel);
    }
  };

  Client->SendRequest(
    ERedwoodConnection::Director,
    TEXT("chat:unread-summary"),
    MakeRequest(),
    [this, Merged, bAskRealm, Collect, OnOutput](const FRedwoodAnswer &Answer) {
      Collect(Answer.Object, *Merged);

      if (!bAskRealm || !Client.IsValid()) {
        OnOutput.ExecuteIfBound(Answer.Error, *Merged);
        return;
      }

      const FString DirectorError = Answer.Error;
      Client->SendRequest(
        ERedwoodConnection::Realm,
        TEXT("chat:unread-summary"),
        MakeRequest(),
        [Merged, Collect, DirectorError, OnOutput](
          const FRedwoodAnswer &RealmAnswer
        ) {
          Collect(RealmAnswer.Object, *Merged);
          OnOutput.ExecuteIfBound(
            DirectorError.IsEmpty() ? RealmAnswer.Error : DirectorError, *Merged
          );
        }
      );
    }
  );
}

void URedwoodClientChatSubsystem::MarkRead(
  ERedwoodChatRoomType Type, FString Id, FString UpToMessageId
) {
  const bool bCharacterSpace = Type == ERedwoodChatRoomType::Custom
    ? CustomRoomUsesCharacter.FindRef(Id)
    : IsCharacterSpace(Type);

  const ERedwoodConnection Connection = ConnectionFor(Type, bCharacterSpace);
  if (!IsConnected(Connection)) {
    return;
  }

  TSharedPtr<FJsonObject> Payload = MakeRequest();
  Payload->SetStringField(TEXT("channelType"), SerializeRoomType(Type));
  Payload->SetStringField(TEXT("channelKey"), Id);
  Payload->SetStringField(TEXT("upToMessageId"), UpToMessageId);

  Client->GetConnection(Connection)->Emit(TEXT("chat:mark-read"), Payload);
}
