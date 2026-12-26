// Copyright Incanta Games. All Rights Reserved.

#include "RedwoodRequests.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "SocketIONative.h"

namespace {

  FRedwoodAnswer ReadAnswer(const TArray<TSharedPtr<FJsonValue>> &Response) {
    const TSharedPtr<FJsonObject> *Object = nullptr;
    if (Response.Num() == 0 || !Response[0].IsValid() ||
        !Response[0]->TryGetObject(Object) || !Object || !Object->IsValid()) {
      return FRedwoodAnswer::Failure(
        ERedwoodAnswerStatus::Invalid, RedwoodRequestErrors::Invalid
      );
    }
    FRedwoodAnswer Answer;
    Answer.Object = *Object;
    Answer.Object->TryGetStringField(TEXT("error"), Answer.Error);
    return Answer;
  }

} // namespace

FRedwoodRequests::FRedwoodRequests() {
  LastTickSeconds = FPlatformTime::Seconds();
  TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
    FTickerDelegate::CreateRaw(this, &FRedwoodRequests::HandleTick)
  );
}

FRedwoodRequests::~FRedwoodRequests() {
  FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
}

void FRedwoodRequests::Send(
  const TSharedPtr<FSocketIONative> &Socket,
  FRedwoodRequest Request,
  FRedwoodPendingRequests::FCallback Callback
) {
  // The number is read first: if the socket reconnects in between, the request
  // counts as lost, and not as one that waits for an answer.
  const FRedwoodConnectionId Connection{
    Socket.Get(), Socket.IsValid() ? Socket->ConnectionNumber.load() : 0
  };
  if (!Socket.IsValid() || !Socket->bIsConnected) {
    if (Callback) {
      Callback(FRedwoodAnswer::Failure(
        ERedwoodAnswerStatus::NotSent, RedwoodRequestErrors::NotConnected
      ));
    }
    return;
  }

  Sockets.Add(Connection.Socket, Socket);
  const uint64 Id =
    Pending.Add(Connection, Request.TimeoutSeconds, MoveTemp(Callback));

  TWeakPtr<FRedwoodRequests> WeakRequests = AsShared();
  auto OnResponse = [WeakRequests, Id, OnAnswer = MoveTemp(Request.OnAnswer)](
                      const TArray<TSharedPtr<FJsonValue>> &Response
                    ) {
    const TSharedPtr<FRedwoodRequests> This = WeakRequests.Pin();
    if (!This.IsValid()) {
      return;
    }
    const FRedwoodAnswer Answer = ReadAnswer(Response);
    if (OnAnswer) {
      OnAnswer(Answer);
    }
    This->Pending.Answer(Id, Answer);
  };
  auto DoSend = [Socket,
                 Event = MoveTemp(Request.Event),
                 Message = MoveTemp(Request.Message),
                 OnResponse = MoveTemp(OnResponse)]() {
    Socket->Emit(Event, Message, OnResponse);
  };

  if (Request.bHold) {
    Held.Add({Id, MoveTemp(DoSend)});
  } else {
    Pending.MarkSent(Id);
    DoSend();
  }
}

void FRedwoodRequests::SendHeld() {
  const TArray<FHeldRequest> Requests = MoveTemp(Held);
  Held.Reset();
  for (const FHeldRequest &Request : Requests) {
    // Not the ones that ended meanwhile: the player was told they failed.
    if (Pending.Has(Request.Id)) {
      Pending.MarkSent(Request.Id);
      Request.Send();
    }
  }
}

void FRedwoodRequests::ConnectionLost(const TSharedPtr<FSocketIONative> &Socket
) {
  if (Socket.IsValid()) {
    Pending.ConnectionLost(Socket.Get());
  }
}

void FRedwoodRequests::EndAll() {
  Pending.EndAll();
}

void FRedwoodRequests::Stop() {
  Pending.Reset();
  Held.Reset();
  Sockets.Reset();
}

bool FRedwoodRequests::HandleTick(float DeltaTime) {
  // A callback can let go of the last reference to this.
  const TSharedRef<FRedwoodRequests> KeepAlive = AsShared();

  // Not `DeltaTime`, which can be a fixed step instead of the real time.
  const double Now = FPlatformTime::Seconds();
  const double DeltaSeconds = Now - LastTickSeconds;
  LastTickSeconds = Now;

  Pending.Tick(DeltaSeconds, [this](const FRedwoodConnectionId &Connection) {
    const TWeakPtr<FSocketIONative> *Found = Sockets.Find(Connection.Socket);
    const TSharedPtr<FSocketIONative> Socket = Found ? Found->Pin() : nullptr;
    return Socket.IsValid() && Socket->bIsConnected &&
      Socket->ConnectionNumber.load() == Connection.Number;
  });

  Held.RemoveAll([this](const FHeldRequest &Request) {
    return !Pending.Has(Request.Id);
  });
  for (auto It = Sockets.CreateIterator(); It; ++It) {
    if (!It.Value().IsValid()) {
      It.RemoveCurrent();
    }
  }
  return true;
}
