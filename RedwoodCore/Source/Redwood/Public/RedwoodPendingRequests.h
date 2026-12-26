// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;

// How a request to the backend ended.
enum class ERedwoodAnswerStatus : uint8 {
  // The backend answered, maybe with an error.
  Answered,
  // Nothing was sent, so trying again is safe.
  NotSent,
  // No answer came. The backend may have done what was asked.
  Unanswered,
  // The backend answered, but not with a JSON object.
  Invalid
};

// The errors the SDK itself gives to requests.
namespace RedwoodRequestErrors {
  inline const TCHAR *const NotConnected = TEXT("Not connected.");
  inline const TCHAR *const ConnectionLost =
    TEXT("The connection was lost before the answer came.");
  inline const TCHAR *const NoAnswer = TEXT("No answer in time.");
  inline const TCHAR *const Invalid =
    TEXT("The backend's answer can't be read.");
}

struct REDWOOD_API FRedwoodAnswer {
  ERedwoodAnswerStatus Status = ERedwoodAnswerStatus::Answered;

  // Empty when the backend did what was asked; for people
  FString Error;

  // What the backend answered. Null unless Status is Answered.
  TSharedPtr<FJsonObject> Object;

  static FRedwoodAnswer Failure(
    ERedwoodAnswerStatus InStatus, const FString &InError
  ) {
    FRedwoodAnswer Answer;
    Answer.Status = InStatus;
    Answer.Error = InError;
    return Answer;
  }
};

// One connection of a socket, which gets a new number when it reconnects.
struct FRedwoodConnectionId {
  const void *Socket = nullptr;
  uint32 Number = 0;
};

/**
 * The list of requests that wait for an answer (see FRedwoodRequests, which
 * sends them).
 *
 * The socket library never reports that an answer can't come any more: when the
 * connection drops, it keeps the callback and doesn't call it. This makes sure
 * that every request ends, once: with its answer, when the connection is lost,
 * or when its time is up.
 */
class REDWOOD_API FRedwoodPendingRequests {
public:
  typedef TFunction<void(const FRedwoodAnswer &)> FCallback;

  // `TimeoutSeconds` of 0 waits for as long as the connection lasts.
  uint64 Add(
    const FRedwoodConnectionId &Connection,
    float TimeoutSeconds,
    FCallback Callback
  );

  // From here on, the backend may have done what was asked.
  void MarkSent(uint64 Id);

  // Ignored when the request has ended already.
  void Answer(uint64 Id, const FRedwoodAnswer &Answer);

  // Ends every request that waits on a socket.
  void ConnectionLost(const void *Socket);

  // Ends every request.
  void EndAll();

  // Call this every frame, with the time since the last one. It ends the
  // requests whose time is up, and the ones whose connection `IsCurrent` says
  // is gone.
  void Tick(
    double DeltaSeconds,
    TFunctionRef<bool(const FRedwoodConnectionId &)> IsCurrent
  );

  // Forgets every request without telling anyone (for shutting down).
  void Reset();

  // Whether the request is still waiting.
  bool Has(uint64 Id) const {
    return Pending.Contains(Id);
  }

private:
  struct FPending {
    FRedwoodConnectionId Connection;
    // How long it still waits, or less than 0 for no limit
    double SecondsLeft = -1;
    FCallback Callback;
    bool bSent = false;
    bool bLost = false;
  };

  // Ends the requests that match, oldest first.
  void End(TFunctionRef<bool(const FPending &)> Matches, const TCHAR *Error);

  uint64 LastId = 0;
  TMap<uint64, FPending> Pending;
};
