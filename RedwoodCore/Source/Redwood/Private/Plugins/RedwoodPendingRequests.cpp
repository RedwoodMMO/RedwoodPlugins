// Copyright Incanta Games. All Rights Reserved.

#include "Plugins/RedwoodPendingRequests.h"

uint64 FRedwoodPendingRequests::Add(
  ERedwoodPluginHost Host, double Deadline, FCallback Callback
) {
  LastId++;
  Pending.Add(LastId, FPending{Host, Deadline, MoveTemp(Callback)});
  return LastId;
}

void FRedwoodPendingRequests::Answer(
  uint64 Id, const FRedwoodPluginResult &Result
) {
  FPending Request;
  if (Pending.RemoveAndCopyValue(Id, Request) && Request.Callback) {
    Request.Callback(Result);
  }
}

void FRedwoodPendingRequests::ConnectionLost(ERedwoodPluginHost Host) {
  End(
    [Host](const FPending &Request) { return Request.Host == Host; },
    TEXT("The connection was lost before the answer came")
  );
}

void FRedwoodPendingRequests::Expire(double Now) {
  End(
    [Now](const FPending &Request) { return Request.Deadline <= Now; },
    TEXT("No answer in time")
  );
}

void FRedwoodPendingRequests::Reset() {
  Pending.Reset();
}

bool FRedwoodPendingRequests::HasAny(ERedwoodPluginHost Host) const {
  for (const TPair<uint64, FPending> &Pair : Pending) {
    if (Pair.Value.Host == Host) {
      return true;
    }
  }
  return false;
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
    Answer(
      Id, FRedwoodPluginResult::Failure(RedwoodPluginErrors::Timeout, Error)
    );
  }
}
