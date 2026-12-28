// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"

#include "RedwoodPendingRequests.h"

class FSocketIONative;

struct REDWOOD_API FRedwoodRequest {
  FString Event;
  TSharedPtr<FJsonObject> Message;

  // How long to wait for the answer, or 0 for as long as the connection lasts
  float TimeoutSeconds = 15.f;

  // Send it only with the next SendHeld(). It can end before that.
  bool bHold = false;

  // Runs for every answer from the backend, also for one that comes after the
  // request has ended, and before the request's own callback.
  FRedwoodPendingRequests::FCallback OnAnswer;
};

/**
 * Sends requests to the backend and makes sure that every one of them ends, on
 * the game thread: with the backend's answer, or with an error when the
 * connection is lost or no answer comes in time.
 */
class REDWOOD_API FRedwoodRequests : public TSharedFromThis<FRedwoodRequests> {
public:
  FRedwoodRequests();
  ~FRedwoodRequests();

  // `Callback` runs exactly once, at once when the socket isn't connected. Only
  // Stop() keeps it from running.
  void Send(
    const TSharedPtr<FSocketIONative> &Socket,
    FRedwoodRequest Request,
    FRedwoodPendingRequests::FCallback Callback
  );

  // Sends the requests that were held and haven't ended.
  void SendHeld();

  // Ends the requests on a socket now. A lost connection is also noticed
  // without this, a moment later.
  void ConnectionLost(const TSharedPtr<FSocketIONative> &Socket);

  // Ends every request now.
  void EndAll();

  // Forgets every request without telling anyone.
  void Stop();

  // How long the SDK waits before it repeats its own work: 2 seconds, 4, 8, and
  // then 15.
  static float GetRetrySeconds(int32 Attempt) {
    return FMath::Min(2.f * (1 << FMath::Clamp(Attempt, 0, 3)), 15.f);
  }

private:
  struct FHeldRequest {
    uint64 Id;
    TFunction<void()> Send;
  };

  bool HandleTick(float DeltaTime);

  FRedwoodPendingRequests Pending;
  TArray<FHeldRequest> Held;
  // The sockets that requests wait on, to look at their connections.
  TMap<const void *, TWeakPtr<FSocketIONative>> Sockets;

  // The core ticker, so that requests also end while the game is paused.
  FTSTicker::FDelegateHandle TickerHandle;
  double LastTickSeconds = 0;
};
