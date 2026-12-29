// Copyright Incanta Games. All Rights Reserved.

#include "BlueprintAsync/RedwoodLoginWithDiscordAsync.h"

URedwoodLoginWithDiscordAsync *URedwoodLoginWithDiscordAsync::LoginWithDiscord(
  URedwoodClientGameSubsystem *Target,
  UObject *WorldContextObject,
  bool bRememberMe,
  ERedwoodOAuthUrlMode UrlMode
) {
  URedwoodLoginWithDiscordAsync *Action =
    NewObject<URedwoodLoginWithDiscordAsync>();
  Action->Target = Target;
  Action->bRememberMe = bRememberMe;
  Action->UrlMode = UrlMode;
  Action->RegisterWithGameInstance(WorldContextObject);

  return Action;
}

void URedwoodLoginWithDiscordAsync::Activate() {
  Target->LoginWithDiscord(
    bRememberMe,
    FRedwoodAuthUpdateDelegate::CreateLambda([this](FRedwoodAuthUpdate Update) {
      OnUpdate.Broadcast(Update);

      // The result is still to come after the URL
      if (Update.Type != ERedwoodAuthUpdateType::AuthorizationUrl) {
        SetReadyToDestroy();
      }
    }),
    UrlMode
  );
}
