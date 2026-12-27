// Copyright Incanta Games. All Rights Reserved.

using UnrealBuildTool;

public class RedwoodChatTests : ModuleRules {
  public RedwoodChatTests(ReadOnlyTargetRules Target) : base(Target) {
    PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

    PublicDependencyModuleNames.AddRange(
      new string[] {
        "Core",
      }
    );

    PrivateDependencyModuleNames.AddRange(
      new string[] {
        "CoreUObject",
        "Engine",
        "Json",
        "Redwood",
        "RedwoodChat",
        "RedwoodTests",
        "SIOJson",
        "SocketIOClient",
      }
    );
  }
}
