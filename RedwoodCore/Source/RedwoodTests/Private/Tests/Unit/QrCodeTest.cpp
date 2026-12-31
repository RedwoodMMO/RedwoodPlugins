// Copyright Incanta Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Engine/Texture2D.h"

#include "RedwoodQrCodeLibrary.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
  FQrCodeTest,
  "Redwood.Unit.QrCode",
  EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
);

bool FQrCodeTest::RunTest(const FString &Parameters) {
  int32 Size = 0;
  TArray<bool> Modules;

  TestTrue(
    TEXT("Encodes a short text"),
    URedwoodQrCodeLibrary::EncodeQrCode(TEXT("HELLO WORLD"), Size, Modules)
  );
  TestEqual(TEXT("Uses the smallest version"), Size, 21);
  if (!TestEqual(TEXT("Has all modules"), Modules.Num(), Size * Size)) {
    return false;
  }

  // Finders: a dark ring of 7 by 7, a light ring, and a dark middle
  const auto TestFinder = [&](const TCHAR *What, int32 Left, int32 Top) {
    bool bMatches = true;
    for (int32 Y = 0; Y < 7; Y++) {
      for (int32 X = 0; X < 7; X++) {
        const int32 Distance = FMath::Max(FMath::Abs(X - 3), FMath::Abs(Y - 3));
        bMatches &= Modules[(Top + Y) * Size + Left + X] == (Distance != 2);
      }
    }
    TestTrue(What, bMatches);
  };
  TestFinder(TEXT("Top left finder"), 0, 0);
  TestFinder(TEXT("Top right finder"), Size - 7, 0);
  TestFinder(TEXT("Bottom left finder"), 0, Size - 7);
  TestTrue(
    TEXT("Encodes the longest text"),
    URedwoodQrCodeLibrary::EncodeQrCode(
      FString::ChrN(2953, TEXT('a')), Size, Modules
    )
  );
  TestEqual(TEXT("Uses the largest version"), Size, 177);
  TestFalse(
    TEXT("Refuses a text that is too long"),
    URedwoodQrCodeLibrary::EncodeQrCode(
      FString::ChrN(2954, TEXT('a')), Size, Modules
    )
  );
  TestEqual(TEXT("Has no size without a code"), Size, 0);
  TestNull(
    TEXT("Makes no texture without a code"),
    URedwoodQrCodeLibrary::MakeQrCodeTexture(FString::ChrN(2954, TEXT('a')))
  );

  const UTexture2D *Texture =
    URedwoodQrCodeLibrary::MakeQrCodeTexture(TEXT("HELLO WORLD"), 2, 4);
  if (TestNotNull(TEXT("Makes a texture"), Texture)) {
    TestEqual(TEXT("With a border"), Texture->GetSizeX(), (21 + 8) * 2);
  }

  return true;
}
