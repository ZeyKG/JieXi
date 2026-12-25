#pragma once
#include "Ink.h"
#include "Blueprint/UserWidget.h"
#include "Components/Image.h"
#include "Components/CanvasPanelSlot.h"
#include "Engine/Texture2D.h"

// Extrude the actual alpha mask of each editable UI brush once, at entry.
// Solid cells form long runs. Boundary cells interpolate the silhouette at
// 50% alpha, including inner contours such as the shield's cut-out.
namespace WristArt
{
inline bool Extrude(Ink& G,UImage* Image,FVector2D Pivot,float Depth)
{
    using P=FVector2D;
    auto* Slot=Cast<UCanvasPanelSlot>(Image->Slot);
    auto* Tex=Cast<UTexture2D>(Image->GetBrush().GetResourceObject());
    if(!Slot||!Tex)return false;
    const auto Format=Tex->GetPixelFormat();
    if(Format!=PF_B8G8R8A8&&Format!=PF_R8G8B8A8)return false;
    auto* Platform=Tex->GetPlatformData();
    if(!Platform||Platform->Mips.IsEmpty())return false;
    auto& Mip=Platform->Mips[0];
    const int Width=Mip.SizeX,Height=Mip.SizeY;
    if(Width<=0||Height<=0||Mip.BulkData.GetBulkDataSize()!=int64(Width)*Height*4)return false;
    if(!Mip.BulkData.IsBulkDataLoaded()&&!Mip.BulkData.CanLoadFromDisk())return false;
    const uint8* Bytes=static_cast<const uint8*>(Mip.BulkData.LockReadOnly());
    if(!Bytes){Mip.BulkData.Unlock();return false;}
    // Match the mesh sampling density to the projected icon, even for 4K replacements.
    const int W=FMath::Min(Width,104),H=FMath::Min(Height,112);
    auto Alpha=[&](int X,int Y)->int{
        if(X<0||Y<0||X>=W||Y>=H)return 0;
        const int U=(2*X+1)*Width/(2*W),V0=(2*Y+1)*Height/(2*H);
        return Bytes[(V0*Width+U)*4+3];
    };
    const P Size=Slot->GetSize(),Pin=Size*Image->GetRenderTransformPivot();
    const auto& R=Image->GetRenderTransform();
    const P Offset=Slot->GetPosition()-Slot->GetAlignment()*Size+Pin+P(R.Translation)-Pivot;
    const double D=Depth*Size.Y*.5;
    const C Tint=Image->GetColorAndOpacity()*Image->GetRenderOpacity();
    auto Point=[&](P UV,double Z){
        const P Q=Offset+(((UV+P(.5,.5))*Size/P(W,H)-Pin)*P(R.Scale)).GetRotated(R.Angle);
        return V(Z,-Q.X,-Q.Y);
    };
    auto Cap=[&](P A,P B,P L,P M){
        G.Face(Point(A,D),Point(B,D),Point(L,D),Point(M,D),Tint);
        G.Face(Point(M,-D),Point(L,-D),Point(B,-D),Point(A,-D),Tint*.92f);
    };
    for(int Y=-1;Y<H;Y++)
    for(int X=-1;X<W;X++)
    {
        int A[]={Alpha(X,Y),Alpha(X+1,Y),Alpha(X+1,Y+1),Alpha(X,Y+1)};
        int Mask=0;
        for(int I=0;I<4;I++)if(A[I]>=128)Mask|=1<<I;
        if(!Mask)continue;
        if(Mask==15){
            int Start=X;
            while(X+2<W&&Alpha(X+2,Y)>=128&&Alpha(X+2,Y+1)>=128)++X;
            Cap(P(Start,Y),P(X+1,Y),P(X+1,Y+1),P(Start,Y+1));
            continue;
        }
        P Corners[]={P(X,Y),P(X+1,Y),P(X+1,Y+1),P(X,Y+1)};
        // Each run of inside corners yields one convex polygon, even at saddles.
        auto Edge=[&](int I,int J){return Corners[I]+(Corners[J]-Corners[I])*((127.5-A[I])/(A[J]-A[I]));};
        for(int I=0;I<4;I++)
        {
            int Prev=(I+3)%4;
            if(A[Prev]>=128||A[I]<128)continue;
            P Poly[5]; int Count=0,J=I;
            Poly[Count++]=Edge(Prev,I);
            while(A[J]>=128){Poly[Count++]=Corners[J];J=(J+1)%4;}
            Poly[Count++]=Edge((J+3)%4,J);
            for(double Plane:{D,-D}){
                const int Base=G.Vertices.Num();
                const FColor Color=(Tint*(Plane>0?1.f:.92f)).ToFColor(false);
                for(int K=0;K<Count;K++){
                    G.Vertices.Add(Point(Poly[Plane>0?K:Count-1-K],Plane));
                    G.Colors.Add(Color);
                    if(K>=2)G.Indices.Append({Base,Base+K-1,Base+K});
                }
            }
            P From=Poly[0],To=Poly[Count-1];
            const P Dir=(To-From).GetSafeNormal();
            const float Shade=.41f+.18f*Dir.X+.09f*Dir.Y;
            G.Quad(Point(From,-D),Point(To,-D),Point(To,D),Point(From,D),Tint*(Shade*.7f),Tint*(Shade+.12f));
        }
    }
    Mip.BulkData.Unlock();
    return true;
}
}

// Compressed mobile textures can use the original UMG action group with
// the same pivot, scale and rotation as the extruded desktop sign.
void AJXWristUI::BuildSign(int32 Index)
{
    const auto* Name=ArcView::Parts[Index].Name;
    const FString Path=FString::Printf(TEXT("/Game/WristLab/RulesArc/%s.%s_C"),Name,Name);
    auto* Class=LoadClass<UUserWidget>(nullptr,*Path);
    if(!Class)return;
    auto* Source=CreateWidget<UUserWidget>(GetWorld(),Class);
    if(!Source)return;
    auto* Group=Source->GetWidgetFromName(TEXT("ActionIcon_Group"));
    auto* Slot=Group?Cast<UCanvasPanelSlot>(Group->Slot):nullptr;
    if(!Slot)return;
    const FVector2D Size=Slot->GetSize();
    if(Size.X<=0.||Size.Y<=0.)return;
    WristArt::Ink Geometry;
    bool Solid=true;
    for(auto Id:{TEXT("Fist"),TEXT("FistLeft"),TEXT("FistRight"),TEXT("Shield")})
    {
        auto* Image=Cast<UImage>(Source->GetWidgetFromName(Id));
        if(!Image||Image->GetVisibility()==ESlateVisibility::Hidden||Image->GetVisibility()==ESlateVisibility::Collapsed)continue;
        if(!WristArt::Extrude(Geometry,Image,Size*.5,Arc->Relief)){Solid=false;break;}
    }
    const FName ComponentName(*FString::Printf(TEXT("SpatialSign%d"),Index));
    UPrimitiveComponent* Symbol;
    if(Solid&&!Geometry.Vertices.IsEmpty())
    {
        // Immutable sign coordinates are normalised to unit span. The double
        // fist keeps the authored relative positions of both hands.
        FBox Bound(ForceInit);
        for(const auto& P:Geometry.Vertices)Bound+=P;
        const double Span=FMath::Max(Bound.GetSize().Y,Bound.GetSize().Z);
        if(Span<=0.)return;
        for(auto& P:Geometry.Vertices)P=(P-Bound.GetCenter())/Span;
        auto* Mesh=NewObject<UProceduralMeshComponent>(this,ComponentName);
        Mesh->SetMaterial(0,Left->GetMaterial(0));
        Geometry.Draw(Mesh);
        Symbol=Mesh;
        UE_LOG(LogTemp,Display,TEXT("SPATIAL_MESH %d triangles=%d depth=%.2f"),Index,Geometry.Indices.Num()/3,Arc->Relief);
    }
    else
    {
        auto* Plane=NewObject<UWidgetComponent>(this,ComponentName);
        RuleSignSources.Add(Source);
        Plane->SetDrawSize(Size);
        Plane->SetBlendMode(EWidgetBlendMode::Transparent);
        Plane->SetBackgroundColor(FLinearColor::Transparent);
        Plane->SetTwoSided(true);
        Plane->SetManuallyRedraw(true);
        Symbol=Plane;
        UE_LOG(LogTemp,Display,TEXT("WristRules %d rotating two-sided brush"),Index);
    }
    RuleSigns[Index]=Symbol;
    Symbol->SetupAttachment(GetRootComponent());
    Symbol->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Symbol->SetCastShadow(false);
    Symbol->SetCanEverAffectNavigation(false);
    Symbol->SetTranslucentSortPriority(202);
    Symbol->SetVisibility(false);
    Symbol->RegisterComponent();
    if(auto* Plane=Cast<UWidgetComponent>(Symbol))
    {
        Plane->SetSlateWidget(Group->TakeWidget());
        Plane->RequestRedraw();
    }
}
