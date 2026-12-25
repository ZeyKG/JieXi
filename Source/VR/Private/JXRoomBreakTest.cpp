#include "JXFractureRoom.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRoomBreakTest,"JieXi.XR.RoomBreak",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRoomBreakTest::RunTest(const FString&)
{
    // The preview scene owns its world. Never spawn or transact in the open map.
    FPreviewScene Scene(FPreviewScene::ConstructionValues()
        .SetTransactional(false).SetCreateDefaultLighting(false).SetForceMipsResident(false));
    UWorld* World=Scene.GetWorld();
    if (!TestNotNull(TEXT("Isolated room preview"),World)) return false;
    FActorSpawnParameters Params;
    Params.ObjectFlags=RF_Transient;
    AActor* Owner=World->SpawnActor<AActor>(FVector::ZeroVector,FRotator::ZeroRotator,Params);
    if (!TestNotNull(TEXT("Transient room owner"),Owner)) return false;
    UJXFractureRoom* Room=NewObject<UJXFractureRoom>(Owner,NAME_None,RF_Transient);
    Owner->SetRootComponent(Room);
    Room->RegisterComponent();
    Room->HalfSizeCm=FVector2D(235.,228.);
    Room->HeightCm=262.f;
    Room->SetAstralFractureEnabled(true);
    Room->BuildRoom();

    // Replay a headset-height ray through the actual procedural mesh, including
    // its animated vertices. A successful logical hit alone is insufficient.
    const FVector Eye(0.,0.,96.618);
    const FVector Contact=Room->GetWallImpact(0,.025f,.60f);
    const FVector Beyond=Eye+1.2*(Contact-Eye);
    for (const bool Trial : {true,false})
    {
        Room->MeasuredFaces=1;
        Room->bTrialEnclosure=Trial;
        Room->ResetWalls();
        int32 Face=INDEX_NONE;
        FVector Hit;
        TestTrue(TEXT("Restart restores the front wall"),
            Room->TraceVisibleRoom(Eye,Beyond,Face,Hit) && Face==0 && Hit.Equals(Contact,.1));
        const FIntPoint Pieces=Room->OpenAstralBreach(0,Contact,2159u,true);
        TestTrue(TEXT("First punch breaks the front"),Pieces.X>0);
        Room->TickComponent(1.2f,LEVELTICK_All,&Room->PrimaryComponentTick);
        TestFalse(TEXT("The struck aperture is visibly clear"),Room->TraceVisibleRoom(Eye,Beyond,Face,Hit));
        TestTrue(TEXT("Part of the front wall remains"),
            Room->GetOpenFraction(0)>0.f && Room->GetOpenFraction(0)<1.f);
        TestEqual(TEXT("Right opening only in the simulated room"),Room->GetOpenFraction(1)>0.f,Trial);
        TestEqual(TEXT("Left opening only in the simulated room"),Room->GetOpenFraction(3)>0.f,Trial);
        TestEqual(TEXT("Roof opening only in the simulated room"),Room->GetOpenFraction(4)>0.f,Trial);
        TestEqual(TEXT("Rear wall remains intact"),Room->GetOpenFraction(2),0.f);
        TestEqual(TEXT("Floor and perimeter remain intact"),Room->GetProtectedOpenCount(),0);
        int32 Total,Components,Largest,Unsupported;
        Room->GetAstralFractureTopology(Total,Components,Largest,Unsupported);
        TestTrue(TEXT("The first breach is connected and leaves no floating fragments"),
            Components==1 && Largest==Room->GetStruckShardCount() && Unsupported==0);
    }
    Owner->Destroy();
    return true;
}
#endif
