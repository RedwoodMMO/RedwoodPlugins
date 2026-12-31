// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/Object.h"

#include "RedwoodClientInterface.h"
#include "RedwoodSaveGame.h"
#include "RedwoodSettings.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "SIOJsonObject.h"
#include "SocketIONative.h"

#include "ClientFaultTest.generated.h"

// For tests that lose answers and connections. They need a backend with the
// `echo` plugin (its `test` config environment), and the backend's
// packages/tests/src/utils/fault-proxy.ts between it and this. The proxy's
// address comes from the command line: -FaultProxy=ws://127.0.0.1:11901

// Counts the connection events of a client.
UCLASS()
class REDWOODTESTS_API UReconnectTestEvents : public UObject {
  GENERATED_BODY()

public:
  void Bind(URedwoodClientInterface *Redwood) {
    Redwood->OnDirectorConnectionLost.AddDynamic(
      this, &UReconnectTestEvents::HandleDirectorLost
    );
    Redwood->OnDirectorConnectionReestablished.AddDynamic(
      this, &UReconnectTestEvents::HandleDirectorBack
    );
    Redwood->OnDirectorAuthFailed.AddDynamic(
      this, &UReconnectTestEvents::HandleRefused
    );
    Redwood->OnRealmConnectionLost.AddDynamic(
      this, &UReconnectTestEvents::HandleRealmLost
    );
    Redwood->OnRealmConnectionReestablished.AddDynamic(
      this, &UReconnectTestEvents::HandleRealmBack
    );
    Redwood->OnRealmAuthFailed.AddDynamic(
      this, &UReconnectTestEvents::HandleRefused
    );
  }

  int32 DirectorLost = 0;
  int32 DirectorBack = 0;
  int32 RealmLost = 0;
  int32 RealmBack = 0;
  int32 Refused = 0;

  UFUNCTION()
  void HandleDirectorLost() {
    DirectorLost++;
  }
  UFUNCTION()
  void HandleDirectorBack() {
    DirectorBack++;
  }
  UFUNCTION()
  void HandleRealmLost() {
    RealmLost++;
  }
  UFUNCTION()
  void HandleRealmBack() {
    RealmBack++;
  }
  UFUNCTION()
  void HandleRefused(FString Message) {
    Refused++;
  }
};

namespace RedwoodFaultTest {

  constexpr const TCHAR *SaveSlot = TEXT("RedwoodSaveGame");

  // One client, and what a test knows about it. Callbacks hold on to it, so
  // that they can still run after a step has failed.
  struct FFaultTest : public TSharedFromThis<FFaultTest> {
    // Without a client, it makes its own.
    explicit FFaultTest(
      FAutomationTestBase *InTest, URedwoodClientInterface *InRedwood = nullptr
    ) : Test(InTest), Redwood(InRedwood), bOwnsRedwood(!InRedwood) {
      if (bOwnsRedwood) {
        Redwood = NewObject<URedwoodClientInterface>();
        Redwood->AddToRoot();
      }
      Events = NewObject<UReconnectTestEvents>();
      Events->AddToRoot();
      Events->Bind(Redwood);
      Name = FGuid::NewGuid().ToString().Left(20);
      Timeout = GetDefault<URedwoodSettings>()->RequestTimeout;
      URedwoodSettings *Settings = GetMutableDefault<URedwoodSettings>();
      Settings->RequestTimeout = 3;
      if (FParse::Value(
            FCommandLine::Get(), TEXT("FaultProxy="), Settings->DirectorUri
          )) {
        // It would take the place of that address
        Settings->bRedwoodJsonEnabled = false;
      }
    }

    void Stop() {
      GetMutableDefault<URedwoodSettings>()->RequestTimeout = Timeout;
      if (bOwnsRedwood) {
        Redwood->Deinitialize();
        Redwood->RemoveFromRoot();
      }
      Events->RemoveFromRoot();
      if (OnStop) {
        OnStop();
      }
    }

    FAutomationTestBase *Test;
    URedwoodClientInterface *Redwood;
    bool bOwnsRedwood;
    TFunction<void()> OnStop;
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
      TSharedRef<FFaultTest> This = AsShared();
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
      TSharedRef<FFaultTest> This = AsShared();
      return FRedwoodSocketConnectedDelegate::CreateLambda(
        [This](const FRedwoodSocketConnected &Result) {
          This->AddAnswer(Result.Error);
        }
      );
    }

    FRedwoodErrorOutputDelegate OnError() {
      TSharedRef<FFaultTest> This = AsShared();
      return FRedwoodErrorOutputDelegate::CreateLambda([This](FString Error) {
        This->AddAnswer(Error);
      });
    }

    // A queue that ends after it was joined answers "over: " and why.
    FRedwoodTicketingUpdateDelegate OnTicketing() {
      TSharedRef<FFaultTest> This = AsShared();
      return FRedwoodTicketingUpdateDelegate::CreateLambda(
        [This](FRedwoodTicketingUpdate Update) {
          if (Update.Type == ERedwoodTicketingUpdateType::JoinResponse) {
            This->AddAnswer(Update.Message);
          } else if (Update.Type == ERedwoodTicketingUpdateType::TicketError) {
            This->AddAnswer(TEXT("over: ") + Update.Message);
          }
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

    // Pretends that the backend sent an event
    void Send(
      const TCHAR *Side, const TCHAR *Event, const TSharedPtr<FJsonObject> &Data
    ) {
      const TSharedPtr<FJsonObject> Message = MakeShared<FJsonObject>();
      Message->SetStringField(TEXT("side"), Side);
      Message->SetStringField(TEXT("event"), Event);
      Message->SetObjectField(TEXT("data"), Data);
      Redwood->GetDirectorConnection()->Emit(TEXT("test:send"), Message);
    }

    // How often the client made a request, by the last stats
    int32 CountRequests(const TCHAR *Event) const {
      double Count = 0;
      if (Stats.IsValid()) {
        Stats->GetObjectField(TEXT("requests"))
          ->TryGetNumberField(Event, Count);
      }
      return static_cast<int32>(Count);
    }

    void Login(bool bRememberMe) {
      Redwood->Login(
        Name, TEXT("password"), TEXT("local"), bRememberMe, OnAuth()
      );
    }

    void AskForStats() {
      Stats = nullptr;
      TSharedRef<FFaultTest> This = AsShared();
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

  typedef TFunction<void(FFaultTest &)> FStart;
  typedef TFunction<bool(FFaultTest &)> FIsDone;

  // Starts something and waits until it is done, or fails after a time.
  class FFaultStep : public IAutomationLatentCommand {
  public:
    FFaultStep(
      const TSharedRef<FFaultTest> &InTest,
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
    TSharedRef<FFaultTest> Test;
    const TCHAR *What;
    float Seconds;
    double StartedAt = 0;
    FStart Start;
    FIsDone IsDone;
  };

  class FFaultEnd : public IAutomationLatentCommand {
  public:
    explicit FFaultEnd(const TSharedRef<FFaultTest> &InTest) : Test(InTest) {}

    virtual bool Update() override {
      Test->Stop();
      return true;
    }

  private:
    TSharedRef<FFaultTest> Test;
  };

  inline void Step(
    const TSharedRef<FFaultTest> &Test,
    const TCHAR *What,
    float Seconds,
    FStart Start,
    FIsDone IsDone
  ) {
    ADD_LATENT_AUTOMATION_COMMAND(
      FFaultStep(Test, What, Seconds, MoveTemp(Start), MoveTemp(IsDone))
    );
  }

  inline void Check(const TSharedRef<FFaultTest> &Test, FStart Checks) {
    Step(Test, TEXT("check"), 1, MoveTemp(Checks), [](FFaultTest &) {
      return true;
    });
  }

  inline bool Answered(FFaultTest &T) {
    return T.Answers.Num() > 0;
  }

  inline bool Succeeded(FFaultTest &T) {
    return T.Answers.Num() > 0 && T.Answers[0] == TEXT("ok");
  }

  inline void ConnectToRealm(FFaultTest &T) {
    T.Redwood->InitializeConnectionForFirstRealm(T.OnConnected());
  }

  // Connects and registers, and goes on to log in and to connect to a realm.
  inline TSharedRef<FFaultTest> Begin(
    FAutomationTestBase *InTest,
    bool bLogin,
    bool bRealm,
    URedwoodClientInterface *Redwood = nullptr
  ) {
    const TSharedRef<FFaultTest> Test = MakeShared<FFaultTest>(InTest, Redwood);
    Step(
      Test,
      TEXT("connect to the director"),
      10,
      [](FFaultTest &T) {
        T.Redwood->InitializeDirectorConnection(T.OnConnected());
      },
      Succeeded
    );
    Step(
      Test,
      TEXT("find the fault proxy"),
      5,
      [](FFaultTest &T) {
        T.Tell(TEXT("test:reset"), {});
        T.AskForStats();
      },
      [](FFaultTest &T) { return T.Stats.IsValid(); }
    );
    Step(
      Test,
      TEXT("register"),
      10,
      [](FFaultTest &T) {
        T.Redwood->Register(T.Name, TEXT("password"), T.OnAuth());
      },
      Succeeded
    );
    if (bLogin) {
      Step(
        Test,
        TEXT("log in"),
        10,
        [](FFaultTest &T) { T.Login(true); },
        Succeeded
      );
    }
    if (bRealm) {
      Step(Test, TEXT("connect to the realm"), 10, ConnectToRealm, Succeeded);
    }
    return Test;
  }

  inline void Wait(const TSharedRef<FFaultTest> &Test, double Seconds) {
    const TSharedRef<double> Start = MakeShared<double>(0);
    Step(
      Test,
      TEXT("wait"),
      static_cast<float>(Seconds) + 5,
      [Start](FFaultTest &) { *Start = FPlatformTime::Seconds(); },
      [Start, Seconds](FFaultTest &) {
        return FPlatformTime::Seconds() - *Start > Seconds;
      }
    );
  }

  inline void SelectCharacter(const TSharedRef<FFaultTest> &Test) {
    Step(
      Test,
      TEXT("select a character"),
      10,
      [](FFaultTest &T) {
        TSharedRef<FFaultTest> This = T.AsShared();
        T.Redwood->CreateCharacter(
          FGuid::NewGuid().ToString().Left(20),
          NewObject<USIOJsonObject>(),
          FRedwoodGetCharacterOutputDelegate::CreateLambda(
            [This](FRedwoodGetCharacterOutput Output) {
              This->Redwood->SetSelectedCharacter(Output.Character.Id);
              This->AddAnswer(Output.Error);
            }
          )
        );
      },
      Succeeded
    );
  }

  inline void End(const TSharedRef<FFaultTest> &Test) {
    ADD_LATENT_AUTOMATION_COMMAND(FFaultEnd(Test));
  }

} // namespace RedwoodFaultTest

// Losing connections logs errors, which aren't failures here.
class FFaultTestBase : public FAutomationTestBase {
public:
  using FAutomationTestBase::FAutomationTestBase;
  virtual bool SuppressLogErrors() override {
    return true;
  }
};

#define FAULT_TEST(Class, Name) \
  IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST( \
    Class, \
    FFaultTestBase, \
    "Redwood.NonMock.Client." Name, \
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter \
  )
