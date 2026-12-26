// Copyright Incanta Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Engine/World.h"

#include "RedwoodCommonGameSubsystem.h"
#include "RedwoodEditorSettings.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FUseBackendTest,
  "Redwood.Unit.UseBackend",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

// Without a world, as while a map loads, the answer has to be the one the game
// got before. This runs in the editor, where that is the PIE setting's.
bool FUseBackendTest::RunTest(const FString &Parameters) {
  URedwoodEditorSettings *Settings =
    GetMutableDefault<URedwoodEditorSettings>();
  TGuardValue<bool> Restore(Settings->bUseBackendInPIE, false);
  UWorld *PIE = UWorld::CreateWorld(EWorldType::PIE, false);
  UWorld *Game = UWorld::CreateWorld(EWorldType::Game, false);

  for (const bool bUse : {false, true}) {
    Settings->bUseBackendInPIE = bUse;
    TestEqual(
      TEXT("PIE"), URedwoodCommonGameSubsystem::ShouldUseBackend(PIE), bUse
    );
    TestEqual(
      TEXT("No world"),
      URedwoodCommonGameSubsystem::ShouldUseBackend(nullptr),
      bUse
    );
    TestTrue(
      TEXT("A game"), URedwoodCommonGameSubsystem::ShouldUseBackend(Game)
    );
  }

  PIE->DestroyWorld(false);
  Game->DestroyWorld(false);
  return true;
}
