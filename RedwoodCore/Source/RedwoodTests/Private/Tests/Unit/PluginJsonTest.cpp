// Copyright Incanta Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Dom/JsonObject.h"
#include "EdGraphSchema_K2.h"
#include "Kismet2/StructureEditorUtils.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"
#include "PluginTestTypes.h"
#include "Plugins/RedwoodPluginJson.h"
#include "SIOJConvert.h"
#include "UObject/StructOnScope.h"
#if __has_include("StructUtils/UserDefinedStruct.h")
  #include "StructUtils/UserDefinedStruct.h"
#else
  #include "Engine/UserDefinedStruct.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FPluginJsonTest,
  "Redwood.Unit.Plugins.Json",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

namespace {

  TSharedPtr<FJsonObject> Parse(const TCHAR *Json) {
    return USIOJConvert::ToJsonObject(FString(Json));
  }

} // namespace

bool FPluginJsonTest::RunTest(const FString &Parameters) {
  FPluginTestPayload Payload;
  Payload.MailId = TEXT("m1");
  Payload.bUnreadOnly = true;
  Payload.blocked = true;
  Payload.State = EPluginTestState::Taken;
  Payload.Item = {TEXT("i1"), true};
  Payload.Items = {{TEXT("i2"), true}, {TEXT("i3"), false}};
  Payload.BySlot.Add(TEXT("Main_Hand_Left"), {TEXT("i4"), true});
  Payload.Currency.Add(TEXT("bGold"), 5);

  const TSharedPtr<FJsonValue> Value = FRedwoodPluginJson::From(Payload);
  if (!TestTrue(TEXT("Converts"), Value.IsValid())) {
    return false;
  }
  const TSharedPtr<FJsonObject> Json = Value->AsObject();
  TestEqual(TEXT("mailId"), Json->GetStringField(TEXT("mailId")), TEXT("m1"));
  TestTrue(TEXT("unreadOnly"), Json->GetBoolField(TEXT("unreadOnly")));
  TestFalse(TEXT("no bUnreadOnly"), Json->HasField(TEXT("bUnreadOnly")));
  TestTrue(TEXT("blocked"), Json->GetBoolField(TEXT("blocked")));
  TestEqual(TEXT("enum"), Json->GetStringField(TEXT("state")), TEXT("Taken"));
  const TSharedPtr<FJsonObject> Item = Json->GetObjectField(TEXT("item"));
  TestEqual(TEXT("itemId"), Item->GetStringField(TEXT("itemId")), TEXT("i1"));
  TestTrue(TEXT("nested"), Item->GetBoolField(TEXT("equipped")));
  TestTrue(
    TEXT("in an array"),
    Json->GetArrayField(TEXT("items"))[0]->AsObject()->GetBoolField(
      TEXT("equipped")
    )
  );
  TestTrue(
    TEXT("in a map, whose keys stay"),
    Json->GetObjectField(TEXT("bySlot"))
      ->GetObjectField(TEXT("Main_Hand_Left"))
      ->GetBoolField(TEXT("equipped"))
  );
  TestEqual(
    TEXT("other keys that look like booleans stay"),
    Json->GetObjectField(TEXT("currency"))->GetIntegerField(TEXT("bGold")),
    5
  );

  FPluginTestPayload Back;
  TestTrue(TEXT("Converts back"), FRedwoodPluginJson::To(Value, Back));
  TestTrue(
    TEXT("Is the same"),
    FPluginTestPayload::StaticStruct()->CompareScriptStruct(
      &Payload, &Back, PPF_None
    )
  );
  TestTrue(
    TEXT("Reading doesn't change the JSON"),
    Json->HasField(TEXT("unreadOnly")) && !Json->HasField(TEXT("bUnreadOnly"))
  );

  // What plugins may send: unknown, missing, and null fields, and the b.
  FPluginTestPayload Partial;
  Partial.MailId = TEXT("kept");
  TestTrue(
    TEXT("Reads a partial answer"),
    FRedwoodPluginJson::To(
      MakeShared<FJsonValueObject>(Parse(
        TEXT("{\"mailId\":null,\"bUnreadOnly\":true,\"new\":[1],\"count\":7}")
      )),
      Partial
    )
  );
  TestEqual(TEXT("null keeps"), Partial.MailId, TEXT("kept"));
  TestTrue(TEXT("the b works too"), Partial.bUnreadOnly);
  TestEqual(TEXT("count"), Partial.Count, 7);

  TestTrue(
    TEXT("Null is an empty answer"),
    FRedwoodPluginJson::To(MakeShared<FJsonValueNull>(), Partial)
  );
  AddExpectedError(TEXT("isn't an object"));
  TestFalse(
    TEXT("A string isn't a struct"),
    FRedwoodPluginJson::To(MakeShared<FJsonValueString>(TEXT("x")), Partial)
  );

  FPluginTestPayload Defaults;
  Defaults.MailId = TEXT("m2");
  const TSharedPtr<FJsonObject> Omitted =
    FRedwoodPluginJson::From(Defaults, true)->AsObject();
  TestEqual(TEXT("Only what was set"), Omitted->Values.Num(), 1);
  TestTrue(TEXT("mailId stays"), Omitted->HasField(TEXT("mailId")));

  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FPluginBlueprintJsonTest,
  "Redwood.Unit.Plugins.BlueprintJson",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

// Structs made in Blueprint have names like `bOpen_2_4F6A...` inside.
bool FPluginBlueprintJsonTest::RunTest(const FString &Parameters) {
  UUserDefinedStruct *Struct = FStructureEditorUtils::CreateUserDefinedStruct(
    GetTransientPackage(),
    MakeUniqueObjectName(
      GetTransientPackage(), UUserDefinedStruct::StaticClass()
    ),
    RF_Transient
  );
  if (!TestNotNull(TEXT("Struct"), Struct)) {
    return false;
  }
  const auto Add = [Struct](const FName &Category, const TCHAR *Name) {
    FEdGraphPinType Type;
    Type.PinCategory = Category;
    FStructureEditorUtils::AddVariable(Struct, Type);
    FStructureEditorUtils::RenameVariable(
      Struct, FStructureEditorUtils::GetVarDesc(Struct).Last().VarGuid, Name
    );
  };
  Add(UEdGraphSchema_K2::PC_Boolean, TEXT("bOpen"));
  Add(UEdGraphSchema_K2::PC_String, TEXT("MailId"));

  TSharedPtr<FJsonObject> Json =
    Parse(TEXT("{\"open\":true,\"mailId\":\"m1\"}"));
  FStructOnScope Data(Struct);
  TestTrue(
    TEXT("Reads"),
    FRedwoodPluginJson::ToStruct(
      MakeShared<FJsonValueObject>(Json), Struct, Data.GetStructMemory()
    )
  );
  const TSharedPtr<FJsonValue> Value =
    FRedwoodPluginJson::FromStruct(Struct, Data.GetStructMemory());
  if (!TestTrue(TEXT("Writes"), Value.IsValid())) {
    return false;
  }
  bool bOpen = false;
  FString MailId;
  TestTrue(
    TEXT("open"),
    Value->AsObject()->TryGetBoolField(TEXT("open"), bOpen) && bOpen
  );
  Value->AsObject()->TryGetStringField(TEXT("mailId"), MailId);
  TestEqual(TEXT("mailId"), MailId, TEXT("m1"));
  TestFalse(TEXT("no bOpen"), Value->AsObject()->HasField(TEXT("bOpen")));

  const FStructOnScope Empty(Struct);
  const TSharedPtr<FJsonValue> Omitted =
    FRedwoodPluginJson::FromStruct(Struct, Empty.GetStructMemory(), true);
  TestFalse(TEXT("Omits open"), Omitted->AsObject()->HasField(TEXT("open")));
  TestFalse(
    TEXT("Omits mailId"), Omitted->AsObject()->HasField(TEXT("mailId"))
  );
  return true;
}
