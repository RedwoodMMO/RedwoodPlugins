// Copyright Incanta Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

#include "PluginTestTypes.h"
#include "Plugins/RedwoodServerPlugins.h"
#include "Types/RedwoodTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FServerPluginsTest,
  "Redwood.Unit.Plugins.Server",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

namespace {

  TSharedPtr<FJsonValue> ParseServerJson(const FString &Text) {
    TSharedPtr<FJsonValue> Value;
    FJsonSerializer::Deserialize(
      TJsonReaderFactory<TCHAR>::Create(Text), Value
    );
    return Value;
  }

} // namespace

// Without a sidecar.
bool FServerPluginsTest::RunTest(const FString &Parameters) {
  URedwoodServerPlugins *Plugins = NewObject<URedwoodServerPlugins>();

  FString Code;
  Plugins->Call<FPluginTestText, FPluginTestEcho>(
    TEXT("echo"),
    TEXT("echo"),
    {TEXT("hello")},
    FRedwoodPluginCallOptions(),
    Plugins,
    [&](const FRedwoodPluginResult &Result, const FPluginTestEcho &) {
      Code = Result.ErrorCode;
    }
  );
  TestEqual(TEXT("Answers at once"), Code, RedwoodPluginErrors::NotConnected);

  TArray<FString> Seen;
  Plugins->Listen<FPluginTestText>(
    TEXT("echo"),
    TEXT("ping"),
    Plugins,
    [&](const FPluginTestText &Text, const FRedwoodServerPluginEvent &Event) {
      Seen.Add(
        Text.Text + TEXT(":") + FString::Join(Event.CharacterIds, TEXT(","))
      );
      TestEqual(TEXT("Nobody is here"), Event.Players.Num(), 0);
    }
  );
  const FDelegateHandle Stopped = Plugins->Listen(
    TEXT("echo"),
    TEXT("ping"),
    FRedwoodServerPluginEventDelegate::CreateLambda(
      [&](const FRedwoodServerPluginEvent &) { Seen.Add(TEXT("stopped")); }
    )
  );
  Plugins->StopListening(Stopped);
  Plugins->HandleEvent(ParseServerJson(TEXT(
    R"({"plugin":"echo","event":"ping","payload":{"text":"a"},"characterIds":["1","2"]})"
  )));
  Plugins->HandleEvent(ParseServerJson(TEXT(
    R"({"plugin":"echo","event":"ping","payload":{"text":"b"},"characterIds":null})"
  )));
  Plugins->HandleEvent(ParseServerJson(
    TEXT(R"({"plugin":"other","event":"ping","payload":{"text":"c"}})")
  ));
  TestEqual(TEXT("Events"), Seen, {TEXT("a:1,2"), TEXT("b:")});

  FRedwoodCharacterOp Op;
  FPluginTestPurchase Purchase;
  TestTrue(TEXT("No payload"), Op.GetPayload(Purchase));
  Op.Payload = NewObject<USIOJsonObject>();
  Op.Payload->SetRootObject(
    ParseServerJson(TEXT(R"({"cosmeticId":"hat"})"))->AsObject()
  );
  TestTrue(TEXT("Payload"), Op.GetPayload(Purchase));
  TestEqual(TEXT("Cosmetic"), Purchase.CosmeticId, TEXT("hat"));
  return true;
}
