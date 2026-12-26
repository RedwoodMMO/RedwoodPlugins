// Copyright Incanta Games. All Rights Reserved.

#include "RedwoodPendingRequests.h"

#include "Dom/JsonObject.h"

namespace {

  // The most time that counts for one frame. Loading a map can take longer than
  // a request may wait, and the answers that came meanwhile are only handled
  // after it.
  constexpr double MaxFrameSeconds = 0.5;

} // namespace

uint64 FRedwoodPendingRequests::Add(
  const FRedwoodConnectionId &Connection,
  float TimeoutSeconds,
  FCallback Callback
) {
  LastId++;
  FPending &Request = Pending.Add(LastId);
  Request.Connection = Connection;
  Request.SecondsLeft = TimeoutSeconds > 0 ? TimeoutSeconds : -1;
  Request.Callback = MoveTemp(Callback);
  return LastId;
}

void FRedwoodPendingRequests::MarkSent(uint64 Id) {
  if (FPending *Request = Pending.Find(Id)) {
    Request->bSent = true;
  }
}

void FRedwoodPendingRequests::Answer(uint64 Id, const FRedwoodAnswer &Answer) {
  FPending Request;
  if (Pending.RemoveAndCopyValue(Id, Request) && Request.Callback) {
    Request.Callback(Answer);
  }
}

void FRedwoodPendingRequests::ConnectionLost(const void *Socket) {
  End(
    [Socket](const FPending &Request) {
      return Request.Connection.Socket == Socket;
    },
    RedwoodRequestErrors::ConnectionLost
  );
}

void FRedwoodPendingRequests::EndAll() {
  End(
    [](const FPending &) { return true; }, RedwoodRequestErrors::ConnectionLost
  );
}

void FRedwoodPendingRequests::Tick(
  double DeltaSeconds,
  TFunctionRef<bool(const FRedwoodConnectionId &)> IsCurrent
) {
  // A request ends one frame after its connection was seen to be gone, because
  // its answer may have come just before and be about to be handled.
  End(
    [](const FPending &Request) { return Request.bLost; },
    RedwoodRequestErrors::ConnectionLost
  );
  const double Seconds = FMath::Clamp(DeltaSeconds, 0.0, MaxFrameSeconds);
  for (TPair<uint64, FPending> &Pair : Pending) {
    FPending &Request = Pair.Value;
    Request.bLost = !IsCurrent(Request.Connection);
    if (Request.SecondsLeft >= 0) {
      Request.SecondsLeft = FMath::Max(0.0, Request.SecondsLeft - Seconds);
    }
  }
  End(
    [](const FPending &Request) { return Request.SecondsLeft == 0; },
    RedwoodRequestErrors::NoAnswer
  );
}

void FRedwoodPendingRequests::Reset() {
  Pending.Reset();
}

void FRedwoodPendingRequests::End(
  TFunctionRef<bool(const FPending &)> Matches, const TCHAR *Error
) {
  TArray<uint64> Ids;
  for (const TPair<uint64, FPending> &Pair : Pending) {
    if (Matches(Pair.Value)) {
      Ids.Add(Pair.Key);
    }
  }
  Ids.Sort();
  // One by one, because a callback can make new requests or end others.
  for (const uint64 Id : Ids) {
    if (const FPending *Request = Pending.Find(Id)) {
      const ERedwoodAnswerStatus Status = Request->bSent
        ? ERedwoodAnswerStatus::Unanswered
        : ERedwoodAnswerStatus::NotSent;
      Answer(Id, FRedwoodAnswer::Failure(Status, Error));
    }
  }
}
