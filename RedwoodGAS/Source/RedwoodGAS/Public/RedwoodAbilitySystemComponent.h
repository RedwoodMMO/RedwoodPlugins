// Copyright Incanta Games. All Rights Reserved.

#pragma once

#include "AbilitySystemComponent.h"
#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "RedwoodPersistenceComponentInterface.h"

#include "RedwoodAbilitySystemComponent.generated.h"

UENUM(BlueprintType)
enum class ERedwoodASCInclusionMode : uint8 { Blacklist, Whitelist };

UCLASS(
  Blueprintable,
  BlueprintType,
  ClassGroup = (Redwood),
  meta = (BlueprintSpawnableComponent)
)
class REDWOODGAS_API URedwoodAbilitySystemComponent
  : public UAbilitySystemComponent,
    public IRedwoodPersistenceComponentInterface {
  GENERATED_BODY()

public:
  URedwoodAbilitySystemComponent(const FObjectInitializer &ObjectInitializer);

  //~ Begin UActorComponent Interface
  virtual void BeginPlay() override;
  //~ End UActorComponent Interface

  //~ Begin IRedwoodPersistenceComponentInterface Interface
  bool AddPersistedData(TSharedPtr<FJsonObject> JsonObject, bool bForce)
    override;
  //~ End IRedwoodPersistenceComponentInterface Interface

protected:
  UFUNCTION()
  void HandleGameplayEffectApplied(
    UAbilitySystemComponent *ASC,
    const FGameplayEffectSpec &Spec,
    FActiveGameplayEffectHandle ActiveHandle
  );
  UFUNCTION()
  void HandleGameplayEffectRemoved(const FActiveGameplayEffect &ActiveEffect);
  UFUNCTION()
  void HandleGameplayEffectStackChanged(
    FActiveGameplayEffectHandle Handle,
    int32 NewStackCount,
    int32 PreviousStackCount
  );

  //~ Begin UAbilitySystemComponent Interface
  virtual void OnGiveAbility(FGameplayAbilitySpec &AbilitySpec) override;
  virtual void OnRemoveAbility(FGameplayAbilitySpec &AbilitySpec) override;
  //~ End UAbilitySystemComponent Interface

public:
  /**
   * How many intervals of URedwoodGameMode(Base)::DatabasePersistenceInterval
   * should this ASC persist? This allows to you persist ASC data less frequently
   * than other data.
   *
   * For example, if you have a URedwoodGameMode(Base)::DatabasePersistenceInterval
   * of 0.5 seconds and you set this variable to 3, this ASC will persist every
   * 1.5 seconds (if there are changes). Keeping this set to 0 will not add any
   * extra delays.
   */
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  int32 UpdateIntervals = 0;

  /**
   * When false (default), the ASC deserializes its persisted data automatically
   * in response to the usual triggers.
   *
   * When true, those automatic triggers no longer deserialize directly.
   * Deserialization is instead driven explicitly by calling ReinitializeASC(),
   * letting you control its timing relative to your own ASC setup.
   *
   * This can be set in the Blueprint editor or in the C++ CDO of a child class.
   */
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  bool bDisableAutoDeserialization = false;

  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  ERedwoodASCInclusionMode AbilityInclusionMode =
    ERedwoodASCInclusionMode::Whitelist;
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  TArray<TSubclassOf<UGameplayAbility>> AbilityInclusionArray;

  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  ERedwoodASCInclusionMode EffectInclusionMode =
    ERedwoodASCInclusionMode::Blacklist;
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  TArray<TSubclassOf<UGameplayEffect>> EffectInclusionArray;

  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  ERedwoodASCInclusionMode AttributeInclusionMode =
    ERedwoodASCInclusionMode::Blacklist;
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  TArray<FGameplayAttribute> AttributeInclusionArray;

  /**
   * When false (default), periodic effects without a duration are paused while
   * the player is offline: they execute no periods for that time, and continue
   * with the time that was left until their next period.
   *
   * When true, they execute the periods they missed when the player is loaded,
   * up to MaxInfiniteCatchUpPeriods, unless the effect has the Skip Offline
   * Periods or Keep Remaining Time component. Consider what that means for a
   * player who returns after a month before enabling this.
   *
   * Effects with a duration always execute the periods they missed, unless they
   * have one of these components.
   */
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  bool bCatchUpInfiniteEffects = false;

  /**
   * The most periods each effect without a duration executes for the time the
   * player was offline. They all execute in the same frame. 0 means no limit.
   */
  UPROPERTY(
    EditAnywhere,
    BlueprintReadWrite,
    Category = "Redwood",
    meta = (ClampMin = "0", EditCondition = "bCatchUpInfiniteEffects")
  )
  int32 MaxInfiniteCatchUpPeriods = 1000;

  UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Redwood")
  void MarkDirty() {
    bDirty = true;
  }

  UFUNCTION(BlueprintCallable, Category = "Redwood")
  bool IsDirty() const {
    return bDirty;
  }

  /**
   * Explicitly (re)deserialize the persisted ASC data from the owning player
   * state's Redwood character. This is the manual entry point used when
   * bDisableAutoDeserialization is true, but it can be called at any time to
   * force a re-deserialization regardless of that setting.
   */
  UFUNCTION(BlueprintCallable, Category = "Redwood")
  void ReinitializeASC();

protected:
  TSharedPtr<FJsonObject> SerializeASC();
  void DeserializeASC(TSharedPtr<FJsonObject> Data);

private:
  UFUNCTION()
  void OnControllerChanged(
    APawn *Pawn, AController *OldController, AController *NewController
  );

  UFUNCTION()
  void RedwoodPlayerStateCharacterUpdated();
  void RedwoodPlayerStateCharacterUpdatedRun();

  bool bDirty = false;
  uint32 UpdateIntervalCounter = 0;
};
