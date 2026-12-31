// Copyright Incanta LLC. All Rights Reserved.

#include "RedwoodEOSClientInterface.h"
#include "RedwoodEOSModule.h"

#include "Interfaces/OnlineFriendsInterface.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Interfaces/OnlinePresenceInterface.h"
#include "OnlineSubsystem.h"
#include "RedwoodClientInterface.h"
#include "RedwoodSettings.h"

#include "Containers/Ticker.h"

namespace {
void EndListEOSFriends(
  const FRedwoodListExternalFriendsOutputDelegate &OnOutput,
  const FString &Error
) {
  UE_LOG(LogRedwoodEOS, Error, TEXT("Failed to list friends: %s"), *Error);
  FRedwoodListExternalFriendsOutput Output;
  Output.Error = Error;
  OnOutput.ExecuteIfBound(Output);
}
}

bool URedwoodEOSClientInterface::LoginEOS_DevAuthTool(
  FString Endpoint, FString CredentialName
) {
  IOnlineSubsystem *OnlineSub = IOnlineSubsystem::Get(EOS_SUBSYSTEM);
  if (OnlineSub) {
    FOnlineAccountCredentials Credentials;
    Credentials.Type = TEXT("Developer");
    Credentials.Id = Endpoint;
    Credentials.Token = CredentialName;

    if (!OnlineSub->GetIdentityInterface()->Login(0, Credentials)) {
      return false;
    }

    return true;
  } else {
    UE_LOG(LogRedwoodEOS, Error, TEXT("EOS subsystem not loaded"));
    return false;
  }
}

bool URedwoodEOSClientInterface::LoginEOS_PromptAccountPortal() {
  IOnlineSubsystem *OnlineSub = IOnlineSubsystem::Get(EOS_SUBSYSTEM);
  if (OnlineSub) {
    FOnlineAccountCredentials Credentials;
    Credentials.Type = TEXT("AccountPortal");

    if (!OnlineSub->GetIdentityInterface()->Login(0, Credentials)) {
      return false;
    }

    return true;
  } else {
    UE_LOG(LogRedwoodEOS, Error, TEXT("EOS subsystem not loaded"));
    return false;
  }
}

bool URedwoodEOSClientInterface::LoginEOS_EpicGamesLauncher() {
  IOnlineSubsystem *OnlineSub = IOnlineSubsystem::Get(EOS_SUBSYSTEM);
  if (OnlineSub) {
    FOnlineAccountCredentials Credentials;
    Credentials.Type = TEXT("ExchangeCode");

    if (!OnlineSub->GetIdentityInterface()->Login(0, Credentials)) {
      return false;
    }

    return true;
  } else {
    UE_LOG(LogRedwoodEOS, Error, TEXT("EOS subsystem not loaded"));
    return false;
  }
}

void URedwoodEOSClientInterface::LoginWithEOS(
  URedwoodClientInterface *ClientInterface, FRedwoodAuthUpdateDelegate OnUpdate
) {
  IOnlineSubsystem *OnlineSub = IOnlineSubsystem::Get(EOS_SUBSYSTEM);
  if (OnlineSub) {
    ELoginStatus::Type LoginStatus =
      OnlineSub->GetIdentityInterface()->GetLoginStatus(0);

    if (LoginStatus != ELoginStatus::LoggedIn) {
      FString Error = TEXT("You must be logged in to EOS before calling the "
                           "URedwoodEOSClientInterface::LoginWithEOS function");

      FRedwoodAuthUpdate Output;
      Output.Type = ERedwoodAuthUpdateType::Error;
      Output.Message = Error;
      OnUpdate.ExecuteIfBound(Output);
      return;
    }

    OnlineSub->GetIdentityInterface()->GetLinkedAccountAuthToken(
      0,
      FString(TEXT("WebAPI:redwood")),
      IOnlineIdentity::FOnGetLinkedAccountAuthTokenCompleteDelegate::
        CreateLambda([ClientInterface, OnUpdate](
                       int32 LocalUserNum,
                       bool bSuccessful,
                       const FExternalAuthToken &Token
                     ) {
          if (bSuccessful && Token.HasTokenString()) {
            ClientInterface->Login(
              "epic", // todo username?
              Token.TokenString,
              "epic",
              false,
              OnUpdate
            );
          } else {
            UE_LOG(LogRedwoodEOS, Error, TEXT("Failed to get EOS token"));
          }
        })
    );
  } else {
    UE_LOG(LogRedwoodEOS, Error, TEXT("EOS subsystem not loaded"));
  }
}

void URedwoodEOSClientInterface::ListEOSFriends(
  URedwoodClientInterface *ClientInterface,
  FRedwoodListExternalFriendsOutputDelegate OnOutput
) {
  if (!ClientInterface) {
    EndListEOSFriends(OnOutput, TEXT("Not connected to Redwood"));
    return;
  }

  IOnlineSubsystem *OnlineSub = IOnlineSubsystem::Get(EOS_SUBSYSTEM);
  if (!OnlineSub) {
    EndListEOSFriends(OnOutput, TEXT("EOS subsystem not loaded"));
    return;
  }

  const IOnlineIdentityPtr Identity = OnlineSub->GetIdentityInterface();
  if (
    !Identity.IsValid() || Identity->GetLoginStatus(0) != ELoginStatus::LoggedIn
  ) {
    EndListEOSFriends(OnOutput, TEXT("Not logged in to EOS"));
    return;
  }

  const IOnlineFriendsPtr FriendsInterface = OnlineSub->GetFriendsInterface();
  if (!FriendsInterface.IsValid()) {
    EndListEOSFriends(OnOutput, TEXT("EOS friends are not available"));
    return;
  }

  const FString ListName = EFriendsLists::ToString(EFriendsLists::Default);
  const TSharedRef<bool> bReadEnded = MakeShared<bool>(false);
  const auto HandleRead = [OnOutput,
                           bReadEnded,
                           Client = TWeakObjectPtr<URedwoodClientInterface>(
                             ClientInterface
                           )](
                            int32 LocalUserNum,
                            bool bWasSuccessful,
                            const FString &ReadListName,
                            const FString &Error
                          ) {
    // It took too long, or the game has ended.
    if (*bReadEnded || !Client.IsValid()) {
      return;
    }
    *bReadEnded = true;

    IOnlineSubsystem *Subsystem = IOnlineSubsystem::Get(EOS_SUBSYSTEM);
    const IOnlineFriendsPtr Interface =
      Subsystem ? Subsystem->GetFriendsInterface() : nullptr;
    TArray<TSharedRef<FOnlineFriend>> PlatformFriends;
    if (
      !bWasSuccessful || !Interface.IsValid() ||
      !Interface->GetFriendsList(LocalUserNum, ReadListName, PlatformFriends)
    ) {
      EndListEOSFriends(
        OnOutput,
        Error.IsEmpty() ? TEXT("Could not read the EOS friends list") : Error
      );
      return;
    }

    TArray<FRedwoodExternalFriend> Friends;
    TArray<FUniqueNetIdRef> UserIds;
    for (const TSharedRef<FOnlineFriend> &PlatformFriend : PlatformFriends) {
      // <Epic account id>|<product user id>. Redwood knows the first one, which
      // is missing for a friend without an Epic account.
      const FUniqueNetIdRef UserId = PlatformFriend->GetUserId();
      FString EpicAccountId;
      if (
        PlatformFriend->GetInviteStatus() != EInviteStatus::Accepted ||
        !UserId->ToString().Split(TEXT("|"), &EpicAccountId, nullptr) ||
        EpicAccountId.IsEmpty()
      ) {
        continue;
      }
      FRedwoodExternalFriend &Friend = Friends.AddDefaulted_GetRef();
      Friend.Provider = TEXT("epic");
      Friend.ProviderId = EpicAccountId;
      Friend.DisplayName = PlatformFriend->GetDisplayName();
      UserIds.Add(UserId);
    }

    TArray<FString> ProviderIds;
    for (const FRedwoodExternalFriend &Friend : Friends) {
      ProviderIds.Add(Friend.ProviderId);
    }

    Client->LookupExternalFriends(
      TEXT("epic"),
      ProviderIds,
      FRedwoodListExternalFriendsOutputDelegate::CreateLambda(
        [OnOutput, Friends, UserIds](
          const FRedwoodListExternalFriendsOutput &Found
        ) {
          TMap<FString, FRedwoodPlayer> Players;
          for (const FRedwoodExternalFriend &Friend : Found.Friends) {
            Players.FindOrAdd(Friend.ProviderId, Friend.Player);
          }

          FRedwoodListExternalFriendsOutput Output;
          Output.Error = Found.Error;
          Output.Friends = Friends;
          for (FRedwoodExternalFriend &Friend : Output.Friends) {
            if (const FRedwoodPlayer *Player =
                  Players.Find(Friend.ProviderId)) {
              Friend.bIsRedwoodPlayer = true;
              Friend.Player = *Player;
            }
          }

          // EOS loads the presence after the friends, so it's read last.
          const IOnlineSubsystem *OnlineSub =
            IOnlineSubsystem::Get(EOS_SUBSYSTEM);
          const IOnlinePresencePtr PresenceInterface =
            OnlineSub ? OnlineSub->GetPresenceInterface() : nullptr;
          for (int32 Index = 0; PresenceInterface && Index < UserIds.Num();
               Index++) {
            TSharedPtr<FOnlineUserPresence> Presence;
            if (
              PresenceInterface->GetCachedPresence(*UserIds[Index], Presence) ==
                EOnlineCachedResult::Success &&
              Presence.IsValid()
            ) {
              Output.Friends[Index].bPlatformOnline = Presence->bIsOnline;
              Output.Friends[Index].bPlatformPlayingThisGame =
                Presence->bIsPlayingThisGame;
            }
          }

          OnOutput.ExecuteIfBound(Output);
        }
      )
    );
  };

  // EOS doesn't answer every read. Some engine versions don't when the player has
  // no Epic friends (UE 5.4), others when the player logs out (UE 5.8).
  const float TimeoutSeconds = GetDefault<URedwoodSettings>()->RequestTimeout;
  // 0 is no limit
  if (TimeoutSeconds > 0) {
    FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda(
        [OnOutput,
         bReadEnded,
         Client = TWeakObjectPtr<URedwoodClientInterface>(ClientInterface)](float
        ) {
          if (!*bReadEnded && Client.IsValid()) {
            *bReadEnded = true;
            EndListEOSFriends(
              OnOutput, TEXT("EOS did not answer with the friends list")
            );
          }
          return false;
        }
      ),
      TimeoutSeconds
    );
  }

  FriendsInterface->ReadFriendsList(
    0, ListName, FOnReadFriendsListComplete::CreateLambda(HandleRead)
  );
}
