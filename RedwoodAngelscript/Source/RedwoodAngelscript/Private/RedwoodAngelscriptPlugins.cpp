// Copyright Incanta Games. All Rights Reserved.

#include "Mixin/RedwoodPluginsMixinLibrary.h"

#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "AngelscriptType.h"
#include "SIOJsonObject.h"
#include "SIOJsonValue.h"

#include "Plugins/RedwoodPluginJson.h"

USIOJsonValue *FRedwoodAngelscriptPlugins::Wrap(TSharedPtr<FJsonValue> Value) {
  if (!Value.IsValid()) {
    Value = MakeShared<FJsonValueNull>();
  }
  USIOJsonValue *Wrapped = NewObject<USIOJsonValue>();
  Wrapped->SetRootValue(Value);
  return Wrapped;
}

void FRedwoodAngelscriptPlugins::Call(
  URedwoodPluginsBase *Plugins,
  const FString &Plugin,
  const FString &Method,
  USIOJsonValue *Payload,
  const FRedwoodCallPluginDynamicCallback &OnOutput,
  const FRedwoodPluginCallOptions &Options
) {
  Plugins->Call(
    Plugin,
    Method,
    IsValid(Payload) ? Payload->GetRootValue() : TSharedPtr<FJsonValue>(),
    Options,
    FRedwoodPluginResultDelegate::CreateLambda(
      [OnOutput](const FRedwoodPluginResult &Result) {
        OnOutput.ExecuteIfBound(
          Result.bSuccess, Wrap(Result.Value), Result.ErrorCode, Result.Error
        );
      }
    )
  );
}

// The struct conversions take any script struct, which a UFUNCTION can't.
namespace {

  const UStruct *StructOf(int TypeId) {
    const UStruct *Struct =
      FAngelscriptTypeUsage::FromTypeId(TypeId).GetUnrealStruct();
    if (!Struct) {
      FAngelscriptManager::Throw("This isn't a USTRUCT");
    }
    return Struct;
  }

  USIOJsonValue *StructToPluginPayload(
    const void *Data, int TypeId, bool bOmitDefaults
  ) {
    const UStruct *Struct = StructOf(TypeId);
    return FRedwoodAngelscriptPlugins::Wrap(
      Struct ? FRedwoodPluginJson::FromStruct(Struct, Data, bOmitDefaults)
             : nullptr
    );
  }

  bool PluginResultToStruct(USIOJsonValue *Value, void *Data, int TypeId) {
    const UStruct *Struct = StructOf(TypeId);
    return Struct && IsValid(Value) &&
      FRedwoodPluginJson::ToStruct(Value->GetRootValue(), Struct, Data);
  }

  bool CharacterOpPayloadToStruct(
    const FRedwoodCharacterOp &Op, void *Data, int TypeId
  ) {
    const UStruct *Struct = StructOf(TypeId);
    return Struct && FRedwoodPluginJson::ToStruct(Op.Payload, Struct, Data);
  }

} // namespace

// Newer versions of the Angelscript plugin want functions with `?` parameters
// wrapped.
#ifdef FUNC_NOJIT
  #define REDWOOD_SCRIPT_FUNCTION(Function) FUNC_NOJIT(Function)
#else
  #define REDWOOD_SCRIPT_FUNCTION(Function) Function
#endif

AS_FORCE_LINK const FAngelscriptBinds::FBind
  Bind_RedwoodPluginStructs(FAngelscriptBinds::EOrder::Late, [] {
    FAngelscriptBinds::FNamespace Namespace("RedwoodPlugin");
    FAngelscriptBinds::BindGlobalFunction(
      "USIOJsonValue StructToPluginPayload(const ?&in Struct, "
      "bool bOmitDefaults = false)",
      REDWOOD_SCRIPT_FUNCTION(StructToPluginPayload)
    );
    FAngelscriptBinds::BindGlobalFunction(
      "bool PluginResultToStruct(USIOJsonValue Value, ?&out Struct)",
      REDWOOD_SCRIPT_FUNCTION(PluginResultToStruct)
    );
    FAngelscriptBinds::BindGlobalFunction(
      "bool CharacterOpPayloadToStruct(const FRedwoodCharacterOp &in Op, "
      "?&out Struct)",
      REDWOOD_SCRIPT_FUNCTION(CharacterOpPayloadToStruct)
    );
  });
