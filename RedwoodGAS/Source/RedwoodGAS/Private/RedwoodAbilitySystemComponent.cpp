// Copyright Incanta Games. All Rights Reserved.

#include "RedwoodAbilitySystemComponent.h"
#include "RedwoodCommonGameSubsystem.h"
#include "RedwoodEffectTiming.h"
#include "RedwoodGASModule.h"
#include "RedwoodKeepRemainingTimeGameplayEffectComponent.h"
#include "RedwoodPlayerStateComponent.h"
#include "RedwoodSkipOfflinePeriodsGameplayEffectComponent.h"

#include "AbilitySystemGlobals.h"
#include "GameFramework/PlayerState.h"
#include "GameplayEffect.h"
#include "GameplayEffectTypes.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"

URedwoodAbilitySystemComponent::URedwoodAbilitySystemComponent(
  const FObjectInitializer &ObjectInitializer
) :
  Super(ObjectInitializer) {
  SetIsReplicatedByDefault(false);
}

void URedwoodAbilitySystemComponent::HandleGameplayEffectApplied(
  UAbilitySystemComponent *ASC,
  const FGameplayEffectSpec &Spec,
  FActiveGameplayEffectHandle ActiveHandle
) {
  FActiveGameplayEffectEvents *EventSet =
    ASC->GetActiveEffectEventSet(ActiveHandle);

  if (EventSet != nullptr) {
    EventSet->OnStackChanged.AddUObject(
      this, &URedwoodAbilitySystemComponent::HandleGameplayEffectStackChanged
    );
  }

  MarkDirty();
}

void URedwoodAbilitySystemComponent::HandleGameplayEffectRemoved(
  const FActiveGameplayEffect &ActiveEffect
) {
  MarkDirty();
}

void URedwoodAbilitySystemComponent::HandleGameplayEffectStackChanged(
  FActiveGameplayEffectHandle Handle,
  int32 NewStackCount,
  int32 PreviousStackCount
) {
  MarkDirty();
}

void URedwoodAbilitySystemComponent::OnGiveAbility(
  FGameplayAbilitySpec &AbilitySpec
) {
  Super::OnGiveAbility(AbilitySpec);

  MarkDirty();
}

void URedwoodAbilitySystemComponent::OnRemoveAbility(
  FGameplayAbilitySpec &AbilitySpec
) {
  Super::OnRemoveAbility(AbilitySpec);

  MarkDirty();
}

void URedwoodAbilitySystemComponent::BeginPlay() {
  Super::BeginPlay();

  UWorld *World = GetWorld();

  if (
    IsValid(World) &&
    (
      World->GetNetMode() == ENetMode::NM_DedicatedServer ||
      World->GetNetMode() == ENetMode::NM_ListenServer
    )
  ) {
    OnGameplayEffectAppliedDelegateToSelf.AddUObject(
      this, &URedwoodAbilitySystemComponent::HandleGameplayEffectApplied
    );

    OnAnyGameplayEffectRemovedDelegate().AddUObject(
      this, &URedwoodAbilitySystemComponent::HandleGameplayEffectRemoved
    );

    AActor *Owner = GetOwner();
    APawn *Pawn = Cast<APawn>(Owner);

    if (Pawn) {
      Pawn->ReceiveControllerChangedDelegate.AddUniqueDynamic(
        this, &URedwoodAbilitySystemComponent::OnControllerChanged
      );
      AController *Controller = Pawn->GetController();
      if (IsValid(Controller)) {
        OnControllerChanged(Pawn, nullptr, Controller);
      }
    } else {
      APlayerState *PlayerState = Cast<APlayerState>(Owner);

      if (IsValid(PlayerState)) {
        URedwoodPlayerStateComponent *PlayerStateComponent =
          PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>();

        if (IsValid(PlayerStateComponent)) {
          PlayerStateComponent->OnRedwoodCharacterUpdated.AddUniqueDynamic(
            this,
            &URedwoodAbilitySystemComponent::RedwoodPlayerStateCharacterUpdated
          );
          RedwoodPlayerStateCharacterUpdated();
        } else {
          UE_LOG(
            LogRedwoodGAS,
            Error,
            TEXT(
              "URedwoodAbilitySystemComponent requires the owning APlayerState to have an attached URedwoodPlayerStateComponent"
            )
          );
        }
      } else {
        UE_LOG(
          LogRedwoodGAS,
          Error,
          TEXT(
            "URedwoodAbilitySystemComponent must be used with APawn or APlayerState"
          )
        );
      }
    }
  }
}

bool URedwoodAbilitySystemComponent::AddPersistedData(
  TSharedPtr<FJsonObject> JsonObject, bool bForce
) {
  UWorld *World = GetWorld();

  if (!IsValid(World)) {
    return false;
  }

  if (IntervalsSinceSave < MAX_int32) {
    IntervalsSinceSave++;
  }

  bool bSave =
    bForce || !URedwoodCommonGameSubsystem::ShouldUseBackend(World);

  if (!bSave && IntervalsSinceSave >= UpdateIntervals) {
    if (!IsDirty() && bMarkDirtyOnAttributeChange && bTrackAttributes) {
      const TArray<float> Values = CollectTrackedAttributeValues();

      // Compares memory instead of floats because NaN never equals itself,
      // which would save on every interval
      if (
        Values.Num() != SavedAttributeValues.Num() ||
        FMemory::Memcmp(
          Values.GetData(),
          SavedAttributeValues.GetData(),
          Values.Num() * sizeof(float)
        ) != 0
      ) {
        MarkDirty();
      }
    }

    bSave = IsDirty();
  }

  if (!bSave) {
    // Stays dirty, so a change is saved once enough intervals have passed
    return false;
  }

  IntervalsSinceSave = 0;
  bDirty = false;

  TSharedPtr<FJsonObject> AbilitySystemObject = SerializeASC();
  if (!AbilitySystemObject.IsValid()) {
    return false;
  }

  SavedAttributeValues = CollectTrackedAttributeValues();
  bTrackAttributes = true;

  JsonObject->SetObjectField(TEXT("abilitySystem"), AbilitySystemObject);
  return true;
}

bool URedwoodAbilitySystemComponent::ShouldPersistAttribute(
  const FGameplayAttribute &Attribute
) const {
  const bool bListed = AttributeInclusionArray.Contains(Attribute);

  return AttributeInclusionMode == ERedwoodASCInclusionMode::Whitelist
    ? bListed
    : !bListed;
}

TArray<float>
URedwoodAbilitySystemComponent::CollectTrackedAttributeValues() const {
  TArray<float> Values;

  for (const UAttributeSet *Set : GetSpawnedAttributes()) {
    if (!Set) {
      continue;
    }

    TArray<FGameplayAttribute> Attributes;
    UAttributeSet::GetAttributesFromSetClass(Set->GetClass(), Attributes);

    for (const FGameplayAttribute &Attribute : Attributes) {
      if (
        !ShouldPersistAttribute(Attribute) ||
        AttributesIgnoredForDirty.Contains(Attribute)
      ) {
        continue;
      }

      const FGameplayAttributeData *AttributeData =
        Attribute.GetGameplayAttributeData(Set);

      if (AttributeData) {
        Values.Add(AttributeData->GetBaseValue());
        Values.Add(AttributeData->GetCurrentValue());
      } else {
        Values.Add(Attribute.GetNumericValue(Set));
      }
    }
  }

  return Values;
}

void URedwoodAbilitySystemComponent::OnControllerChanged(
  APawn *Pawn, AController *OldController, AController *NewController
) {
  APlayerState *PlayerState = IsValid(NewController)
    ? Cast<APlayerState>(NewController->PlayerState)
    : Cast<APlayerState>(GetOwner());

  URedwoodPlayerStateComponent *PlayerStateComponent = IsValid(PlayerState)
    ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
    : nullptr;

  if (IsValid(PlayerStateComponent)) {
    PlayerStateComponent->OnRedwoodCharacterUpdated.AddUniqueDynamic(
      this, &URedwoodAbilitySystemComponent::RedwoodPlayerStateCharacterUpdated
    );
    RedwoodPlayerStateCharacterUpdated();
  }
}

void URedwoodAbilitySystemComponent::RedwoodPlayerStateCharacterUpdated() {
  if (!bDisableAutoDeserialization) {
    RedwoodPlayerStateCharacterUpdatedRun();
  }
}

void URedwoodAbilitySystemComponent::ReinitializeASC() {
  RedwoodPlayerStateCharacterUpdatedRun();
}

void URedwoodAbilitySystemComponent::RedwoodPlayerStateCharacterUpdatedRun() {
  APawn *Pawn = Cast<APawn>(GetOwner());
  AController *Controller = IsValid(Pawn) ? Pawn->GetController() : nullptr;
  APlayerState *PlayerState = IsValid(Controller)
    ? Cast<APlayerState>(Controller->PlayerState)
    : Cast<APlayerState>(GetOwner());

  URedwoodPlayerStateComponent *PlayerStateComponent = IsValid(PlayerState)
    ? PlayerState->FindComponentByClass<URedwoodPlayerStateComponent>()
    : nullptr;

  if (IsValid(PlayerStateComponent)) {
    if (!PlayerStateComponent->RedwoodCharacter.Id.IsEmpty()) {
      bPersistedDataLoaded = true;
    }

    FRedwoodCharacterBackend RedwoodCharacterBackend =
      PlayerStateComponent->RedwoodCharacter;

    if (IsValid(RedwoodCharacterBackend.AbilitySystem)) {
      DeserializeASC(RedwoodCharacterBackend.AbilitySystem->GetRootObject());
    }

    // This also runs before the character is known, when nothing is loaded yet
    if (!RedwoodCharacterBackend.Id.IsEmpty()) {
      bTrackAttributes = true;
    }
  }
}

TSharedPtr<FJsonObject> URedwoodAbilitySystemComponent::SerializeASC() {
  UWorld *World = GetWorld();

  if (!IsValid(World)) {
    return nullptr;
  }

  double WorldTimeSeconds = World->GetTimeSeconds();

  TSharedPtr<FJsonObject> JsonObject = MakeShareable(new FJsonObject);

  double CurrentTimestampMs = FMath::FloorToDouble(
    FDateTime::UtcNow().ToUnixTimestampDecimal() * 1000.0
  );
  JsonObject->SetNumberField(TEXT("timestampMs"), CurrentTimestampMs);

  const FTimerManager &TimerManager = World->GetTimerManager();

  // -----------
  // --EFFECTS--
  // -----------
  const FActiveGameplayEffectsContainer &OutActiveEffectsContainer =
    GetActiveGameplayEffects();
  TArray<FActiveGameplayEffectHandle> OutActiveEffectHandles =
    OutActiveEffectsContainer.GetAllActiveEffectHandles();

  TArray<TSharedPtr<FJsonValue>> EffectObjects;
  for (const FActiveGameplayEffectHandle &ActiveEffectHandle :
       OutActiveEffectHandles) {
    // Serialize each spec
    const FActiveGameplayEffect *ActiveEffect =
      OutActiveEffectsContainer.GetActiveGameplayEffect(ActiveEffectHandle);

    FTopLevelAssetPath EffectClassName =
      ActiveEffect->Spec.Def->GetClass()->GetClassPathName();

    bool bFoundClass = false;
    for (TSubclassOf<UGameplayEffect> Subclass : EffectInclusionArray) {
      if (Subclass != nullptr && EffectClassName == Subclass->GetClassPathName()) {
        bFoundClass = true;
      }
    }

    if ((EffectInclusionMode == ERedwoodASCInclusionMode::Blacklist && bFoundClass) || (EffectInclusionMode == ERedwoodASCInclusionMode::Whitelist && !bFoundClass)) {
      continue;
    }

    float Level = ActiveEffect->Spec.GetLevel();
    float TimeLeft = ActiveEffect->GetTimeRemaining(WorldTimeSeconds);

    // The effect's own time left loses precision as the world gets older, which
    // moves its end relative to its periods. The timer doesn't have this issue,
    // but it can be outdated if the duration was changed.
    if (
      ActiveEffect->GetDuration() > 0 &&
      TimerManager.TimerExists(ActiveEffect->DurationHandle)
    ) {
      const float TimerTimeLeft =
        TimerManager.GetTimerRemaining(ActiveEffect->DurationHandle);

      if (FMath::IsNearlyEqual(TimerTimeLeft, TimeLeft, 0.25f)) {
        TimeLeft = TimerTimeLeft;
      }
    }

    int32 StackCount = ActiveEffect->Spec.GetStackCount();

    TSharedPtr<FJsonObject> EffectObject = MakeShareable(new FJsonObject);
    EffectObject->SetStringField(TEXT("class"), EffectClassName.ToString());
    EffectObject->SetNumberField(TEXT("level"), Level);
    EffectObject->SetNumberField(TEXT("timeLeft"), TimeLeft);
    EffectObject->SetNumberField(TEXT("stackCount"), StackCount);

    if (
      ActiveEffect->GetPeriod() > 0 &&
      TimerManager.TimerExists(ActiveEffect->PeriodHandle)
    ) {
      EffectObject->SetNumberField(
        TEXT("periodTimeLeft"),
        TimerManager.GetTimerRemaining(ActiveEffect->PeriodHandle)
      );
    }

    // SetByCaller magnitudes (Data.Damage, Data.Healing, etc.)
    if (ActiveEffect->Spec.SetByCallerTagMagnitudes.Num() > 0)
    {
      TSharedPtr<FJsonObject> MagnitudesObj = MakeShareable(new FJsonObject);
      for (const auto &Pair : ActiveEffect->Spec.SetByCallerTagMagnitudes)
      {
        MagnitudesObj->SetNumberField(Pair.Key.ToString(), Pair.Value);
      }
      EffectObject->SetObjectField(TEXT("setByCallerMagnitudes"), MagnitudesObj);
    }

    // Dynamic asset tags (Ability.Source.Magic, Damage.Magic.Fire, etc.)
    const FGameplayTagContainer &DynTags = ActiveEffect->Spec.GetDynamicAssetTags();
    if (DynTags.Num() > 0)
    {
      TArray<TSharedPtr<FJsonValue>> TagsArray;
      for (const FGameplayTag &Tag : DynTags)
      {
        TagsArray.Add(MakeShareable(new FJsonValueString(Tag.ToString())));
      }
      EffectObject->SetArrayField(TEXT("dynamicAssetTags"), TagsArray);
    }

    EffectObjects.Add(MakeShareable(new FJsonValueObject(EffectObject)));
  }
  JsonObject->SetArrayField(TEXT("effects"), EffectObjects);

  // -------------
  // --ABILITIES--
  // -------------
  TArray<FGameplayAbilitySpecHandle> OutAbilityHandles;
  GetAllAbilities(OutAbilityHandles);

  TArray<TSharedPtr<FJsonValue>> AbilitiesArray;
  for (const FGameplayAbilitySpecHandle &AbilityHandle : OutAbilityHandles) {
    FGameplayAbilitySpec *AbilitySpec =
      FindAbilitySpecFromHandle(AbilityHandle, EConsiderPending::PendingAdd);

    if (AbilitySpec) {
      FTopLevelAssetPath AbilityClassName =
        AbilitySpec->Ability->GetClass()->GetClassPathName();
      int32 Level = AbilitySpec->Level;
      int32 InputID = AbilitySpec->InputID;

      bool bFoundClass = false;
      for (TSubclassOf<UGameplayAbility> Subclass : AbilityInclusionArray) {
        if (Subclass != nullptr && AbilityClassName == Subclass->GetClassPathName()) {
          bFoundClass = true;
        }
      }

      if ((AbilityInclusionMode == ERedwoodASCInclusionMode::Blacklist && bFoundClass) || (AbilityInclusionMode == ERedwoodASCInclusionMode::Whitelist && !bFoundClass)) {
        continue;
      }

      TSharedPtr<FJsonObject> AbilityObject = MakeShareable(new FJsonObject);
      AbilityObject->SetStringField(TEXT("class"), AbilityClassName.ToString());
      AbilityObject->SetNumberField(TEXT("level"), Level);
      AbilityObject->SetNumberField(TEXT("inputId"), InputID);

      AbilitiesArray.Add(MakeShareable(new FJsonValueObject(AbilityObject)));
    }
  }
  JsonObject->SetArrayField(TEXT("abilities"), AbilitiesArray);

  // --------------
  // --ATTRIBUTES--
  // --------------
  TArray<TSharedPtr<FJsonValue>> AttributeSetsObject;
  for (const UAttributeSet *Set : GetSpawnedAttributes()) {
    if (!Set) {
      continue;
    }

    TArray<FGameplayAttribute> OutAttributes;
    UAttributeSet::GetAttributesFromSetClass(Set->GetClass(), OutAttributes);

    TArray<TSharedPtr<FJsonValue>> AttributesObject;
    for (const FGameplayAttribute &Attribute : OutAttributes) {
      if (!ShouldPersistAttribute(Attribute)) {
        continue;
      }

      const FGameplayAttributeData *AttributeData =
        Attribute.GetGameplayAttributeData(Set);

      bool bHasBase = false;
      float Base = 0;
      float Current = Attribute.GetNumericValue(Set);
      if (AttributeData) {
        bHasBase = true;
        Base = AttributeData->GetBaseValue();
        Current = AttributeData->GetCurrentValue();
      }

      TSharedPtr<FJsonObject> AttributeObject = MakeShareable(new FJsonObject);
      AttributeObject->SetStringField(TEXT("name"), Attribute.GetName());
      if (bHasBase) {
        AttributeObject->SetNumberField(TEXT("base"), Base);
      } else {
        TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull);
        AttributeObject->SetField(TEXT("base"), NullValue);
      }
      AttributeObject->SetNumberField(TEXT("current"), Current);

      AttributesObject.Add(MakeShareable(new FJsonValueObject(AttributeObject))
      );
    }

    if (AttributesObject.Num() > 0) {
      FTopLevelAssetPath AttributeSetName = Set->GetClass()->GetClassPathName();

      TSharedPtr<FJsonObject> AttributeSetObject =
        MakeShareable(new FJsonObject);
      AttributeSetObject->SetStringField(
        TEXT("name"), AttributeSetName.ToString()
      );
      AttributeSetObject->SetArrayField(TEXT("attributes"), AttributesObject);

      AttributeSetsObject.Add(
        MakeShareable(new FJsonValueObject(AttributeSetObject))
      );
    }
  }
  JsonObject->SetArrayField(TEXT("attributeSets"), AttributeSetsObject);

  return JsonObject;
}

void URedwoodAbilitySystemComponent::DeserializeASC(TSharedPtr<FJsonObject> Data
) {
  if (!Data.IsValid()) {
    return;
  }

  UWorld *World = GetWorld();

  if (!World) {
    return;
  }

  if (
    !Data->HasField(TEXT("timestampMs")) ||
    !Data->HasField(TEXT("effects")) ||
    !Data->HasField(TEXT("abilities")) ||
    !Data->HasField(TEXT("attributeSets"))
  ) {
    return;
  }

  // Older versions saved whole seconds, so their data can look up to 1 s older
  double TimestampMs = Data->GetNumberField(TEXT("timestampMs"));
  double CurrentTimestampMs =
    FDateTime::UtcNow().ToUnixTimestampDecimal() * 1000.0;
  double TimeSinceSaveSec = (CurrentTimestampMs - TimestampMs) / 1000.0;

  TMap<FActiveGameplayEffectHandle, int32> EffectsToExecutePeriods;
  const TArray<TSharedPtr<FJsonValue>> *EffectsArray;
  if (Data->TryGetArrayField(TEXT("effects"), EffectsArray)) {
    for (const TSharedPtr<FJsonValue> &EffectValue : *EffectsArray) {
      const TSharedPtr<FJsonObject> &EffectObject = EffectValue->AsObject();
      if (EffectObject) {
        FString ClassName = EffectObject->GetStringField(TEXT("class"));
        float Level = EffectObject->GetNumberField(TEXT("level"));
        float TimeLeft = EffectObject->GetNumberField(TEXT("timeLeft"));
        int32 StackCount = 1;
        EffectObject->TryGetNumberField(TEXT("stackCount"), StackCount);
        double PeriodTimeLeft = 0;
        EffectObject->TryGetNumberField(TEXT("periodTimeLeft"), PeriodTimeLeft);

        TSubclassOf<UGameplayEffect> EffectClass =
          LoadClass<UGameplayEffect>(nullptr, *ClassName);

        UGameplayEffect *Effect =
          EffectClass->GetDefaultObject<UGameplayEffect>();

        bool bShouldPreserveTimeLeft =
          Effect->FindComponent(
            URedwoodKeepRemainingTimeGameplayEffectComponent::StaticClass()
          ) != nullptr;

        bool bShouldSkipOfflinePeriods = bShouldPreserveTimeLeft ||
          Effect->FindComponent(
            URedwoodSkipOfflinePeriodsGameplayEffectComponent::StaticClass()
          ) != nullptr;

        FGameplayEffectContext *EffectContext =
          UAbilitySystemGlobals::Get().AllocGameplayEffectContext();

        FGameplayEffectSpec EffectSpec(
          Effect, FGameplayEffectContextHandle(EffectContext), Level
        );

        // Restore SetByCaller magnitudes before application (ExecCalc reads these)
        const TSharedPtr<FJsonObject> *MagnitudesObj;
        if (EffectObject->TryGetObjectField(TEXT("setByCallerMagnitudes"), MagnitudesObj))
        {
          for (const auto &Pair : (*MagnitudesObj)->Values)
          {
            FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*Pair.Key), false);
            if (Tag.IsValid())
            {
              EffectSpec.SetSetByCallerMagnitude(Tag, Pair.Value->AsNumber());
            }
          }
        }

        // Restore dynamic asset tags before application (ExecCalc branches on these)
        const TArray<TSharedPtr<FJsonValue>> *DynTagsArray;
        if (EffectObject->TryGetArrayField(TEXT("dynamicAssetTags"), DynTagsArray))
        {
          for (const TSharedPtr<FJsonValue> &TagValue : *DynTagsArray)
          {
            FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*TagValue->AsString()), false);
            if (Tag.IsValid())
            {
              EffectSpec.AddDynamicAssetTag(Tag);
            }
          }
        }

        FPredictionKey FakePredictionKey;
        bool bFoundExistingStackableGE = false;
        FActiveGameplayEffect *ActiveGameplayEffect = nullptr;
        {
          // Applying the effect must not execute it. The engine only reads these
          // from the class default object, which every other application of this
          // effect also uses, so they need to be restored right after.
          TGuardValue<bool> ExecuteOnApplicationGuard(
            Effect->bExecutePeriodicEffectOnApplication, false
          );
          TGuardValue<EGameplayEffectPeriodInhibitionRemovedPolicy>
            InhibitionPolicyGuard(
              Effect->PeriodicInhibitionPolicy,
              EGameplayEffectPeriodInhibitionRemovedPolicy::NeverReset
            );

          ActiveGameplayEffect = ActiveGameplayEffects.ApplyGameplayEffectSpec(
            EffectSpec, FakePredictionKey, bFoundExistingStackableGE
          );
        }

        if (!ActiveGameplayEffect) {
          UE_LOG(
            LogRedwoodGAS,
            Error,
            TEXT(
              "URedwoodAbilitySystemComponent::DeserializeASC: Could not apply gameplay effect spec for class %s"
            ),
            *ClassName
          );
          continue;
        }

        // For some reason the pointer returned above doesn't seem to actually
        // modify the effect, so look it up again to get the right pointer
        ActiveGameplayEffect = ActiveGameplayEffects.GetActiveGameplayEffect(
          ActiveGameplayEffect->Handle
        );

        ActiveGameplayEffect->Spec.SetStackCount(FMath::Max(1, StackCount));

        // Only the applied spec has the final values (e.g. a duration that is set
        // by the caller)
        const float Duration = ActiveGameplayEffect->Spec.GetDuration();
        const float Period = ActiveGameplayEffect->Spec.GetPeriod();

        FRedwoodEffectTiming::FSaved SavedTiming;
        SavedTiming.Period = Period;
        SavedTiming.PeriodTimeLeft = PeriodTimeLeft;
        if (Duration > 0) {
          // -1 means the effect had no duration when it was saved
          SavedTiming.TimeLeft =
            TimeLeft == -1 ? Duration : FMath::Max(0.f, TimeLeft);
        }

        FRedwoodEffectTiming::FRules TimingRules;
        TimingRules.bKeepRemainingTime = bShouldPreserveTimeLeft;
        TimingRules.bSkipOfflinePeriods = bShouldSkipOfflinePeriods;
        TimingRules.bCatchUpInfiniteEffects = bCatchUpInfiniteEffects;
        TimingRules.MaxInfiniteCatchUpPeriods = MaxInfiniteCatchUpPeriods;

        const FRedwoodEffectTiming::FLoaded Timing =
          FRedwoodEffectTiming::Load(SavedTiming, TimingRules, TimeSinceSaveSec);

        FTimerManager &TimerManager = World->GetTimerManager();

        if (Duration > 0) {
          float StartTime = World->GetTimeSeconds() + Timing.TimeLeft - Duration;

          ActiveGameplayEffect->StartWorldTime = StartTime;
          ActiveGameplayEffect->StartServerWorldTime = StartTime;
          ActiveGameplayEffect->CachedStartServerWorldTime = StartTime;

          FTimerDelegate Delegate = FTimerDelegate::CreateUObject(
            this,
            &URedwoodAbilitySystemComponent::CheckDurationExpired,
            ActiveGameplayEffect->Handle
          );

          if (Timing.TimeLeft > 0) {
            TimerManager.SetTimer(
              ActiveGameplayEffect->DurationHandle,
              Delegate,
              Timing.TimeLeft,
              false
            );
          } else {
            // Expired while offline, so remove it next frame, after its last
            // periods were executed below
            TimerManager.ClearTimer(ActiveGameplayEffect->DurationHandle);
            TimerManager.SetTimerForNextTick(Delegate);
          }
        }

        if (Period > 0) {
          TimerManager.SetTimer(
            ActiveGameplayEffect->PeriodHandle,
            FTimerDelegate::CreateUObject(
              this,
              &URedwoodAbilitySystemComponent::ExecutePeriodicEffect,
              ActiveGameplayEffect->Handle
            ),
            Period,
            true,
            Timing.NextPeriodDelay
          );

          if (Timing.PeriodsToExecute > 0) {
            EffectsToExecutePeriods.Add(
              ActiveGameplayEffect->Handle, Timing.PeriodsToExecute
            );
          }

          if (Timing.PeriodsDropped > 0) {
            UE_LOG(
              LogRedwoodGAS,
              Warning,
              TEXT(
                "URedwoodAbilitySystemComponent::DeserializeASC: Skipped %d offline periods of %s because of MaxInfiniteCatchUpPeriods (%d)"
              ),
              Timing.PeriodsDropped,
              *ClassName,
              MaxInfiniteCatchUpPeriods
            );
          }
        }
      }
    }
  }

  const TArray<TSharedPtr<FJsonValue>> *AbilitiesArray;
  if (Data->TryGetArrayField(TEXT("abilities"), AbilitiesArray)) {
    for (const TSharedPtr<FJsonValue> &AbilityValue : *AbilitiesArray) {
      const TSharedPtr<FJsonObject> &AbilityObject = AbilityValue->AsObject();
      if (AbilityObject) {
        FString ClassName = AbilityObject->GetStringField(TEXT("class"));
        int32 Level =
          FMath::FloorToInt(AbilityObject->GetNumberField(TEXT("level")));
        int32 InputID =
          FMath::FloorToInt(AbilityObject->GetNumberField(TEXT("inputId")));

        TSubclassOf<UGameplayAbility> AbilityClass =
          LoadClass<UGameplayAbility>(nullptr, *ClassName);

        FGameplayAbilitySpec NewSpec(AbilityClass, Level, InputID, this);

        GiveAbility(NewSpec);
      }
    }
  }

  const TArray<TSharedPtr<FJsonValue>> *AttributeSetsArray;
  if (Data->TryGetArrayField(TEXT("attributeSets"), AttributeSetsArray)) {
    for (const TSharedPtr<FJsonValue> &AttributeSetValue :
         *AttributeSetsArray) {
      const TSharedPtr<FJsonObject> &AttributeSetObject =
        AttributeSetValue->AsObject();
      if (AttributeSetObject) {
        FString AttributeSetName =
          AttributeSetObject->GetStringField(TEXT("name"));

        const TArray<UAttributeSet *> &AttributeSets = GetSpawnedAttributes();

        UAttributeSet *AttributeSet = nullptr;

        for (UAttributeSet *SpawnedAttributeSet : AttributeSets) {
          if (SpawnedAttributeSet->GetClass()->GetClassPathName().ToString() == AttributeSetName) {
            AttributeSet = SpawnedAttributeSet;
            break;
          }
        }

        if (!AttributeSet) {
          UE_LOG(
            LogRedwoodGAS,
            Error,
            TEXT(
              "URedwoodAbilitySystemComponent::DeserializeASC: Could not find attribute set for class %s"
            ),
            *AttributeSetName
          );
          continue;
        }

        TArray<FGameplayAttribute> OutAttributes;
        UAttributeSet::GetAttributesFromSetClass(
          AttributeSet->GetClass(), OutAttributes
        );

        TArray<TSharedPtr<FJsonValue>> AttributesArray =
          AttributeSetObject->GetArrayField(TEXT("attributes"));

        for (const FGameplayAttribute &Attribute : OutAttributes) {
          for (const TSharedPtr<FJsonValue> &AttributeValue : AttributesArray) {
            const TSharedPtr<FJsonObject> &AttributeObject =
              AttributeValue->AsObject();
            if (AttributeObject) {
              FString AttributeName =
                AttributeObject->GetStringField(TEXT("name"));

              if (AttributeName != Attribute.GetName()) {
                continue;
              }

              FGameplayAttributeData *AttributeData =
                Attribute.GetGameplayAttributeData(AttributeSet);

              float Base = -1;
              AttributeObject->TryGetNumberField(TEXT("base"), Base);
              float Current = AttributeObject->GetNumberField(TEXT("current"));

              if (AttributeData) {
                AttributeData->SetBaseValue(Base);
                AttributeData->SetCurrentValue(Current);
              } else {
                Attribute.SetNumericValueChecked(Current, AttributeSet);
              }

              break;
            }
          }
        }
      }
    }
  }

  for (const TPair<FActiveGameplayEffectHandle, int32> &Pair :
       EffectsToExecutePeriods) {
    FActiveGameplayEffectHandle Handle = Pair.Key;
    int32 NumPeriodsToExecute = Pair.Value;

    for (int32 i = 0; i < NumPeriodsToExecute; i++) {
      // A period can remove its own effect (e.g. by killing the player)
      if (!ActiveGameplayEffects.GetActiveGameplayEffect(Handle)) {
        break;
      }

      ActiveGameplayEffects.ExecutePeriodicGameplayEffect(Handle);
    }
  }
}
