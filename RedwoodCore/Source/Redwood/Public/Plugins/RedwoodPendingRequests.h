// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Types/RedwoodTypesPlugins.h"

/**
 * Requests that wait for an answer over a connection.
 *
 * The socket library never reports that an answer can't come any more: when the
 * connection drops, it keeps the callback and doesn't call it. This makes sure
 * that every request ends, once: with its answer, when the connection is lost,
 * or when its time is up.
 */
class REDWOOD_API FRedwoodPendingRequests {
public:
  typedef TFunction<void(const FRedwoodPluginResult &)> FCallback;

  // `Now` and `Deadline` are on the same clock, in seconds.
  uint64 Add(ERedwoodPluginHost Host, double Deadline, FCallback Callback);

  // Ignored when the request has ended already.
  void Answer(uint64 Id, const FRedwoodPluginResult &Result);

  // Ends every request that waits on a connection: it may have been handled.
  void ConnectionLost(ERedwoodPluginHost Host);

  // Ends the requests whose time is up.
  void Expire(double Now);

  // Forgets every request without telling anyone (for shutting down).
  void Reset();

  // Whether the request is still waiting.
  bool Has(uint64 Id) const {
    return Pending.Contains(Id);
  }

  bool HasAny(ERedwoodPluginHost Host) const;

private:
  struct FPending {
    ERedwoodPluginHost Host;
    double Deadline;
    FCallback Callback;
  };

  // Ends the requests that match, oldest first.
  void End(TFunctionRef<bool(const FPending &)> Matches, const TCHAR *Error);

  uint64 LastId = 0;
  TMap<uint64, FPending> Pending;
};
