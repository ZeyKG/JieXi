// Private to NatureWater.cpp. All points and the encoded shading normals are world-space.
namespace NatureWater
{
constexpr double Tau=UE_TWO_PI;
static double S(double x){return FMath::Sin(x);}
static double C(double x){return FMath::Cos(x);}
static double Step(double a,double b,double x){return FMath::SmoothStep(a,b,x);}
static double Fr(double z){return z-FMath::FloorToDouble(z);}
static double Sq(double v){return v*v;}
static FVector Disc(const FVector& U,const FVector& V,double A){return U*C(A)+V*S(A);}
static FVector Orthogonal(FVector N)
{
    FVector T=(FMath::Abs(N.Z)>.85?FVector::RightVector:FVector::UpVector)^N;
    return T.GetSafeNormal();
}

struct FSurface
{
    TArray<FVector> P;
    TArray<FVector2D> UV,Data;
    TArray<FColor> Color;
    TArray<int32> Tris;
    FTransform Frame;
    void Reset(const FTransform& In)
    {
        Frame=In;
        P.Reset(); UV.Reset(); Data.Reset(); Color.Reset(); Tris.Reset();
    }
    void Point(FVector Pos,FVector N,double U,double V,double Kind,double Value)
    {
        P.Add(Frame.InverseTransformPosition(Pos));
        UV.Emplace(U,V);
        Data.Emplace(Kind,Value);
        Color.Add(FLinearColor(.5+.5*N.X,.5+.5*N.Y,.5+.5*N.Z,1).ToFColor(false));
    }
    void Face(int32 Stride)
    {
        int i=P.Num()-Stride-2;
        Tris.Append({i,i+Stride,i+1,i+1,i+Stride,i+1+Stride});
    }
    void Apply(UProceduralMeshComponent* Mesh)
    {
        if(Tris.IsEmpty()){ if(Mesh->GetNumSections()) Mesh->ClearAllMeshSections(); return; }
        auto* Old=Mesh->GetProcMeshSection(0);
        if(Old && Old->ProcVertexBuffer.Num()==P.Num() && Old->ProcIndexBuffer.Num()==Tris.Num() &&
            !FMemory::Memcmp(Old->ProcIndexBuffer.GetData(),Tris.GetData(),Tris.Num()*sizeof(int32)))
            Mesh->UpdateMeshSection(0,P,{},UV,Data,{},{},Color,{});
        else Mesh->CreateMeshSection(0,P,Tris,{},UV,Data,{},{},Color,{},false);
    }

    // Smooth capillary oscillations with independent axes, two fast ripples and a slow rolling bulge.
    void Lens(FVector O,double R,double t,double strength,double amount,double flying,FVector Axis)
    {
#if PLATFORM_ANDROID
        constexpr int Rows=18,Cols=32;
#else
        constexpr int Rows=36,Cols=68;
#endif
        const FVector A(C(t*2.5),S(t*2.5),.54*S(t*3.2));
        const FVector B(.18*S(5*t),C(2.4*t),S(2.4*t));
        const double Shift=3.9*t;
        auto Shape=[&](FVector n)
        {
            double a=n|A,b=n|B;
            double field=.083*S(3.45*a+Shift)+.058*S(4.7*b-Shift*1.34)+.027*C(6.4*n.X-7.3*n.Z+1.65*Shift)
                +.013*S(n.Y*12+n.Z*8+11*t)*S(n.X*12+7*t)+.006*C(n.X*19+n.Y*7-13*n.Z+17*t);
            FVector p=n*(1+field*strength);
            p.Y*=1.04+.064*S(6.1*t);
            p.Z*=.962-.034*S(6.1*t);
            p.Z+=.097*p.Y*S(5.4*t)+.048*S(p.X*3.0+t*8)*p.Y;
            p+=Axis*((Axis|n)*flying*.49);
            return p;
        };
        for(int j=0;j<=Rows;++j)
        {
            double v=UE_PI*(double(j)/Rows-.5);
            for(int i=0;i<=Cols;++i)
            {
                double u=Tau*i/Cols;
                FVector n(C(v)*C(u),C(v)*S(u),S(v)), du(-S(u),C(u),0), dv=n^du;
                FVector p=Shape(n);
                FVector norm=((Shape(n+du*.017)-p)^(Shape(n+dv*.017)-p)).GetSafeNormal();
                Point(O+p*R,norm,n.X,n.Y,n.Z,amount);
                if(i&&j)Face(Cols+1);
            }
        }
    }

    // Ellipsoids with actual depth, used for travelling beads, reflected points and the soft volume.
    void Bead(FVector O,FVector Axis,double Width,double HalfLength,double Power,int kind=1,int sides=5,int rows=3,bool half=false)
    {
        if(Width<.0001 || Power<.001)return;
        FVector N=Axis.GetSafeNormal();
        if(N.IsNearlyZero())N=FVector::UpVector;
        FVector U=Orthogonal(N),V=N^U;
        for(int j=0;j<=rows;++j)
        {
            const double a=UE_PI*(half?.5*j/rows:double(j)/rows-.5);
            for(int i=0;i<=sides;++i)
            {
                FVector Dir=Disc(U,V,Tau*i/sides);
                // A stretched droplet has the normal of an ellipsoid, not of the unit sphere.
                const FVector g=kind==1 ? (Dir*(C(a)*HalfLength)+N*(S(a)*Width)).GetSafeNormal() : Dir*C(a)+N*S(a);
                Point(O+Dir*(C(a)*Width)+N*(S(a)*HalfLength),g,double(i)/sides,S(a),kind,Power);
                if(i&&j)Face(sides+1);
            }
        }
    }

    // Twisting film with an unsteady free edge. Each segment covers a different arc of the sphere.
    void Fan(FVector O,FVector Axis,double R,double Width,double Offset,double Span,double t,double Seed,double Power,int Kind,double Buckle)
    {
        if(Power<.001||R<.001)return;
        FVector U=Orthogonal(Axis),V=Axis^U;
        const int Steps=Kind==6?64:Kind==7?88:(Kind==0 && PLATFORM_ANDROID?22:44);
        const int Bands=Kind==6?2:(Kind==0?(PLATFORM_ANDROID?4:8):6);
        for(int i=0;i<=Steps;++i)
        {
            double u=double(i)/Steps,a=Offset+u*Span;
            FVector d=Disc(U,V,a);
            const double crest=S(5*a+t*7+Seed)+.6*C(9*a-11*t)+.34*S(18*a+Seed*8-t*13)+.19*S(33*a+t*22);
            const double lap=C(3*a-t*6)+.39*S(7*a+Seed+t*4)+.25*C(16*a-10*t);
            double edge=Kind==6?1.:.12+.88*FMath::Pow(FMath::Max(0.,S(UE_PI*u)),.51);
            for(int j=0;j<=Bands;++j)
            {
                double v=double(j)/Bands,k=v-.5;
                double radius=R*(1.+Buckle*(.028*crest+.066*lap))+Width*edge*(k*(1.+.19*crest)+Buckle*.083*S(18*a+v*5+t*8));
                double lift=Buckle*(R*.105*lap+Width*(v*crest*.35+.34*S(5.5*v+5*a+t*6)));
                if(Kind==0 || Kind==7)
                {
                    const double curl=Step(.46,1.,v),wave=9.6*u+Seed+3.1*t;
                    const double rolled=1.71*curl*(.7+.3*C(wave));
                    radius+=Width*edge*(.134*curl*S(wave+3.4*v)-.173*Sq(rolled));
                    lift+=Width*edge*(.24*S(rolled)+.093*S(2.7*wave+4.8*v)*curl);
                }
                FVector normal=(Axis+d*(.48*S(6*v+a*5+Seed)+.18*crest)).GetSafeNormal();
                Point(O+d*radius+Axis*lift,normal,u,v,Kind,Power);
                if(j&&i)Face(Bands+1);
            }
        }
    }
    void Thread(FVector A,FVector B,FVector Curve,double Radius,double t,double Power,double seed)
    {
        if(Power<.001)return;
        FVector N=(B-A).GetSafeNormal(),U=Orthogonal(N),V=N^U;
        for(int i=0;i<=14;++i)
        {
            const double u=i/14.,fade=S(u*UE_PI);
            FVector p=A+(B-A)*u+fade*(Curve+(U*S(t*8+u*16+seed)+V*S(u*23-t*5))*Radius*.5);
            double w=Radius*(.64+.32*S(u*13+seed+t*14)+.17*C(36*u+20*t))*(.2+.8*fade);
            for(int j=0;j<=4;++j)
            {
                FVector d=Disc(U,V,UE_PI*.5*j);
                Point(p+d*w,d,u,j*.25,2,Power);
                if(i&&j) Face(5);
            }
        }
    }
    void Orbit(FVector O,double R,double t,double age,double charge,double Power,double density,int seed)
    {
        FRandomStream rnd(seed);
        // Sheets wrap the outside of the lens on tilted, independently rotating great circles.
        for(int i=0;i<9;++i)
        {
            double k=i*2.39996,phase=Fr(t*(.91+.06*i)+i*.3512);
            FVector axis=FVector(.72+.21*C(k),.64*C(k+.73*t),.68*S(k+.73*t)).GetSafeNormal();
            const double spin=(i%2?1:-1)*(2.6+.37*i);
            double a=k+t*spin,extent=1.54+.65*C(k*2);
            Fan(O,axis,R*(.981+phase*.62),R*(.359+.133*S(k)),a,extent,t,k,Power*(.54+.46*S(phase*UE_PI))*S(phase*UE_PI),0,1.2);
            if(i<5)
            {
                FVector U=Orthogonal(axis),V=axis^U;
                FVector edge=Disc(U,V,a+extent);
                FVector tip=O+edge*(R*(1.05+phase*.63))+(axis^edge)*R*.36;
                Thread(O+edge*R*.87,tip,-axis*(R*.19),R*.034,t,Power*S(phase*UE_PI),k);
            }
        }
        // Filaments detach in clusters. Evaluate the release tangent at the birth
        // time so each droplet keeps its momentum while the next crest rolls past.
        for(int i=0;i<int(14*density);++i)
        {
            double seedAngle=2.399963*i,period=.56+.14*C(i*5.31);
            double f=Fr(t/period+i*.427),birth=t-f*period;
            double theta=seedAngle+birth*(i%2?2.38:-2.1);
            FVector axis=FVector(.72,.75*C(seedAngle+.73*birth),.75*S(seedAngle+.73*birth)).GetSafeNormal();
            FVector U=Orthogonal(axis),V=axis^U,D=Disc(U,V,theta);
            FVector tangent=(axis^D)*(i%2?1.:-1.);
            FVector start=O+R*D*1.025;
            FVector speed=(D*(.46+.28*S(i*3.18))+tangent*(.99+.38*C(i*.78)) + axis*.14);
            FVector fall=FVector::UpVector*(.76+.46*C(i*2.15));
            auto path=[&](double x){return start+R*(speed*x-fall*Sq(x));};
            const double w=R*(.019+.010*S(i*4.1));
            const double alpha=Power*Step(.0,.18,f)*(1.-Step(.54,.99,f));
            FVector tip=path(f),direction=speed-2.*fall*f;
            Bead(tip,direction,w*1.35,w*(2.02+1.27*f),alpha,1,7,4);
            const double tail=FMath::Max(0.,f-.31);
            if(f<.81)Thread(path(tail),tip,fall*(.024*R),w*.49,t,alpha*(1.-Step(.43,.81,f)),seedAngle);
            for(int j=1;j<=3;++j)
            {
                double s=f-.053*j;
                if(s<=0.)continue;
                FVector Pj=path(s)+axis*(R*(.036+.009*j)*S(j*5.11+i)*f);
                double wj=w*(.83-.148*j);
                Bead(Pj,direction,wj,wj*(1.88+.4*S(j+i)),alpha*.94,1,5,3);
            }
        }
        const double rise=1.-Step(.56,1.34,age);
        for(int i=0;i<5;++i)
        {
            double a=i*2.4+t*1.79;
            FVector D(C(a)*.68,S(a),0);
            double f=Fr(age*1.91+i*.217);
            FVector head=O+D*R*(.77+.47*f)-FVector::UpVector*R*(1.33-1.41*f);
            FVector tail=head+D*(.46*R)+FVector::RightVector*(R*.88*C(a))-FVector::UpVector*R*(1.65+.88*S(a));
            Thread(head,tail,D*(R*.22),R*(.033+.019*S(f*UE_PI)),t,rise*S(f*UE_PI)*.87,i*7.3);
        }
        for(int i=0;i<int(88*density);++i)
        {
            double speed=rnd.FRandRange(.97f,2.4f),q=Fr(t*speed+rnd.FRand()),s=rnd.FRand();
            FVector radial=rnd.VRand();
            FVector tangent=FVector(.55,.39,.82)^radial;
            FVector p=O+R*((1+q*(.31+1.04*s))*radial+tangent*(q*1.08)-FVector::UpVector*(q*q*.68));
            FVector vel=radial*(.3+s)+tangent-FVector::UpVector*(1.36*q);
            if(i%4==0 && rise>0.)
            {
                const FVector stream=O+R*FVector(radial.X*1.3,radial.Y*1.46,-3.47+q*3.26);
                p=FMath::Lerp(p,stream,rise);
                vel=FMath::Lerp(vel,FVector::UpVector+radial*.24,rise);
            }
            double w=R*rnd.FRandRange(.0055,.026)*(.68+Sq(1-q));
            double vis=FMath::Min(1.,age*5)*(.24+.76*Sq(S(t*9+i*53.5)))*S(q*UE_PI);
            Bead(p,vel,w,w*(1.41+3.27*s),vis*(i%4==0?1.:Power),1,6,4);
        }
    }
};
}

