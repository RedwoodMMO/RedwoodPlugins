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
  bool IsPersistedDataLoaded() const override {
    return bPersistedDataLoaded;
  }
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
   * The ASC persists at most once per this many intervals of
   * URedwoodGameMode(Base)::DatabasePersistenceInterval. This allows you to
   * persist ASC data less frequently than other data. Forced saves (e.g. when
   * the player leaves) don't wait.
   *
   * For example, if you have a URedwoodGameMode(Base)::DatabasePersistenceInterval
   * of 0.5 seconds and you set this variable to 3, this ASC will persist at most
   * every 1.5 seconds (if there are changes). Keeping this set to 0 will not add
   * any extra delays.
   */
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  int32 UpdateIntervals = 0;

  /**
   * When true (default), a change to the base or current value of any persisted
   * attribute marks this ASC dirty. Values are compared with the last save, so
   * it doesn't matter how they were changed. Attributes excluded by
   * AttributeInclusionMode/AttributeInclusionArray are not compared.
   *
   * When false, only effects and abilities mark this ASC dirty, and you need to
   * call MarkDirty() yourself after changing an attribute any other way.
   */
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  bool bMarkDirtyOnAttributeChange = true;

  /**
   * Attributes that don't mark this ASC dirty when they change. They're still
   * persisted whenever this ASC is saved for another reason. Use this for
   * attributes that change all the time but aren't worth a save (e.g. Stamina).
   */
  UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Redwood")
  TArray<FGameplayAttribute> AttributesIgnoredForDirty;

  /**
   * When false (default), the ASC deserializes its persisted data automatically
   * in response to the usual triggers.
   *
   * When true, those automatic triggers no longer deserialize directly.
   * Deserialization is instead driven explicitly by calling ReinitializeASC(),
   * letting you control its timing relative to your own ASC setup. That call
   * also tells the ASC that the data is loaded: if the ASC is on a pawn and the
   * player leaves before it, the last save doesn't have the ASC.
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

  /**
   * Attribute changes are only noticed when the next save is considered, so this
   * can still be false right after an attribute changed.
   */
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
  // The character's data was loaded into this ASC
  bool bPersistedDataLoaded = false;

  UFUNCTION()
  void OnControllerChanged(
    APawn *Pawn, AController *OldController, AController *NewController
  );

  UFUNCTION()
  void RedwoodPlayerStateCharacterUpdated();
  void RedwoodPlayerStateCharacterUpdatedRun();

  bool ShouldPersistAttribute(const FGameplayAttribute &Attribute) const;

  // The base and current values of every attribute that marks this ASC dirty
  TArray<float> CollectTrackedAttributeValues() const;

  bool bDirty = false;

  // Starts at the maximum so that the first change is saved right away
  int32 IntervalsSinceSave = MAX_int32;

  // False until the persisted data was loaded (or replaced by a save), so that
  // initial attribute values never overwrite data that isn't loaded yet
  bool bTrackAttributes = false;
  TArray<float> SavedAttributeValues;
};
