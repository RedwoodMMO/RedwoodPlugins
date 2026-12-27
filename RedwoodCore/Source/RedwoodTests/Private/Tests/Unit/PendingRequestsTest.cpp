// Copyright Incanta Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "RedwoodCommonGameSubsystem.h"
#include "RedwoodPendingRequests.h"
#include "RedwoodRequests.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FPendingRequestsTest,
  "Redwood.Unit.PendingRequests",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

bool FPendingRequestsTest::RunTest(const FString &Parameters) {
  FRedwoodPendingRequests Pending;
  TArray<FString> Ended;
  const auto Describe = [](const TCHAR *Name, const FRedwoodAnswer &Answer) {
    const TCHAR *Status = Answer.Status == ERedwoodAnswerStatus::Answered
      ? TEXT("ok")
      : Answer.Status == ERedwoodAnswerStatus::NotSent ? TEXT("not sent")
      : Answer.Error == RedwoodRequestErrors::NoAnswer ? TEXT("time")
                                                       : TEXT("lost");
    return FString(Name) + TEXT(":") + Status;
  };
  // Two sockets, each on its first connection
  const int32 Sockets[2] = {0, 0};
  const FRedwoodConnectionId Director{&Sockets[0], 1};
  const FRedwoodConnectionId Realm{&Sockets[1], 1};
  const auto Add = [&](
                     const TCHAR *Name,
                     const FRedwoodConnectionId &Connection,
                     float Timeout,
                     bool bSent = true
                   ) {
    const uint64 Id = Pending.Add(
      Connection,
      Timeout,
      [&Ended, &Describe, Name](const FRedwoodAnswer &Answer) {
        Ended.Add(Describe(Name, Answer));
      }
    );
    if (bSent) {
      Pending.MarkSent(Id);
    }
    return Id;
  };
  const auto Took = [&](const TCHAR *What, const TArray<FString> &Expected) {
    TestEqual(What, Ended, Expected);
    Ended.Reset();
  };
  const auto Pass = [&](double Seconds) {
    while (Seconds > 0) {
      Pending.Tick(FMath::Min(Seconds, 0.25), [](const FRedwoodConnectionId &) {
        return true;
      });
      Seconds -= 0.25;
    }
  };
  const FRedwoodAnswer Ok;

  const uint64 A = Add(TEXT("a"), Director, 10);
  Pending.Answer(A, Ok);
  Pending.Answer(A, Ok);
  Pending.ConnectionLost(Director.Socket);
  Took(TEXT("An answer ends a request once"), {TEXT("a:ok")});

  Add(TEXT("b"), Director, 10);
  const uint64 C = Add(TEXT("c"), Realm, 10);
  Add(TEXT("d"), Director, 10);
  Add(TEXT("e"), Director, 10, false);
  Pending.ConnectionLost(Director.Socket);
  Took(
    TEXT("A lost connection ends its own requests, in order"),
    {TEXT("b:lost"), TEXT("d:lost"), TEXT("e:not sent")}
  );
  TestTrue(TEXT("The realm's request still waits"), Pending.Has(C));

  Add(TEXT("f"), Realm, 5);
  const uint64 Unlimited = Add(TEXT("g"), Realm, 0);
  Pass(4.75);
  Took(TEXT("Not before its time"), {});
  Pass(0.25);
  Took(TEXT("Only the one whose time is up"), {TEXT("f:time")});
  Pending.Answer(C, Ok);
  Took(TEXT("The other still gets its answer"), {TEXT("c:ok")});
  Pass(1000);
  Took(TEXT("No limit"), {});
  Pending.Answer(Unlimited, Ok);
  Took(TEXT("Answered at last"), {TEXT("g:ok")});

  // A map that loads for a minute is one frame.
  const uint64 H = Add(TEXT("h"), Director, 5);
  Pending.Tick(60, [](const FRedwoodConnectionId &) { return true; });
  Took(TEXT("A long frame doesn't use up the time"), {});
  Pending.Answer(H, Ok);
  Took(TEXT("The answer from meanwhile counts"), {TEXT("h:ok")});

  // The director has reconnected between two frames.
  const auto OnSecond = [&](const FRedwoodConnectionId &Connection) {
    return Connection.Socket != Director.Socket || Connection.Number == 2;
  };
  const uint64 I = Add(TEXT("i"), Director, 10);
  Add(TEXT("j"), Director, 10);
  Add(TEXT("k"), {Director.Socket, 2}, 10);
  Pending.Tick(0.1, OnSecond);
  Took(TEXT("Its answer may be about to be handled"), {});
  Pending.Answer(I, Ok);
  Pending.Tick(0.1, OnSecond);
  Took(
    TEXT("Only requests on the old connection are lost"),
    {TEXT("i:ok"), TEXT("j:lost")}
  );
  Pending.EndAll();
  Took(TEXT("All end"), {TEXT("k:lost")});

  // A callback that makes a new request, and one that ends another.
  uint64 M = 0;
  Pending.Add(Director, 10, [&](const FRedwoodAnswer &) {
    Ended.Add(TEXT("l"));
    Add(TEXT("n"), Director, 10);
    Pending.Answer(M, Ok);
  });
  M = Add(TEXT("m"), Director, 10);
  Pending.ConnectionLost(Director.Socket);
  Took(TEXT("Callbacks can change the list"), {TEXT("l"), TEXT("m:ok")});

  Pending.Reset();
  Pass(100);
  Took(TEXT("A reset tells nobody"), {});

  const TSharedRef<FRedwoodRequests> Requests = MakeShared<FRedwoodRequests>();
  Requests->Send(nullptr, FRedwoodRequest(), [&](const FRedwoodAnswer &Answer) {
    Ended.Add(Describe(TEXT("o"), Answer));
  });
  Took(TEXT("Ends at once without a socket"), {TEXT("o:not sent")});
  // Games can tell an answer that never came from a refusal.
  for (const TCHAR *Error :
       {RedwoodRequestErrors::ConnectionLost, RedwoodRequestErrors::NoAnswer}) {
    TestTrue(Error, URedwoodCommonGameSubsystem::IsUnansweredError(Error));
  }
  for (const TCHAR *Error : {TEXT(""), TEXT("Not connected to Realm.")}) {
    TestFalse(Error, URedwoodCommonGameSubsystem::IsUnansweredError(Error));
  }

  return true;
}
