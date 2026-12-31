// Copyright Incanta LLC. All Rights Reserved.

#include "RedwoodSteamClientInterface.h"
#include "RedwoodSteamModule.h"

#include "Interfaces/OnlineFriendsInterface.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Interfaces/OnlinePresenceInterface.h"
#include "OnlineSubsystem.h"
#include "RedwoodClientInterface.h"
#include "RedwoodSettings.h"

#include "Containers/Ticker.h"

namespace {
void EndListSteamFriends(
  const FRedwoodListExternalFriendsOutputDelegate &OnOutput,
  const FString &Error
) {
  UE_LOG(LogRedwoodSteam, Error, TEXT("Failed to list friends: %s"), *Error);
  FRedwoodListExternalFriendsOutput Output;
  Output.Error = Error;
  OnOutput.ExecuteIfBound(Output);
}
}

void URedwoodSteamClientInterface::LoginWithSteam(
  URedwoodClientInterface *ClientInterface, FRedwoodAuthUpdateDelegate OnUpdate
) {
  IOnlineSubsystem *OnlineSub = IOnlineSubsystem::Get(STEAM_SUBSYSTEM);
  if (OnlineSub) {
    UE_LOG(LogRedwoodSteam, Log, TEXT("Steam subsystem loaded"));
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
              "steam", // todo?
              Token.TokenString,
              "steam",
              false,
              OnUpdate
            );
          } else {
            UE_LOG(LogRedwoodSteam, Error, TEXT("Failed to get Steam token"));
          }
        })
    );
  } else {
    UE_LOG(LogRedwoodSteam, Error, TEXT("Steam subsystem not loaded"));
  }
}

void URedwoodSteamClientInterface::ListSteamFriends(
  URedwoodClientInterface *ClientInterface,
  FRedwoodListExternalFriendsOutputDelegate OnOutput
) {
  if (!ClientInterface) {
    EndListSteamFriends(OnOutput, TEXT("Not connected to Redwood"));
    return;
  }

  IOnlineSubsystem *OnlineSub = IOnlineSubsystem::Get(STEAM_SUBSYSTEM);
  if (!OnlineSub) {
    EndListSteamFriends(OnOutput, TEXT("Steam subsystem not loaded"));
    return;
  }

  const IOnlineIdentityPtr Identity = OnlineSub->GetIdentityInterface();
  if (
    !Identity.IsValid() || Identity->GetLoginStatus(0) != ELoginStatus::LoggedIn
  ) {
    EndListSteamFriends(OnOutput, TEXT("Not logged in to Steam"));
    return;
  }

  const IOnlineFriendsPtr FriendsInterface = OnlineSub->GetFriendsInterface();
  if (!FriendsInterface.IsValid()) {
    EndListSteamFriends(OnOutput, TEXT("Steam friends are not available"));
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

    IOnlineSubsystem *Subsystem = IOnlineSubsystem::Get(STEAM_SUBSYSTEM);
    const IOnlineFriendsPtr Interface =
      Subsystem ? Subsystem->GetFriendsInterface() : nullptr;
    TArray<TSharedRef<FOnlineFriend>> PlatformFriends;
    if (
      !bWasSuccessful || !Interface.IsValid() ||
      !Interface->GetFriendsList(LocalUserNum, ReadListName, PlatformFriends)
    ) {
      EndListSteamFriends(
        OnOutput,
        Error.IsEmpty() ? TEXT("Could not read the Steam friends list") : Error
      );
      return;
    }

    TArray<FRedwoodExternalFriend> Friends;
    for (const TSharedRef<FOnlineFriend> &PlatformFriend : PlatformFriends) {
      FRedwoodExternalFriend &Friend = Friends.AddDefaulted_GetRef();
      Friend.Provider = TEXT("steam");
      Friend.ProviderId = PlatformFriend->GetUserId()->ToString();
      Friend.DisplayName = PlatformFriend->GetDisplayName();
      const FOnlineUserPresence &Presence = PlatformFriend->GetPresence();
      Friend.bPlatformOnline = Presence.bIsOnline;
      Friend.bPlatformPlayingThisGame = Presence.bIsPlayingThisGame;
    }

    TArray<FString> ProviderIds;
    for (const FRedwoodExternalFriend &Friend : Friends) {
      ProviderIds.Add(Friend.ProviderId);
    }

    Client->LookupExternalFriends(
      TEXT("steam"),
      ProviderIds,
      FRedwoodListExternalFriendsOutputDelegate::CreateLambda(
        [OnOutput, Friends](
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

          OnOutput.ExecuteIfBound(Output);
        }
      )
    );
  };

  // Steam forgets the read when it shuts down first.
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
            EndListSteamFriends(
              OnOutput, TEXT("Steam did not answer with the friends list")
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
