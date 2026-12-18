// Local-space optical geometry for T4.1. UV1 holds the layer ID and radiant flux.
namespace AnchorShape
{
constexpr double Tau=UE_TWO_PI;
static double S(double a){return FMath::Sin(a);}
static double C(double a){return FMath::Cos(a);}
static double Fr(double a){return a-FMath::FloorToDouble(a);}
static double Sat(double a){return FMath::Clamp(a,0.,1.);}
static double Ease(double a,double b,double t){return FMath::SmoothStep(a,b,t);}
static double Bell(double a){return FMath::Exp(-a*a);}
static FVector Wheel(double a){return FVector(0.,C(a),S(a));}
static FVector Plane(double a){return FVector(C(a),S(a),0.);}
const FVector X(1.,0.,0.),Y(0.,1.,0.),Z(0.,0.,1.);
struct FPhase
{
    double T,F,Flash,Glow,Hold,Wave,Chime;
    explicit FPhase(double In):T(In),F(37.+30.*T)
    {
        Flash=Bell((F-58.45)/1.32)+.20*Bell((F-60.)/2.2);
        Hold=Ease(56.6,63.,F);
        Glow=(.135*Bell((F-39.3)/.82)+.36*Bell((F-43.1)/.97)+Ease(45.15,51.6,F))*(.74+.26*Hold)+Flash*.45;
        Wave=Bell((Fr((F-64.)/12.)-.5)*3.8);
        Chime=Bell((Fr((F-84.)/30.)-.5)*3.4);
    }
};
struct FSurface
{
    TArray<FVector> V;
    TArray<FVector2D> UV,Data;
    TArray<FColor> Color;
    TArray<int32> Index;
    FQuat Space;
    FSurface()
    {
        V.Reserve(9600);UV.Reserve(9600);Data.Reserve(9600);
        Color.Reserve(9600);Index.Reserve(44100);
    }
    void Reset(FQuat Orientation)
    {
        Space=Orientation;
        V.Reset(); UV.Reset(); Data.Reset(); Color.Reset(); Index.Reset();
    }
    void Add(FVector P,FVector N,double U,double TexY,double Mode,double W,double Seed=0.)
    {
        N=Space.RotateVector(N);
        V.Add(P);UV.Emplace(U,TexY);Data.Emplace(Mode,W);
        Color.Add(FLinearColor(.5+.5*N.X,.5+.5*N.Y,.5+.5*N.Z,Fr(Seed)).ToFColor(false));
    }
    void Quad(int J,int D)
    {
        Index.Append({J,J+1,J+D,J+D,J+1,J+D+1});
    }
    void Send(UProceduralMeshComponent* M)
    {
        if(Index.IsEmpty()){if(M->GetNumSections()) M->ClearAllMeshSections();return;}
        auto* Old=M->GetProcMeshSection(0);
        if(Old && Old->ProcVertexBuffer.Num()==V.Num() && Old->ProcIndexBuffer.Num()==Index.Num() &&
            !FMemory::Memcmp(Old->ProcIndexBuffer.GetData(),Index.GetData(),Index.Num()*sizeof(int32)))
            M->UpdateMeshSection(0,V,{},UV,Data,{},{},Color,{});
        else
            M->CreateMeshSection(0,V,Index,{},UV,Data,{},{},Color,{},false);
    }
    // Rounded volumes have no screen-facing quad. Only the near hemisphere contributes.
    void Volume(FVector Center,double Radius,double Type,double Gain,double Seed=0.,int Rows=6)
    {
        if(Gain<.0003 || Radius<=0.) return;
        int Cols=Rows*2;
        for(int J=0;J<=Rows;++J)
        {
            const double A=UE_PI*(double(J)/Rows-.5);
            for(int I=0;I<=Cols;++I)
            {
                const double B=Tau*I/Cols;
                const FVector N=Plane(B)*C(A)+Z*S(A);
                if(I&&J)Quad(V.Num()-Cols-2,Cols+1);
                Add(Center+N*Radius,N,double(I)/Cols,double(J)/Rows,Type,Gain,Seed);
            }
        }
    }
    // A shared spine with tapered wings keeps the thread present at oblique views.
    void Stroke(FVector A,FVector B,double Radius,double Mode,double Gain,double Seed=0.,bool Crossed=true)
    {
        if(Gain<.0002 || Radius<=0.) return;
        FVector D=(B-A).GetSafeNormal();
        if(D.IsNearlyZero()) return;
        FVector U=(D^X).GetSafeNormal();
        if(U.IsNearlyZero()) U=Y;
        for(int K=0;K<(Crossed?2:1);++K)
        {
            FVector Axis=K?(U^D):U;
            Quad(V.Num(),2);
            for(FVector P:{A,B})
            {
                const double T=P==A?0.:1.;
                Add(P-Axis*Radius,D,T,0.,Mode,Gain,Seed);
                Add(P+Axis*Radius,D,T,1.,Mode,Gain,Seed);
            }
        }
    }
    template<class F> void Strip(int Steps,double Type,double Power,double Seed,F Sample,int WidthSteps=4)
    {
        if(Power<.0001) return;
        FVector P,W,Prev,Pnext,Wnext;
        Sample(0.,P,W);
        Prev=P;
        for(int J=0;J<=Steps;++J)
        {
            double T=double(J)/Steps;
            Sample(FMath::Min(1.,double(J+1)/Steps),Pnext,Wnext);
            const FVector N=((Pnext-Prev)^W).GetSafeNormal();
            const FVector Right=W.GetSafeNormal();
            for(int K=0;K<=WidthSteps;++K)
            {
                double Q=double(K)*2./WidthSteps-1.;
                double L=1.+.08*S(T*28.+K*1.7+Seed*73.);
                FVector Pos=P+W*(Q*L)+N*(W.Size()*.28*(1.-Q*Q));
                if(J&&K)Quad(V.Num()-WidthSteps-2,WidthSteps+1);
                Add(Pos,(N+.65*Q*Right).GetSafeNormal(),T,.5+.5*Q,Type,Power,Seed);
            }
            Prev=P;P=Pnext;W=Wnext;
        }
    }
};

// Water breaks away from the palms and sweeps overhead before the central flash.
static void Converge(FSurface& M,FSurface& L,const FPhase& P)
{
    const double F=P.F;
    if(F>=70.)return;
    FRandomStream R(5171);
    const double Pinch=Sat((F-38.)/6.1);
    const FVector Gathering=FVector(0.,-7.56,-5.43)*(1.-Pinch)+Z*(.58*S(Pinch*UE_PI));
    const double PinchWeight=Ease(37.,39.,F)*(1.-Ease(43.,45.,F));
    L.Volume(Gathering,1.18,4,PinchWeight,.73);
    for(int I=0;I<17 && PinchWeight>0.;++I)
    {
        FVector D=Wheel(.28+.72*Fr(I*.328))*(.44+.72*Fr(I*.46));
        FVector A=Gathering+FVector(S(I*61.),C(I*4.3)*.93,.41*S(I*2.1))-.39*D;
        L.Stroke(A,A+D,.106,3,PinchWeight*(.45+.64*Fr(I*.618)),I*.35);
    }
    for(int I=0;I<26;++I)
    {
        const double Start=39.8+R.FRandRange(0,3.9),T=Sat((F-Start)/7.8);
        const FVector From(R.FRandRange(-3,2),R.FRandRange(-11,-7.7),R.FRandRange(-4,-2));
        const FVector End(R.FRandRange(-3,2),R.FRandRange(.5,7.),R.FRandRange(-2,2));
        const FVector Path=FMath::Lerp(From,End,T)+Z*(S(T*UE_PI)*R.FRandRange(-2.,1.8));
        L.Stroke(Path,Path+(End-From)*.083,.102,3,.68*S(T*UE_PI),I*.27);
    }
    // Foam is dragged up and out along the two lips of the closing film.
    // The left lip folds first. The right lip catches the flash higher up.
    const double Break=Ease(53.5,58.,F)*(1.-Ease(58.,65.,F));
    if(Break>.001) for(int Hand=0;Hand<2;++Hand)
    {
        const double Side=Hand?1.:-1.;
        auto Lip=[&](double U,FVector& Pos,FVector& Width)
        {
            const double t=(F-58.)/5.;
            const double Phase=12.*U-2.7*t+Hand*6.8;
            double Rad=Hand?16.6:14.7;
            double Theta=(Hand?.36:.22)+1.14*U+.14*t;
            Rad+=.58*S(Phase)+2.76*t+.77*C(6.*U+t*3.);
            FVector D(0.,Side*C(Theta),S(Theta));
            Pos=D*Rad+X*(1.54*C(7.*U+2.*t)-1.);
            Pos.Z+=.53*C(U*13.+Hand*1.66);
            Width=(D+X*S(13.*U+1.4*t))*(1.+.57*S(21.*U+t*2.5));
        };
        M.Strip(31,3,Break,Hand*.62,Lip,4);
        for(int J=0;J<18;++J)
        {
            const double U=Fr(J*.053+.085*(F-58.));
            FVector Pos,Width;
            Lip(U,Pos,Width);
            const double Clump=.31+.69*Bell((U-(Hand?.68:.46))/.25);
            const double Weight=Break*Clump*Ease(0.,.2,U)*(1.-Ease(.82,1.,U));
            Pos+=Width*(.42*S(114.*J));
            L.Volume(Pos,1.54+.71*C(J*.92),4,Weight*(.71+.31*S(17.*J)),Fr(J*.717),5);
            L.Stroke(Pos+Width,Pos+Width+FVector(0.,-Side*.36,.26),.11,3,.81*Weight);
        }
    }
    for(int B=0;B<7;++B)
    {
        const double Side=B%2?-1.:1.;
        const double A=Fr(.379*B);
        const double T=Sat((F-42.6-3.5*A)/20.);
        const double Vis=Ease(.045,.29,T)*(1.-Ease(.59,.99,T));
        auto Path=[&](double U,FVector& Pos,FVector& Width)
        {
            const double V=U*.80+T*.84;
            const double Angle=-1.27+V*2.75+.12*S(V*8.+A*9.)+.54*C(B*3.88);
            const double Rad=(31.-18.*T+4.8*C(A*27.+V*5.)+5.7*S(4.1*B+T*4.))*(1.-.41*U*U);
            FVector Out(0.,-Side*C(Angle),S(Angle));
            Pos=Out*Rad+X*(S(Angle+A*1.8)*7.-3.9)+Y*(Side*2.4*S(6.*U+A*6.));
            Pos.Z+=1.25*C(A*34.+U*13.)-3.86*T;
            const double Twist=.67*S(8.*U+A*8.)+.45;
            Width=(Out*C(Twist)+X*S(Twist))*((B<3?3.46:1.4)*(.13+.87*S(UE_PI*U))*(.83+.23*S(A*13.+U*20.)));
        };
        M.Strip(43,0,Vis*(B<3?.89:.4),A,Path,6);
        if(B<4)for(int I=0;I<9;++I)
        {
            double U=Fr(.102*I+.033*(F-58.)+.11*B);
            FVector Pos,W;
            Path(U,Pos,W);
            L.Volume(Pos+W*(.48*C(2.*I+B)),2.18+.87*S(2.*I+B),4,
                Bell((F-58.5)/2.36)*S(UE_PI*U)*(.27+.19*C(I*4.+B)),Fr(I*.26+A));
        }
        for(int I=0;I<19;++I)
        {
            const double U=Fr(.617*I+T*.93+B*.064);
            FVector Pos,Width,Next,W;
            Path(U,Pos,Width); Path(U+.006+.012*Fr(I*.84),Next,W);
            const FVector Drift=Width*(I%2?1.13:-1.06)+R.VRand()*.48;
            L.Stroke(Pos+Drift,Next+Drift,R.FRandRange(.022,.114),3,Vis*S(UE_PI*U)*R.FRandRange(.02,.35),A);
        }
    }
}


// The low orbit winds around the hands. A narrow, broken meniscus rolls
// along the top of each stream; the wide sheets above only exist at onset.
static void Orbit(FSurface& M,FSurface& L,const FPhase& P,double R,double Gain,bool bGlove)
{
    const double T=P.T;
    const double Level=Gain*Ease(54.,64.,P.F);
    if(Level<=0.)return;
    FRandomStream Noise(4721);
    for(int J=0;J<13;++J)
    {
        const double A=Fr(.61803*J);
        const double Span=J==0?1.64:J<5?1.29:J<9?1.11:.62;
        const double Begin=J<3?UE_PI+Tau*((P.F-69.)/37.5+J/3.)-.5*Span:
            Tau*A+T*(J<8?4.89:4.35)+.28*S(T*4.+J);
        const double Power=Level*(J==0?1.68:(.50+.27*C(4.8*T+J*4.))*(J<6?1.:.58));
        const FQuat Tilt=bGlove?FQuat(Plane(A*Tau),(.48+.68*A)*S(1.9*T+J*1.8)):FQuat::Identity;
        auto Path=[&](double U,FVector& Pos,FVector& W)
        {
            double a=Begin+U*Span;
            double w=4.*a-5.*T;
            double dr=.54*S(w)+.37*C(9.*a+T*2.3)+.20*S(13.*a-11.*T+A*5.);
            Pos=Plane(a)*(R+dr+(A-.5)*1.53);
            Pos.Z=2.05+.086*Pos.Y+.33*S(w+1.4)+.19*S(11.*a+3.*A-6.*T)+.41*C(J*2.76);
            double twist=.45+.84*S(4.*a-5.6*T+J*.074)+.28*S(a*15.+T*3.14);
            double width=(.19+.74*FMath::Pow(Sat(S(UE_PI*U)),.62))*(J<5?.61:.28);
            W=(Z*C(twist)+Plane(a)*S(twist))*(width*(.81+.23*C(19.*a+T*7.8)));
            if(bGlove)
            {
                // A few currents cross the knuckles and roll under the palm.
                Pos=Tilt.RotateVector(Pos);
                W=Tilt.RotateVector(W)*(J<5?1.85:1.45);
            }
        };
        M.Strip(J<5?46:27,1,Power,A,Path);
        for(int I=0;I<8;++I)
        {
            double U=Fr(I*.173+T*.36);
            FVector Pos,W,Q,V;Path(U,Pos,W);Path(U+.014,Q,V);
            const FVector Delta=W*(I%2?1.2:-1.4)+Noise.VRand()*.16;
            L.Stroke(Pos+Delta,Q+Delta,Noise.FRandRange(.037,.081),3,Power*(.25+.75*C(I+T*8.)*C(I+T*8.))*S(U*UE_PI)*.39,A);
        }
    }
    // Wavering fragments lifted above the equator by the first pressure wave.
    const double Lift=Ease(56.,62.,P.F)*(1.-Ease(66.,75.,P.F));
    for(int J=0;J<10 && Lift>.001;++J)
    {
        double a=J*Tau/10.+2.8*T;
        M.Strip(17,1,Lift*.55*Gain,J*.29,[&](double U,FVector& Pos,FVector& W)
        {
            double b=a+(.26+.23*Fr(.674*J))*U;
            Pos=Wheel(b)*(18.+1.22*S(4.*b-5.*T)+1.04*C(J*1.66)+.67*C(17.*b+J))+X*(4.5*S(3.*a+3.2*U));
            Pos.Z*=.82;
            W=(Wheel(b)+X*.62)*(.35+.85*FMath::Square(C(13.*b)));
        });
    }
}

static void Fountain(FSurface& M,FSurface& L,const FPhase& P,double Foam,bool bGlove)
{
    const double T=P.T, F=P.F;
    if(F<56.) return;
    FRandomStream R(38512);
    // Fine branching jets of different ages approach the rim at different speeds.
    for(int J=0;J<65;++J)
    {
        double q=Fr(J*.618034),s=Fr(.3191*J);
        double a=Tau*q+.25*S(4.1*T+J*2.61)+.47*T;
        const double Age=Fr(T*(1.77+.95*s)+q*6.);
        double V=Ease(0.,.23,Age)*(1.-Ease(.53,1.,Age))*P.Hold;
        double L0=Age*Age*(3.+s*3.);
        double L1=1.35+(1.-FMath::Square(1.-Age))*(5.24+5.46*s);
        L1*=.884+.116*Ease(68.,76.,F)+.038*S(3.3*T+q*12.);
        V*=.76+.22*Ease(68.,74.,F)+.14*C(6.*a-3.8*T);
        double Curl=R.FRandRange(-.27,.27);
        double Lean=R.FRandRange(-.87,.87);
        auto Shape=[&](double U,FVector& Pos,FVector& W)
        {
            double Rad=FMath::Lerp(L0,L1,U);
            double Tip=a+Curl*U*U+.054*S(8.*U+T*8.+J)+.018*S(27.*U+T*11.-J);
            Pos=(Wheel(Tip)+X*(Lean*.9+.14*S(7.*U+J+T*5.)))*Rad;
            Pos.Z-=.72*U*U*Age;
            const double Roll=U*4.+T*3.+q*14.;
            W=(Wheel(Tip+1.57)*C(Roll)+X*S(Roll))*((.2+.64*s)*(.28+.84*U)*(.84+.28*S(U*26.+q*5.)));
            if(bGlove)
            {
                // Bend the same jets over both hemispheres. Straight rays would
                // spend most of their lifetime inside the opaque clenched hand.
                const double Angle=Rad*.132;
                const FVector Pole=J%3==0?X:-X;
                const FVector Out=Wheel(Tip)*S(Angle)+Pole*C(Angle);
                const FVector Along=Wheel(Tip)*C(Angle)-Pole*S(Angle);
                Pos=Out*(11.7+.21*Rad+Lean+.42*S(7.*U+J+T*5.));
                W=(Wheel(Tip+UE_HALF_PI)*C(Roll)+Along*S(Roll))*(W.Size()*1.6);
            }
        };
        M.Strip(12,2,V*(.93+.61*s)*Foam,q,Shape,3);
        if(J%2==0)
        {
            FVector Tip,W;
            Shape(.97,Tip,W);
            L.Volume(Tip,1.1+1.12*s,4,V*Foam*.31,q,4);
        }
        for(int I=0;I<4;++I)
        {
            const double U=R.FRandRange(.32,.98);
            FVector Pos,W,Next,W1; Shape(U,Pos,W);Shape(U+.083,Next,W1);
            FVector D=R.VRand()*.25;
            L.Stroke(Pos+D,Next+D,.081,3,V*R.FRandRange(.045,.26)*Foam,s);
        }
    }
    // The crest travels outward once every 12 frames. New lobes form at
    // the base while the preceding crest fragments into isolated filaments.
    const double Cycle=(F-52.75)/12.;
    for(int J=0;J<18;++J)
    {
        const double Q=Fr(J*.618034);
        const double A=Tau*Q+.88*T;
        const double Age=Fr(Cycle+.068*S(3.*A+T)-.09*Q);
        const double Radius=4.+10.2*Ease(.04,.94,Age);
        const double Crest=Ease(.15,.48,Age)*(1.-Ease(.54,.86,Age))*Ease(57.,64.,F)
            *(.16+.73*FMath::Square(.5+.5*C(J*7.5+T*6.1)));
        const double Ripple=1.+.112*C(12.2*Age+J*.63)+.086*S(14.*A-2.7*T);
        FVector Head=Wheel(A)*(Radius*Ripple)+X*(3.5*C(A*3.+T*2.));
        L.Volume(Head,1.85+1.52*Q,4,Crest*(.54+.29*Q)*Foam,Q);
        L.Volume(Head*.82+X*.34,1.26+1.04*Q,4,Crest*.38*Foam,Q*.23);
        M.Strip(13,3,Crest*Foam,Q,[&](double U,FVector& Pos,FVector& W)
        {
            const double a=A+(U-.5)*.59;
            Pos=Head+Wheel(a)*(.46*S(17.*U+A))+(Wheel(a)-Wheel(A))*Radius+X*(.73*C(U*9.+A));
            W=(Wheel(a)+X*S(U*6.+J))*(.84+.41*C(12.*U+A));
        });
    }
    // Flung flecks and short axial bubbles are independent of the spray emitter.
    for(int J=0;J<82;++J)
    {
        const double Q=Fr(J*.6311);
        const double A=J*2.39996+.13*S(J+4.*T);
        const double Age=Fr(T*(1.+Q*1.26)+J*.45);
        double Flight=FMath::Min(1.,(F-56.)/9.);
        double Len=Age*Flight*(6.+R.FRandRange(6.,23.));
        FVector D=Wheel(A)+X*R.FRandRange(-.74,.8);
        FVector Pos=D*Len-Z*(Age*Age*3.);
        if(J<14){D=Z;Pos=Z*(23.*Age)+Y*(.14*J*S(A+Age*6.))+X*S(J*7.);}
        L.Stroke(Pos,Pos+D*R.FRandRange(.15,.5),R.FRandRange(.03,.092),3,S(Age*UE_PI)*Flight*R.FRandRange(.066,.39)*Foam,Q);
    }
    for(int J=0;J<45;++J)
    {
        const double A=J*2.4+.18*C(J*3.114);
        FVector Dir=Wheel(A)+X*R.FRandRange(-.4,.4);
        double Spread=R.FRandRange(1.2,4.7)*(.38+.62*Sat((F-56.8)/1.67));
        const double Fly=FMath::Max(0.,F-58.15)*(2.9+1.39*Fr(J*.287));
        FVector Tip=Dir*(Spread+Fly);
        L.Stroke(Dir*(.46+.36*Spread+Fly*.91),Tip,.092+Fr(J*.345)*.128,3,(2.71*P.Flash+1.25*Bell((F-60.)/1.49)),Fr(J*.287));
        if(J%3) L.Stroke(Tip,Tip+.32*Wheel(A+.3),.144,3,(2.77*P.Flash+1.32*Bell((F-60.)/1.77)),Fr(J*.287));
    }
}


// Broken ice-white sigils aligned on the beam. Each line is real geometry
// and has a faint meniscus highlight along its edge.
static void Rune(FSurface& M,FVector At,double Angle,int Id,double Power)
{
    const FVector Across=Y*C(Angle)+X*S(Angle);
    auto Line=[&](double a,double b,double c,double d)
    {
        FVector A=At+Across*(a*.53)+Z*(b*.57), B=At+Across*(c*.53)+Z*(d*.57);
        const double Ripple=S(9.*Angle+a*3.+b*2.+Id*.48);
        const FVector Middle=(A+B)*.5+Across*(.079*Ripple)+Z*(.04*C(Id+Angle*3.));
        M.Stroke(A,Middle,.27+.054*Ripple,5,Power*(.91+.18*Ripple),Id*.127,false);
        M.Stroke(Middle,B,.26-.041*Ripple,5,Power*(.9-.24*Ripple),Id*.127,false);
    };
    switch((Id+30)%10)
    {
    case 0: Line(-.83,.88,.69,.88); Line(.73,.88,-.7,-.83); Line(-.74,-.84,.83,-.84);break;
    case 1: Line(-.71,-.96,-.71,.95); Line(-.75,.54,.22,.83); Line(.22,.83,.86,.34);Line(.86,.34,.23,-.2); break;
    case 2: Line(-.77,.33,-.39,.92);Line(-.39,.92,.66,.76);Line(.66,.76,.82,.09);Line(.82,.09,-.61,-.97);Line(.0,-.07,.69,-.96);break;
    case 3: Line(-.67,-.9,-.67,.85);Line(-.67,.8,.8,.8);Line(.8,.8,.8,-.9);break;
    case 4: Line(-.96,.14,0.,.85);Line(0.,.85,.8,-.78);Line(-.87,-.8,.83,-.8);Line(-.16,-.93,-.16,.67);break;
    case 5: Line(-.8,.72,.72,.72);Line(-.71,.66,-.71,-.87);Line(-.65,-.24,.8,.26);Line(.74,.95,.74,-.95);break;
    case 6: Line(-.78,-.58,.82,.58);Line(-.21,.86,.78,.58);Line(-.54,-.42,.6,-.92);break;
    case 7: Line(-.91,.42,-.73,-.71);Line(-.73,-.71,.83,-.71);Line(.71,.85,.81,-.73);Line(-.14,-.7,-.14,.25);break;
    case 8: Line(-.83,.84,-.83,-.77);Line(-.83,.14,.64,.87);Line(-.83,.09,.8,-.84);break;
    case 9: Line(-.84,.92,-.84,-.77);Line(-.84,-.77,.8,-.77);Line(-.2,-.76,-.2,.81);Line(.65,-.78,.65,.34);break;
    }
}
static void Beacon(FSurface& L,const FPhase& P,double Intensity,double Glyphs,double Split)
{
    const double F=P.F,T=P.T;
    const double Energy=Intensity*P.Glow*(.89+.13*S(19.*T)+.10*P.Wave);
    const double Glint=Bell((Fr((F-75.)/30.)-.5)*10.)*P.Hold;
    L.Volume(FVector::ZeroVector,3.7+9.3*Ease(40.,46.,F),0,Energy*(1.+.44*Glint),0,15);
    L.Volume(FVector(0.,-2.48,21.87),4.9,8,Split*Bell((F-58.7)/1.41));
    // Broadband diffraction is confined to the sides of the specular source.
    const double Arc=Bell((Fr((F-75.)/30.)-.5)*20.)+.45*Bell((Fr((F-70.)/30.)-.5)*17.);
    const double Rainbow=P.Hold*(.128+.93*Arc)+Bell((F-59.8)/1.92);
    L.Volume(FVector::ZeroVector,33.,6,P.Glow*(1.+.12*P.Hold),.436*Rainbow,21);
    L.Stroke(-Z*46.,Z*46.,2.22,1,Energy*Ease(41.,48.,F)*(1.-.33*P.Flash),0.,true);
    if(P.Glow>.05 && F>42.) for(int I=0;I<18;++I)
    {
        double A=I*2.4+.045*C(T*5.+I);
        FVector D=Wheel(A)+X*.23*C(A*5.);
        L.Stroke(D*.3,D*(3.2+6.*Fr(I*.719)),.19+.41*Fr(I*.537),2,Energy*(.35+.25*C(I+T*13.)),Fr(.237*I));
    }
    for(int I=-6;I<=6;++I)
    {
        if(I==0)continue;
        double A=FMath::Abs(double(I));
        double Entry=Ease(39.,43.,F);
        double Flash=Bell((F-62.-.75*A)/5.8);
        double Pulse=Bell((Fr((F-79.5-A*1.33)/30.)-.5)*4.5);
        double Drop=Bell((F-52.+1.5*A)/2.65)*(.14+.43*Sat((A-3.)*.5));
        double Reveal=Drop+.92*Flash+.91*Pulse*Ease(73.,81.,F)+.027*P.Hold;
        double Power=Glyphs*Entry*Reveal*(1.-Ease(5.,5.94,A))*(.84+.16*C(I+T*12.));
        if(Power<.007)continue;
        FVector At(.11*C(5.*T+I),.087*S(4.6*T+.65*I),2.8*I+.13*S(3.2*T));
        Rune(L,At,.49*S(6.28*T+.59*I),I+7+int(FMath::FloorToDouble((F+5.)/30.))*2,Power);
        L.Volume(At,1.54,7,Power,.047*I);
    }
}
} // namespace AnchorShape
