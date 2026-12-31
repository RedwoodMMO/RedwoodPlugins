// Copyright Incanta Games. All Rights Reserved.

// Losing connections while logging in and reconnecting (see ClientFaultTest.h
// for what these tests need).

#include "ClientFaultTest.h"
#include "Plugins/RedwoodClientPlugins.h"

using namespace RedwoodFaultTest;

// The connection drops on the login screen.
FAULT_TEST(FReconnectLoggedOutTest, "Reconnect.LoggedOut");
bool FReconnectLoggedOutTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, false, false);
  Step(
    Test,
    TEXT("reconnect without a login"),
    12,
    [](FFaultTest &T) {
      URedwoodSaveGame *Save = NewObject<URedwoodSaveGame>();
      Save->Username = TEXT("somebody");
      Save->AuthToken = TEXT("remembered");
      UGameplayStatics::SaveGameToSlot(Save, SaveSlot, 0);
      T.Drop(TEXT("director"));
    },
    [](FFaultTest &T) { return T.Events->DirectorBack + T.Events->Refused > 0; }
  );
  Check(Test, [](FFaultTest &T) {
    T.Test->TestEqual(TEXT("Nobody was refused"), T.Events->Refused, 0);
    T.Test->TestEqual(
      TEXT("The saved login stays"), T.SavedToken(), TEXT("remembered")
    );
  });
  End(Test);
  return true;
}

// The connection drops during a login.
FAULT_TEST(FReconnectLoginTest, "Reconnect.Login");
bool FReconnectLoginTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, false, false);
  Step(
    Test,
    TEXT("hear that the login wasn't answered"),
    10,
    [](FFaultTest &T) {
      T.Fault(TEXT("player:login:username"), TEXT("drop"));
      T.Login(true);
    },
    Answered
  );
  Step(Test, TEXT("reconnect"), 12, nullptr, [](FFaultTest &T) {
    return T.Events->DirectorBack > 0;
  });
  Step(
    Test,
    TEXT("log in again"),
    10,
    [](FFaultTest &T) { T.Login(true); },
    Succeeded
  );
  Check(Test, [](FFaultTest &T) {
    T.Test->TestEqual(TEXT("Nobody was refused"), T.Events->Refused, 0);
    T.Test->TestFalse(TEXT("Remembered"), T.SavedToken().IsEmpty());
  });
  End(Test);
  return true;
}

// The login after a reconnect never reaches the backend.
FAULT_TEST(FReconnectReloginTest, "Reconnect.Relogin");
bool FReconnectReloginTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, false);
  Step(
    Test,
    TEXT("log in again by itself"),
    30,
    [](FFaultTest &T) {
      T.Fault(TEXT("player:login:username"), TEXT("lose"));
      T.Drop(TEXT("director"));
    },
    [](FFaultTest &T) { return T.Events->DirectorBack > 0; }
  );
  Check(Test, [](FFaultTest &T) {
    T.Test->TestTrue(TEXT("Logged in"), T.Redwood->IsLoggedIn());
    T.Test->TestEqual(TEXT("Nobody was refused"), T.Events->Refused, 0);
    T.Test->TestFalse(TEXT("Still remembered"), T.SavedToken().IsEmpty());
  });
  End(Test);
  return true;
}

// Only the answer to that login is lost, and with it the new token that the
// backend gave the player instead of the old one. So the client can't log in by
// itself any more, and the game has to hear it.
FAULT_TEST(FReconnectTokenLostTest, "Reconnect.TokenLost");
bool FReconnectTokenLostTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, false);
  Step(
    Test,
    TEXT("tell the game"),
    30,
    [](FFaultTest &T) {
      T.Fault(TEXT("player:login:username"), TEXT("swallow"));
      T.Drop(TEXT("director"));
    },
    [](FFaultTest &T) { return T.Events->Refused > 0; }
  );
  Step(
    Test,
    TEXT("log in with the password"),
    10,
    [](FFaultTest &T) { T.Login(true); },
    Succeeded
  );
  End(Test);
  return true;
}

// A player who didn't want to be remembered isn't after a reconnect either.
FAULT_TEST(FReconnectForgetTest, "Reconnect.Forget");
bool FReconnectForgetTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, false, false);
  Step(
    Test, TEXT("log in"), 10, [](FFaultTest &T) { T.Login(false); }, Succeeded
  );
  Step(
    Test,
    TEXT("log in again by itself"),
    12,
    [](FFaultTest &T) { T.Drop(TEXT("director")); },
    [](FFaultTest &T) { return T.Events->DirectorBack > 0; }
  );
  Check(Test, [](FFaultTest &T) {
    T.Test->TestEqual(TEXT("Not remembered"), T.SavedToken(), TEXT(""));
  });
  End(Test);
  return true;
}

// The player logs out while the client reconnects.
FAULT_TEST(FReconnectLogoutTest, "Reconnect.Logout");
bool FReconnectLogoutTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, false);
  Step(
    Test,
    TEXT("lose the director"),
    10,
    [](FFaultTest &T) { T.Drop(TEXT("director")); },
    [](FFaultTest &T) { return T.Events->DirectorLost > 0; }
  );
  Step(
    Test,
    TEXT("reconnect"),
    12,
    [](FFaultTest &T) { T.Redwood->Logout(); },
    [](FFaultTest &T) { return T.Events->DirectorBack > 0; }
  );
  Check(Test, [](FFaultTest &T) {
    T.Test->TestFalse(TEXT("Logged out"), T.Redwood->IsLoggedIn());
    T.Test->TestEqual(TEXT("Not remembered"), T.SavedToken(), TEXT(""));
  });
  End(Test);
  return true;
}

// The player logs out before the login is through.
FAULT_TEST(FReconnectCancelLoginTest, "Reconnect.CancelLogin");
bool FReconnectCancelLoginTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, false, false);
  Step(
    Test,
    TEXT("end the login"),
    5,
    [](FFaultTest &T) {
      T.Login(true);
      T.Redwood->Logout();
    },
    Answered
  );
  // Longer than the login takes
  Step(Test, TEXT("wait"), 5, nullptr, [Start = 0.0](FFaultTest &) mutable {
    Start = Start == 0 ? FPlatformTime::Seconds() : Start;
    return FPlatformTime::Seconds() - Start > 1.5;
  });
  Check(Test, [](FFaultTest &T) {
    T.Test->TestFalse(TEXT("Not logged in"), T.Redwood->IsLoggedIn());
  });
  End(Test);
  return true;
}

// The realm drops the first time, before the handshake is through.
FAULT_TEST(FReconnectFirstRealmTest, "Reconnect.FirstRealm");
bool FReconnectFirstRealmTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, false);
  Step(
    Test,
    TEXT("connect to the realm in the end"),
    20,
    [](FFaultTest &T) {
      T.Fault(TEXT("realm:auth:player:connect:client-to-realm"), TEXT("drop"));
      ConnectToRealm(T);
    },
    Succeeded
  );
  Check(Test, [](FFaultTest &T) {
    T.Test->TestTrue(TEXT("Ready"), T.Redwood->IsRealmAuthenticated());
    T.Test->TestEqual(TEXT("Not back, but new"), T.Events->RealmBack, 0);
  });
  Step(
    Test,
    TEXT("reconnect"),
    20,
    [](FFaultTest &T) { T.Drop(TEXT("realm")); },
    [](FFaultTest &T) {
      T.Test->TestEqual(TEXT("Only told once"), T.Answers.Num(), 0);
      return T.Events->RealmBack > 0;
    }
  );
  End(Test);
  return true;
}

// Logging in to the realm again needs the director, which `Action`s.
static void TestRealmRelogin(FAutomationTestBase *InTest, const TCHAR *Action) {
  const TSharedRef<FFaultTest> Test = Begin(InTest, true, true);
  Step(
    Test,
    TEXT("log in to the realm again by itself"),
    30,
    [Action](FFaultTest &T) {
      T.Fault(TEXT("realm:auth:player:connect:client-to-director"), Action);
      T.Drop(TEXT("realm"));
    },
    [](FFaultTest &T) { return T.Events->RealmBack > 0; }
  );
  Check(Test, [](FFaultTest &T) {
    T.Test->TestTrue(TEXT("Ready"), T.Redwood->IsRealmAuthenticated());
    T.Test->TestEqual(TEXT("Nobody was refused"), T.Events->Refused, 0);
  });
  End(Test);
}

FAULT_TEST(FReconnectRealmDropTest, "Reconnect.RealmAndDirectorDrop");
bool FReconnectRealmDropTest::RunTest(const FString &) {
  TestRealmRelogin(this, TEXT("drop"));
  return true;
}

FAULT_TEST(FReconnectRealmSilentTest, "Reconnect.RealmAndDirectorSilent");
bool FReconnectRealmSilentTest::RunTest(const FString &) {
  TestRealmRelogin(this, TEXT("swallow"));
  return true;
}

// The realm doesn't confirm the selected character, which plugin calls wait for.
FAULT_TEST(FReconnectSelectTest, "Reconnect.Select");
bool FReconnectSelectTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, true);
  Step(
    Test,
    TEXT("call a plugin after selecting a character"),
    30,
    [](FFaultTest &T) {
      TSharedRef<FFaultTest> This = T.AsShared();
      T.Redwood->CreateCharacter(
        T.Name,
        NewObject<USIOJsonObject>(),
        FRedwoodGetCharacterOutputDelegate::CreateLambda(
          [This](const FRedwoodGetCharacterOutput &Output) {
            This->Fault(TEXT("realm:characters:select"), TEXT("swallow"));
            This->Redwood->SetSelectedCharacter(Output.Character.Id);

            FRedwoodPluginCallOptions Options =
              FRedwoodPluginCallOptions::Realm();
            Options.TimeoutSeconds = 25;
            const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
            Payload->SetStringField(TEXT("text"), TEXT("hello"));
            This->Redwood->GetPlugins()->Call(
              TEXT("echo"),
              TEXT("echo"),
              MakeShared<FJsonValueObject>(Payload),
              Options,
              FRedwoodPluginResultDelegate::CreateLambda(
                [This](const FRedwoodPluginResult &Result) {
                  This->AddAnswer(Result.Error);
                }
              )
            );
          }
        )
      );
    },
    Succeeded
  );
  End(Test);
  return true;
}

// Changing realms leaves the old one.
FAULT_TEST(FReconnectChangeRealmTest, "Reconnect.ChangeRealm");
bool FReconnectChangeRealmTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, true);
  Step(Test, TEXT("connect again"), 10, ConnectToRealm, Succeeded);
  Step(
    Test,
    TEXT("have one realm connection"),
    5,
    [](FFaultTest &T) { T.AskForStats(); },
    [](FFaultTest &T) {
      if (!T.Stats.IsValid()) {
        return false;
      }
      if (T.Stats->GetIntegerField(TEXT("realm")) == 1) {
        return true;
      }
      T.AskForStats();
      return false;
    }
  );
  End(Test);
  return true;
}

// The player leaves the realm, but stays logged in.
FAULT_TEST(FReconnectLeaveRealmTest, "Reconnect.LeaveRealm");
bool FReconnectLeaveRealmTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, true);
  SelectCharacter(Test);
  Step(
    Test,
    TEXT("end the call that waits"),
    5,
    [](FFaultTest &T) {
      T.Fault(TEXT("realm:parties:leave"), TEXT("swallow"));
      T.Redwood->LeaveParty(T.OnError());
      T.Redwood->LeaveRealm();
    },
    Answered
  );
  Wait(Test, 3);
  Check(Test, [](FFaultTest &T) {
    T.Test->TestFalse(TEXT("Left"), T.Redwood->IsRealmConnected());
    T.Test->TestEqual(TEXT("Realm"), T.Redwood->GetRealmId(), TEXT(""));
    T.Test->TestEqual(TEXT("Character"), T.Redwood->GetCharacterId(), TEXT(""));
    T.Test->TestTrue(TEXT("Logged in"), T.Redwood->IsLoggedIn());
    T.Test->TestEqual(TEXT("Not lost"), T.Events->RealmLost, 0);
    T.Test->TestEqual(TEXT("Not back"), T.Events->RealmBack, 0);
  });
  Step(
    Test,
    TEXT("stay away when leaving while the realms are listed"),
    10,
    [](FFaultTest &T) {
      ConnectToRealm(T);
      T.Redwood->LeaveRealm();
    },
    [](FFaultTest &T) { return Answered(T) && !Succeeded(T); }
  );
  Wait(Test, 2);
  Check(Test, [](FFaultTest &T) {
    T.Test->TestFalse(TEXT("Still away"), T.Redwood->IsRealmConnected());
  });
  Step(Test, TEXT("connect again"), 10, ConnectToRealm, Succeeded);
  End(Test);
  return true;
}

// An event that waits for the game thread isn't handled after leaving.
FAULT_TEST(FReconnectLateEventTest, "Reconnect.LateEvent");
bool FReconnectLateEventTest::RunTest(const FString &) {
  const TSharedRef<FFaultTest> Test = Begin(this, true, true);
  const auto SendEvent = [](FFaultTest &T) {
    const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("plugin"), TEXT("test"));
    Data->SetStringField(TEXT("event"), TEXT("late"));
    T.Send(TEXT("realm"), TEXT("plugin:event"), Data);
  };
  Step(
    Test,
    TEXT("receive an event"),
    5,
    [SendEvent](FFaultTest &T) {
      TSharedRef<FFaultTest> This = T.AsShared();
      T.Redwood->GetPlugins()->Listen(
        TEXT("test"),
        TEXT("late"),
        FRedwoodPluginEventDelegate::CreateLambda(
          [This](const TSharedPtr<FJsonValue> &, ERedwoodPluginHost) {
            This->AddAnswer(FString());
          }
        )
      );
      SendEvent(T);
    },
    Succeeded
  );
  Step(
    Test,
    TEXT("leave before the game thread handles the next one"),
    5,
    [SendEvent](FFaultTest &T) {
      SendEvent(T);
      // It arrives on the network thread meanwhile
      FPlatformProcess::Sleep(1);
      T.Redwood->LeaveRealm();
    },
    [Start = 0.0](FFaultTest &T) mutable {
      Start = Start == 0 ? FPlatformTime::Seconds() : Start;
      T.Test->TestEqual(TEXT("No event"), T.Answers.Num(), 0);
      return FPlatformTime::Seconds() - Start > 1;
    }
  );
  End(Test);
  return true;
}
