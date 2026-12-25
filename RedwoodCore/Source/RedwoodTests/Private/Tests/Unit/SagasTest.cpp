// Copyright Incanta Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

#include "PluginTestTypes.h"
#include "Plugins/RedwoodClientSagas.h"
#include "Plugins/RedwoodPluginLibrary.h"
#include "Plugins/RedwoodSagaTracker.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FSagaTrackerTest,
  "Redwood.Unit.Plugins.SagaTracker",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FSagasTest,
  "Redwood.Unit.Plugins.Sagas",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

namespace {

  TSharedPtr<FJsonValue> ParseSagaJson(const FString &Text) {
    TSharedPtr<FJsonValue> Value;
    FJsonSerializer::Deserialize(
      TJsonReaderFactory<TCHAR>::Create(Text), Value
    );
    return Value;
  }

  FRedwoodSaga MakeSaga(const FString &Id, ERedwoodSagaStatus Status) {
    FRedwoodSaga Saga;
    Saga.Id = Id;
    Saga.Status = Status;
    return Saga;
  }

  constexpr ERedwoodSagaStatus Pending = ERedwoodSagaStatus::Pending;
  constexpr ERedwoodSagaStatus Completed = ERedwoodSagaStatus::Completed;
  constexpr ERedwoodSagaStatus Failed = ERedwoodSagaStatus::Failed;

} // namespace

bool FSagaTrackerTest::RunTest(const FString &Parameters) {
  FRedwoodSaga Saga;
  TestTrue(
    TEXT("Reads a plugin's answer"),
    FRedwoodSaga::FromJson(
      ParseSagaJson(TEXT(
        R"({"saga":{"id":"1","owner":"plugin:echo","type":"buy","status":"completed","failure":null,"output":{"cosmeticId":"hat"}}})"
      )),
      Saga
    )
  );
  TestEqual(TEXT("Id"), Saga.Id, TEXT("1"));
  TestEqual(TEXT("Owner"), Saga.Owner, TEXT("plugin:echo"));
  TestEqual(TEXT("Type"), Saga.Type, TEXT("buy"));
  TestTrue(TEXT("Completed"), Saga.Status == Completed);
  FPluginTestPurchase Purchase;
  TestTrue(TEXT("Output"), Saga.GetOutput(Purchase));
  TestEqual(TEXT("Cosmetic"), Purchase.CosmeticId, TEXT("hat"));

  TestTrue(
    TEXT("Reads a saga itself"),
    FRedwoodSaga::FromJson(
      ParseSagaJson(TEXT(
        R"({"id":"2","owner":"core","type":"t","status":"failed","failure":{"code":"poor","message":"Too poor"},"output":null})"
      )),
      Saga
    )
  );
  TestTrue(TEXT("Failed"), Saga.Status == Failed);
  TestEqual(TEXT("Failure code"), Saga.FailureCode, TEXT("poor"));
  TestEqual(TEXT("Failure message"), Saga.FailureMessage, TEXT("Too poor"));
  TestFalse(TEXT("No output"), Saga.Output.IsValid());

  for (const TCHAR *Other :
       {TEXT("null"),
        TEXT("[1]"),
        TEXT(R"({"saga":"x"})"),
        TEXT(R"({"id":"3","owner":"core","type":"t"})"),
        TEXT(R"({"id":"3","owner":"core","type":"t","status":"odd"})")}) {
    TestFalse(Other, FRedwoodSaga::FromJson(ParseSagaJson(Other), Saga));
  }
  TestEqual(TEXT("Left alone"), Saga.Id, TEXT("2"));

  FRedwoodSagaTracker Tracker;
  TestFalse(TEXT("Pending"), Tracker.Observe(MakeSaga(TEXT("a"), Pending), 0));
  TestTrue(TEXT("Is pending"), Tracker.GetPending().Contains(TEXT("a")));
  TestTrue(TEXT("First"), Tracker.Observe(MakeSaga(TEXT("a"), Completed), 0));
  TestFalse(TEXT("Again"), Tracker.Observe(MakeSaga(TEXT("a"), Completed), 0));
  TestFalse(
    TEXT("Late pending"), Tracker.Observe(MakeSaga(TEXT("a"), Pending), 0)
  );
  TestEqual(TEXT("None pending"), Tracker.GetPending().Num(), 0);

  Tracker.Observe(MakeSaga(TEXT("b"), Failed), 3600);
  TestNotNull(TEXT("An hour"), Tracker.FindSettled(TEXT("a")));
  Tracker.Observe(MakeSaga(TEXT("c"), Failed), 3601);
  TestNull(TEXT("Over an hour"), Tracker.FindSettled(TEXT("a")));
  TestNotNull(TEXT("Newer"), Tracker.FindSettled(TEXT("b")));

  for (int32 Index = 0; Index < FRedwoodSagaTracker::SettledLimit - 1;
       Index++) {
    Tracker.Observe(MakeSaga(FString::FromInt(Index), Completed), 3602);
  }
  TestNull(TEXT("Over the limit"), Tracker.FindSettled(TEXT("b")));
  TestNotNull(TEXT("Within the limit"), Tracker.FindSettled(TEXT("c")));
  return true;
}

// Without a backend.
bool FSagasTest::RunTest(const FString &Parameters) {
  URedwoodClientSagas *Sagas = NewObject<URedwoodClientSagas>();
  TArray<FString> Seen;
  Sagas->OnSagaSettledNative.AddLambda([&](const FRedwoodSaga &Saga) {
    Seen.Add(TEXT("settled ") + Saga.Id);
  });
  const auto Wait = [&](const TCHAR *Id) {
    Sagas->Wait(
      Id, FRedwoodSagaDelegate::CreateLambda([&Seen](const FRedwoodSaga &Saga) {
        Seen.Add(TEXT("waited ") + Saga.Id);
      })
    );
  };
  const auto Saw = [&](const TCHAR *What, const TArray<FString> &Expected) {
    TestEqual(What, Seen, Expected);
    Seen.Reset();
  };

  // Before the first login, as a game that kept an id from its last run does.
  Wait(TEXT("a"));
  Sagas->HandleLoggedIn(TEXT("player 1"));
  Sagas->Track(MakeSaga(TEXT("a"), Pending));
  Saw(TEXT("Pending"), {});
  TestEqual(TEXT("One pending"), Sagas->GetPending().Num(), 1);
  Wait(TEXT("a"));
  Sagas->Track(MakeSaga(TEXT("a"), Completed));
  Sagas->Track(MakeSaga(TEXT("a"), Completed));
  Saw(
    TEXT("Settles once"),
    {TEXT("waited a"), TEXT("waited a"), TEXT("settled a")}
  );
  Wait(TEXT("a"));
  Saw(TEXT("Settled already"), {TEXT("waited a")});

  Sagas->Track(MakeSaga(TEXT("b"), Pending));
  Wait(TEXT("b"));
  Sagas->HandleLoggedIn(TEXT("player 1"));
  TestEqual(TEXT("The same player"), Sagas->GetPending().Num(), 1);
  Sagas->HandleLoggedIn(TEXT("player 2"));
  TestEqual(TEXT("Another player"), Sagas->GetPending().Num(), 0);
  Sagas->Track(MakeSaga(TEXT("b"), Completed));
  Saw(TEXT("Waits of the other player are gone"), {TEXT("settled b")});

  // What Blueprints use.
  TSharedPtr<FJsonValue> Json = ParseSagaJson(TEXT(
    R"({"saga":{"id":"c","owner":"core","type":"t","status":"completed","output":"done"}})"
  ));
  USIOJsonValue *Value = NewObject<USIOJsonValue>();
  Value->SetRootValue(Json);
  FRedwoodSaga Saga;
  TestTrue(
    TEXT("Finds the saga"),
    URedwoodPluginLibrary::GetSagaFromPluginResult(Value, Saga)
  );
  // Blueprints copy structs this way, which has to keep the output.
  FRedwoodSaga Copy;
  FRedwoodSaga::StaticStruct()->CopyScriptStruct(&Copy, &Saga);
  TestEqual(
    TEXT("Output"),
    URedwoodPluginLibrary::GetSagaOutput(Copy)->GetRootValue()->AsString(),
    TEXT("done")
  );
  TestFalse(
    TEXT("No saga"),
    URedwoodPluginLibrary::GetSagaFromPluginResult(nullptr, Saga)
  );
  return true;
}
