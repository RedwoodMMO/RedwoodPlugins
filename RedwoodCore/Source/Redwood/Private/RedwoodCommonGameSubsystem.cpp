// Copyright Incanta Games. All Rights Reserved.

#include "RedwoodCommonGameSubsystem.h"
#include "RedwoodPendingRequests.h"

#if WITH_EDITOR
  #include "RedwoodEditorSettings.h"
#endif

#include "SIOJConvert.h"
#include "SIOJsonObject.h"
#include "UObject/StructOnScope.h"

void URedwoodCommonGameSubsystem::Initialize(
  FSubsystemCollectionBase &Collection
) {
  Super::Initialize(Collection);
}

void URedwoodCommonGameSubsystem::Deinitialize() {
  Super::Deinitialize();
}

void URedwoodCommonGameSubsystem::SaveCharacterJsonToDisk(
  TSharedPtr<FJsonObject> JsonObject
) {
  FString CharacterId = JsonObject->GetStringField(TEXT("id"));

  FString SavePath =
    FPaths::ProjectSavedDir() / TEXT("Persistence") / TEXT("Characters");
  FPaths::NormalizeFilename(SavePath);
  FString FileName = SavePath / (CharacterId + TEXT(".json"));

  if (FPaths::FileExists(FileName)) {
    TSharedPtr<FJsonObject> ExistingObject =
      LoadCharacterJsonFromDisk(CharacterId);
    if (ExistingObject.IsValid()) {
      JsonObject->SetStringField(
        TEXT("updatedAt"), FDateTime::UtcNow().ToIso8601()
      );
      JsonObject->SetStringField(
        TEXT("createdAt"), ExistingObject->GetStringField(TEXT("createdAt"))
      );
      JsonObject->SetStringField(
        TEXT("name"), ExistingObject->GetStringField(TEXT("name"))
      );
      TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull());
      JsonObject->SetField(TEXT("archivedAt"), NullValue);
    }
  }

  FString OutputString;
  TSharedRef<TJsonWriter<TCHAR>> JsonWriter =
    TJsonWriterFactory<TCHAR>::Create(&OutputString);
  FJsonSerializer::Serialize(JsonObject.ToSharedRef(), JsonWriter);

  FFileHelper::SaveStringToFile(OutputString, *FileName);
}

void URedwoodCommonGameSubsystem::SaveCharacterToDisk(
  FRedwoodCharacterBackend &Character
) {
  TSharedPtr<FJsonObject> JsonObject = MakeShareable(new FJsonObject);

  JsonObject->SetStringField(TEXT("id"), Character.Id);
  JsonObject->SetStringField(TEXT("createdAt"), Character.CreatedAt.ToString());
  JsonObject->SetStringField(TEXT("updatedAt"), Character.UpdatedAt.ToString());

  if (Character.bArchived) {
    JsonObject->SetStringField(
      TEXT("archivedAt"), Character.ArchivedAt.ToString()
    );
  } else {
    TSharedPtr<FJsonValue> NullValue = MakeShareable(new FJsonValueNull);
    JsonObject->SetField(TEXT("archivedAt"), NullValue);
  }

  JsonObject->SetStringField(TEXT("playerId"), Character.PlayerId);
  JsonObject->SetStringField(TEXT("name"), Character.Name);
  if (Character.CharacterCreatorData) {
    JsonObject->SetObjectField(
      TEXT("characterCreatorData"),
      Character.CharacterCreatorData->GetRootObject()
    );
  }
  if (Character.Metadata) {
    JsonObject->SetObjectField(
      TEXT("metadata"), Character.Metadata->GetRootObject()
    );
  }
  if (Character.EquippedInventory) {
    JsonObject->SetObjectField(
      TEXT("equippedInventory"), Character.EquippedInventory->GetRootObject()
    );
  }
  if (Character.NonequippedInventory) {
    JsonObject->SetObjectField(
      TEXT("nonequippedInventory"),
      Character.NonequippedInventory->GetRootObject()
    );
  }
  if (Character.Progress) {
    JsonObject->SetObjectField(
      TEXT("progress"), Character.Progress->GetRootObject()
    );
  }
  if (Character.Data) {
    JsonObject->SetObjectField(TEXT("data"), Character.Data->GetRootObject());
  }
  if (Character.AbilitySystem) {
    JsonObject->SetObjectField(
      TEXT("abilitySystem"), Character.AbilitySystem->GetRootObject()
    );
  }

  SaveCharacterJsonToDisk(JsonObject);
}

TArray<FRedwoodCharacterBackend>
URedwoodCommonGameSubsystem::LoadAllCharactersFromDisk() {
  FString SavePath =
    FPaths::ProjectSavedDir() / TEXT("Persistence") / TEXT("Characters");
  FPaths::NormalizeFilename(SavePath);

  TArray<FString> Files;
  IFileManager::Get().FindFiles(Files, *SavePath, TEXT("json"));

  TArray<FRedwoodCharacterBackend> Characters;

  for (FString File : Files) {
    Characters.Add(LoadCharacterFromDisk(FPaths::GetBaseFilename(File)));
  }

  return Characters;
}

TSharedPtr<FJsonObject> URedwoodCommonGameSubsystem::LoadCharacterJsonFromDisk(
  FString CharacterId
) {
  FString SavePath =
    FPaths::ProjectSavedDir() / TEXT("Persistence") / TEXT("Characters");
  FPaths::NormalizeFilename(SavePath);

  FString FilePath = SavePath / CharacterId + TEXT(".json");
  FString FileContents;
  FFileHelper::LoadFileToString(FileContents, *FilePath);

  TSharedPtr<FJsonObject> JsonObject;
  TSharedRef<TJsonReader<TCHAR>> JsonReader =
    TJsonReaderFactory<TCHAR>::Create(FileContents);
  FJsonSerializer::Deserialize(JsonReader, JsonObject);

  return JsonObject;
}

FRedwoodCharacterBackend URedwoodCommonGameSubsystem::LoadCharacterFromDisk(
  FString CharacterId
) {
  TSharedPtr<FJsonObject> JsonObject = LoadCharacterJsonFromDisk(CharacterId);
  if (!JsonObject.IsValid()) {
    return FRedwoodCharacterBackend();
  }

  FRedwoodCharacterBackend Character = ParseCharacter(JsonObject);

  return Character;
}

uint8 URedwoodCommonGameSubsystem::GetCharactersOnDiskCount() {
  FString SavePath =
    FPaths::ProjectSavedDir() / TEXT("Persistence") / TEXT("Characters");
  FPaths::NormalizeFilename(SavePath);

  TArray<FString> Files;
  IFileManager::Get().FindFiles(Files, *SavePath, TEXT("json"));

  return Files.Num();
}

FRedwoodCharacterBackend URedwoodCommonGameSubsystem::ParseCharacter(
  TSharedPtr<FJsonObject> CharacterObj
) {
  FRedwoodCharacterBackend Character;
  Character.Id = CharacterObj->GetStringField(TEXT("id"));

  FDateTime::ParseIso8601(
    *CharacterObj->GetStringField(TEXT("createdAt")), Character.CreatedAt
  );

  FDateTime::ParseIso8601(
    *CharacterObj->GetStringField(TEXT("updatedAt")), Character.UpdatedAt
  );

  FString ArchivedAt;
  if (CharacterObj->TryGetStringField(TEXT("archivedAt"), ArchivedAt)) {
    FDateTime::ParseIso8601(*ArchivedAt, Character.ArchivedAt);
    Character.bArchived = true;
  }

  Character.PlayerId = CharacterObj->GetStringField(TEXT("playerId"));

  Character.Name = CharacterObj->GetStringField(TEXT("name"));

  const TSharedPtr<FJsonObject> *CharacterCharacterCreatorData = nullptr;
  if (CharacterObj->TryGetObjectField(
        TEXT("characterCreatorData"), CharacterCharacterCreatorData
      )) {
    Character.CharacterCreatorData = NewObject<USIOJsonObject>();
    Character.CharacterCreatorData->SetRootObject(*CharacterCharacterCreatorData
    );
  }

  const TSharedPtr<FJsonObject> *CharacterMetadata = nullptr;
  if (CharacterObj->TryGetObjectField(TEXT("metadata"), CharacterMetadata)) {
    Character.Metadata = NewObject<USIOJsonObject>();
    Character.Metadata->SetRootObject(*CharacterMetadata);
  }

  const TSharedPtr<FJsonObject> *CharacterEquippedInventory = nullptr;
  if (CharacterObj->TryGetObjectField(
        TEXT("equippedInventory"), CharacterEquippedInventory
      )) {
    Character.EquippedInventory = NewObject<USIOJsonObject>();
    Character.EquippedInventory->SetRootObject(*CharacterEquippedInventory);
  }

  const TSharedPtr<FJsonObject> *NonequippedInventory = nullptr;
  if (CharacterObj->TryGetObjectField(
        TEXT("nonequippedInventory"), NonequippedInventory
      )) {
    Character.NonequippedInventory = NewObject<USIOJsonObject>();
    Character.NonequippedInventory->SetRootObject(*NonequippedInventory);
  }

  const TSharedPtr<FJsonObject> *Progress = nullptr;
  if (CharacterObj->TryGetObjectField(TEXT("progress"), Progress)) {
    Character.Progress = NewObject<USIOJsonObject>();
    Character.Progress->SetRootObject(*Progress);
  }

  const TSharedPtr<FJsonObject> *CharacterData = nullptr;
  if (CharacterObj->TryGetObjectField(TEXT("data"), CharacterData)) {
    Character.Data = NewObject<USIOJsonObject>();
    Character.Data->SetRootObject(*CharacterData);
  }

  const TSharedPtr<FJsonObject> *AbilitySystem = nullptr;
  if (CharacterObj->TryGetObjectField(TEXT("abilitySystem"), AbilitySystem)) {
    Character.AbilitySystem = NewObject<USIOJsonObject>();
    Character.AbilitySystem->SetRootObject(*AbilitySystem);
  }

  const TSharedPtr<FJsonObject> *RedwoodData = nullptr;
  if (CharacterObj->TryGetObjectField(TEXT("redwoodData"), RedwoodData)) {
    Character.RedwoodData = NewObject<USIOJsonObject>();
    Character.RedwoodData->SetRootObject(*RedwoodData);
  }

  return Character;
}

FRedwoodGameServerProxy URedwoodCommonGameSubsystem::ParseServerProxy(
  TSharedPtr<FJsonObject> ServerProxy
) {
  FRedwoodGameServerProxy Server;

  Server.Id = ServerProxy->GetStringField(TEXT("id"));

  FDateTime::ParseIso8601(
    *ServerProxy->GetStringField(TEXT("createdAt")), Server.CreatedAt
  );

  FDateTime::ParseIso8601(
    *ServerProxy->GetStringField(TEXT("updatedAt")), Server.UpdatedAt
  );

  FString EndedAt;
  if (ServerProxy->TryGetStringField(TEXT("endedAt"), EndedAt)) {
    FDateTime::ParseIso8601(*EndedAt, Server.EndedAt);
    Server.bEnded = true;
  }

  // Start common properties for GameServerInstance loading details

  Server.Name = ServerProxy->GetStringField(TEXT("name"));

  Server.ModeId = ServerProxy->GetStringField(TEXT("modeId"));

  ServerProxy->TryGetStringField(TEXT("mapId"), Server.MapId);

  Server.bContinuousPlay = ServerProxy->GetBoolField(TEXT("continuousPlay"));

  ServerProxy->TryGetStringField(TEXT("password"), Server.Password);

  ServerProxy->TryGetStringField(TEXT("shortCode"), Server.ShortCode);

  const TSharedPtr<FJsonObject> *Data;
  if (ServerProxy->TryGetObjectField(TEXT("data"), Data)) {
    USIOJsonObject *DataObject = NewObject<USIOJsonObject>();
    DataObject->SetRootObject(*Data);
    Server.Data = DataObject;
  }

  ServerProxy->TryGetStringField(TEXT("ownerPlayerId"), Server.OwnerPlayerId);

  // End common properties for GameServerInstance loading details

  Server.Region = ServerProxy->GetStringField(TEXT("region"));

  Server.bStartOnBoot = ServerProxy->GetBoolField(TEXT("startOnBoot"));

  FString ZonesCSV;
  if (ServerProxy->TryGetStringField(TEXT("zones"), ZonesCSV)) {
    ZonesCSV.ParseIntoArray(Server.Zones, TEXT(","), true);
  }

  Server.bPublic = ServerProxy->GetBoolField(TEXT("public"));

  Server.bProxyEndsWhenCollectionEnds =
    ServerProxy->GetBoolField(TEXT("proxyEndsWhenCollectionEnds"));

  Server.CurrentPlayers = ServerProxy->GetIntegerField(TEXT("currentPlayers"));

  ServerProxy->TryGetBoolField(TEXT("hasPassword"), Server.bHasPassword);

  ServerProxy->TryGetStringField(
    TEXT("activeCollectionId"), Server.ActiveCollectionId
  );

  return Server;
}

FRedwoodGameServerInstance URedwoodCommonGameSubsystem::ParseServerInstance(
  TSharedPtr<FJsonObject> ServerInstance
) {
  FRedwoodGameServerInstance Instance;

  Instance.Id = ServerInstance->GetStringField(TEXT("id"));

  FDateTime::ParseIso8601(
    *ServerInstance->GetStringField(TEXT("createdAt")), Instance.CreatedAt
  );

  FDateTime::ParseIso8601(
    *ServerInstance->GetStringField(TEXT("updatedAt")), Instance.UpdatedAt
  );

  Instance.ProviderId = ServerInstance->GetStringField(TEXT("providerId"));

  FString StartedAt;
  if (ServerInstance->TryGetStringField(TEXT("startedAt"), StartedAt)) {
    FDateTime::ParseIso8601(*StartedAt, Instance.StartedAt);
  }

  FString EndedAt;
  if (ServerInstance->TryGetStringField(TEXT("endedAt"), EndedAt)) {
    FDateTime::ParseIso8601(*EndedAt, Instance.EndedAt);
    Instance.bEnded = true;
  }

  ServerInstance->TryGetStringField(TEXT("connection"), Instance.Connection);

  ServerInstance->TryGetStringField(TEXT("channel"), Instance.Channel);

  if (Instance.Channel.Contains(":")) {
    TArray<FString> ChannelParts;
    Instance.Channel.ParseIntoArray(ChannelParts, TEXT(":"), true);

    if (ChannelParts.Num() > 0) {
      Instance.ZoneName = ChannelParts[0];
    }

    if (ChannelParts.Num() > 1) {
      Instance.ShardName = ChannelParts[1];
    }
  }

  Instance.ContainerId = ServerInstance->GetStringField(TEXT("containerId"));

  Instance.CollectionId = ServerInstance->GetStringField(TEXT("collectionId"));

  return Instance;
}

FRedwoodInitialLoadData URedwoodCommonGameSubsystem::ParseInitialLoadData(
  TSharedPtr<FJsonObject> InitialLoadJsonObject
) {
  FRedwoodInitialLoadData InitialLoad;

  const TSharedPtr<FJsonObject> *DataObj;
  if (InitialLoadJsonObject->TryGetObjectField(TEXT("data"), DataObj)) {
    InitialLoad.Data = NewObject<USIOJsonObject>();
    InitialLoad.Data->SetRootObject(*DataObj);
  }

  const TSharedPtr<FJsonObject> *ZoneDataObj;
  if (InitialLoadJsonObject->TryGetObjectField(TEXT("zoneData"), ZoneDataObj)) {
    InitialLoad.ZoneData = NewObject<USIOJsonObject>();
    InitialLoad.ZoneData->SetRootObject(*ZoneDataObj);
  }

  const TArray<TSharedPtr<FJsonValue>> *PersistentItems;
  if (InitialLoadJsonObject->TryGetArrayField(TEXT("items"), PersistentItems)) {
    for (const TSharedPtr<FJsonValue> &Item : *PersistentItems) {
      if (Item->Type == EJson::Object) {
        TSharedPtr<FJsonObject> ItemObj = Item->AsObject();
        FRedwoodSyncItem SyncItem = ParseSyncItem(ItemObj);
        InitialLoad.Items.Add(SyncItem);
      }
    }
  }

  return InitialLoad;
}

FRedwoodSyncItem URedwoodCommonGameSubsystem::ParseSyncItem(
  TSharedPtr<FJsonObject> SyncItem
) {
  FRedwoodSyncItem Item;

  TSharedPtr<FJsonObject> StateObj = SyncItem->GetObjectField(TEXT("state"));
  Item.State = ParseSyncItemState(StateObj);

  TSharedPtr<FJsonObject> MovementObj =
    SyncItem->GetObjectField(TEXT("movement"));
  Item.Movement = ParseSyncItemMovement(MovementObj);

  const TSharedPtr<FJsonObject> *DataObj;
  if (SyncItem->TryGetObjectField(TEXT("data"), DataObj)) {
    Item.Data = ParseSyncItemData(*DataObj);
  }

  return Item;
}

FRedwoodSyncItemState URedwoodCommonGameSubsystem::ParseSyncItemState(
  TSharedPtr<FJsonObject> SyncItemState
) {
  FRedwoodSyncItemState State;

  if (SyncItemState.IsValid()) {
    State.Id = SyncItemState->GetStringField(TEXT("id"));
    State.TypeId = SyncItemState->GetStringField(TEXT("typeId"));
    State.bDestroyed = SyncItemState->GetBoolField(TEXT("destroyed"));
    State.ZoneName = SyncItemState->GetStringField(TEXT("zoneName"));
  }

  return State;
}

FRedwoodSyncItemMovement URedwoodCommonGameSubsystem::ParseSyncItemMovement(
  TSharedPtr<FJsonObject> SyncItemMovement
) {
  FRedwoodSyncItemMovement Movement;

  if (SyncItemMovement.IsValid()) {
    TSharedPtr<FJsonObject> TransformObj =
      SyncItemMovement->GetObjectField(TEXT("transform"));
    if (TransformObj.IsValid()) {
      Movement.Transform = ParseWorldTransform(TransformObj);
    }
  }

  return Movement;
}

FTransform URedwoodCommonGameSubsystem::ParseWorldTransform(
  TSharedPtr<FJsonObject> TransformObj
) {
  FVector Location;
  FRotator Rotation;
  FVector Scale;

  if (TransformObj.IsValid()) {
    TSharedPtr<FJsonObject> LocationObj =
      TransformObj->GetObjectField(TEXT("location"));
    if (LocationObj.IsValid()) {
      Location.X = LocationObj->GetNumberField(TEXT("x"));
      Location.Y = LocationObj->GetNumberField(TEXT("y"));
      Location.Z = LocationObj->GetNumberField(TEXT("z"));
    }

    TSharedPtr<FJsonObject> RotationObj =
      TransformObj->GetObjectField(TEXT("rotation"));
    if (RotationObj.IsValid()) {
      float Roll = RotationObj->GetNumberField(TEXT("x"));
      float Pitch = RotationObj->GetNumberField(TEXT("y"));
      float Yaw = RotationObj->GetNumberField(TEXT("z"));
      Rotation = FRotator(Pitch, Yaw, Roll);
    }

    TSharedPtr<FJsonObject> ScaleObj =
      TransformObj->GetObjectField(TEXT("scale"));
    if (ScaleObj.IsValid()) {
      Scale.X = ScaleObj->GetNumberField(TEXT("x"));
      Scale.Y = ScaleObj->GetNumberField(TEXT("y"));
      Scale.Z = ScaleObj->GetNumberField(TEXT("z"));
    }
  }

  return FTransform(Rotation, Location, Scale);
}

TSharedPtr<FJsonObject> URedwoodCommonGameSubsystem::SerializeWorldTransform(
  const FTransform &Transform
) {
  FVector Location = Transform.GetLocation();
  FVector Rotation = Transform.GetRotation().Euler();
  FVector Scale = Transform.GetScale3D();

  TSharedPtr<FJsonObject> TransformObject = MakeShareable(new FJsonObject());
  TSharedPtr<FJsonObject> LocationObject = MakeShareable(new FJsonObject());
  TSharedPtr<FJsonObject> RotationObject = MakeShareable(new FJsonObject());
  TSharedPtr<FJsonObject> ScaleObject = MakeShareable(new FJsonObject());
  LocationObject->SetNumberField(TEXT("x"), Location.X);
  LocationObject->SetNumberField(TEXT("y"), Location.Y);
  LocationObject->SetNumberField(TEXT("z"), Location.Z);
  RotationObject->SetNumberField(TEXT("x"), Rotation.X);
  RotationObject->SetNumberField(TEXT("y"), Rotation.Y);
  RotationObject->SetNumberField(TEXT("z"), Rotation.Z);
  ScaleObject->SetNumberField(TEXT("x"), Scale.X);
  ScaleObject->SetNumberField(TEXT("y"), Scale.Y);
  ScaleObject->SetNumberField(TEXT("z"), Scale.Z);
  TransformObject->SetObjectField(TEXT("location"), LocationObject);
  TransformObject->SetObjectField(TEXT("rotation"), RotationObject);
  TransformObject->SetObjectField(TEXT("scale"), ScaleObject);

  return TransformObject;
}

FRedwoodPersistentItem URedwoodCommonGameSubsystem::ParsePersistentItem(
  TSharedPtr<FJsonObject> ItemObj
) {
  FRedwoodPersistentItem Item;

  if (ItemObj.IsValid()) {
    Item.Id = ItemObj->GetStringField(TEXT("id"));
    Item.TypeId = ItemObj->GetStringField(TEXT("typeId"));

    // the ownership fields are null (not just missing) for all but one
    // of parentId/ownerCharacterId/ownerProxyId; TryGetStringField
    // leaves the member empty for both null and missing
    ItemObj->TryGetStringField(TEXT("parentId"), Item.ParentId);
    ItemObj->TryGetStringField(TEXT("ownerCharacterId"), Item.OwnerCharacterId);
    ItemObj->TryGetStringField(TEXT("ownerProxyId"), Item.OwnerProxyId);
    ItemObj->TryGetStringField(TEXT("proxyZoneName"), Item.ProxyZoneName);

    const TSharedPtr<FJsonObject> *TransformObj;
    if (ItemObj->TryGetObjectField(TEXT("proxyTransform"), TransformObj)) {
      Item.bHasProxyTransform = true;
      Item.ProxyTransform = ParseWorldTransform(*TransformObj);
    }

    const TSharedPtr<FJsonObject> *DataObj;
    if (ItemObj->TryGetObjectField(TEXT("data"), DataObj)) {
      Item.Data = NewObject<USIOJsonObject>();
      Item.Data->SetRootObject(*DataObj);
    }

  }

  return Item;
}

URedwoodPersistentItemNode *URedwoodCommonGameSubsystem::
  ParsePersistentItemNode(TSharedPtr<FJsonObject> ItemObj, UObject *Outer) {
  if (!ItemObj.IsValid()) {
    return nullptr;
  }

  URedwoodPersistentItemNode *Node = NewObject<URedwoodPersistentItemNode>(
    Outer ? Outer : (UObject *)GetTransientPackage()
  );
  Node->Item = ParsePersistentItem(ItemObj);
  ItemObj->TryGetBoolField(
    TEXT("childrenTruncated"), Node->bChildrenTruncated
  );

  const TArray<TSharedPtr<FJsonValue>> *ChildrenArray;
  if (ItemObj->TryGetArrayField(TEXT("children"), ChildrenArray)) {
    for (const TSharedPtr<FJsonValue> &ChildValue : *ChildrenArray) {
      if (ChildValue->Type == EJson::Object) {
        URedwoodPersistentItemNode *Child =
          ParsePersistentItemNode(ChildValue->AsObject(), Outer);
        if (Child) {
          Node->Children.Add(Child);
        }
      }
    }
  }

  return Node;
}

FRedwoodPersistentItemsTreeOutput
URedwoodCommonGameSubsystem::ParsePersistentItemsTreeOutput(
  TSharedPtr<FJsonObject> OutputObj, UObject *Outer
) {
  FRedwoodPersistentItemsTreeOutput Output;

  if (OutputObj.IsValid()) {
    OutputObj->TryGetStringField(TEXT("error"), Output.Error);

    const TArray<TSharedPtr<FJsonValue>> *ItemsArray;
    if (OutputObj->TryGetArrayField(TEXT("items"), ItemsArray)) {
      for (const TSharedPtr<FJsonValue> &ItemValue : *ItemsArray) {
        if (ItemValue->Type == EJson::Object) {
          URedwoodPersistentItemNode *Node =
            ParsePersistentItemNode(ItemValue->AsObject(), Outer);
          if (Node) {
            Output.Items.Add(Node);
          }
        }
      }
    }
  } else {
    Output.Error = TEXT("Invalid response from backend");
  }

  return Output;
}

FRedwoodPersistentItemsOutput
URedwoodCommonGameSubsystem::ParsePersistentItemsOutput(
  TSharedPtr<FJsonObject> OutputObj
) {
  FRedwoodPersistentItemsOutput Output;

  if (OutputObj.IsValid()) {
    OutputObj->TryGetStringField(TEXT("error"), Output.Error);

    const TArray<TSharedPtr<FJsonValue>> *ItemsArray;
    if (OutputObj->TryGetArrayField(TEXT("items"), ItemsArray)) {
      for (const TSharedPtr<FJsonValue> &ItemValue : *ItemsArray) {
        if (ItemValue->Type == EJson::Object) {
          Output.Items.Add(ParsePersistentItem(ItemValue->AsObject()));
        }
      }
    }
  } else {
    Output.Error = TEXT("Invalid response from backend");
  }

  return Output;
}

USIOJsonObject *URedwoodCommonGameSubsystem::ParseSyncItemData(
  TSharedPtr<FJsonObject> SyncItemData
) {
  USIOJsonObject *Data = nullptr;

  if (SyncItemData.IsValid()) {
    Data = NewObject<USIOJsonObject>();
    Data->SetRootObject(SyncItemData);
  }

  return Data;
}

bool URedwoodCommonGameSubsystem::DeserializeBackendData(
  UObject *TargetObject,
  USIOJsonObject *SIOJsonObject,
  FString VariableName,
  int32 LatestSchemaVersion,
  bool &bErrored
) {
  bool bDirty = false;
  bErrored = false;

  if (SIOJsonObject) {
    FProperty *Prop =
      TargetObject->GetClass()->FindPropertyByName(*VariableName);
    if (Prop) {
      FStructProperty *StructProp = CastField<FStructProperty>(Prop);
      if (StructProp) {
        TSharedPtr<FJsonObject> JsonObject = SIOJsonObject->GetRootObject();

        UStruct *StructDefinition = StructProp->Struct;

        int32 SchemaVersion = -1;
        if (!JsonObject->TryGetNumberField(
              TEXT("schemaVersion"), SchemaVersion
            )) {
          // Empty objects don't need an error because it means they
          // just haven't persisted to the database yet (i.e. character
          // was created by the client but the metadata/etc hasn't been
          // synced by the game server). Nonempty objects however imply
          // they've tried to save something but it's missing schemaVersion
          if (JsonObject->Values.Num() > 0) {
            FString JsonString;
            TSharedRef<TJsonWriter<>> Writer =
              TJsonWriterFactory<>::Create(&JsonString);
            FJsonSerializer::Serialize(JsonObject.ToSharedRef(), Writer);
            UE_LOG(
              LogRedwood,
              Error,
              TEXT(
                "schemaVersion not found in Redwood backend field for %s, did you add one to your struct? Not updating %s. %s"
              ),
              *VariableName,
              *VariableName,
              *JsonString
            );

            bErrored = true;

            return false;
          }
        }

        if (SchemaVersion > LatestSchemaVersion) {
          UE_LOG(
            LogRedwood,
            Error,
            TEXT(
              "schemaVersion from the database (%d) is greater than the LatestSchemaVersion for variable '%s' (%d). "
              "We cannot apply the data because it's from a future schema that this server doesn't have awareness of. "
              "If you're seeing this error in development, you likely set the default value of SchemaVersion in one of "
              "your structs greater than what is set in the RedwoodCharacterComponent or RedwoodSyncComponent."
            ),
            SchemaVersion,
            *VariableName,
            LatestSchemaVersion
          );

          bErrored = true;

          return false;
        }

        // Allocated, initialized, and destroyed by the scope, so the struct's
        // strings and arrays are constructed and freed properly on every path.
        UScriptStruct *ScriptStruct = StructProp->Struct;
        FStructOnScope StructData(ScriptStruct);
        void *StructPtr = StructData.GetStructMemory();

        if (SchemaVersion == -1) {
          bDirty = true;
          SchemaVersion = LatestSchemaVersion;

          FString MigrationFunctionName =
            FString::Printf(TEXT("%s_Creation"), *VariableName);
          UFunction *MigrationFunction =
            TargetObject->GetClass()->FindFunctionByName(*MigrationFunctionName
            );

          if (MigrationFunction) {
            // Ensure the function is valid and has the correct signature
            if (!MigrationFunction->IsValidLowLevel() || MigrationFunction->NumParms != 0) {
              UE_LOG(
                LogRedwood,
                Error,
                TEXT(
                  "Migration function %s in %s has an invalid signature, not calling."
                ),
                *MigrationFunctionName,
                *TargetObject->GetName()
              );
            } else {
              // Allocate memory for the parameters
              void *Params = FMemory::Malloc(MigrationFunction->ParmsSize);
              FMemory::Memzero(Params, MigrationFunction->ParmsSize);

              // Call the function
              TargetObject->ProcessEvent(MigrationFunction, Params);

              // Clean up
              FMemory::Free(Params);
            }
          }
        } else {
          bool bSuccess = StructDefinition == nullptr
            ? false
            : USIOJConvert::JsonObjectToUStruct(
                JsonObject, StructDefinition, StructPtr, true
              );

          if (bSuccess) {
            while (SchemaVersion < LatestSchemaVersion) {
              // call migration functions
              FString MigrationFunctionName = FString::Printf(
                TEXT("%s_Migrate_v%d"), *VariableName, SchemaVersion
              );
              UFunction *MigrationFunction =
                TargetObject->GetClass()->FindFunctionByName(
                  *MigrationFunctionName
                );

              if (MigrationFunction) {
                // Expected signature: (Struct Data, USIOJsonObject* Json) ->
                // Struct, where every Struct is this variable's struct type.
                FStructProperty *FunctionStructProp =
                  CastField<FStructProperty>(MigrationFunction->PropertyLink);
                FObjectProperty *FunctionObjectProp = FunctionStructProp
                  ? CastField<FObjectProperty>(
                      FunctionStructProp->PropertyLinkNext
                    )
                  : nullptr;
                FStructProperty *ReturnProp = CastField<FStructProperty>(
                  MigrationFunction->GetReturnProperty()
                );

                if (!MigrationFunction->IsValidLowLevel() ||
                    MigrationFunction->NumParms != 3 ||
                    !FunctionStructProp ||
                    FunctionStructProp->Struct != ScriptStruct ||
                    !FunctionObjectProp ||
                    !ReturnProp || ReturnProp->Struct != ScriptStruct) {
                  UE_LOG(
                    LogRedwood,
                    Error,
                    TEXT(
                      "Migration function %s in %s has an invalid signature, skipping update."
                    ),
                    *MigrationFunctionName,
                    *TargetObject->GetName()
                  );

                  break;
                } else {
                  // Initialized and destroyed by the scope, like the struct.
                  FStructOnScope Params(MigrationFunction);
                  uint8 *ParamsMemory = Params.GetStructMemory();

                  ScriptStruct->CopyScriptStruct(
                    FunctionStructProp->ContainerPtrToValuePtr<void>(
                      ParamsMemory
                    ),
                    StructPtr
                  );
                  FunctionObjectProp->SetObjectPropertyValue(
                    FunctionObjectProp->ContainerPtrToValuePtr<void>(
                      ParamsMemory
                    ),
                    SIOJsonObject
                  );

                  TargetObject->ProcessEvent(MigrationFunction, ParamsMemory);

                  ScriptStruct->CopyScriptStruct(
                    StructPtr,
                    ReturnProp->ContainerPtrToValuePtr<void>(ParamsMemory)
                  );
                }
              }

              SchemaVersion++;
            }

            if (SchemaVersion == LatestSchemaVersion) {
              StructProp->CopySingleValue(
                StructProp->ContainerPtrToValuePtr<void>(TargetObject),
                StructPtr
              );
            }
          } else {
            UE_LOG(
              LogRedwood,
              Error,
              TEXT("Failed to convert JSON object for %s, schemaVersion %d"),
              *TargetObject->GetName(),
              SchemaVersion
            );

            bErrored = true;
          }
        }
      } else {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("%s variable in %s is not a struct"),
          *VariableName,
          *TargetObject->GetName()
        );

        bErrored = true;
      }
    } else {
      bool bIsActor = TargetObject->IsA<AActor>();
      bool bIsActorComponent = TargetObject->IsA<UActorComponent>();

      if (bIsActor) {
        AActor *Actor = Cast<AActor>(TargetObject);
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("%s variable not found in %s (Owner: %s)"),
          *VariableName,
          *TargetObject->GetName(),
          Actor->GetOwner() ? *Actor->GetOwner()->GetName() : TEXT("")
        );
      } else if (bIsActorComponent) {
        UActorComponent *ActorComponent = Cast<UActorComponent>(TargetObject);
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("%s variable not found in %s (Owner: %s)"),
          *VariableName,
          *TargetObject->GetName(),
          ActorComponent->GetOwner() ? *ActorComponent->GetOwner()->GetName()
                                     : TEXT("")
        );
      } else {
        UE_LOG(
          LogRedwood,
          Error,
          TEXT("%s variable not found in %s"),
          *VariableName,
          *TargetObject->GetName()
        );
      }

      bErrored = true;
    }
  }

  return bDirty;
}

USIOJsonObject *URedwoodCommonGameSubsystem::SerializeBackendData(
  UObject *TargetObject, FString VariableName
) {
  FProperty *Prop = TargetObject->GetClass()->FindPropertyByName(*VariableName);
  if (Prop) {
    FStructProperty *StructProp = CastField<FStructProperty>(Prop);
    if (StructProp) {
      UStruct *StructDefinition = StructProp->Struct;

      void *StructPtr = StructProp->ContainerPtrToValuePtr<void>(TargetObject);

      TSharedPtr<FJsonObject> JsonObject =
        USIOJConvert::ToJsonObject(StructDefinition, StructPtr, true);

      USIOJsonObject *SIOJsonObject = NewObject<USIOJsonObject>();
      SIOJsonObject->SetRootObject(JsonObject);

      return SIOJsonObject;
    } else {
      UE_LOG(
        LogRedwood,
        Error,
        TEXT("%s variable in %s is not a struct"),
        *VariableName,
        *TargetObject->GetName()
      );
    }
  } else {
    bool bIsActor = TargetObject->IsA<AActor>();
    bool bIsActorComponent = TargetObject->IsA<UActorComponent>();

    if (bIsActor) {
      AActor *Actor = Cast<AActor>(TargetObject);
      UE_LOG(
        LogRedwood,
        Error,
        TEXT("%s variable not found in %s (Owner: %s)"),
        *VariableName,
        *TargetObject->GetName(),
        Actor->GetOwner() ? *Actor->GetOwner()->GetName() : TEXT("")
      );
    } else if (bIsActorComponent) {
      UActorComponent *ActorComponent = Cast<UActorComponent>(TargetObject);
      UE_LOG(
        LogRedwood,
        Error,
        TEXT("%s variable not found in %s (Owner: %s)"),
        *VariableName,
        *TargetObject->GetName(),
        ActorComponent->GetOwner() ? *ActorComponent->GetOwner()->GetName()
                                   : TEXT("")
      );
    } else {
      UE_LOG(
        LogRedwood,
        Error,
        TEXT("%s variable not found in %s"),
        *VariableName,
        *TargetObject->GetName()
      );
    }
  }

  return nullptr;
}

bool URedwoodCommonGameSubsystem::ShouldUseBackend(UWorld *World) {
#if WITH_EDITOR
  URedwoodEditorSettings *RedwoodEditorSettings =
    GetMutableDefault<URedwoodEditorSettings>();

  // There is no world while a map loads, and answers from the backend can come
  // in then. A game that runs inside the editor is always PIE.
  const bool bIsPIE =
    World ? World->WorldType == EWorldType::PIE : GIsEditor;

  return !bIsPIE || RedwoodEditorSettings->bUseBackendInPIE;
#else
  return true;
#endif
}

bool URedwoodCommonGameSubsystem::IsUnansweredError(const FString &Error) {
  return Error == RedwoodRequestErrors::ConnectionLost ||
    Error == RedwoodRequestErrors::NoAnswer;
}

ERedwoodFriendListType URedwoodCommonGameSubsystem::ParseFriendListType(
  FString StringValue
) {
  ERedwoodFriendListType EnumValue = ERedwoodFriendListType::Unknown;

  if (StringValue == TEXT("active")) {
    EnumValue = ERedwoodFriendListType::Active;
  } else if (StringValue == TEXT("pending-all")) {
    EnumValue = ERedwoodFriendListType::PendingAll;
  } else if (StringValue == TEXT("pending-received")) {
    EnumValue = ERedwoodFriendListType::PendingReceived;
  } else if (StringValue == TEXT("pending-sent")) {
    EnumValue = ERedwoodFriendListType::PendingSent;
  } else if (StringValue == TEXT("blocked")) {
    EnumValue = ERedwoodFriendListType::Blocked;
  }

  return EnumValue;
}

ERedwoodGuildInviteType URedwoodCommonGameSubsystem::ParseGuildInviteType(
  FString StringValue
) {
  if (StringValue == TEXT("public")) {
    return ERedwoodGuildInviteType::Public;
  } else if (StringValue == TEXT("admin")) {
    return ERedwoodGuildInviteType::Admin;
  } else if (StringValue == TEXT("member")) {
    return ERedwoodGuildInviteType::Member;
  }

  return ERedwoodGuildInviteType::Unknown;
}

FString URedwoodCommonGameSubsystem::SerializeGuildInviteType(
  ERedwoodGuildInviteType InviteType
) {
  switch (InviteType) {
    case ERedwoodGuildInviteType::Public:
      return TEXT("public");
    case ERedwoodGuildInviteType::Admin:
      return TEXT("admin");
    case ERedwoodGuildInviteType::Member:
      return TEXT("member");
    default:
      return TEXT("unknown");
  }
}

ERedwoodGuildAndAllianceMemberState
URedwoodCommonGameSubsystem::ParseGuildAndAllianceMemberState(
  FString StringValue
) {
  if (StringValue == TEXT("none")) {
    return ERedwoodGuildAndAllianceMemberState::None;
  } else if (StringValue == TEXT("invited")) {
    return ERedwoodGuildAndAllianceMemberState::Invited;
  } else if (StringValue == TEXT("member")) {
    return ERedwoodGuildAndAllianceMemberState::Member;
  } else if (StringValue == TEXT("banned")) {
    return ERedwoodGuildAndAllianceMemberState::Banned;
  } else if (StringValue == TEXT("admin")) {
    return ERedwoodGuildAndAllianceMemberState::Admin;
  }

  return ERedwoodGuildAndAllianceMemberState::Unknown;
}

FString URedwoodCommonGameSubsystem::SerializeGuildAndAllianceMemberState(
  ERedwoodGuildAndAllianceMemberState State
) {
  switch (State) {
    case ERedwoodGuildAndAllianceMemberState::None:
      return TEXT("none");
    case ERedwoodGuildAndAllianceMemberState::Invited:
      return TEXT("invited");
    case ERedwoodGuildAndAllianceMemberState::Member:
      return TEXT("member");
    case ERedwoodGuildAndAllianceMemberState::Banned:
      return TEXT("banned");
    case ERedwoodGuildAndAllianceMemberState::Admin:
      return TEXT("admin");
    default:
      return TEXT("unknown");
  }
}

FRedwoodGuild URedwoodCommonGameSubsystem::ParseGuild(
  TSharedPtr<FJsonObject> GuildObject
) {
  FRedwoodGuild Guild;

  Guild.Id = GuildObject->GetStringField(TEXT("id"));
  FDateTime::ParseIso8601(
    *GuildObject->GetStringField(TEXT("createdAt")), Guild.CreatedAt
  );
  FDateTime::ParseIso8601(
    *GuildObject->GetStringField(TEXT("updatedAt")), Guild.UpdatedAt
  );
  Guild.Name = GuildObject->GetStringField(TEXT("name"));
  Guild.Tag = GuildObject->GetStringField(TEXT("tag"));
  Guild.InviteType = URedwoodCommonGameSubsystem::ParseGuildInviteType(
    GuildObject->GetStringField(TEXT("inviteType"))
  );
  Guild.bListed = GuildObject->GetBoolField(TEXT("listed"));
  Guild.bMembershipPublic = GuildObject->GetBoolField(TEXT("membershipPublic"));

  return Guild;
}

FRedwoodGuildInfo URedwoodCommonGameSubsystem::ParseGuildInfo(
  TSharedPtr<FJsonObject> GuildInfoObject
) {
  FRedwoodGuildInfo GuildInfo;

  TSharedPtr<FJsonObject> GuildObject =
    GuildInfoObject->GetObjectField(TEXT("guild"));
  GuildInfo.Guild = URedwoodCommonGameSubsystem::ParseGuild(GuildObject);

  GuildInfo.PlayerState =
    URedwoodCommonGameSubsystem::ParseGuildAndAllianceMemberState(
      GuildInfoObject->GetStringField(TEXT("playerState"))
    );

  const TArray<TSharedPtr<FJsonValue>> *AlliancesArray;
  if (GuildInfoObject->TryGetArrayField(TEXT("alliances"), AlliancesArray)) {
    for (const TSharedPtr<FJsonValue> &AllianceValue : *AlliancesArray) {
      TSharedPtr<FJsonObject> AllianceObject = AllianceValue->AsObject();
      FRedwoodGuildAllianceMembership AllianceMembership;

      AllianceMembership.AllianceId =
        AllianceObject->GetStringField(TEXT("allianceId"));
      AllianceMembership.AllianceName =
        AllianceObject->GetStringField(TEXT("allianceName"));
      AllianceMembership.GuildState =
        URedwoodCommonGameSubsystem::ParseGuildAndAllianceMemberState(
          AllianceObject->GetStringField(TEXT("guildState"))
        );

      GuildInfo.Alliances.Add(AllianceMembership);
    }
  }

  return GuildInfo;
}

FRedwoodAlliance URedwoodCommonGameSubsystem::ParseAlliance(
  TSharedPtr<FJsonObject> AllianceObj
) {
  FRedwoodAlliance OutAlliance;

  OutAlliance.Id = AllianceObj->GetStringField(TEXT("id"));
  FDateTime::ParseIso8601(
    *AllianceObj->GetStringField(TEXT("createdAt")), OutAlliance.CreatedAt
  );
  FDateTime::ParseIso8601(
    *AllianceObj->GetStringField(TEXT("updatedAt")), OutAlliance.UpdatedAt
  );
  OutAlliance.Name = AllianceObj->GetStringField(TEXT("name"));
  OutAlliance.bInviteOnly = AllianceObj->GetBoolField(TEXT("inviteOnly"));

  return OutAlliance;
}

FRedwoodPlayerData URedwoodCommonGameSubsystem::ParsePlayerData(
  TSharedPtr<FJsonObject> PlayerDataObj
) {
  FRedwoodPlayerData PlayerData;

  PlayerData.Id = PlayerDataObj->GetStringField(TEXT("id"));
  PlayerData.Nickname = PlayerDataObj->GetStringField(TEXT("nickname"));

  const TSharedPtr<FJsonObject> *SelectedGuildObj;
  PlayerData.bSelectedGuildValid =
    PlayerDataObj->TryGetObjectField(TEXT("selectedGuild"), SelectedGuildObj);

  if (PlayerData.bSelectedGuildValid) {
    PlayerData.SelectedGuild =
      URedwoodCommonGameSubsystem::ParseGuildInfo(*SelectedGuildObj);
  }

  TSharedPtr<FJsonObject> DataObj = PlayerDataObj->GetObjectField(TEXT("data"));
  if (DataObj.IsValid()) {
    PlayerData.Data = NewObject<USIOJsonObject>();
    PlayerData.Data->SetRootObject(DataObj);
  }

  return PlayerData;
}

FRedwoodPartyInvite URedwoodCommonGameSubsystem::ParsePartyInvite(
  const TSharedPtr<FJsonObject> &InviteObject
) {
  FRedwoodPartyInvite PartyInvite;

  if (InviteObject.IsValid()) {
    PartyInvite.Id = InviteObject->GetStringField(TEXT("id"));
    PartyInvite.FromPlayerId =
      InviteObject->GetStringField(TEXT("fromPlayerId"));
    PartyInvite.FromPlayerName =
      InviteObject->GetStringField(TEXT("fromPlayerName"));
  }

  return PartyInvite;
}

TArray<FRedwoodPartyInvite> URedwoodCommonGameSubsystem::ParsePartyInvites(
  const TArray<TSharedPtr<FJsonValue>> &InvitesArray
) {
  TArray<FRedwoodPartyInvite> PartyInvites;

  for (const TSharedPtr<FJsonValue> &InviteValue : InvitesArray) {
    TSharedPtr<FJsonObject> InviteObject = InviteValue->AsObject();
    if (InviteObject.IsValid()) {
      PartyInvites.Add(
        URedwoodCommonGameSubsystem::ParsePartyInvite(InviteObject)
      );
    }
  }

  return PartyInvites;
}

FRedwoodParty URedwoodCommonGameSubsystem::ParseParty(
  const TSharedPtr<FJsonObject> &PartyObj
) {
  FRedwoodParty Party;

  Party.bValid = true;
  Party.Id = PartyObj->GetStringField(TEXT("id"));
  Party.LootType = PartyObj->GetStringField(TEXT("lootType"));
  Party.LeaderId = PartyObj->GetStringField(TEXT("leaderId"));

  const TArray<TSharedPtr<FJsonValue>> *MembersArray;
  if (PartyObj->TryGetArrayField(TEXT("members"), MembersArray)) {
    for (const TSharedPtr<FJsonValue> &MemberValue : *MembersArray) {
      FRedwoodPartyMember Member;
      TSharedPtr<FJsonObject> MemberObject = MemberValue->AsObject();

      Member.PlayerId = MemberObject->GetStringField(TEXT("playerId"));
      Member.Nickname = MemberObject->GetStringField(TEXT("nickname"));
      Member.bInstanceIdValid =
        MemberObject->TryGetStringField(TEXT("instanceId"), Member.InstanceId);

      TSharedPtr<FJsonObject> CharacterObj =
        MemberObject->GetObjectField(TEXT("character"));

      Member.Character.Id = CharacterObj->GetStringField(TEXT("id"));
      Member.Character.Name = CharacterObj->GetStringField(TEXT("name"));

      const TSharedPtr<FJsonObject> *CharacterCreatorData = nullptr;
      if (CharacterObj->TryGetObjectField(
            TEXT("characterCreatorData"), CharacterCreatorData
          )) {
        Member.Character.CharacterCreatorData = NewObject<USIOJsonObject>();
        Member.Character.CharacterCreatorData->SetRootObject(
          *CharacterCreatorData
        );
      }

      const TSharedPtr<FJsonObject> *Metadata = nullptr;
      if (CharacterObj->TryGetObjectField(TEXT("metadata"), Metadata)) {
        Member.Character.Metadata = NewObject<USIOJsonObject>();
        Member.Character.Metadata->SetRootObject(*Metadata);
      }

      const TSharedPtr<FJsonObject> *EquippedInventory = nullptr;
      if (CharacterObj->TryGetObjectField(
            TEXT("equippedInventory"), EquippedInventory
          )) {
        Member.Character.EquippedInventory = NewObject<USIOJsonObject>();
        Member.Character.EquippedInventory->SetRootObject(*EquippedInventory);
      }

      const TSharedPtr<FJsonObject> *NonequippedInventory = nullptr;
      if (CharacterObj->TryGetObjectField(
            TEXT("nonequippedInventory"), NonequippedInventory
          )) {
        Member.Character.NonequippedInventory = NewObject<USIOJsonObject>();
        Member.Character.NonequippedInventory->SetRootObject(
          *NonequippedInventory
        );
      }

      const TSharedPtr<FJsonObject> *Progress = nullptr;
      if (CharacterObj->TryGetObjectField(TEXT("progress"), Progress)) {
        Member.Character.Progress = NewObject<USIOJsonObject>();
        Member.Character.Progress->SetRootObject(*Progress);
      }

      const TSharedPtr<FJsonObject> *Data = nullptr;
      if (CharacterObj->TryGetObjectField(TEXT("data"), Data)) {
        Member.Character.Data = NewObject<USIOJsonObject>();
        Member.Character.Data->SetRootObject(*Data);
      }

      const TSharedPtr<FJsonObject> *AbilitySystem = nullptr;
      if (PartyObj->TryGetObjectField(TEXT("abilitySystem"), AbilitySystem)) {
        Member.Character.AbilitySystem = NewObject<USIOJsonObject>();
        Member.Character.AbilitySystem->SetRootObject(*AbilitySystem);
      }

      Party.Members.Add(Member);
    }
  }

  const TSharedPtr<FJsonObject> *Data = nullptr;
  if (PartyObj->TryGetObjectField(TEXT("data"), Data)) {
    Party.Data = NewObject<USIOJsonObject>();
    Party.Data->SetRootObject(*Data);
  }

  return Party;
}
