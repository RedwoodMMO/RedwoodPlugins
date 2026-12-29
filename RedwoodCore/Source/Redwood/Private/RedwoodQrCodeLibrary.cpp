// Copyright Incanta Games. All Rights Reserved.

#include "RedwoodQrCodeLibrary.h"

#include "Engine/Texture2D.h"
#include "Misc/CoreMisc.h"
#include "TextureResource.h"

#include "ThirdParty/QrCodeGenerator.h"

bool URedwoodQrCodeLibrary::EncodeQrCode(
  const FString &Text, int32 &OutSize, TArray<bool> &OutModules
) {
  OutSize = 0;
  OutModules.Reset();

  const FTCHARToUTF8 Utf8(*Text);
  RedwoodQrCode::FQrCode Code;
  if (!RedwoodQrCode::Encode(
        reinterpret_cast<const uint8 *>(Utf8.Get()),
        static_cast<size_t>(Utf8.Length()),
        RedwoodQrCode::EErrorCorrection::Low,
        Code
      )) {
    return false;
  }

  OutSize = Code.Size;
  OutModules.Reserve(Code.Size * Code.Size);
  for (const uint8 Module : Code.Modules) {
    OutModules.Add(Module != 0);
  }
  return true;
}

UTexture2D *URedwoodQrCodeLibrary::MakeQrCodeTexture(
  const FString &Text,
  int32 PixelsPerModule,
  int32 QuietZoneModules,
  FLinearColor DarkColor,
  FLinearColor LightColor
) {
  if (IsRunningDedicatedServer()) {
    return nullptr;
  }

  int32 Size = 0;
  TArray<bool> Modules;
  if (!EncodeQrCode(Text, Size, Modules)) {
    return nullptr;
  }

  // The largest code with these limits is 7760 pixels wide
  const int32 Scale = FMath::Clamp(PixelsPerModule, 1, 40);
  const int32 Border = FMath::Clamp(QuietZoneModules, 0, 8);
  const int32 Width = (Size + Border * 2) * Scale;

  UTexture2D *Texture = UTexture2D::CreateTransient(Width, Width, PF_B8G8R8A8);
  if (!Texture || !Texture->GetPlatformData()) {
    return nullptr;
  }
  // Keep the edges sharp when the UI scales the texture
  Texture->Filter = TF_Nearest;
  Texture->SRGB = true;
  Texture->AddressX = TA_Clamp;
  Texture->AddressY = TA_Clamp;

  const FColor Dark = DarkColor.ToFColor(true);
  const FColor Light = LightColor.ToFColor(true);
  FTexture2DMipMap &Mip = Texture->GetPlatformData()->Mips[0];
  FColor *Pixels = static_cast<FColor *>(Mip.BulkData.Lock(LOCK_READ_WRITE));
  for (int32 Y = 0; Y < Width; Y++) {
    for (int32 X = 0; X < Width; X++) {
      const int32 Column = X / Scale - Border;
      const int32 Row = Y / Scale - Border;
      const bool bInside =
        Column >= 0 && Column < Size && Row >= 0 && Row < Size;
      Pixels[Y * Width + X] =
        bInside && Modules[Row * Size + Column] ? Dark : Light;
    }
  }
  Mip.BulkData.Unlock();
  Texture->UpdateResource();
  return Texture;
}
