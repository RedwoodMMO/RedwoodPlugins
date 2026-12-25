// Copyright Incanta Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Plugins/RedwoodPendingRequests.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FPendingRequestsTest,
  "Redwood.Unit.Plugins.PendingRequests",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

bool FPendingRequestsTest::RunTest(const FString &Parameters) {
  FRedwoodPendingRequests Pending;
  TArray<FString> Ended;
  const auto Add =
    [&](const TCHAR *Name, ERedwoodPluginHost Host, double Deadline) {
      return Pending.Add(
        Host,
        Deadline,
        [&Ended, Name](const FRedwoodPluginResult &Result) {
          Ended.Add(
            FString(Name) + TEXT(":") +
            (Result.bSuccess ? TEXT("ok") : *Result.ErrorCode)
          );
        }
      );
    };
  const auto Took = [&](const TCHAR *What, const TArray<FString> &Expected) {
    TestEqual(What, Ended, Expected);
    Ended.Reset();
  };
  FRedwoodPluginResult Ok;
  Ok.bSuccess = true;
  constexpr ERedwoodPluginHost Director = ERedwoodPluginHost::Director;
  constexpr ERedwoodPluginHost Realm = ERedwoodPluginHost::Realm;

  const uint64 A = Add(TEXT("a"), Director, 10);
  Pending.Answer(A, Ok);
  Pending.Answer(A, Ok);
  Pending.ConnectionLost(Director);
  Took(TEXT("An answer ends a request once"), {TEXT("a:ok")});

  Add(TEXT("b"), Director, 10);
  const uint64 C = Add(TEXT("c"), Realm, 10);
  Add(TEXT("d"), Director, 10);
  Pending.ConnectionLost(Director);
  Took(
    TEXT("A lost connection ends its own requests, in order"),
    {TEXT("b:timeout"), TEXT("d:timeout")}
  );
  TestFalse(TEXT("None on the director"), Pending.HasAny(Director));
  TestTrue(TEXT("One on the realm"), Pending.HasAny(Realm));

  Add(TEXT("e"), Realm, 5);
  Pending.Expire(4.9);
  Took(TEXT("Not before its time"), {});
  Pending.Expire(5);
  Took(TEXT("Only the one whose time is up"), {TEXT("e:timeout")});
  Pending.Answer(C, Ok);
  Took(TEXT("The other still gets its answer"), {TEXT("c:ok")});

  // A callback that makes a new request, and one that ends another.
  uint64 G = 0;
  Pending.Add(Director, 10, [&](const FRedwoodPluginResult &) {
    Ended.Add(TEXT("f"));
    Add(TEXT("h"), Director, 10);
    Pending.Answer(G, Ok);
  });
  G = Add(TEXT("g"), Director, 10);
  Pending.ConnectionLost(Director);
  Took(TEXT("Callbacks can change the list"), {TEXT("f"), TEXT("g:ok")});
  TestTrue(TEXT("The new request waits"), Pending.HasAny(Director));

  Pending.Reset();
  Pending.Expire(100);
  Took(TEXT("A reset tells nobody"), {});
  return true;
}
