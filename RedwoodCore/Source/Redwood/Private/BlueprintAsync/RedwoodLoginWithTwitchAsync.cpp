// Copyright Incanta Games. All Rights Reserved.

#include "BlueprintAsync/RedwoodLoginWithTwitchAsync.h"

URedwoodLoginWithTwitchAsync *URedwoodLoginWithTwitchAsync::LoginWithTwitch(
  URedwoodClientGameSubsystem *Target,
  UObject *WorldContextObject,
  bool bRememberMe,
  ERedwoodOAuthUrlMode UrlMode
) {
  URedwoodLoginWithTwitchAsync *Action =
    NewObject<URedwoodLoginWithTwitchAsync>();
  Action->Target = Target;
  Action->bRememberMe = bRememberMe;
  Action->UrlMode = UrlMode;
  Action->RegisterWithGameInstance(WorldContextObject);

  return Action;
}

void URedwoodLoginWithTwitchAsync::Activate() {
  Target->LoginWithTwitch(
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
