// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintAsyncActionBase.h"

#include "RedwoodAsyncCommon.h"
#include "RedwoodClientGameSubsystem.h"

#include "RedwoodPlayerAuthsAsync.generated.h"

// The logins of a player. See the functions of URedwoodClientGameSubsystem.

UCLASS()
class REDWOOD_API URedwoodAsync_ListPlayerAuths
  : public UBlueprintAsyncActionBase {
  GENERATED_BODY()
public:
  virtual void Activate() override {
    Target->ListPlayerAuths(
      FRedwoodListPlayerAuthsOutputDelegate::CreateLambda([this](auto Output) {
        OnOutput.Broadcast(Output);
        SetReadyToDestroy();
      })
    );
  };

  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       Category = "Redwood",
       WorldContext = "WorldContextObject")
  )
  static URedwoodAsync_ListPlayerAuths *ListPlayerAuths(
    URedwoodClientGameSubsystem *Target,
    UObject *WorldContextObject
  ) {
    URedwoodAsync_ListPlayerAuths *Action =
      NewObject<URedwoodAsync_ListPlayerAuths>();
    Action->Target = Target;
    Action->RegisterWithGameInstance(WorldContextObject);
    return Action;
  };

  UPROPERTY(BlueprintAssignable)
  FRedwoodListPlayerAuthsOutputDynamicDelegate OnOutput;

  UPROPERTY()
  URedwoodClientGameSubsystem *Target;
};

UCLASS()
class REDWOOD_API URedwoodAsync_LinkPlayerAuth
  : public UBlueprintAsyncActionBase {
  GENERATED_BODY()
public:
  virtual void Activate() override {
    Target->LinkPlayerAuth(
      Provider,
      Username,
      Secret,
      FRedwoodListPlayerAuthsOutputDelegate::CreateLambda([this](auto Output) {
        OnOutput.Broadcast(Output);
        SetReadyToDestroy();
      })
    );
  };

  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       Category = "Redwood",
       WorldContext = "WorldContextObject")
  )
  static URedwoodAsync_LinkPlayerAuth *LinkPlayerAuth(
    URedwoodClientGameSubsystem *Target,
    UObject *WorldContextObject,
    const FString &Provider,
    const FString &Username,
    const FString &Secret
  ) {
    URedwoodAsync_LinkPlayerAuth *Action =
      NewObject<URedwoodAsync_LinkPlayerAuth>();
    Action->Target = Target;
    Action->Provider = Provider;
    Action->Username = Username;
    Action->Secret = Secret;
    Action->RegisterWithGameInstance(WorldContextObject);
    return Action;
  };

  UPROPERTY(BlueprintAssignable)
  FRedwoodListPlayerAuthsOutputDynamicDelegate OnOutput;

  UPROPERTY()
  URedwoodClientGameSubsystem *Target;

  UPROPERTY()
  FString Provider;

  UPROPERTY()
  FString Username;

  UPROPERTY()
  FString Secret;
};

UCLASS()
class REDWOOD_API URedwoodAsync_LinkPlayerAuthWithDiscord
  : public UBlueprintAsyncActionBase {
  GENERATED_BODY()
public:
  virtual void Activate() override {
    Target->LinkPlayerAuthWithDiscord(
      FRedwoodPlayerAuthApprovalDelegate::CreateLambda([this](auto Output) {
        OnOutput.Broadcast(Output);
        SetReadyToDestroy();
      })
    );
  };

  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       Category = "Redwood",
       WorldContext = "WorldContextObject")
  )
  static URedwoodAsync_LinkPlayerAuthWithDiscord *LinkPlayerAuthWithDiscord(
    URedwoodClientGameSubsystem *Target,
    UObject *WorldContextObject
  ) {
    URedwoodAsync_LinkPlayerAuthWithDiscord *Action =
      NewObject<URedwoodAsync_LinkPlayerAuthWithDiscord>();
    Action->Target = Target;
    Action->RegisterWithGameInstance(WorldContextObject);
    return Action;
  };

  UPROPERTY(BlueprintAssignable)
  FRedwoodPlayerAuthApprovalDynamicDelegate OnOutput;

  UPROPERTY()
  URedwoodClientGameSubsystem *Target;
};

UCLASS()
class REDWOOD_API URedwoodAsync_LinkPlayerAuthWithTwitch
  : public UBlueprintAsyncActionBase {
  GENERATED_BODY()
public:
  virtual void Activate() override {
    Target->LinkPlayerAuthWithTwitch(
      FRedwoodPlayerAuthApprovalDelegate::CreateLambda([this](auto Output) {
        OnOutput.Broadcast(Output);
        SetReadyToDestroy();
      })
    );
  };

  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       Category = "Redwood",
       WorldContext = "WorldContextObject")
  )
  static URedwoodAsync_LinkPlayerAuthWithTwitch *LinkPlayerAuthWithTwitch(
    URedwoodClientGameSubsystem *Target,
    UObject *WorldContextObject
  ) {
    URedwoodAsync_LinkPlayerAuthWithTwitch *Action =
      NewObject<URedwoodAsync_LinkPlayerAuthWithTwitch>();
    Action->Target = Target;
    Action->RegisterWithGameInstance(WorldContextObject);
    return Action;
  };

  UPROPERTY(BlueprintAssignable)
  FRedwoodPlayerAuthApprovalDynamicDelegate OnOutput;

  UPROPERTY()
  URedwoodClientGameSubsystem *Target;
};

UCLASS()
class REDWOOD_API URedwoodAsync_ConfirmPlayerAuthLink
  : public UBlueprintAsyncActionBase {
  GENERATED_BODY()
public:
  virtual void Activate() override {
    Target->ConfirmPlayerAuthLink(
      LinkToken,
      bAccept,
      FRedwoodListPlayerAuthsOutputDelegate::CreateLambda([this](auto Output) {
        OnOutput.Broadcast(Output);
        SetReadyToDestroy();
      })
    );
  };

  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       Category = "Redwood",
       WorldContext = "WorldContextObject")
  )
  static URedwoodAsync_ConfirmPlayerAuthLink *ConfirmPlayerAuthLink(
    URedwoodClientGameSubsystem *Target,
    UObject *WorldContextObject,
    const FString &LinkToken,
    bool bAccept
  ) {
    URedwoodAsync_ConfirmPlayerAuthLink *Action =
      NewObject<URedwoodAsync_ConfirmPlayerAuthLink>();
    Action->Target = Target;
    Action->LinkToken = LinkToken;
    Action->bAccept = bAccept;
    Action->RegisterWithGameInstance(WorldContextObject);
    return Action;
  };

  UPROPERTY(BlueprintAssignable)
  FRedwoodListPlayerAuthsOutputDynamicDelegate OnOutput;

  UPROPERTY()
  URedwoodClientGameSubsystem *Target;

  UPROPERTY()
  FString LinkToken;

  UPROPERTY()
  bool bAccept = false;
};

UCLASS()
class REDWOOD_API URedwoodAsync_UnlinkPlayerAuth
  : public UBlueprintAsyncActionBase {
  GENERATED_BODY()
public:
  virtual void Activate() override {
    Target->UnlinkPlayerAuth(
      Provider,
      FRedwoodListPlayerAuthsOutputDelegate::CreateLambda([this](auto Output) {
        OnOutput.Broadcast(Output);
        SetReadyToDestroy();
      })
    );
  };

  UFUNCTION(
    BlueprintCallable,
    meta =
      (BlueprintInternalUseOnly = "true",
       Category = "Redwood",
       WorldContext = "WorldContextObject")
  )
  static URedwoodAsync_UnlinkPlayerAuth *UnlinkPlayerAuth(
    URedwoodClientGameSubsystem *Target,
    UObject *WorldContextObject,
    const FString &Provider
  ) {
    URedwoodAsync_UnlinkPlayerAuth *Action =
      NewObject<URedwoodAsync_UnlinkPlayerAuth>();
    Action->Target = Target;
    Action->Provider = Provider;
    Action->RegisterWithGameInstance(WorldContextObject);
    return Action;
  };

  UPROPERTY(BlueprintAssignable)
  FRedwoodListPlayerAuthsOutputDynamicDelegate OnOutput;

  UPROPERTY()
  URedwoodClientGameSubsystem *Target;

  UPROPERTY()
  FString Provider;
};
