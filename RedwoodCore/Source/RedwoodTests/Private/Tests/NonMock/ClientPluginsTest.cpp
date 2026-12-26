// Copyright Incanta Games. All Rights Reserved.

// Needs a backend with the `echo` plugin (its `test` config environment).

#include "../../TestCommon.h"

#include "../Unit/PluginTestTypes.h"
#include "Plugins/RedwoodClientPlugins.h"
#include "SocketIONative.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FClientPluginsTest,
  "Redwood.NonMock.Client.Plugins",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

namespace {

  FRedwoodPluginCallOptions OnHost(ERedwoodPluginHost Host) {
    FRedwoodPluginCallOptions Options;
    Options.Host = Host;
    return Options;
  }

} // namespace

DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FPluginsBeforeConnecting);
void FPluginsBeforeConnecting::Initialize() {
  bool bAnswered = false;
  Redwood->GetPlugins()->Call(
    TEXT("echo"),
    TEXT("echo"),
    nullptr,
    FRedwoodPluginCallOptions(),
    FRedwoodPluginResultDelegate::CreateLambda(
      [&](const FRedwoodPluginResult &Result) {
        bAnswered = true;
        CurrentTest->TestEqual(
          TEXT("Before connecting"),
          Result.ErrorCode,
          RedwoodPluginErrors::NotConnected
        );
      }
    )
  );
  CurrentTest->TestTrue(TEXT("Answers at once"), bAnswered);
  Context->bIsCurrentTestComplete = true;
}

DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FPluginsLogin);
void FPluginsLogin::Initialize() {
  Redwood->InitializeDirectorConnection(
    FRedwoodSocketConnectedDelegate::CreateLambda(
      [this](const FRedwoodSocketConnected &Result) {
        CurrentTest->TestEqual(TEXT("Connected"), Result.Error, TEXT(""));
        const FString Name = FGuid::NewGuid().ToString().Left(20);
        Redwood->Register(
          Name,
          TEXT("password"),
          FRedwoodAuthUpdateDelegate::CreateLambda(
            [this, Name](const FRedwoodAuthUpdate &) {
              Redwood->Login(
                Name,
                TEXT("password"),
                TEXT("local"),
                false,
                FRedwoodAuthUpdateDelegate::CreateLambda(
                  [this](const FRedwoodAuthUpdate &Update) {
                    CurrentTest->TestEqual(
                      TEXT("Logged in"),
                      Update.Type,
                      ERedwoodAuthUpdateType::Success
                    );
                    Context->bIsCurrentTestComplete = true;
                  }
                )
              );
            }
          )
        );
      }
    )
  );
}

DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FPluginsConnectRealm);
void FPluginsConnectRealm::Initialize() {
  Redwood->InitializeConnectionForFirstRealm(
    FRedwoodSocketConnectedDelegate::CreateLambda(
      [this](const FRedwoodSocketConnected &Result) {
        CurrentTest->TestEqual(TEXT("Realm"), Result.Error, TEXT(""));
        Context->bIsCurrentTestComplete = true;
      }
    )
  );
}

// Calls both sides with structs.
DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FPluginsTypedCalls);
void FPluginsTypedCalls::Initialize() {
  Redwood->GetPlugins()->Call<FPluginTestText, FPluginTestEcho>(
    TEXT("echo"),
    TEXT("echo"),
    {TEXT("hello")},
    OnHost(ERedwoodPluginHost::Director),
    Context,
    [this](const FRedwoodPluginResult &Result, const FPluginTestEcho &Echo) {
      CurrentTest->TestEqual(TEXT("Director error"), Result.Error, TEXT(""));
      CurrentTest->TestEqual(TEXT("Text"), Echo.Text, TEXT("hello"));
      CurrentTest->TestEqual(TEXT("Side"), Echo.Side, TEXT("director"));

      Redwood->GetPlugins()->Call<FPluginTestText, FPluginTestEcho>(
        TEXT("echo"),
        TEXT("echo"),
        {TEXT("realm")},
        FRedwoodPluginCallOptions::Realm(),
        Context,
        [this](
          const FRedwoodPluginResult &RealmResult, const FPluginTestEcho &Realm
        ) {
          CurrentTest->TestEqual(
            TEXT("Realm error"), RealmResult.Error, TEXT("")
          );
          CurrentTest->TestEqual(TEXT("Side"), Realm.Side, TEXT("realm"));
          Context->bIsCurrentTestComplete = true;
        }
      );
    }
  );
}

// The plugin runtime's own refusals, and a result that isn't a struct.
DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FPluginsRefusals);
void FPluginsRefusals::Initialize() {
  TSharedRef<int32> Left = MakeShared<int32>(5);
  const auto Expect = [this, Left](
                        const TCHAR *Method,
                        const TSharedPtr<FJsonValue> &Payload,
                        const TCHAR *Code
                      ) {
    Redwood->GetPlugins()->Call(
      TEXT("echo"),
      Method,
      Payload,
      FRedwoodPluginCallOptions(),
      FRedwoodPluginResultDelegate::CreateLambda(
        [this, Left, Method, Code](const FRedwoodPluginResult &Result) {
          CurrentTest->TestEqual(Method, Result.ErrorCode, Code);
          CurrentTest->TestFalse(Method, Result.bSuccess);
          CurrentTest->TestEqual(
            TEXT("Only fail gives details"),
            Result.Value.IsValid(),
            FCString::Strcmp(Method, TEXT("fail")) == 0
          );
          Context->bIsCurrentTestComplete = --*Left == 0;
        }
      )
    );
  };
  Expect(TEXT("nope"), nullptr, TEXT("unknown_method"));
  Expect(TEXT("echo"), MakeShared<FJsonValueNumber>(5), TEXT("invalid_input"));
  Expect(TEXT("crash"), nullptr, TEXT("internal"));
  Expect(TEXT("fail"), nullptr, TEXT("echo_failed"));
  // The plugin's own time limit answers before the SDK's.
  Expect(TEXT("slow"), nullptr, TEXT("timeout"));
}

DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FPluginsList);
void FPluginsList::Initialize() {
  Redwood->GetPlugins()->List(
    ERedwoodPluginHost::Director,
    FRedwoodListPluginsOutputDelegate::CreateLambda(
      [this](
        const FString &Error, const TArray<FRedwoodPluginSummary> &Plugins
      ) {
        CurrentTest->TestEqual(TEXT("List error"), Error, TEXT(""));
        const FRedwoodPluginSummary *Echo =
          Plugins.FindByPredicate([](const FRedwoodPluginSummary &Plugin) {
            return Plugin.Name == TEXT("echo");
          });
        CurrentTest->TestTrue(
          TEXT("Lists echo and its methods"),
          Echo && Echo->Methods.Contains(TEXT("pushMe"))
        );
        Context->bIsCurrentTestComplete = true;
      }
    )
  );
}

DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FPluginsEvents);
void FPluginsEvents::Initialize() {
  URedwoodClientPlugins *Plugins = Redwood->GetPlugins();
  TSharedRef<int32> Stopped = MakeShared<int32>(0);
  const FDelegateHandle Handle = Plugins->Listen<FPluginTestPinged>(
    TEXT("echo"),
    TEXT("pinged"),
    Context,
    [Stopped](const FPluginTestPinged &, ERedwoodPluginHost) { ++*Stopped; }
  );
  Plugins->StopListening(Handle);

  Plugins->Listen<FPluginTestPinged>(
    TEXT("echo"),
    TEXT("pinged"),
    Context,
    [this, Stopped](const FPluginTestPinged &Pinged, ERedwoodPluginHost Host) {
      CurrentTest->TestEqual(TEXT("Side"), Pinged.Side, TEXT("director"));
      CurrentTest->TestEqual(TEXT("Echo"), Pinged.Echo.Text, TEXT("ping"));
      CurrentTest->TestTrue(TEXT("Host"), Host == ERedwoodPluginHost::Director);
      CurrentTest->TestEqual(TEXT("Stopped listening"), *Stopped, 0);
      Context->bIsCurrentTestComplete = true;
    }
  );
  Plugins->Call(
    TEXT("echo"),
    TEXT("pushMe"),
    FRedwoodPluginJson::From(FPluginTestText{TEXT("ping")}),
    FRedwoodPluginCallOptions(),
    FRedwoodPluginResultDelegate()
  );
}

// Logging out ends a call too, so that it doesn't end as the next player's.
DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FPluginsLogout);
void FPluginsLogout::Initialize() {
  TSharedRef<FString> Code = MakeShared<FString>();
  Redwood->GetPlugins()->Call(
    TEXT("echo"),
    TEXT("slow"),
    nullptr,
    FRedwoodPluginCallOptions(),
    FRedwoodPluginResultDelegate::CreateLambda(
      [Code](const FRedwoodPluginResult &Result) { *Code = Result.ErrorCode; }
    )
  );
  Redwood->Logout();
  CurrentTest->TestEqual(
    TEXT("Logged out"), *Code, RedwoodPluginErrors::Timeout
  );
  Context->bIsCurrentTestComplete = true;
}

// Losing the connection ends a call at once, though its answer can't come.
DEFINE_REDWOOD_LATENT_AUTOMATION_COMMAND(FPluginsLostConnection);
void FPluginsLostConnection::Initialize() {
  const double Start = FPlatformTime::Seconds();
  Redwood->GetPlugins()->Call(
    TEXT("echo"),
    TEXT("slow"),
    nullptr,
    FRedwoodPluginCallOptions(),
    FRedwoodPluginResultDelegate::CreateLambda(
      [this, Start](const FRedwoodPluginResult &Result) {
        CurrentTest->TestEqual(
          TEXT("Lost"), Result.ErrorCode, RedwoodPluginErrors::Timeout
        );
        CurrentTest->TestTrue(
          TEXT("Lost, not answered"), Result.Error.Contains(TEXT("connection"))
        );
        CurrentTest->TestTrue(
          TEXT("At once"), FPlatformTime::Seconds() - Start < 5
        );
        Context->bIsCurrentTestComplete = true;
      }
    )
  );
  Redwood->GetDirectorConnection()->Disconnect();
}

bool FClientPluginsTest::RunTest(const FString &Parameters) {
  URedwoodClientInterface *Redwood = NewObject<URedwoodClientInterface>();
  UAsyncTestContext *Context = NewObject<UAsyncTestContext>();

  Redwood->AddToRoot();
  Context->AddToRoot();

  ADD_LATENT_AUTOMATION_COMMAND(FPluginsBeforeConnecting(Redwood, Context, 0));
  ADD_LATENT_AUTOMATION_COMMAND(FPluginsLogin(Redwood, Context, 1));
  ADD_LATENT_AUTOMATION_COMMAND(FPluginsConnectRealm(Redwood, Context, 2));
  ADD_LATENT_AUTOMATION_COMMAND(FPluginsTypedCalls(Redwood, Context, 3));
  ADD_LATENT_AUTOMATION_COMMAND(FPluginsRefusals(Redwood, Context, 4));
  ADD_LATENT_AUTOMATION_COMMAND(FPluginsList(Redwood, Context, 5));
  ADD_LATENT_AUTOMATION_COMMAND(FPluginsEvents(Redwood, Context, 6));
  ADD_LATENT_AUTOMATION_COMMAND(FPluginsLogout(Redwood, Context, 7));
  ADD_LATENT_AUTOMATION_COMMAND(FPluginsLogin(Redwood, Context, 8));
  ADD_LATENT_AUTOMATION_COMMAND(FPluginsLostConnection(Redwood, Context, 9));

  ADD_LATENT_AUTOMATION_COMMAND(FWaitForEnd(Redwood, Context, 10));

  Context->Start();

  return true;
}
