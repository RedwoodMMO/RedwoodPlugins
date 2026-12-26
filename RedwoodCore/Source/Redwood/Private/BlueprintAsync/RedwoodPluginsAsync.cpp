// Copyright Incanta Games. All Rights Reserved.

#include "BlueprintAsync/RedwoodPluginsAsync.h"
#include "Plugins/RedwoodClientPlugins.h"
#include "Plugins/RedwoodServerPlugins.h"

namespace {

  USIOJsonValue *ToBlueprint(TSharedPtr<FJsonValue> Value) {
    if (!Value.IsValid()) {
      Value = MakeShared<FJsonValueNull>();
    }
    USIOJsonValue *Wrapped = NewObject<USIOJsonValue>();
    Wrapped->SetRootValue(Value);
    return Wrapped;
  }

} // namespace

URedwoodCallPluginAsync *URedwoodCallPluginAsync::CallPlugin(
  URedwoodClientGameSubsystem *Target,
  UObject *WorldContextObject,
  FString Plugin,
  FString Method,
  USIOJsonValue *Payload,
  ERedwoodPluginHost Host,
  const FString &IdempotencyKey,
  float TimeoutSeconds
) {
  URedwoodCallPluginAsync *Action = NewObject<URedwoodCallPluginAsync>();
  Action->Plugins = Target->GetPlugins();
  Action->Plugin = Plugin;
  Action->Method = Method;
  Action->Payload = IsValid(Payload) ? Payload->GetRootValue() : nullptr;
  Action->Options.Host = Host;
  Action->Options.IdempotencyKey = IdempotencyKey;
  Action->Options.TimeoutSeconds = TimeoutSeconds;
  Action->RegisterWithGameInstance(WorldContextObject);

  return Action;
}

URedwoodCallPluginAsync *URedwoodCallPluginAsync::CallPluginFromServer(
  URedwoodServerGameSubsystem *Target,
  UObject *WorldContextObject,
  FString Plugin,
  FString Method,
  USIOJsonValue *Payload,
  const FString &IdempotencyKey,
  float TimeoutSeconds
) {
  URedwoodCallPluginAsync *Action = NewObject<URedwoodCallPluginAsync>();
  Action->Plugins = Target->GetPlugins();
  Action->Plugin = Plugin;
  Action->Method = Method;
  Action->Payload = IsValid(Payload) ? Payload->GetRootValue() : nullptr;
  Action->Options.Host = ERedwoodPluginHost::Realm;
  Action->Options.IdempotencyKey = IdempotencyKey;
  Action->Options.TimeoutSeconds = TimeoutSeconds;
  Action->RegisterWithGameInstance(WorldContextObject);

  return Action;
}

void URedwoodCallPluginAsync::Activate() {
  Plugins->Call(
    Plugin,
    Method,
    Payload,
    Options,
    FRedwoodPluginResultDelegate::CreateWeakLambda(
      this,
      [this](const FRedwoodPluginResult &Result) {
        (Result.bSuccess ? OnSuccess : OnFailure)
          .Broadcast(ToBlueprint(Result.Value), Result.ErrorCode, Result.Error);
        SetReadyToDestroy();
      }
    )
  );
}

URedwoodListenForPluginEventAsync *
URedwoodListenForPluginEventAsync::ListenForPluginEvent(
  URedwoodClientGameSubsystem *Target,
  UObject *WorldContextObject,
  FString Plugin,
  FString Event
) {
  URedwoodListenForPluginEventAsync *Action =
    NewObject<URedwoodListenForPluginEventAsync>();
  Action->Target = Target;
  Action->Listener = WorldContextObject;
  Action->Plugin = Plugin;
  Action->Event = Event;
  Action->RegisterWithGameInstance(WorldContextObject);

  return Action;
}

void URedwoodListenForPluginEventAsync::Activate() {
  Handle = Target->GetPlugins()->Listen(
    Plugin,
    Event,
    FRedwoodPluginEventDelegate::CreateWeakLambda(
      this,
      [this](const TSharedPtr<FJsonValue> &Payload, ERedwoodPluginHost Host) {
        if (Listener.IsValid()) {
          OnEvent.Broadcast(ToBlueprint(Payload), Host);
        } else {
          Cancel();
        }
      }
    )
  );
}

void URedwoodListenForPluginEventAsync::Cancel() {
  if (IsValid(Target)) {
    Target->GetPlugins()->StopListening(Handle);
  }
  Super::Cancel();
}
