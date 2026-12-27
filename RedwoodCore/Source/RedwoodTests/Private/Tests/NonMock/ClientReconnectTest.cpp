// Copyright Incanta Games. All Rights Reserved.

// Needs a backend with the `echo` plugin (its `test` config environment), and
// the backend's packages/tests/src/utils/fault-proxy.ts between it and this.

#include "Misc/AutomationTest.h"

#include "ClientReconnectTestTypes.h"
#include "Plugins/RedwoodClientPlugins.h"
#include "RedwoodSaveGame.h"
#include "RedwoodSettings.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "SocketIONative.h"

namespace {

  constexpr const TCHAR *SaveSlot = TEXT("RedwoodSaveGame");

  // One client, and what a test knows about it. Callbacks hold on to it, so
  // that they can still run after a step has failed.
  struct FReconnectTest : public TSharedFromThis<FReconnectTest> {
    explicit FReconnectTest(FAutomationTestBase *InTest) : Test(InTest) {
      Redwood = NewObject<URedwoodClientInterface>();
      Redwood->AddToRoot();
      Events = NewObject<UReconnectTestEvents>();
      Events->AddToRoot();
      Events->Bind(Redwood);
      Name = FGuid::NewGuid().ToString().Left(20);
      Timeout = GetDefault<URedwoodSettings>()->RequestTimeout;
      GetMutableDefault<URedwoodSettings>()->RequestTimeout = 3;
    }

    void Stop() {
      GetMutableDefault<URedwoodSettings>()->RequestTimeout = Timeout;
      Redwood->Deinitialize();
      Redwood->RemoveFromRoot();
      Events->RemoveFromRoot();
    }

    FAutomationTestBase *Test;
    URedwoodClientInterface *Redwood;
    UReconnectTestEvents *Events;
    FString Name;
    float Timeout;

    // The answers to what a step asked for, in order: "ok" or the error
    TArray<FString> Answers;

    // The proxy's numbers, once they are there
    TSharedPtr<FJsonObject> Stats;

    void AddAnswer(const FString &Error) {
      Answers.Add(Error.IsEmpty() ? FString(TEXT("ok")) : Error);
    }

    FRedwoodAuthUpdateDelegate OnAuth() {
      TSharedRef<FReconnectTest> This = AsShared();
      return FRedwoodAuthUpdateDelegate::CreateLambda(
        [This](const FRedwoodAuthUpdate &Update) {
          This->AddAnswer(
            Update.Type == ERedwoodAuthUpdateType::Success ? FString()
                                                           : Update.Message
          );
        }
      );
    }

    FRedwoodSocketConnectedDelegate OnConnected() {
      TSharedRef<FReconnectTest> This = AsShared();
      return FRedwoodSocketConnectedDelegate::CreateLambda(
        [This](const FRedwoodSocketConnected &Result) {
          This->AddAnswer(Result.Error);
        }
      );
    }

    void Tell(const TCHAR *Event, const TMap<FString, FString> &Fields) {
      const TSharedPtr<FJsonObject> Message = MakeShared<FJsonObject>();
      for (const TPair<FString, FString> &Field : Fields) {
        Message->SetStringField(Field.Key, Field.Value);
      }
      Redwood->GetDirectorConnection()->Emit(Event, Message);
    }

    // What happens to the answer to the next request of this name
    void Fault(const TCHAR *Event, const TCHAR *Action) {
      Tell(
        TEXT("test:fault"), {{TEXT("event"), Event}, {TEXT("action"), Action}}
      );
    }

    void Drop(const TCHAR *Side) {
      Tell(TEXT("test:drop"), {{TEXT("side"), Side}});
    }

    void Login(bool bRememberMe) {
      Redwood->Login(
        Name, TEXT("password"), TEXT("local"), bRememberMe, OnAuth()
      );
    }

    void AskForStats() {
      Stats = nullptr;
      TSharedRef<FReconnectTest> This = AsShared();
      Redwood->GetDirectorConnection()->Emit(
        TEXT("test:stats"),
        MakeShared<FJsonObject>(),
        [This](const TArray<TSharedPtr<FJsonValue>> &Response) {
          This->Stats = Response[0]->AsObject();
        }
      );
    }

    static FString SavedToken() {
      const URedwoodSaveGame *Save =
        Cast<URedwoodSaveGame>(UGameplayStatics::LoadGameFromSlot(SaveSlot, 0));
      return Save ? Save->AuthToken : FString();
    }
  };

  typedef TFunction<void(FReconnectTest &)> FStart;
  typedef TFunction<bool(FReconnectTest &)> FIsDone;

  // Starts something and waits until it is done, or fails after a time.
  class FReconnectStep : public IAutomationLatentCommand {
  public:
    FReconnectStep(
      const TSharedRef<FReconnectTest> &InTest,
      const TCHAR *InWhat,
      float InSeconds,
      FStart InStart,
      FIsDone InIsDone
    ) :
      Test(InTest), What(InWhat), Seconds(InSeconds), Start(MoveTemp(InStart)),
      IsDone(MoveTemp(InIsDone)) {}

    virtual bool Update() override {
      if (Test->Test->HasAnyErrors()) {
        return true;
      }
      const double Now = FPlatformTime::Seconds();
      if (StartedAt == 0) {
        StartedAt = Now;
        Test->Answers.Reset();
        if (Start) {
          Start(*Test);
        }
      }
      if (IsDone(*Test)) {
        return true;
      }
      if (Now - StartedAt > Seconds) {
        Test->Test->AddError(FString::Printf(
          TEXT("Didn't happen in %.0f seconds: %s (answers: %s)"),
          Seconds,
          What,
          *FString::Join(Test->Answers, TEXT(", "))
        ));
        return true;
      }
      return false;
    }

  private:
    TSharedRef<FReconnectTest> Test;
    const TCHAR *What;
    float Seconds;
    double StartedAt = 0;
    FStart Start;
    FIsDone IsDone;
  };

  class FReconnectEnd : public IAutomationLatentCommand {
  public:
    explicit FReconnectEnd(const TSharedRef<FReconnectTest> &InTest) :
      Test(InTest) {}

    virtual bool Update() override {
      Test->Stop();
      return true;
    }

  private:
    TSharedRef<FReconnectTest> Test;
  };

  void Step(
    const TSharedRef<FReconnectTest> &Test,
    const TCHAR *What,
    float Seconds,
    FStart Start,
    FIsDone IsDone
  ) {
    ADD_LATENT_AUTOMATION_COMMAND(
      FReconnectStep(Test, What, Seconds, MoveTemp(Start), MoveTemp(IsDone))
    );
  }

  void Check(const TSharedRef<FReconnectTest> &Test, FStart Checks) {
    Step(Test, TEXT("check"), 1, MoveTemp(Checks), [](FReconnectTest &) {
      return true;
    });
  }

  bool Answered(FReconnectTest &T) {
    return T.Answers.Num() > 0;
  }

  bool Succeeded(FReconnectTest &T) {
    return T.Answers.Num() > 0 && T.Answers[0] == TEXT("ok");
  }

  void ConnectToRealm(FReconnectTest &T) {
    T.Redwood->InitializeConnectionForFirstRealm(T.OnConnected());
  }

  // Connects and registers, and goes on to log in and to connect to a realm.
  TSharedRef<FReconnectTest> Begin(
    FAutomationTestBase *InTest, bool bLogin, bool bRealm
  ) {
    const TSharedRef<FReconnectTest> Test = MakeShared<FReconnectTest>(InTest);
    Step(
      Test,
      TEXT("connect to the director"),
      10,
      [](FReconnectTest &T) {
        T.Redwood->InitializeDirectorConnection(T.OnConnected());
      },
      Succeeded
    );
    Step(
      Test,
      TEXT("find the fault proxy"),
      5,
      [](FReconnectTest &T) {
        T.Tell(TEXT("test:reset"), {});
        T.AskForStats();
      },
      [](FReconnectTest &T) { return T.Stats.IsValid(); }
    );
    Step(
      Test,
      TEXT("register"),
      10,
      [](FReconnectTest &T) {
        T.Redwood->Register(T.Name, TEXT("password"), T.OnAuth());
      },
      Succeeded
    );
    if (bLogin) {
      Step(
        Test,
        TEXT("log in"),
        10,
        [](FReconnectTest &T) { T.Login(true); },
        Succeeded
      );
    }
    if (bRealm) {
      Step(Test, TEXT("connect to the realm"), 10, ConnectToRealm, Succeeded);
    }
    return Test;
  }

  void End(const TSharedRef<FReconnectTest> &Test) {
    ADD_LATENT_AUTOMATION_COMMAND(FReconnectEnd(Test));
  }

} // namespace

// Losing connections logs errors, which aren't failures here.
class FReconnectTestBase : public FAutomationTestBase {
public:
  using FAutomationTestBase::FAutomationTestBase;
  virtual bool SuppressLogErrors() override {
    return true;
  }
};

#define RECONNECT_TEST(Class, Name) \
  IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST( \
    Class, \
    FReconnectTestBase, \
    "Redwood.NonMock.Client.Reconnect." Name, \
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter \
  )

// The connection drops on the login screen.
RECONNECT_TEST(FReconnectLoggedOutTest, "LoggedOut");
bool FReconnectLoggedOutTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, false, false);
  Step(
    Test,
    TEXT("reconnect without a login"),
    12,
    [](FReconnectTest &T) {
      URedwoodSaveGame *Save = NewObject<URedwoodSaveGame>();
      Save->Username = TEXT("somebody");
      Save->AuthToken = TEXT("remembered");
      UGameplayStatics::SaveGameToSlot(Save, SaveSlot, 0);
      T.Drop(TEXT("director"));
    },
    [](FReconnectTest &T) {
      return T.Events->DirectorBack + T.Events->Refused > 0;
    }
  );
  Check(Test, [](FReconnectTest &T) {
    T.Test->TestEqual(TEXT("Nobody was refused"), T.Events->Refused, 0);
    T.Test->TestEqual(
      TEXT("The saved login stays"), T.SavedToken(), TEXT("remembered")
    );
  });
  End(Test);
  return true;
}

// The connection drops during a login.
RECONNECT_TEST(FReconnectLoginTest, "Login");
bool FReconnectLoginTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, false, false);
  Step(
    Test,
    TEXT("hear that the login wasn't answered"),
    10,
    [](FReconnectTest &T) {
      T.Fault(TEXT("player:login:username"), TEXT("drop"));
      T.Login(true);
    },
    Answered
  );
  Step(Test, TEXT("reconnect"), 12, nullptr, [](FReconnectTest &T) {
    return T.Events->DirectorBack > 0;
  });
  Step(
    Test,
    TEXT("log in again"),
    10,
    [](FReconnectTest &T) { T.Login(true); },
    Succeeded
  );
  Check(Test, [](FReconnectTest &T) {
    T.Test->TestEqual(TEXT("Nobody was refused"), T.Events->Refused, 0);
    T.Test->TestFalse(TEXT("Remembered"), T.SavedToken().IsEmpty());
  });
  End(Test);
  return true;
}

// The login after a reconnect never reaches the backend.
RECONNECT_TEST(FReconnectReloginTest, "Relogin");
bool FReconnectReloginTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, true, false);
  Step(
    Test,
    TEXT("log in again by itself"),
    30,
    [](FReconnectTest &T) {
      T.Fault(TEXT("player:login:username"), TEXT("lose"));
      T.Drop(TEXT("director"));
    },
    [](FReconnectTest &T) { return T.Events->DirectorBack > 0; }
  );
  Check(Test, [](FReconnectTest &T) {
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
RECONNECT_TEST(FReconnectTokenLostTest, "TokenLost");
bool FReconnectTokenLostTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, true, false);
  Step(
    Test,
    TEXT("tell the game"),
    30,
    [](FReconnectTest &T) {
      T.Fault(TEXT("player:login:username"), TEXT("swallow"));
      T.Drop(TEXT("director"));
    },
    [](FReconnectTest &T) { return T.Events->Refused > 0; }
  );
  Step(
    Test,
    TEXT("log in with the password"),
    10,
    [](FReconnectTest &T) { T.Login(true); },
    Succeeded
  );
  End(Test);
  return true;
}

// A player who didn't want to be remembered isn't after a reconnect either.
RECONNECT_TEST(FReconnectForgetTest, "Forget");
bool FReconnectForgetTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, false, false);
  Step(
    Test,
    TEXT("log in"),
    10,
    [](FReconnectTest &T) { T.Login(false); },
    Succeeded
  );
  Step(
    Test,
    TEXT("log in again by itself"),
    12,
    [](FReconnectTest &T) { T.Drop(TEXT("director")); },
    [](FReconnectTest &T) { return T.Events->DirectorBack > 0; }
  );
  Check(Test, [](FReconnectTest &T) {
    T.Test->TestEqual(TEXT("Not remembered"), T.SavedToken(), TEXT(""));
  });
  End(Test);
  return true;
}

// The player logs out while the client reconnects.
RECONNECT_TEST(FReconnectLogoutTest, "Logout");
bool FReconnectLogoutTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, true, false);
  Step(
    Test,
    TEXT("lose the director"),
    10,
    [](FReconnectTest &T) { T.Drop(TEXT("director")); },
    [](FReconnectTest &T) { return T.Events->DirectorLost > 0; }
  );
  Step(
    Test,
    TEXT("reconnect"),
    12,
    [](FReconnectTest &T) { T.Redwood->Logout(); },
    [](FReconnectTest &T) { return T.Events->DirectorBack > 0; }
  );
  Check(Test, [](FReconnectTest &T) {
    T.Test->TestFalse(TEXT("Logged out"), T.Redwood->IsLoggedIn());
    T.Test->TestEqual(TEXT("Not remembered"), T.SavedToken(), TEXT(""));
  });
  End(Test);
  return true;
}

// The player logs out before the login is through.
RECONNECT_TEST(FReconnectCancelLoginTest, "CancelLogin");
bool FReconnectCancelLoginTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, false, false);
  Step(
    Test,
    TEXT("end the login"),
    5,
    [](FReconnectTest &T) {
      T.Login(true);
      T.Redwood->Logout();
    },
    Answered
  );
  // Longer than the login takes
  Step(Test, TEXT("wait"), 5, nullptr, [Start = 0.0](FReconnectTest &) mutable {
    Start = Start == 0 ? FPlatformTime::Seconds() : Start;
    return FPlatformTime::Seconds() - Start > 1.5;
  });
  Check(Test, [](FReconnectTest &T) {
    T.Test->TestFalse(TEXT("Not logged in"), T.Redwood->IsLoggedIn());
  });
  End(Test);
  return true;
}

// The realm drops the first time, before the handshake is through.
RECONNECT_TEST(FReconnectFirstRealmTest, "FirstRealm");
bool FReconnectFirstRealmTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, true, false);
  Step(
    Test,
    TEXT("connect to the realm in the end"),
    20,
    [](FReconnectTest &T) {
      T.Fault(TEXT("realm:auth:player:connect:client-to-realm"), TEXT("drop"));
      ConnectToRealm(T);
    },
    Succeeded
  );
  Check(Test, [](FReconnectTest &T) {
    T.Test->TestTrue(TEXT("Ready"), T.Redwood->IsRealmAuthenticated());
    T.Test->TestEqual(TEXT("Not back, but new"), T.Events->RealmBack, 0);
  });
  Step(
    Test,
    TEXT("reconnect"),
    20,
    [](FReconnectTest &T) { T.Drop(TEXT("realm")); },
    [](FReconnectTest &T) {
      T.Test->TestEqual(TEXT("Only told once"), T.Answers.Num(), 0);
      return T.Events->RealmBack > 0;
    }
  );
  End(Test);
  return true;
}

// Logging in to the realm again needs the director, which `Action`s.
static void TestRealmRelogin(FAutomationTestBase *InTest, const TCHAR *Action) {
  const TSharedRef<FReconnectTest> Test = Begin(InTest, true, true);
  Step(
    Test,
    TEXT("log in to the realm again by itself"),
    30,
    [Action](FReconnectTest &T) {
      T.Fault(TEXT("realm:auth:player:connect:client-to-director"), Action);
      T.Drop(TEXT("realm"));
    },
    [](FReconnectTest &T) { return T.Events->RealmBack > 0; }
  );
  Check(Test, [](FReconnectTest &T) {
    T.Test->TestTrue(TEXT("Ready"), T.Redwood->IsRealmAuthenticated());
    T.Test->TestEqual(TEXT("Nobody was refused"), T.Events->Refused, 0);
  });
  End(Test);
}

RECONNECT_TEST(FReconnectRealmDropTest, "RealmAndDirectorDrop");
bool FReconnectRealmDropTest::RunTest(const FString &) {
  TestRealmRelogin(this, TEXT("drop"));
  return true;
}

RECONNECT_TEST(FReconnectRealmSilentTest, "RealmAndDirectorSilent");
bool FReconnectRealmSilentTest::RunTest(const FString &) {
  TestRealmRelogin(this, TEXT("swallow"));
  return true;
}

// The realm doesn't confirm the selected character, which plugin calls wait for.
RECONNECT_TEST(FReconnectSelectTest, "Select");
bool FReconnectSelectTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, true, true);
  Step(
    Test,
    TEXT("call a plugin after selecting a character"),
    30,
    [](FReconnectTest &T) {
      TSharedRef<FReconnectTest> This = T.AsShared();
      T.Redwood->CreateCharacter(
        T.Name,
        nullptr,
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
RECONNECT_TEST(FReconnectChangeRealmTest, "ChangeRealm");
bool FReconnectChangeRealmTest::RunTest(const FString &) {
  const TSharedRef<FReconnectTest> Test = Begin(this, true, true);
  Step(Test, TEXT("connect again"), 10, ConnectToRealm, Succeeded);
  Step(
    Test,
    TEXT("have one realm connection"),
    5,
    [](FReconnectTest &T) { T.AskForStats(); },
    [](FReconnectTest &T) {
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
