// Copyright Incanta Games. All Rights Reserved.

// A game server that loses answers and its connection to the sidecar. These
// need the backend's packages/tests/src/utils/fake-sidecar.ts, on the port of
// the command line's -SidecarPort.

#include "Misc/AutomationTest.h"

#include "RedwoodServerGameSubsystem.h"
#include "RedwoodSettings.h"
#include "ServerFaultTestTypes.h"

#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformTime.h"
#include "SocketIOClient.h"
#include "SocketIONative.h"

// Not a nameless one, because unity builds put other tests into this file.
namespace RedwoodServerTest {

  constexpr const TCHAR *Auth =
    TEXT("realm:servers:player-auth:game-server-to-sidecar");
  constexpr const TCHAR *Left =
    TEXT("realm:servers:player-left:game-server-to-sidecar");
  constexpr const TCHAR *Save = TEXT("realm:characters:set:server");
  constexpr const TCHAR *Load =
    TEXT("realm:servers:session:persistence:initial-load");
  constexpr const TCHAR *SaveZone =
    TEXT("realm:servers:session:persistence:update-zone");
  constexpr const TCHAR *Transfer =
    TEXT("realm:servers:transfer-zone:game-server-to-sidecar");
  constexpr const TCHAR *Claim = TEXT("realm:characters:ops:claim");

  constexpr const TCHAR *Lost =
    TEXT("The connection was lost before the answer came.");
  constexpr const TCHAR *NoAnswer = TEXT("No answer in time.");
  constexpr const TCHAR *NotConnected = TEXT("Sidecar is not connected");

  // A game server in a world of its own, and what a test knows about it.
  struct FServerTest : public TSharedFromThis<FServerTest> {
    explicit FServerTest(FAutomationTestBase *InTest) : Test(InTest) {
      Settings = GetMutableDefault<URedwoodSettings>();
      Timeout = Settings->ServerRequestTimeout;
      Settings->ServerRequestTimeout = 2;
      Game = NewObject<UGameInstance>(GEngine);
      Game->AddToRoot();
      Game->InitializeStandalone();
      World = Game->GetWorld();
      Server = Game->GetSubsystem<URedwoodServerGameSubsystem>();
      Server->InitializeSidecar();
      // Not the server's connection, which can drop
      Control = ISocketIOClientModule::Get().NewValidNativePointer();
      Control->Connect(Server->SidecarUri);
    }

    void Stop() {
      Settings->ServerRequestTimeout = Timeout;
      ISocketIOClientModule::Get().ReleaseNativePointer(Control);
      Game->Shutdown();
      GEngine->DestroyWorldContext(World);
      World->DestroyWorld(false);
      Game->RemoveFromRoot();
    }

    FAutomationTestBase *Test;
    URedwoodSettings *Settings;
    float Timeout;
    UGameInstance *Game;
    UWorld *World;
    URedwoodServerGameSubsystem *Server;
    TSharedPtr<FSocketIONative> Control;
    APlayerController *Player = nullptr;
    TArray<FString> Answers;
    TSharedPtr<FJsonObject> Stats;

    bool IsConnected() const {
      return Server->GetSidecar()->bIsConnected;
    }

    void Begin() {
      FURL Url;
      World->GetWorldSettings()->DefaultGameMode =
        AServerTestGameMode::StaticClass();
      World->SetGameMode(Url);
      World->InitializeActorsForPlay(Url);
      World->BeginPlay();
    }

    AServerTestGameMode *GameMode() const {
      return World->GetAuthGameMode<AServerTestGameMode>();
    }

    const TArray<FString> &Kicked() const {
      return CastChecked<AServerTestSession>(GameMode()->GameSession)->Kicked;
    }

    AServerTestPlayerState *PlayerState() const {
      return CastChecked<AServerTestPlayerState>(Player->PlayerState);
    }

    void Join() {
      FString Error;
      Player = GameMode()->Redwood->Login(
        nullptr,
        ROLE_SimulatedProxy,
        TEXT(""),
        TEXT("?RedwoodAuth=1?PlayerId=player?CharacterId=character?Token=token"
        ),
        FUniqueNetIdRepl(),
        Error,
        [this](UPlayer *, ENetRole, const FString &, const FString &, const FUniqueNetIdRepl &, FString &) {
          return World->SpawnActor<APlayerController>();
        }
      );
    }

    void Leave() {
      Player->Destroy();
      Player = nullptr;
    }

    // Something to save
    void Change(const TCHAR *Text) {
      const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
      Data->SetStringField(TEXT("text"), Text);
      URedwoodPlayerStateComponent *Component = PlayerState()->Redwood;
      Component->RedwoodCharacter.Metadata =
        NewObject<USIOJsonObject>(Component);
      Component->RedwoodCharacter.Metadata->SetRootObject(Data);
      Component->MarkCharacterDataDirty();
      PlayerState()->Persistence->bDirty = true;
    }

    void Tell(const TCHAR *Event, const TMap<FString, FString> &Fields) {
      const TSharedPtr<FJsonObject> Message = MakeShared<FJsonObject>();
      for (const TPair<FString, FString> &Field : Fields) {
        Message->SetStringField(Field.Key, Field.Value);
      }
      Control->Emit(Event, Message);
    }

    void Fault(const TCHAR *Event, const TCHAR *Action) {
      Tell(
        TEXT("test:fault"), {{TEXT("event"), Event}, {TEXT("action"), Action}}
      );
    }

    void Refuse(const TCHAR *Event, const TCHAR *Error) {
      const TSharedPtr<FJsonObject> Answer = MakeShared<FJsonObject>();
      Answer->SetStringField(TEXT("error"), Error);
      const TSharedPtr<FJsonObject> Message = MakeShared<FJsonObject>();
      Message->SetStringField(TEXT("event"), Event);
      Message->SetStringField(TEXT("action"), TEXT("answer"));
      Message->SetObjectField(TEXT("answer"), Answer);
      Control->Emit(TEXT("test:fault"), Message);
    }

    void Reset() {
      Tell(TEXT("test:reset"), {});
    }

    void Drop() {
      Tell(TEXT("test:drop"), {{TEXT("side"), TEXT("other")}});
    }

    void AskForStats() {
      Stats = nullptr;
      TSharedRef<FServerTest> This = AsShared();
      Control->Emit(
        TEXT("test:stats"),
        MakeShared<FJsonObject>(),
        [This](const TArray<TSharedPtr<FJsonValue>> &Response) {
          This->Stats = Response[0]->AsObject();
        }
      );
    }

    int32 Count(const TCHAR *Event) const {
      double Number = 0;
      Stats->GetObjectField(TEXT("requests"))->TryGetNumberField(Event, Number);
      return static_cast<int32>(Number);
    }

    // The character in the last save
    TSharedPtr<FJsonObject> Saved() const {
      const TSharedPtr<FJsonObject> *Payload = nullptr;
      if (!Stats->GetObjectField(TEXT("latest"))
             ->TryGetObjectField(Save, Payload)) {
        return nullptr;
      }
      return (*Payload)->GetArrayField(TEXT("characters"))[0]->AsObject();
    }
    FString SavedText(const TCHAR *Section) const {
      const TSharedPtr<FJsonObject> Character = Saved();
      const TSharedPtr<FJsonObject> *Object = nullptr;
      return Character && Character->TryGetObjectField(Section, Object)
        ? (*Object)->GetStringField(TEXT("text"))
        : FString();
    }

    // Whether the player's last save came right before the news that they left
    bool SavedBeforeLeft() const {
      TArray<FString> Order;
      Stats->TryGetStringArrayField(TEXT("order"), Order);
      const int32 At = Order.FindLast(Left);
      return At > 0 && Order.FindLast(Save) == At - 1;
    }
  };

  typedef TFunction<void(FServerTest &)> FStart;
  typedef TFunction<bool(FServerTest &)> FIsDone;

  // Starts something and waits until it is done, or fails after a time.
  class FServerStep : public IAutomationLatentCommand {
  public:
    FServerStep(
      const TSharedRef<FServerTest> &InTest,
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
        TickedAt = Now;
        Test->Answers.Reset();
        if (Start) {
          Start(*Test);
        }
      }
      // Nothing else ticks this world.
      Test->World->Tick(LEVELTICK_All, static_cast<float>(Now - TickedAt));
      TickedAt = Now;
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
    TSharedRef<FServerTest> Test;
    const TCHAR *What;
    float Seconds;
    double StartedAt = 0;
    double TickedAt = 0;
    FStart Start;
    FIsDone IsDone;
  };

  class FServerEnd : public IAutomationLatentCommand {
  public:
    explicit FServerEnd(const TSharedRef<FServerTest> &InTest) : Test(InTest) {}

    virtual bool Update() override {
      Test->Stop();
      return true;
    }

  private:
    TSharedRef<FServerTest> Test;
  };

  void Step(
    const TSharedRef<FServerTest> &Test,
    const TCHAR *What,
    float Seconds,
    FStart Start,
    FIsDone IsDone
  ) {
    ADD_LATENT_AUTOMATION_COMMAND(
      FServerStep(Test, What, Seconds, MoveTemp(Start), MoveTemp(IsDone))
    );
  }

  // Waits until the fault proxy's numbers are as expected.
  void StepStats(
    const TSharedRef<FServerTest> &Test,
    const TCHAR *What,
    float Seconds,
    FStart Start,
    FIsDone IsDone
  ) {
    Step(
      Test,
      What,
      Seconds,
      [Start](FServerTest &T) {
        if (Start) {
          Start(T);
        }
        T.AskForStats();
      },
      [IsDone](FServerTest &T) {
        if (!T.Stats.IsValid()) {
          return false;
        }
        if (IsDone(T)) {
          return true;
        }
        T.AskForStats();
        return false;
      }
    );
  }

  void WaitFor(const TSharedRef<FServerTest> &Test, double Seconds) {
    const TSharedRef<double> Start = MakeShared<double>(0);
    Step(
      Test,
      TEXT("wait"),
      static_cast<float>(Seconds) + 5,
      [Start](FServerTest &) { *Start = FPlatformTime::Seconds(); },
      [Start, Seconds](FServerTest &) {
        return FPlatformTime::Seconds() - *Start > Seconds;
      }
    );
  }

  TSharedRef<FServerTest> Connect(FAutomationTestBase *InTest) {
    const TSharedRef<FServerTest> Test = MakeShared<FServerTest>(InTest);
    Step(Test, TEXT("connect to the sidecar"), 10, nullptr, [](FServerTest &T) {
      return T.IsConnected() && T.Control->bIsConnected;
    });
    StepStats(
      Test,
      TEXT("reset the proxy"),
      5,
      [](FServerTest &T) { T.Reset(); },
      [](FServerTest &) { return true; }
    );
    return Test;
  }

  // Runs the game, with one player in it if `bPlayer`.
  TSharedRef<FServerTest> Run(FAutomationTestBase *InTest, bool bPlayer) {
    const TSharedRef<FServerTest> Test = Connect(InTest);
    StepStats(
      Test,
      TEXT("load the game"),
      10,
      [](FServerTest &T) { T.Begin(); },
      [](FServerTest &T) { return T.Count(Load) > 0; }
    );
    // Until the answer is there, and for a connection too many
    WaitFor(Test, 1);
    if (bPlayer) {
      Step(
        Test,
        TEXT("join"),
        10,
        [](FServerTest &T) { T.Join(); },
        [](FServerTest &T) { return T.PlayerState()->Redwood->bServerReady; }
      );
    }
    return Test;
  }

  void Lose(const TSharedRef<FServerTest> &Test) {
    Step(
      Test,
      TEXT("lose the sidecar"),
      5,
      [](FServerTest &T) { T.Drop(); },
      [](FServerTest &T) { return !T.IsConnected(); }
    );
  }

  void ExpectKick(
    const TSharedRef<FServerTest> &Test, const FString &Reason, FStart Start
  ) {
    Step(
      Test,
      TEXT("kick the player"),
      10,
      MoveTemp(Start),
      [Reason](FServerTest &T) {
        if (T.Kicked().Num() == 0) {
          return false;
        }
        T.Test->TestEqual(TEXT("The reason"), T.Kicked()[0], Reason);
        return true;
      }
    );
  }

  void End(const TSharedRef<FServerTest> &Test) {
    ADD_LATENT_AUTOMATION_COMMAND(FServerEnd(Test));
  }

  // Losing connections logs errors, which aren't failures here.
  class FServerFaultTestBase : public FAutomationTestBase {
  public:
    using FAutomationTestBase::FAutomationTestBase;
    virtual bool SuppressLogErrors() override {
      return true;
    }
  };

#define SERVER_TEST(Class, Name) \
  IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST( \
    Class, \
    FServerFaultTestBase, \
    "Redwood.NonMock.Server." Name, \
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter \
  )

  // One connection keeps saves and the players who leave in order.
  SERVER_TEST(FServerOneConnectionTest, "OneConnection");
  bool FServerOneConnectionTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, true);
    StepStats(
      Test,
      TEXT("have one connection, besides the test's"),
      3,
      nullptr,
      [](FServerTest &T) {
        return T.Stats->GetIntegerField(TEXT("director")) == 2;
      }
    );
    End(Test);
    return true;
  }

  SERVER_TEST(FServerAuthSilentTest, "Auth.Silent");
  bool FServerAuthSilentTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, false);
    ExpectKick(Test, NoAnswer, [](FServerTest &T) {
      T.Fault(Auth, TEXT("swallow"));
      T.Join();
    });
    End(Test);
    return true;
  }

  SERVER_TEST(FServerAuthDropTest, "Auth.Drop");
  bool FServerAuthDropTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, false);
    ExpectKick(Test, Lost, [](FServerTest &T) {
      T.Fault(Auth, TEXT("drop"));
      T.Join();
    });
    End(Test);
    return true;
  }

  // `Action` happens to a save, and the server saves the same again.
  static void TestSave(FAutomationTestBase *InTest, const TCHAR *Action) {
    const TSharedRef<FServerTest> Test = Run(InTest, true);
    StepStats(
      Test,
      TEXT("save"),
      5,
      [Action](FServerTest &T) {
        T.Reset();
        T.Fault(Save, Action);
        T.Change(TEXT("hello"));
      },
      [](FServerTest &T) { return T.Count(Save) == 1; }
    );
    StepStats(Test, TEXT("save again"), 12, nullptr, [](FServerTest &T) {
      return T.Count(Save) == 2;
    });
    StepStats(Test, TEXT("save the same"), 1, nullptr, [](FServerTest &T) {
      T.Test->TestEqual(
        TEXT("Data"), T.SavedText(TEXT("metadata")), TEXT("hello")
      );
      T.Test->TestEqual(
        TEXT("The game's own data"),
        T.SavedText(TEXT("progress")),
        TEXT("custom")
      );
      return true;
    });
    // It was accepted
    WaitFor(Test, 2);
    StepStats(Test, TEXT("stop saving"), 1, nullptr, [](FServerTest &T) {
      T.Test->TestEqual(TEXT("Saves"), T.Count(Save), 2);
      return true;
    });
    End(Test);
  }

  SERVER_TEST(FServerSaveDropTest, "Save.Drop");
  bool FServerSaveDropTest::RunTest(const FString &) {
    TestSave(this, TEXT("drop"));
    return true;
  }

  SERVER_TEST(FServerSaveSilentTest, "Save.Silent");
  bool FServerSaveSilentTest::RunTest(const FString &) {
    TestSave(this, TEXT("swallow"));
    return true;
  }

  // Changes made without a connection wait for it.
  SERVER_TEST(FServerSaveOfflineTest, "Save.Offline");
  bool FServerSaveOfflineTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, true);
    Lose(Test);
    Step(
      Test,
      TEXT("reconnect"),
      12,
      [](FServerTest &T) {
        T.Reset();
        T.Change(TEXT("offline"));
      },
      [](FServerTest &T) { return T.IsConnected(); }
    );
    WaitFor(Test, 2);
    StepStats(Test, TEXT("save"), 1, nullptr, [](FServerTest &T) {
      T.Test->TestEqual(TEXT("Saves"), T.Count(Save), 1);
      T.Test->TestEqual(
        TEXT("Data"), T.SavedText(TEXT("metadata")), TEXT("offline")
      );
      return true;
    });
    End(Test);
    return true;
  }

  // The last save of a player, and the news that they left, arrive in the end.
  static void TestLeave(FAutomationTestBase *InTest, FStart Start) {
    const TSharedRef<FServerTest> Test = Run(InTest, true);
    StepStats(
      Test,
      TEXT("save and leave"),
      20,
      [Start](FServerTest &T) {
        T.Reset();
        Start(T);
        T.Change(TEXT("bye"));
        T.Leave();
      },
      [](FServerTest &T) {
        return T.IsConnected() && T.SavedBeforeLeft() && T.Count(Save) == 2;
      }
    );
    WaitFor(Test, 3);
    StepStats(Test, TEXT("be done"), 1, nullptr, [](FServerTest &T) {
      T.Test->TestEqual(
        TEXT("Data"), T.SavedText(TEXT("metadata")), TEXT("bye")
      );
      T.Test->TestEqual(TEXT("Saves"), T.Count(Save), 2);
      return true;
    });
    End(Test);
  }

  SERVER_TEST(FServerLeaveDropTest, "Leave.Drop");
  bool FServerLeaveDropTest::RunTest(const FString &) {
    TestLeave(this, [](FServerTest &T) { T.Fault(Save, TEXT("drop")); });
    return true;
  }

  SERVER_TEST(FServerLeaveSilentTest, "Leave.Silent");
  bool FServerLeaveSilentTest::RunTest(const FString &) {
    TestLeave(this, [](FServerTest &T) { T.Fault(Save, TEXT("swallow")); });
    return true;
  }

  // The sidecar has no realm for a moment.
  SERVER_TEST(FServerLeaveRefusedTest, "Leave.Refused");
  bool FServerLeaveRefusedTest::RunTest(const FString &) {
    TestLeave(this, [](FServerTest &T) {
      T.Refuse(Save, TEXT("Realm server not connected"));
    });
    return true;
  }

  SERVER_TEST(FServerLeaveOfflineTest, "Leave.Offline");
  bool FServerLeaveOfflineTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, true);
    Lose(Test);
    StepStats(
      Test,
      TEXT("save and leave after the reconnect"),
      15,
      [](FServerTest &T) {
        T.Reset();
        T.Change(TEXT("bye"));
        T.Leave();
      },
      [](FServerTest &T) { return T.SavedBeforeLeft(); }
    );
    StepStats(Test, TEXT("save the data"), 1, nullptr, [](FServerTest &T) {
      T.Test->TestEqual(TEXT("Saves"), T.Count(Save), 1);
      T.Test->TestEqual(
        TEXT("Data"), T.SavedText(TEXT("metadata")), TEXT("bye")
      );
      return true;
    });
    End(Test);
    return true;
  }

  void Play(const TSharedRef<FServerTest> &Test, FStart Before = nullptr) {
    Step(
      Test,
      TEXT("play"),
      5,
      [Before](FServerTest &T) {
        if (Before) {
          Before(T);
        }
        T.Player->Possess(T.World->SpawnActor<AServerTestPawn>());
      },
      [](FServerTest &T) { return T.Player->GetPawn() != nullptr; }
    );
  }

  void ChangePawn(FServerTest &T) {
    AServerTestPawn *Pawn = CastChecked<AServerTestPawn>(T.Player->GetPawn());
    Pawn->SetActorLocation(FVector(100, 200, 300));
    Pawn->Metadata.Text = TEXT("pawn");
    Pawn->Redwood->MarkMetadataDirty();
    Pawn->Persistence->bDirty = true;
  }

  // What the engine leaves behind after AGameSession::KickPlayer: the pawn is
  // gone, and the connection is marked, but the controller stays until the
  // connection is cleaned up. This sets that state by hand, because these
  // players have no real connection. It doesn't show that the engine does this,
  // only a kick on a real server does.
  void MarkAsKicked(FServerTest &T) {
    if (T.Player->GetPawn()) {
      T.Player->GetPawn()->Destroy();
    }
    UServerTestConnection *Connection = NewObject<UServerTestConnection>();
    Connection->bPendingDestroy = true;
    T.Player->Player = Connection;
  }

  // `Start` runs in the frame of the leave.
  void LeaveAndSave(const TSharedRef<FServerTest> &Test, FStart Start) {
    StepStats(
      Test,
      TEXT("save and leave"),
      5,
      [Start](FServerTest &T) {
        T.Reset();
        if (Start) {
          Start(T);
        }
        // As APlayerController::OnNetCleanup does
        T.Player->Player = nullptr;
        T.Leave();
      },
      [](FServerTest &T) { return T.SavedBeforeLeft(); }
    );
  }

  void CheckSaved(
    const TSharedRef<FServerTest> &Test,
    const FString &Metadata,
    const FString &Custom,
    bool bPosition
  ) {
    StepStats(
      Test,
      TEXT("check the last save"),
      1,
      nullptr,
      [Metadata, Custom, bPosition](FServerTest &T) {
        T.Test->TestEqual(
          TEXT("Data"), T.SavedText(TEXT("metadata")), Metadata
        );
        T.Test->TestEqual(
          TEXT("The pawn's own data"),
          T.SavedText(TEXT("abilitySystem")),
          Custom
        );
        const TSharedPtr<FJsonObject> *Location = nullptr;
        const bool bHasPosition =
          T.Saved()->TryGetObjectField(TEXT("lastLocation"), Location);
        T.Test->TestEqual(TEXT("Has a position"), bHasPosition, bPosition);
        if (bHasPosition) {
          T.Test->TestEqual(
            TEXT("X"),
            (*Location)
              ->GetObjectField(TEXT("transform"))
              ->GetObjectField(TEXT("location"))
              ->GetNumberField(TEXT("x")),
            100.0
          );
        }
        return true;
      }
    );
  }

  // The last save has what the pawn had, although the pawn is gone by then.
  SERVER_TEST(FServerLeavePawnTest, "Leave.Pawn");
  bool FServerLeavePawnTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, true);
    Play(Test);
    LeaveAndSave(Test, ChangePawn);
    CheckSaved(Test, TEXT("pawn"), TEXT("custom"), true);
    End(Test);
    return true;
  }

  // The player state's data wins, but not over the pawn's own components.
  SERVER_TEST(FServerLeavePawnDirtyTest, "Leave.PawnDirtyPlayerState");
  bool FServerLeavePawnDirtyTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, true);
    Play(Test);
    LeaveAndSave(Test, [](FServerTest &T) {
      ChangePawn(T);
      T.Change(TEXT("newer"));
      const TSharedPtr<FJsonObject> Old = MakeShared<FJsonObject>();
      Old->SetStringField(TEXT("text"), TEXT("old"));
      URedwoodPlayerStateComponent *Component = T.PlayerState()->Redwood;
      Component->RedwoodCharacter.AbilitySystem =
        NewObject<USIOJsonObject>(Component);
      Component->RedwoodCharacter.AbilitySystem->SetRootObject(Old);
    });
    CheckSaved(Test, TEXT("newer"), TEXT("custom"), true);
    End(Test);
    return true;
  }

  // The logout of a kicked player comes many frames after their pawn is gone.
  SERVER_TEST(FServerLeaveKickedTest, "Leave.MarkedAsKicked");
  bool FServerLeaveKickedTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, true);
    Play(Test);
    Step(
      Test,
      TEXT("kick"),
      5,
      [](FServerTest &T) {
        ChangePawn(T);
        MarkAsKicked(T);
      },
      [](FServerTest &T) { return T.Player->GetPawn() == nullptr; }
    );
    WaitFor(Test, 2);
    LeaveAndSave(Test, nullptr);
    CheckSaved(Test, TEXT("pawn"), TEXT("custom"), true);
    End(Test);
    return true;
  }

  // A pawn that died earlier has no part in the last save, also when the player
  // is kicked after that.
  static void TestLeaveDead(FAutomationTestBase *InTest, bool bKick) {
    const TSharedRef<FServerTest> Test = Run(InTest, true);
    Play(Test);
    Step(
      Test,
      TEXT("die"),
      5,
      [](FServerTest &T) {
        ChangePawn(T);
        T.Player->GetPawn()->Destroy();
      },
      [](FServerTest &T) { return T.Player->GetPawn() == nullptr; }
    );
    WaitFor(Test, 0.2);
    if (bKick) {
      Step(
        Test,
        TEXT("kick"),
        5,
        MarkAsKicked,
        [](FServerTest &) { return true; }
      );
      WaitFor(Test, 1);
    }
    LeaveAndSave(Test, [](FServerTest &T) { T.Change(TEXT("newer")); });
    CheckSaved(Test, TEXT("newer"), TEXT(""), false);
    End(Test);
  }

  SERVER_TEST(FServerLeaveDeadTest, "Leave.Dead");
  bool FServerLeaveDeadTest::RunTest(const FString &) {
    TestLeaveDead(this, false);
    return true;
  }

  SERVER_TEST(FServerLeaveDeadKickedTest, "Leave.DeadMarkedAsKicked");
  bool FServerLeaveDeadKickedTest::RunTest(const FString &) {
    TestLeaveDead(this, true);
    return true;
  }

  // Data without a schemaVersion can't be loaded, so the pawn has only defaults.
  SERVER_TEST(FServerLeaveNotLoadedTest, "Leave.NotLoaded");
  bool FServerLeaveNotLoadedTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, true);
    Play(Test, [](FServerTest &T) {
      const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
      Data->SetStringField(TEXT("text"), TEXT("unknown"));
      URedwoodPlayerStateComponent *Component = T.PlayerState()->Redwood;
      Component->RedwoodCharacter.Metadata =
        NewObject<USIOJsonObject>(Component);
      Component->RedwoodCharacter.Metadata->SetRootObject(Data);
    });
    LeaveAndSave(Test, nullptr);
    CheckSaved(Test, TEXT(""), TEXT(""), false);
    End(Test);
    return true;
  }

  // The game starts although loading it fails at first, and then it saves.
  static void TestLoad(FAutomationTestBase *InTest, FStart Start) {
    const TSharedRef<FServerTest> Test = Connect(InTest);
    StepStats(
      Test,
      TEXT("load again"),
      20,
      [Start](FServerTest &T) {
        Start(T);
        T.Begin();
      },
      [](FServerTest &T) { return T.Count(Load) == 2; }
    );
    StepStats(
      Test,
      TEXT("save the zone"),
      5,
      [](FServerTest &T) {
        AServerTestGameState *State =
          T.World->GetGameState<AServerTestGameState>();
        State->Data.Text = TEXT("zone");
        State->Zone->MarkDataDirty();
      },
      [](FServerTest &T) { return T.Count(SaveZone) > 0; }
    );
    End(Test);
  }

  SERVER_TEST(FServerLoadRefusedTest, "Load.Refused");
  bool FServerLoadRefusedTest::RunTest(const FString &) {
    TestLoad(this, [](FServerTest &T) {
      T.Refuse(Load, TEXT("Realm server not connected"));
    });
    return true;
  }

  SERVER_TEST(FServerLoadSilentTest, "Load.Silent");
  bool FServerLoadSilentTest::RunTest(const FString &) {
    TestLoad(this, [](FServerTest &T) { T.Fault(Load, TEXT("swallow")); });
    return true;
  }

  SERVER_TEST(FServerLoadDropTest, "Load.Drop");
  bool FServerLoadDropTest::RunTest(const FString &) {
    TestLoad(this, [](FServerTest &T) { T.Fault(Load, TEXT("drop")); });
    return true;
  }

  SERVER_TEST(FServerZoneOfflineTest, "Zone.Offline");
  bool FServerZoneOfflineTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, false);
    Lose(Test);
    Step(
      Test,
      TEXT("reconnect"),
      12,
      [](FServerTest &T) {
        T.Reset();
        AServerTestGameState *State =
          T.World->GetGameState<AServerTestGameState>();
        State->Data.Text = TEXT("offline");
        State->Zone->MarkDataDirty();
      },
      [](FServerTest &T) { return T.IsConnected(); }
    );
    StepStats(Test, TEXT("save the zone"), 3, nullptr, [](FServerTest &T) {
      const TSharedPtr<FJsonObject> *Zone = nullptr;
      return T.Stats->GetObjectField(TEXT("latest"))
               ->TryGetObjectField(SaveZone, Zone) &&
        (*Zone)
          ->GetObjectField(TEXT("zoneData"))
          ->GetStringField(TEXT("text")) == TEXT("offline");
    });
    End(Test);
    return true;
  }

  static void Travel(FServerTest &T) {
    T.Server->TravelPlayerToZoneSpawnName(T.Player, TEXT("elsewhere"));
  }

  SERVER_TEST(FServerTransferSilentTest, "Transfer.Silent");
  bool FServerTransferSilentTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, true);
    ExpectKick(Test, NoAnswer, [](FServerTest &T) {
      T.Fault(Transfer, TEXT("swallow"));
      Travel(T);
    });
    End(Test);
    return true;
  }

  SERVER_TEST(FServerTransferOfflineTest, "Transfer.Offline");
  bool FServerTransferOfflineTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, true);
    Lose(Test);
    ExpectKick(Test, NotConnected, Travel);
    End(Test);
    return true;
  }

  // Ops that the server asked for, but didn't get.
  SERVER_TEST(FServerOpsDropTest, "Ops.Drop");
  bool FServerOpsDropTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, false);
    Step(
      Test,
      TEXT("join"),
      5,
      [](FServerTest &T) {
        T.Fault(Claim, TEXT("drop"));
        T.Join();
      },
      [](FServerTest &T) { return T.PlayerState()->Redwood->bServerReady; }
    );
    StepStats(Test, TEXT("ask again"), 12, nullptr, [](FServerTest &T) {
      return T.Count(Claim) == 2;
    });
    End(Test);
    return true;
  }

  SERVER_TEST(FServerBlobDropTest, "Blob.Drop");
  bool FServerBlobDropTest::RunTest(const FString &) {
    const TSharedRef<FServerTest> Test = Run(this, false);
    const auto Put = [](FServerTest &T) {
      TSharedRef<FServerTest> This = T.AsShared();
      T.Server->PutBlob(
        TEXT("key"),
        {1, 2, 3},
        FRedwoodErrorOutputDelegate::CreateLambda([This](const FString &Error) {
          This->Answers.Add(Error);
        })
      );
    };
    Step(
      Test,
      TEXT("hear that the connection dropped"),
      5,
      [Put](FServerTest &T) {
        T.Fault(TEXT("realm:blobs:put"), TEXT("drop"));
        Put(T);
      },
      [](FServerTest &T) { return T.Answers == TArray<FString>{Lost}; }
    );
    Step(
      Test,
      TEXT("hear that there is no connection"),
      1,
      Put,
      [](FServerTest &T) { return T.Answers == TArray<FString>{NotConnected}; }
    );
    End(Test);
    return true;
  }

} // namespace RedwoodServerTest
