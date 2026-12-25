// Copyright Incanta Games. All Rights Reserved.

// Needs a backend with the `echo` plugin (its `test` config environment).

#include "../../TestCommon.h"

#include "Containers/Ticker.h"

#include "../Unit/PluginTestTypes.h"
#include "Plugins/RedwoodClientPlugins.h"
#include "Plugins/RedwoodClientSagas.h"
#include "SocketIONative.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FClientSagasTest,
  "Redwood.NonMock.Client.Sagas",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

namespace {

  // How often each saga settled.
  TMap<FString, int32> SagasSettled;
  FString SagasUsername;

  void AfterSeconds(float Seconds, TFunction<void()> Then) {
    FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda([Then](float) {
        Then();
        return false;
      }),
      Seconds
    );
  }

  void ConnectAndLogin(
    URedwoodClientInterface *Redwood, bool bRegister, TFunction<void()> Then
  ) {
    const auto Login = [Redwood, Then]() {
      Redwood->Login(
        SagasUsername,
        TEXT("password"),
        TEXT("local"),
        false,
        FRedwoodAuthUpdateDelegate::CreateLambda(
          [Then](const FRedwoodAuthUpdate &) { Then(); }
        )
      );
    };
    Redwood->InitializeDirectorConnection(
      FRedwoodSocketConnectedDelegate::CreateLambda(
        [Redwood, bRegister, Login](const FRedwoodSocketConnected &) {
          if (!bRegister) {
            Login();
            return;
          }
          Redwood->Register(
            SagasUsername,
            TEXT("password"),
            FRedwoodAuthUpdateDelegate::CreateLambda(
              [Login](const FRedwoodAuthUpdate &) { Login(); }
            )
          );
        }
      )
    );
  }

  void CallEcho(
    URedwoodClientInterface *Redwood,
    const TCHAR *Method,
    const TMap<FString, TSharedPtr<FJsonValue>> &Fields,
    ERedwoodPluginHost Host,
    TFunction<void(const FRedwoodPluginResult &)> Then
  ) {
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    for (const TPair<FString, TSharedPtr<FJsonValue>> &Field : Fields) {
      Payload->SetField(Field.Key, Field.Value);
    }
    FRedwoodPluginCallOptions Options;
    Options.Host = Host;
    Redwood->GetPlugins()->Call(
      TEXT("echo"),
      Method,
      MakeShared<FJsonValueObject>(Payload),
      Options.WithNewKey(),
      FRedwoodPluginResultDelegate::CreateLambda(
        [Then](const FRedwoodPluginResult &Result) { Then(Result); }
      )
    );
  }

  // `WaitMs` is how long the backend waits for the outcome before it answers.
  void Buy(
    URedwoodClientInterface *Redwood,
    int32 Price,
    int32 WaitMs,
    TFunction<void(const FRedwoodPluginResult &)> Then
  ) {
    CallEcho(
      Redwood,
      TEXT("buy"),
      {{TEXT("cosmeticId"), MakeShared<FJsonValueString>(TEXT("hat"))},
       {TEXT("price"), MakeShared<FJsonValueNumber>(Price)},
       {TEXT("waitMs"), MakeShared<FJsonValueNumber>(WaitMs)}},
      ERedwoodPluginHost::Realm,
      Then
    );
  }

} // namespace

// A step ends at its first failed check, and is destroyed soon after. So the
// steps below return when a check fails that more callbacks would follow.

DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FSagasLogin);
void FSagasLogin::Initialize() {
  Redwood->GetSagas()->OnSagaSettledNative.AddLambda(
    [](const FRedwoodSaga &Saga) { SagasSettled.FindOrAdd(Saga.Id)++; }
  );
  ConnectAndLogin(Redwood, true, [this]() {
    if (!CurrentTest->TestTrue(TEXT("Logged in"), Redwood->IsLoggedIn())) {
      return;
    }
    Redwood->InitializeConnectionForFirstRealm(
      FRedwoodSocketConnectedDelegate::CreateLambda(
        [this](const FRedwoodSocketConnected &Result) {
          CurrentTest->TestEqual(TEXT("Realm"), Result.Error, TEXT(""));
          Context->bIsCurrentTestComplete = true;
        }
      )
    );
  });
}

// A character that may buy the hat, and a player who can pay for some.
DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FSagasPrepare);
void FSagasPrepare::Initialize() {
  Redwood->CreateCharacter(
    TEXT("Buyer"),
    NewObject<USIOJsonObject>(),
    FRedwoodGetCharacterOutputDelegate::CreateLambda(
      [this](const FRedwoodGetCharacterOutput &Output) {
        if (!CurrentTest->TestEqual(
              TEXT("Character"), Output.Error, TEXT("")
            )) {
          return;
        }
        Redwood->SetSelectedCharacter(Output.Character.Id);
        CallEcho(
          Redwood,
          TEXT("unlock"),
          {{TEXT("cosmeticId"), MakeShared<FJsonValueString>(TEXT("hat"))}},
          ERedwoodPluginHost::Realm,
          [this](const FRedwoodPluginResult &Unlocked) {
            if (!CurrentTest->TestEqual(
                  TEXT("Unlock"), Unlocked.Error, TEXT("")
                )) {
              return;
            }
            CallEcho(
              Redwood,
              TEXT("gems"),
              {{TEXT("amount"), MakeShared<FJsonValueNumber>(10)}},
              ERedwoodPluginHost::Director,
              [this](const FRedwoodPluginResult &Gems) {
                CurrentTest->TestEqual(TEXT("Gems"), Gems.Error, TEXT(""));
                Context->bIsCurrentTestComplete = true;
              }
            );
          }
        );
      }
    )
  );
}

// The outcome is in the answer, and is pushed as well.
DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FSagasSettledInAnswer);
void FSagasSettledInAnswer::Initialize() {
  Buy(Redwood, 1, 5000, [this](const FRedwoodPluginResult &Result) {
    if (!CurrentTest->TestEqual(TEXT("Error"), Result.Error, TEXT("")) ||
        !CurrentTest->TestTrue(TEXT("Has a saga"), Result.Saga.IsSet())) {
      return;
    }
    const FRedwoodSaga Saga = *Result.Saga;
    CurrentTest->TestTrue(
      TEXT("Completed"), Saga.Status == ERedwoodSagaStatus::Completed
    );
    CurrentTest->TestEqual(TEXT("Type"), Saga.Type, TEXT("buy-cosmetic"));
    FPluginTestPurchase Purchase;
    CurrentTest->TestTrue(TEXT("Output"), Saga.GetOutput(Purchase));
    CurrentTest->TestEqual(TEXT("Hat"), Purchase.CosmeticId, TEXT("hat"));
    CurrentTest->TestEqual(
      TEXT("Settled before the callback"), SagasSettled.FindRef(Saga.Id), 1
    );
    if (CurrentTest->HasAnyErrors()) {
      return;
    }
    AfterSeconds(1, [this, Saga]() {
      CurrentTest->TestEqual(TEXT("Once"), SagasSettled.FindRef(Saga.Id), 1);
      Context->bIsCurrentTestComplete = true;
    });
  });
}

DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FSagasFailed);
void FSagasFailed::Initialize() {
  Buy(Redwood, 1000, 5000, [this](const FRedwoodPluginResult &Result) {
    CurrentTest->TestTrue(TEXT("The call worked"), Result.bSuccess);
    if (CurrentTest->TestTrue(TEXT("Has a saga"), Result.Saga.IsSet())) {
      CurrentTest->TestTrue(
        TEXT("Failed"), Result.Saga->Status == ERedwoodSagaStatus::Failed
      );
      CurrentTest->TestEqual(
        TEXT("Why"), Result.Saga->FailureCode, TEXT("insufficient_gems")
      );
    }
    Context->bIsCurrentTestComplete = true;
  });
}

// The answer says pending, and the outcome is pushed.
DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FSagasSettledLater);
void FSagasSettledLater::Initialize() {
  Buy(Redwood, 1, 0, [this](const FRedwoodPluginResult &Result) {
    if (!CurrentTest->TestTrue(TEXT("Has a saga"), Result.Saga.IsSet())) {
      return;
    }
    if (!CurrentTest->TestTrue(TEXT("Pending"), Result.Saga->IsPending())) {
      return;
    }
    Redwood->GetSagas()->Wait(
      Result.Saga->Id,
      FRedwoodSagaDelegate::CreateLambda([this](const FRedwoodSaga &Saga) {
        CurrentTest->TestTrue(
          TEXT("Completed"), Saga.Status == ERedwoodSagaStatus::Completed
        );
        CurrentTest->TestEqual(
          TEXT("None pending"), Redwood->GetSagas()->GetPending().Num(), 0
        );
        if (CurrentTest->HasAnyErrors()) {
          return;
        }
        // The backend tells the same, and leaves out what it doesn't know.
        Redwood->GetSagas()->Get(
          {Saga.Id, TEXT("nope")},
          FRedwoodGetSagasOutputDelegate::CreateLambda(
            [this,
             Id =
               Saga.Id](const FString &Error, const TArray<FRedwoodSaga> &Got) {
              CurrentTest->TestEqual(TEXT("Get"), Error, TEXT(""));
              CurrentTest->TestEqual(TEXT("Only its own"), Got.Num(), 1);
              CurrentTest->TestEqual(TEXT("Once"), SagasSettled.FindRef(Id), 1);
              Context->bIsCurrentTestComplete = true;
            }
          )
        );
      })
    );
  });
}

// The outcome is pushed while the player isn't connected to the director.
DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FSagasSettledOffline);
void FSagasSettledOffline::Initialize() {
  Redwood->GetDirectorConnection()->Disconnect();
  Buy(Redwood, 1, 0, [this](const FRedwoodPluginResult &Result) {
    if (!CurrentTest->TestEqual(TEXT("Error"), Result.Error, TEXT("")) ||
        !CurrentTest->TestTrue(TEXT("Has a saga"), Result.Saga.IsSet())) {
      return;
    }
    const FString Id = Result.Saga->Id;
    AfterSeconds(2, [this, Id]() {
      CurrentTest->TestFalse(TEXT("Offline"), Redwood->IsDirectorConnected());
      CurrentTest->TestEqual(
        TEXT("Nothing heard"), Redwood->GetSagas()->GetPending().Num(), 1
      );
      if (CurrentTest->HasAnyErrors()) {
        return;
      }
      Redwood->GetSagas()->Wait(
        Id,
        FRedwoodSagaDelegate::CreateLambda([this](const FRedwoodSaga &Saga) {
          CurrentTest->TestTrue(
            TEXT("Completed"), Saga.Status == ERedwoodSagaStatus::Completed
          );
          if (CurrentTest->HasAnyErrors()) {
            return;
          }
          AfterSeconds(1, [this, Id = Saga.Id]() {
            CurrentTest->TestEqual(TEXT("Once"), SagasSettled.FindRef(Id), 1);
            Context->bIsCurrentTestComplete = true;
          });
        })
      );
      ConnectAndLogin(Redwood, false, []() {});
    });
  });
}

bool FClientSagasTest::RunTest(const FString &Parameters) {
  URedwoodClientInterface *Redwood = NewObject<URedwoodClientInterface>();
  UAsyncTestContext *Context = NewObject<UAsyncTestContext>();

  Redwood->AddToRoot();
  Context->AddToRoot();
  SagasSettled.Reset();
  SagasUsername = FGuid::NewGuid().ToString().Left(20);

  ADD_LATENT_AUTOMATION_COMMAND(FSagasLogin(Redwood, Context, 0));
  ADD_LATENT_AUTOMATION_COMMAND(FSagasPrepare(Redwood, Context, 1));
  ADD_LATENT_AUTOMATION_COMMAND(FSagasSettledInAnswer(Redwood, Context, 2));
  ADD_LATENT_AUTOMATION_COMMAND(FSagasFailed(Redwood, Context, 3));
  ADD_LATENT_AUTOMATION_COMMAND(FSagasSettledLater(Redwood, Context, 4));
  ADD_LATENT_AUTOMATION_COMMAND(FSagasSettledOffline(Redwood, Context, 5));

  ADD_LATENT_AUTOMATION_COMMAND(FWaitForEnd(Redwood, Context, 6));

  Context->Start();

  return true;
}
