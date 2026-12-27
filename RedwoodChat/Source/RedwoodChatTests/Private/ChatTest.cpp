// Copyright Incanta Games. All Rights Reserved.

// Chat across lost and changed connections (see ClientFaultTest.h for what
// these tests need).

#include "ChatTestTypes.h"
#include "ClientFaultTest.h"
#include "RedwoodClientGameSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

using namespace RedwoodFaultTest;

namespace {

  // A game with a player who is connected to a realm and has chat running.
  struct FChatTest {
    UGameInstance *Game;
    URedwoodClientChatSubsystem *Chat;
    UChatTestEvents *Events;
    TSharedPtr<FFaultTest> Test;

    explicit FChatTest(FAutomationTestBase *InTest) {
      Game = NewObject<UGameInstance>(GEngine);
      Game->AddToRoot();
      Game->InitializeStandalone();
      Chat = Game->GetSubsystem<URedwoodClientChatSubsystem>();
      Events = NewObject<UChatTestEvents>();
      Events->AddToRoot();
      Chat->OnRoomChatReceived.AddDynamic(
        Events, &UChatTestEvents::HandleRoomChat
      );

      Test = Begin(
        InTest,
        true,
        true,
        Game->GetSubsystem<URedwoodClientGameSubsystem>()->GetClientInterface()
      );
      Test->OnStop = [Game = Game, Events = Events]() {
        UWorld *World = Game->GetWorld();
        Game->Shutdown();
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
        Game->RemoveFromRoot();
        Events->RemoveFromRoot();
      };
      SelectCharacter(Test.ToSharedRef());
      Step(
        Test.ToSharedRef(),
        TEXT("start chat"),
        5,
        [Chat = Chat](FFaultTest &T) {
          Chat->InitializeChatConnection(T.OnError());
        },
        Succeeded
      );
    }

    // The realm sends a message, and the player gets it once.
    void ExpectMessage() const {
      Step(
        Test.ToSharedRef(),
        TEXT("receive a message from the realm"),
        5,
        [Events = Events](FFaultTest &T) {
          Events->Messages.Reset();
          const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
          Data->SetStringField(TEXT("channelType"), TEXT("realm"));
          Data->SetStringField(TEXT("body"), TEXT("hello"));
          T.Send(TEXT("realm"), TEXT("chat:received"), Data);
        },
        [Events = Events](FFaultTest &T) { return Events->Messages.Num() > 0; }
      );
      Wait(Test.ToSharedRef(), 0.5);
      Check(Test.ToSharedRef(), [Events = Events](FFaultTest &T) {
        T.Test->TestEqual(TEXT("Received once"), Events->Messages.Num(), 1);
      });
    }

    void ListRooms(FFaultTest &T) const {
      TSharedRef<FFaultTest> This = T.AsShared();
      Chat->ListRooms(
        true,
        FRedwoodChatRoomListOutputDelegate::CreateLambda(
          [This](const FString &Error, const TArray<FRedwoodChatRoom> &) {
            This->AddAnswer(Error);
          }
        )
      );
    }
  };

} // namespace

FAULT_TEST(FChatChangeRealmTest, "Chat.ChangeRealm");
bool FChatChangeRealmTest::RunTest(const FString &) {
  const FChatTest Chat(this);
  const TSharedRef<FFaultTest> Test = Chat.Test.ToSharedRef();
  Chat.ExpectMessage();
  Step(Test, TEXT("connect again"), 10, ConnectToRealm, Succeeded);
  SelectCharacter(Test);
  Chat.ExpectMessage();
  Step(
    Test,
    TEXT("list the rooms on the new connection"),
    10,
    [Chat](FFaultTest &T) { Chat.ListRooms(T); },
    Succeeded
  );
  End(Test);
  return true;
}

FAULT_TEST(FChatLostTest, "Chat.Lost");
bool FChatLostTest::RunTest(const FString &) {
  const FChatTest Chat(this);
  const TSharedRef<FFaultTest> Test = Chat.Test.ToSharedRef();
  Step(
    Test,
    TEXT("hear that the realm dropped"),
    10,
    [Chat](FFaultTest &T) {
      T.Fault(TEXT("chat:room:list"), TEXT("drop"));
      Chat.ListRooms(T);
    },
    Answered
  );
  Step(Test, TEXT("reconnect"), 20, nullptr, [](FFaultTest &T) {
    return T.Events->RealmBack > 0;
  });
  Chat.ExpectMessage();
  End(Test);
  return true;
}
