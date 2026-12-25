#include "JXAutoRoom.h"
#include "JXWorldQuality.h"
#include "JXOpenXR.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXAnchorQualityTest,"JieXi.XR.RoomFrameAndDeviceQuality",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXAnchorQualityTest::RunTest(const FString&)
{
    using namespace JXWorldQuality;
    const FString Trial=TEXT("com.betweenworlds.jiexi.trial");
    TestTrue(TEXT("Trial Ultra"),IsTrialUltra(Trial,TEXT("A9210"),TEXT("sparrow"),TEXT("OpenXR")));
    TestFalse(TEXT("Retail Ultra"),IsTrialUltra(TEXT("com.betweenworlds.jiexi"),TEXT("A9210"),TEXT("sparrow"),TEXT("OpenXR")));
    TestFalse(TEXT("Swan is never a test Ultra"),IsTrialUltra(Trial,TEXT("Swan"),TEXT("sparrow"),TEXT("PICO 4 Ultra HMD")));
    TestTrue(TEXT("Separate choices"),FCString::Strcmp(SettingsKey(true),SettingsKey(false))!=0);
    TestTrue(TEXT("Space Pro defaults"),ResolveQuality(true,-1)==2 && ResolveQuality(true,3)==2);
    TestTrue(TEXT("Ultra defaults"),ResolveQuality(false,-1)==1 && ResolveQuality(false,37)==1);
    for(int32 Q=0;Q<3;++Q)
        TestTrue(TEXT("User override"),ResolveQuality(true,Q)==Q && ResolveQuality(false,Q)==Q);
    for(bool Combat:{false,true})
    {
        const auto Full=Resolve(true,false,2,Combat,60.f,.72f,.90f,3,2);
        const auto Ultra=Resolve(false,true,1,Combat,75.f,.80f,.90f,3,2);
        const auto Retail=Resolve(false,false,2,Combat,60.f,.72f,.75f,3,2);
        TestTrue(TEXT("Full Space Pro world"),Full.Target==100 && Full.Density==1 && Full.Foveation==0 && Full.Aniso==8);
        TestTrue(TEXT("Ultra trial"),Ultra.Target==75 && Ultra.Floor==(Combat?.80f:0.f));
        TestTrue(TEXT("Retail Ultra settings"),Retail.Target==60 && Retail.Foveation==3 && Retail.Aniso==2);
    }
    const auto Low=Resolve(false,true,0,true,75,.80f,.9f,3,2);
    TestTrue(TEXT("Ultra low preset"),Low.Target==60 && Low.Density==.60f && !Low.bSuper);
    // A recenter changes how the head and the same physical room are expressed.
    // Use the rigid displacement observed between the two measured Ultra room snapshots.
    const FTransform OldToNew(FRotator(0.,-69.23,0.),FVector(30.94,-41.36,0.));
    const FTransform Prior(FRotator(0.,24.,0.),FVector(-9.,14.,0.));
    const FTransform Next=JXOpenXR::RebaseRoom(Prior,OldToNew.Inverse());
    TestTrue(TEXT("No drift after inverse recenter"),JXOpenXR::RebaseRoom(Next,OldToNew).Equals(Prior,.0001));
    for(double Yaw:{-165.,-69.,0.,32.,179.})
    {
        const FTransform Head(FRotator(-12.,Yaw,5.),FVector(18.,-34.,162.));
        const FTransform Wall(FRotator(0.,6.13,0.),FVector(235.,4.,121.));
        for(const auto& T:{Head,Wall})
            TestTrue(TEXT("Both camera and wall retain their common coordinates"),
                (T*Prior.Inverse()).Equals(T*OldToNew*Next.Inverse(),.0001));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXAutoRoomTest,"JieXi.XR.AutoRoom",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJXAutoRoomTest::RunTest(const FString&)
{
    using namespace JXAutoRoom;
    const FString Trial=TEXT("com.betweenworlds.jiexi.trial");
    TestTrue(TEXT("Ultra by model"),AllowsTestSurface(Trial,TEXT("A9210"),TEXT(""),TEXT("OpenXR")));
    TestTrue(TEXT("Ultra by product"),AllowsTestSurface(Trial,TEXT(""),TEXT("sparrow"),TEXT("PICO 4 Ultra")));
    TestFalse(TEXT("Not a production shortcut"),AllowsTestSurface(TEXT("com.betweenworlds.jiexi"),
        TEXT("A9210"),TEXT("sparrow"),TEXT("PICO 4 Ultra")));
    for(const TCHAR* Model:{TEXT("swan_x86_64"),TEXT("PICO Space Pro"),TEXT("Swan"),TEXT("SpacePro")})
    {
        TestFalse(TEXT("Space Pro and emulator require measurements"),AllowsTestSurface(Trial,Model,TEXT(""),TEXT("OpenXR")));
        TestFalse(TEXT("Space Pro overrides ambiguous identifiers"),AllowsTestSurface(Trial,TEXT("A9210"),TEXT("sparrow"),Model));
    }
    TestFalse(TEXT("Unknown headset requires measurements"),AllowsTestSurface(Trial,TEXT("unknown"),TEXT(""),TEXT("")));
    for(double Yaw:{-179.,-8.87,0.,35.,179.})
    {
        for(double Height:{74.,112.291,154.,216.})
        {
            const FVector Eye(-4.509,-4.77,Height+14.);
            const FVector Ray=FRotator(0.,Yaw,0.).Vector();
            const FVector Right=FVector::UpVector^Ray;
            TArray<JXRoundFront::FWallPlane> Planes;
            JXRoundFront::FHit Hit;
            Planes.Add({Eye-Ray*212.,Right,452.,440.});
            Hit.Consider(Eye,Ray,Planes[0].Center,Right,452.,440.);
            TestFalse(TEXT("Never invent a Pro wall after rear-only scan"),TestSurface(Eye,Ray,14.,false,Planes,Hit));
            TestFalse(TEXT("Rear wall does not count"),CoversFront(Hit));
            TestTrue(TEXT("Ultra can play immediately"),TestSurface(Eye,Ray,14.,true,Planes,Hit));
            const auto Fit=JXRoundFront::Fit(Hit,Planes,14.);
            TestTrue(TEXT("One isolated front face at tracked floor"),Planes.Num()==1 && Fit.Walls==1 &&
                Fit.Floor.Equals(FVector(Eye.X,Eye.Y,14.),.001) && FMath::Abs(Hit.Depth-235.)<.001 &&
                Hit.Forward.Equals(Ray,.00001));
            JXRoundFront::FHit Real;
            Real.Consider(Eye,Ray,Eye+Ray*158.,Right,400.,240.);
            TestFalse(TEXT("Even Ultra prefers the real surface"),TestSurface(Eye,Ray,14.,true,Planes,Real));
            TestTrue(TEXT("Real depth preserved"),FMath::Abs(Real.Depth-158.)<.001);
        }
    }
    return true;
}
#endif
