// Copyright Incanta LLC. All Rights Reserved.

#include "RedwoodSteamClientInterface.h"
#include "RedwoodSteamModule.h"

#include "Interfaces/OnlineFriendsInterface.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Interfaces/OnlinePresenceInterface.h"
#include "OnlineSubsystem.h"
#include "RedwoodClientInterface.h"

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

  const IOnlineFriendsPtr FriendsInterface = OnlineSub->GetFriendsInterface();
  if (!FriendsInterface.IsValid()) {
    EndListSteamFriends(OnOutput, TEXT("Steam friends are not available"));
    return;
  }

  const FString ListName = EFriendsLists::ToString(EFriendsLists::Default);
  const auto HandleRead = [OnOutput,
                           Client = TWeakObjectPtr<URedwoodClientInterface>(
                             ClientInterface
                           )](
                            int32 LocalUserNum,
                            bool bWasSuccessful,
                            const FString &ReadListName,
                            const FString &Error
                          ) {
    // The game has ended.
    if (!Client.IsValid()) {
      return;
    }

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
          if (!Found.Error.IsEmpty()) {
            EndListSteamFriends(OnOutput, Found.Error);
            return;
          }

          TMap<FString, FRedwoodPlayer> Players;
          for (const FRedwoodExternalFriend &Friend : Found.Friends) {
            Players.FindOrAdd(Friend.ProviderId, Friend.Player);
          }

          FRedwoodListExternalFriendsOutput Output;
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

  // Runs the callback also when it fails.
  FriendsInterface->ReadFriendsList(
    0, ListName, FOnReadFriendsListComplete::CreateLambda(HandleRead)
  );
}
