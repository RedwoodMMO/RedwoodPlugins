// Copyright Incanta Games. All Rights Reserved.

// Requests and queues that lose their answer or connection (see
// ClientFaultTest.h for what these tests need).

#include "ClientFaultTest.h"

using namespace RedwoodFaultTest;

namespace {

  constexpr const TCHAR *Lost =
    TEXT("The connection was lost before the answer came.");
  constexpr const TCHAR *NoAnswer = TEXT("No answer in time.");

  void ExpectAnswer(
    const TSharedRef<FFaultTest> &Test,
    const TCHAR *What,
    const FString &Expected,
    FStart Start
  ) {
    Step(Test, What, 12, MoveTemp(Start), [Expected](FFaultTest &T) {
      if (T.Answers.Num() == 0) {
        return false;
      }
      T.Test->TestEqual(TEXT("The answer"), T.Answers[0], Expected);
      return true;
    });
  }

  // The player stays queued, because nobody else wants this game mode.
  void JoinQueue(FFaultTest &T) {
    T.Redwood->JoinMatchmaking(
      TEXT("nobody"), {TEXT("nowhere")}, T.OnTicketing()
    );
  }

  TSharedRef<FFaultTest> BeginQueue(FAutomationTestBase *InTest) {
    const TSharedRef<FFaultTest> Test = Begin(InTest, true, true);
    SelectCharacter(Test);
    return Test;
  }

  // Tells the client that the realm has these regions, and not its real ones.
  void SendRegions(FFaultTest &T, const TMap<FString, FString> &PingUrls) {
    TArray<TSharedPtr<FJsonValue>> Regions;
    for (const TPair<FString, FString> &Pair : PingUrls) {
      const TSharedPtr<FJsonObject> Region = MakeShared<FJsonObject>();
      Region->SetStringField(TEXT("name"), Pair.Key);
      Region->SetStringField(TEXT("ping"), Pair.Value);
      Regions.Add(MakeShared<FJsonValueObject>(Region));
    }
    const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetArrayField(TEXT("regions"), Regions);
    T.Send(TEXT("realm"), TEXT("realm:regions"), Data);
  }

  void TestMatchmaking(
    FAutomationTestBase *InTest,
    const TMap<FString, FString> &PingUrls,
    const FString &ExpectedRegions
  ) {
    const TSharedRef<FFaultTest> Test = BeginQueue(InTest);
    Step(
      Test,
      TEXT("join matchmaking"),
      20,
      [PingUrls](FFaultTest &T) {
        SendRegions(T, PingUrls);
        // Once the client has the region, before it has pinged it
        TSharedRef<FFaultTest> This = T.AsShared();
        T.Redwood->GetRealmConnection()->OnEvent(
          TEXT("test:join"),
          [This](const FString &, const TSharedPtr<FJsonValue> &) {
            This->Redwood->JoinMatchmaking(
              TEXT("nobody"), {TEXT("here"), TEXT("there")}, This->OnTicketing()
            );
          },
          TEXT("/"),
          ESIOThreadOverrideOption::USE_GAME_THREAD
        );
        T.Send(TEXT("realm"), TEXT("test:join"), MakeShared<FJsonObject>());
      },
      Succeeded
    );
    Step(
      Test,
      TEXT("ask what was sent"),
      5,
      [](FFaultTest &T) { T.AskForStats(); },
      [](FFaultTest &T) { return T.Stats.IsValid(); }
    );
    Check(Test, [ExpectedRegions](FFaultTest &T) {
      const TSharedPtr<FJsonObject> Join =
        T.Stats->GetObjectField(TEXT("latest"))
          ->GetObjectField(TEXT("realm:ticketing:join:matchmaking"));
      TArray<FString> Regions;
      for (const TSharedPtr<FJsonValue> &Region :
           Join->GetObjectField(TEXT("data"))->GetArrayField(TEXT("regions"))) {
        Regions.Add(Region->AsObject()->GetStringField(TEXT("name")));
      }
      T.Test->TestEqual(
        TEXT("Regions"), FString::Join(Regions, TEXT(",")), ExpectedRegions
      );
    });
    End(Test);
  }

} // namespace

FAULT_TEST(FRequestsDropTest, "Requests.Drop");
bool FRequestsDropTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, true);
  ExpectAnswer(
    Test,
    TEXT("hear that the director dropped"),
    Lost,
    [](FFaultTest &T) {
      T.Fault(TEXT("director:friends:remove"), TEXT("drop"));
      T.Redwood->RemoveFriend(TEXT("somebody"), T.OnError());
    }
  );
  End(Test);
  return true;
}

FAULT_TEST(FRequestsSilentTest, "Requests.Silent");
bool FRequestsSilentTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, true);
  ExpectAnswer(
    Test,
    TEXT("hear that the realm didn't answer"),
    NoAnswer,
    [](FFaultTest &T) {
      T.Fault(TEXT("realm:characters:list"), TEXT("swallow"));
      TSharedRef<FFaultTest> This = T.AsShared();
      T.Redwood->ListCharacters(
        FRedwoodListCharactersOutputDelegate::CreateLambda(
          [This](FRedwoodListCharactersOutput Output) {
            This->AddAnswer(Output.Error);
          }
        )
      );
    }
  );
  End(Test);
  return true;
}

// Waits for as long as the server takes to start.
FAULT_TEST(FRequestsServerStartTest, "Requests.ServerStart");
bool FRequestsServerStartTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, true);
  Step(
    Test,
    TEXT("ask for a server"),
    5,
    [](FFaultTest &T) {
      T.Fault(TEXT("realm:servers:create-proxy"), TEXT("swallow"));
      TSharedRef<FFaultTest> This = T.AsShared();
      T.Redwood->CreateProxy(
        false,
        FRedwoodCreateProxyInput(),
        FRedwoodCreateProxyOutputDelegate::CreateLambda(
          [This](FRedwoodCreateProxyOutput Output) {
            This->AddAnswer(Output.Error);
          }
        )
      );
    },
    [](FFaultTest &) { return true; }
  );
  Wait(Test, 5);
  Check(Test, [](FFaultTest &T) {
    T.Test->TestEqual(TEXT("Still waiting"), T.Answers.Num(), 0);
  });
  ExpectAnswer(
    Test,
    TEXT("hear that the realm dropped"),
    Lost,
    [](FFaultTest &T) { T.Drop(TEXT("realm")); }
  );
  End(Test);
  return true;
}

FAULT_TEST(FRequestsBanGuildTest, "Requests.BanGuild");
bool FRequestsBanGuildTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, false);
  Step(
    Test,
    TEXT("ask to ban a guild from an alliance"),
    10,
    [](FFaultTest &T) {
      T.Redwood->BanGuildFromAlliance(
        TEXT("alliance"), TEXT("guild"), T.OnError()
      );
    },
    [](FFaultTest &T) {
      if (T.Answers.Num() == 0) {
        return false;
      }
      // There is no such alliance, but the request itself has to be right.
      T.Test->TestFalse(
        T.Answers[0], T.Answers[0].Contains(TEXT("required field"))
      );
      return true;
    }
  );
  End(Test);
  return true;
}

// The backend takes players out of the queue when their connection drops.
FAULT_TEST(FQueueLostTest, "Queue.Lost");
bool FQueueLostTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = BeginQueue(this);
  Step(Test, TEXT("join a queue"), 10, JoinQueue, Succeeded);
  ExpectAnswer(
    Test,
    TEXT("hear that the queue is over"),
    FString(TEXT("over: ")) + Lost,
    [](FFaultTest &T) { T.Drop(TEXT("realm")); }
  );
  Step(Test, TEXT("reconnect"), 20, nullptr, [](FFaultTest &T) {
    return T.Events->RealmBack > 0;
  });
  Step(Test, TEXT("join again"), 10, JoinQueue, Succeeded);
  End(Test);
  return true;
}

FAULT_TEST(FQueueJoinLostTest, "Queue.JoinLost");
bool FQueueJoinLostTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = BeginQueue(this);
  ExpectAnswer(
    Test,
    TEXT("hear that the queue is over"),
    FString(TEXT("over: ")) + Lost,
    [](FFaultTest &T) {
      T.Fault(TEXT("realm:ticketing:join:matchmaking"), TEXT("drop"));
      JoinQueue(T);
    }
  );
  Wait(Test, 1);
  Check(Test, [](FFaultTest &T) {
    T.Test->TestEqual(TEXT("Told once"), T.Answers.Num(), 0);
  });
  End(Test);
  return true;
}

// The player was told that joining failed, so they mustn't end up in a match.
FAULT_TEST(FQueueJoinSilentTest, "Queue.JoinSilent");
bool FQueueJoinSilentTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = BeginQueue(this);
  ExpectAnswer(
    Test,
    TEXT("hear that joining failed"),
    NoAnswer,
    [](FFaultTest &T) {
      T.Fault(TEXT("realm:ticketing:join:matchmaking"), TEXT("swallow"));
      JoinQueue(T);
    }
  );
  Step(
    Test,
    TEXT("leave the queue"),
    5,
    [](FFaultTest &T) { T.AskForStats(); },
    [](FFaultTest &T) {
      if (T.CountRequests(TEXT("realm:ticketing:leave")) > 0) {
        return true;
      }
      if (T.Stats.IsValid()) {
        T.AskForStats();
      }
      return false;
    }
  );
  End(Test);
  return true;
}

// A player who left the queue doesn't hear about it any more.
FAULT_TEST(FQueueLeftTest, "Queue.Left");
bool FQueueLeftTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = BeginQueue(this);
  Step(Test, TEXT("join a queue"), 10, JoinQueue, Succeeded);
  Step(
    Test,
    TEXT("leave it"),
    10,
    [](FFaultTest &T) { T.Redwood->LeaveTicketing(T.OnError()); },
    Succeeded
  );
  Step(
    Test,
    TEXT("reconnect"),
    20,
    [](FFaultTest &T) { T.Drop(TEXT("realm")); },
    [](FFaultTest &T) {
      T.Test->TestEqual(TEXT("Not told"), T.Answers.Num(), 0);
      return T.Events->RealmBack > 0;
    }
  );
  End(Test);
  return true;
}

// The first pings to the regions come back after the player joined.
FAULT_TEST(FQueuePingsTest, "Queue.Pings");
bool FQueuePingsTest::RunTest(const FString &) {
  TestMatchmaking(
    this,
    {{TEXT("here"), TEXT("127.0.0.1")}, {TEXT("there"), TEXT("127.0.0.2")}},
    TEXT("here,there")
  );
  return true;
}

// Only one region answers the pings.
FAULT_TEST(FQueueOnePingTest, "Queue.OnePing");
bool FQueueOnePingTest::RunTest(const FString &) {
  TestMatchmaking(
    this,
    {{TEXT("here"), TEXT("127.0.0.1")}, {TEXT("there"), TEXT("nowhere.invalid")}
    },
    TEXT("here")
  );
  return true;
}

// No region answers the pings, so the backend has to choose without them.
FAULT_TEST(FQueueNoPingsTest, "Queue.NoPings");
bool FQueueNoPingsTest::RunTest(const FString &) {
  TestMatchmaking(
    this,
    {{TEXT("here"), TEXT("ws://127.0.0.1:1")},
     {TEXT("there"), TEXT("ws://127.0.0.1:2")}},
    TEXT("here,there")
  );
  return true;
}

FAULT_TEST(FQueueNoRealmTest, "Queue.NoRealm");
bool FQueueNoRealmTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, false);
  ExpectAnswer(
    Test,
    TEXT("hear that there is no realm"),
    TEXT("Not connected to Realm."),
    [](FFaultTest &T) {
      T.Redwood->SetSelectedCharacter(TEXT("somebody"));
      T.Redwood->JoinQueue(
        TEXT("server"), TEXT("zone"), false, false, T.OnTicketing()
      );
    }
  );
  End(Test);
  return true;
}
