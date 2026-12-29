// Copyright Incanta LLC. All rights reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "UObject/Interface.h"

#include "RedwoodPersistenceComponentInterface.generated.h"

UINTERFACE(MinimalApi)
class URedwoodPersistenceComponentInterface : public UInterface {
  GENERATED_BODY()
};

class REDWOOD_API IRedwoodPersistenceComponentInterface {
  GENERATED_BODY()

public:
  virtual bool AddPersistedData(
    TSharedPtr<FJsonObject> JsonObject, bool bForce
  ) = 0;

  // Return false while the component still has its defaults instead of what was
  // saved. If it is on the pawn of a player who leaves then, the last save
  // doesn't have it. Other saves don't ask.
  virtual bool IsPersistedDataLoaded() const {
    return true;
  }
};
