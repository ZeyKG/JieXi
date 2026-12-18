// Local to the release point. All rings, membranes, mist volumes and drops are
// positioned in world space. Neither the tracking camera nor either eye drives them.
namespace JXWater
{
using namespace JXTide;

constexpr double TailDuration=.41;
constexpr double ContactDuration=.80;

// A watertight, compressing lens. The three lobes tumble independently. A
// finite-difference tangent keeps the moving mirror crescents on the silhouette.
static void Lens(FSurface& L,FVector Center,FVector D,double R,double T,double Seed,double Gain)
{
    const FVector B=Across(D),A=D^B;
    const double W=T*12.1+Seed*Tau;
    const double Turn=.613+W*.43;
    const FVector I=Plane(B,A,Turn),J=D^I;
    const double Stretch=1.12+.484*Ease(.004,.034,T)-.28*Ease(.045,.11,T);
    auto Bulge=[&](double x,double y,double z)
    {
        const double Lobe=.069*S(2.9*x+2.46*y-1.07*z+.81*W)+.041*C(6.12*z-2.4*y+.5*W)+
            .027*C(3.14*y+8.63*x+1.57*z-.93*W)+.011*S(12.*x-9.*z+4.7*y+W);
        return (I*(x*1.045+.046*y*z)+J*(y*.935+.048*x*x)+D*(z*Stretch+.05*x*y))*(1.+Lobe);
    };
    constexpr int Lon=40,Lat=22;
    for(int j=0;j<=Lat;++j)
    {
        const double P=UE_PI*(double(j)/Lat-.5);
        const double Z0=S(P),H=C(P);
        for(int i=0;i<=Lon;++i)
        {
            const double Angle=Tau*double(i)/Lon;
            const double X0=C(Angle)*H,Y0=S(Angle)*H;
            const FVector Q=Bulge(X0,Y0,Z0);
            const FVector Az=Bulge(X0-S(Angle)*.013,Y0+C(Angle)*.013,Z0)-Q;
            const FVector Elev=Bulge(X0-.013*C(Angle)*Z0,Y0-.013*S(Angle)*Z0,Z0+.013*H)-Q;
            if(i && j)L.Quad(L.P.Num()-Lon-2,Lon+1);
            L.Vertex(Center+Q*R,Normal(Az^Elev),.5+.452*X0,.5-.452*Y0,0.,Gain,Seed,T);
        }
    }
}

// Projected growth measured at 30 Hz. Each membrane has its own moving lip,
// forward curl and varying depth across the cross-section.
static void Collar(FSurface& L,FVector Center,FVector D,double R,double Age,double Gain,double Seed,int Family)
{
    if(Age<0. || Age>=9.8 || Gain<.001)return;
    const FVector U=Across(D),V=D^U;
    const bool Head=Family==2;
    const double H=Head?.58:1.;
    const double Loose=Ease(2.,6.,Age);
    const double Span=(.834-.497*Loose+.261*Fade(1.,2.32,Age))*H;
    const double Spin=Seed*Tau-.132*Age;
    const double Strength=Gain*Ease(-.2,.26,Age)*Fade(6.22,9.78,Age);
    constexpr int Cols=68,Rows=8;
    for(int i=0;i<=Cols;++i)
    {
        const double t=double(i)/Cols,a=t*Tau;
        const FVector Axis=Plane(U,V,a),Side=D^Axis;
        const double Arc=.032*S(3.*a-Spin)+.023*S(6.*a+Spin*2.11)+.011*C(11.*a+.71*Spin);
        const double Edge=.033*S(9.*a+Spin*1.7)+.021*S(18.*a-Spin)+.019*C(26.*a+.81*Age);
        const double Drag=(.081+.063*Loose)*S(4.*a+Spin)+.038*C(7.*a-.7*Spin);
        const double Hole=1.+.093*C(5.*a-Spin)+.077*S(7.*a+Spin)+.05*C(13.*a+Age*.4);
        for(int j=0;j<=Rows;++j)
        {
            const double v=double(j)/Rows,q=2.*v-1.;
            const double Scallop=S(a*7.+5.*v+Age*.732);
            const double Radius=1.+Arc+Edge*(.17+.369*Sq(q)+.266*Loose)+q*Span*.62*Hole;
            const double Sweep=Drag-.174*q-.094*C(q*3.14)+.048*Scallop+.031*S(10.*a+Spin*3.+v*9.);
            const FVector N=Normal(D+Axis*(q*.97+.35*Scallop)+Side*(Edge*3.+.17*S(a*8.+Spin)));
            const FVector P=Center+R*(Axis*Radius+D*(Sweep*H*.441)+Side*(.023*q*Scallop));
            if(i && j)L.Quad(L.P.Num()-Rows-2,Rows+1);
            const double Roll=Head?0.:Bell((Age-2.34)/1.061)*FMath::Max(.0,-Axis.Z);
            L.Vertex(P,N,t,v,Family,Strength*(1.+.53*Roll),Seed,Age);
        }
    }
}

static void Release(FSurface& L,FSurface& Srf,FVector Palm,FVector D,double R,double T,double Seed,
                    double FilmGain,double SprayGain,double Reach,int32 Hand)
{
    const double F=T*30.;
    const FVector U=Across(D),V=D^U;
    const double Angle=Seed*Tau;
    // The centre moves along the release ray only briefly. As the front
    // recedes the oldest ring stays near the hand and opens first.
    constexpr double Lag[]={.0,1.05,1.8};
    constexpr double Level[]={1.184,1.32,1.28};
    constexpr double Gap[]={.181,1.81,3.07};
    constexpr double Scale[]={.953,.851,.652};
    for(int k=0;k<3;++k)
    {
        const double Time=F-Lag[k];
        if(Time<-.01)continue;
        const double Q=FMath::Max(0.,Time);
        const double A=Angle+2.4*k;
        const FVector Side=Plane(U,V,A);
        const FVector Pole=Normal(D+Side*(.038+.017*k));
        const double Offset=R*(Gap[k]+.212*(1.-FMath::Exp(-Q*.73)));
        if(Reach<Offset*.6)continue;
        const FVector Center=Palm+D*FMath::Min(Reach*.82,Offset)+Side*R*(.034+.016*k)-Z*(.035*R*Q);
        const double Size=R*Scale[k]*(.158+2.768*(1.-FMath::Exp(-.425*Q))-.386*Bell((Q-.86)/.64));
        const double Open=Fade(4.32,8.52,Q)*(1.-.144*Ease(2.76,5.48,Q))*(.81+.19*Ease(1.06,2.01,Q));
        const double Gain=FilmGain*Level[k]*Ease(-.05,.58,Q)*Open;
        Collar(L,Center,Pole,Size,Q,Gain,Fr(Seed+.32*k),1);
    }
    const double G=SprayGain*Fade(.168,.329,T);
    FRandomStream Drops(107+int32(Seed*9313.));
    if(G>.0001)
    {
        for(int i=0;i<39;++i)
        {
            const double A=2.3999632*i+Angle+Drops.FRandRange(-.54f,.54f);
            const FVector Radial=Plane(U,V,A);
            const double Rate=Drops.FRandRange(.48f,1.38f);
            const double Speed=Drops.FRandRange(1.8f,5.91f);
            const double Width=Drops.FRandRange(.0072f,.027f)*R;
            const double Life=Drops.FRandRange(.096f,.337f);
            const FVector Velocity=R*(Radial*(4.8*Rate)+D*(Speed*4.));
            const FVector P=Palm+R*(Radial*(.39+.37*Rate)+D*.49)+Velocity*T-Z*(312.*Sq(T));
            const double Shine=G*Fade(.0,Life,T)*(.39+.952*Sq(S(1.1*i+T*19.)));
            Srf.Drop(P,Velocity-Z*(624.*T),Width*(3.+Rate*5.4),Width,Shine,Fr(i*.3819));
        }
        // A short fan of white spindrift flies through the first collar. The
        // larger pieces separate before the slower water membrane opens.
        for(int i=0;i<21;++i)
        {
            const double Key=Drops.FRand();
            const double Side=Hand==0?UE_PI:0.;
            const bool Outward=i<16;
            const double Tilt=Outward?.39:3.48;
            const FVector E=Plane(U,V,Side+Tilt+Drops.FRandRange(-.76f,.76f));
            const double Projection=Outward?-2.63+3.49*Key:11.+Key*19.;
            const FVector Vel=R*(E*(8.4+12.9*Fr(Key*4.37))+D*Projection);
            const FVector At=Palm+R*(D*(.23+.81*Key)+E*(.27+.78*Key))+Vel*T-Z*(278.*Sq(T));
            const double Life=Fade(.024+.011*Key,.103+.041*Key,T);
            const double W=R*(.022+.026*Fr(Key*13.));
            const double Size=R*(.147+.166*Key)*(.33+.67*Fade(.01,.173,T));
            Srf.Drop(At,Vel-Z*(556.*T),Size,W,G*Life*(.264+Key*.677),Key);
        }
    }
}

// A recirculating, torn cap follows the moving core. The rim sheds real
// fluid strips and the centre breaks into smaller bubbles.
static void Aerate(FSurface& L,FSurface& Mist,FVector O,FVector D,double R,double T,double Seed,double Gain)
{
    const FVector A=Across(D),B=D^A;
    const double Twist=.094*S(T*14.+Seed*Tau)+.104*(Seed-.5);
    const FVector I=Plane(A,B,Twist),J=D^I;
    // The bottom of the cap opens under gravity. Register its optical field
    // in the same coordinates as the curved, folding surface.
    const double Drop=.72*Ease(.2,13./30.,T);
    const double Down=Ease(.0,.168,-D.Z);
    constexpr int Lon=26,Lat=21;
    for(int j=0;j<=Lat;++j)
    {
        const double v=double(j)/Lat,y=2.*v-1.;
        const double YCoord=y*(1.+Drop*FMath::Max(0.,y));
        for(int i=0;i<=Lon;++i)
        {
            const double u=double(i)/Lon,x=2.*u-1.;
            const double H=Sq(x)+Sq(y);
            const double Q=FMath::Sqrt(FMath::Max(.0,1.-H));
            const double Fold=.115*S(4.*x+9.1*y+T*18.)+.067*C(13.*x-7.*y-21.*T)+.024*C(23.*x+17.*y+12.*T);
            const FVector Pos=O+R*((I*x-J*YCoord)*(1.286+Fold*.47)+D*(-.928+.737*Q+Fold));
            if(i && j)L.Quad(L.P.Num()-Lon-2,Lon+1);
            L.Vertex(Pos,Normal(I*x-J*y-D*(.23+Q)),u,v,6.,Gain,Down,T);
        }
    }
    Mist.Cloud(O-D*(R*.17),R*.66,2.,Gain*.049,Seed,T,6,D,1.27);
    Mist.Cloud(O-D*(R*.247),R*.214,3.,Gain*.027,Seed,T,5,D,1.17);
}

// Small folded streams between the crown and its trailing edge. The optical
// depth is shortest along the shot direction. Encode that axis in the normal
// channel for the side scattering term (family 9).
static void Interior(FSurface& L,FSurface& Mist,FVector Center,FVector D,double R,double T,
                     double Seed,double Gain)
{
    const FVector I=Across(D),J=D^I;
    constexpr int Along=18, AcrossCount=6;
    for(int k=0;k<4;++k)
    {
        const double Phase=Fr(Seed+.618034*k);
        const double Twist=k*.8031+Seed*Tau+T*2.2;
        const double Length=6.25+Phase*4.83;
        for(int i=0;i<=Along;++i)
        {
            const double u=double(i)/Along;
            const double Drift=Twist+.714*u+.167*S(9.*u+Seed);
            const FVector A=Plane(I,J,Drift),B=D^A;
            const double Size=(.79+2.04*S(UE_PI*u)+u*.33)*(.741+.32*Phase);
            const double Tuck=.21+.11*S(T*23.+k+13.*u);
            const double Lag=Length*u;
            for(int j=0;j<=AcrossCount;++j)
            {
                const double v=double(j)/AcrossCount,q=2.*v-1.;
                const double Swell=.37*S(6.*u+q*4.+k-T*14.)+.17*C(17.*u-q*4.-T*16.)+.09*S(37.*u+q*13.+T*15.);
                const FVector O=A*(q*Size+.193*S(8.2*u-T*17.))+B*(Tuck+.472*q*q+Swell);
                const FVector P=Center+R*(O+D*(.43-Lag+Swell*.777-.836*q*q)-Z*(.318*u*u));
                if(i && j)L.Quad(L.P.Num()-AcrossCount-2,AcrossCount+1);
                L.Vertex(P,D,u,v,9.,Gain,Phase,T);
            }
        }
    }
    Mist.Cloud(Center-D*(R*3.21),R*2.74,2.,Gain*.0207,Seed,T,6,D,1.93);
}

static void Travelling(FSurface& L,FSurface& Srf,FVector Center,FVector D,double R,double T,
                       double Seed,double FilmGain,double SprayGain)
{
    const FVector U=Across(D),V=D^U;
    const double F=T*30.;
    const double Burst=Ease(.94,1.78,F);
    const double Width=R*(.66+.34*Ease(.95,1.61,F)+.42*Ease(.16,2.5,F));
    const double Rotation=Seed*Tau;
    Lens(L,Center,D,Width,T,Seed,FilmGain*(.179-.148*Burst));
    Srf.Cloud(Center,Width*(1.63+1.86*Burst),2.,(.012+.020*Burst)*SprayGain,Seed,T,6,D,1.13);
    if(Burst>.0001)
    {
        Aerate(L,Srf,Center,D,Width*(3.77-.742*Ease(.118,.4,T)),T,Seed,FilmGain*Burst*(.797+.045*Ease(.172,.39,T)));
        Interior(L,Srf,Center,D,Width,T,Seed,FilmGain*Burst);
        for(int k=0;k<2;++k)
        {
            const double Phi=Rotation+3.27*k;
            const FVector Axis=Normal(D+Plane(U,V,Phi)*.31);
            const FVector O=Center-D*Width*(.45+1.34*k);
            const double Q=1.49+Burst*(1.24+.71*k)+.47*S(41.*T+Phi);
            Collar(L,O,Axis,Width*Q,1.29+.58*k+.46*S(T*18.),FilmGain*Burst*(k?.079:.119)*(.124+.876*Fade(.075,.28,T)),Fr(Seed+.53*k),2);
        }
        for(int i=0;i<9;++i)
        {
            const double Phi=2.399963*i+Rotation;
            const double Offset=.51+.48*S(i*3.883+T*15.84);
            auto Flute=[&](double t,FVector& P,FVector& W)
            {
                const double Angle=Phi+t*(.512-.335*S(Phi))+T*4.3+.115*S(11.*t+Phi);
                const FVector E=Plane(U,V,Angle);
                const double Height=.213+t*(2.42+2.42*Offset)+.62*S(4.*t+Phi)+.173*S(t*18.+Phi);
                P=Center+Width*(E*Height+D*(.7-t*(3.42+3.1*Offset)));
                W=Normal((D^E)+D*.37)*Width*(.193+.782*Sq(S(t*UE_PI)))*(.84+.33*C(t*15.+Phi));
            };
            L.Stream(18,4,8.,FilmGain*Burst*(.224+.123*Offset)*(1.-.783*Ease(.116,.432,T)),Fr(.173*i+Seed),T,Flute);
        }
    }
    FRandomStream Bits(3029+int32(Seed*7307.));
    for(int i=0;i<21;++i)
    {
        // The glints travel in groups with the broken front and stream aft.
        const double A=Rotation+(i%3)*2.08+Bits.FRandRange(-.91f,.91f);
        const double Q=Fr(Bits.FRand()+T*3.6);
        const FVector Dir=Plane(U,V,A);
        const double Span=(.39+Q*1.91+Bits.FRandRange(.0f,1.19f))*(.91+.34*Burst);
        const FVector At=Center+Width*(Dir*Span-D*(.51+Q*4.3));
        const double W=Width*(.086+.118*Bits.FRand())*(1.-.661*Burst);
        const double Size=W*(2.36+4.73*Q)*(1.+.214*(1.-Burst));
        const double Shine=SprayGain*S(UE_PI*Q)*(.56+1.21*Bits.FRand())*(1.+.119*(1.-Burst));
        Srf.Drop(At,D-Dir*.326+(Dir^D)*.41,Size,W,Shine,Fr(i*.371));
    }
}

// Torn fragments linger at the early part of the flight. They curve down
// in gravity and break up individually rather than stretching to the target.
static void Wake(FSurface& L,FSurface& Light,FVector D,double Distance,double R,double T,double Seed,double Gain,bool bMoving)
{
    if(T<.039 || T>.58 || Distance<4.*R)return;
    const FVector A=Across(D),B=D^A;
    FRandomStream Fragments(1735+int32(Seed*5841.));
    double Offset=10.3;
    for(int i=0;i<14;++i)
    {
        // Draw the same sequence whether or not a strip is visible yet.
        const double Key=Fragments.FRand();
        const double Tuft=Fragments.FRand();
        const double Phase=Fragments.FRand();
        Offset+=.67+7.04*Phase;
        const double At=R*Offset;
        const double Life=T-.00147*Offset;
        if(!bMoving && At>=Distance*.967)break;
        const double FadeIn=Ease(.0,.044,Life)*Ease(At,At+4.36*R,Distance);
        const double Power=Gain*FadeIn*Fade(.104+.124*Key,.349+.109*Tuft,Life)*(.602+.376*Tuft);
        if(Power<.001 || Life<=.0 || At>=Distance*.967)
        {
            // Leave empty slots for this fragment until the whole wake ends.
            L.Collapse(4,20);
            for(int k=0;k<2;++k) Light.Collapse(1,1);
            Light.Collapse(8,4);
            for(int k=0;k<6;++k) Light.Collapse(1,1);
            continue;
        }
        const double Phi=(Seed+Tuft)*Tau;
        const double Size=R*(.91+.61*Key+.076*i);
        const double Wobble=Life*5.2;
        const double Reach=FMath::Min(Distance-At,Size*(1.9+4.75*Key));
        const FVector O=D*At-Z*((311.+125.*Phase)*Life*Life)+Plane(A,B,Phi)*Size*(.15+Tuft);
        auto Curl=[&](double q,FVector& P,FVector& W)
        {
            const double a=Phi+q*(1.07+1.573*Key)+Wobble+.169*S(9.*q+Phi);
            const FVector E=Plane(A,B,a);
            const double Span=.43+1.36*Key+.46*Wobble+.37*C(5.42*q-Phi)+.23*S(17.*q+Phi+T*17.);
            P=O+E*Span*Size+D*(q*Reach+Size*.26*S(q*8.+Phi));
            W=(D^E)*Size*(.18+.59*S(q*UE_PI))*(.63+.31*S(16.*q+Key*17.));
        };
        L.Stream(20,4,7.,Power*.181,Key,T,Curl);
        FVector Point,Width;
        Curl(.23+.486*Phase,Point,Width);
        Light.Drop(Point,Normal(D+Width*.063-Z*Life*1.7),.228*Size,.044*Size,Power*1.17,Key);
        Light.Cloud(Point,Size*1.42,2.,Power*(.011+.023*Key),Key,T,4,D,1.51+Tuft);
        const FVector Shear=Plane(A,B,Phi+Life*3.);
        for(int k=0;k<3;++k)
        {
            const double DropSeed=Fr(Key+.723*k);
            const double Drift=(3.1+11.3*DropSeed)*Size;
            const FVector DriftVelocity=Shear*Drift+D*(6.18*Size*(k+1));
            const FVector Droplet=Point+DriftVelocity*Life-Z*(109.*Life*Life);
            Light.Drop(Droplet,DriftVelocity-Z*(1076.*Life),Size*(.149+.069*k),Size*(.014+.017*DropSeed),
                Power*(.478+.821*Key),DropSeed);
        }
    }
}

struct FStrike
{
    FVector Point,Normal,Right,Up,Front,Tangent;
    double Height,FaceOn,Skim;
    bool bTarget;
    FStrike(FVector P,FVector N,FVector D,double R,bool Target)
        :Point(P),Normal(N),Height(R),bTarget(Target)
    {
        // Choose a frame from the incoming trajectory and the contact plane.
        // Overhead shots use the same construction as a front-facing wall.
        const FVector Back=-D;
        const double H=FMath::Abs(N.Z);
        // For steep floor or ceiling shots let both lobes spread around the
        // contact. A tangent-oriented fan would clip an entire half against
        // the surface long before the trajectory is exactly perpendicular.
        const double Incidence=FMath::Abs(Back|N);
        FaceOn=bTarget?1.:FMath::Max(1.-Ease(.48,.91,H),Ease(.422,.921,Incidence));
        // At grazing incidence the compressed footprint sends a brief fan
        // of reflected light sideways without a second pressure pulse.
        Skim=(1.-FaceOn)*Fade(.091,.224,Incidence);
        const FVector Lateral=Back-N*(Back|N);
        Tangent=Lateral.GetSafeNormal(UE_SMALL_NUMBER,Across(N));
        Front=JXTide::Normal(FMath::Lerp(Tangent,N,FaceOn));
        // Keep the tangent continuous as a floor hit approaches vertical.
        Right=H>.65?JXTide::Normal(Tangent^N):JXTide::Normal(Front^Z);
        Up=Right^Front;
    }
    FVector Constrain(FVector P) const
    {
        if(bTarget)return P;
        const double Below=(P-Point)|Normal;
        return P+Normal*FMath::Max(0.,.49-Below);
    }
};

// The transmitted light rides the rear half of the expanding cap. Its broken
// specular edge is farther forward. Their changing separation is visible in VR.
static void Fronts(FSurface& M,const FStrike& Hit,double T,double Gain)
{
    const double F=T*30.;
    if(F>=23.99)return;
    const double R=Hit.Height;
    const double Face=Hit.FaceOn;
    const double Spread=Ease(-.056,.285,T);
    constexpr int Cols=34, Rows=27;
    for(int k=0;k<2;++k)
    {
        for(int j=0;j<=Rows;++j)
        {
            const double V=double(j)/Rows;
            const double y=1.-V*2.;
            for(int i=0;i<=Cols;++i)
            {
                const double U=double(i)/Cols;
                const double x=2.*U-1.;
                const double Fold=S(5.9*x+4.8*y+1.3*k-5.31*T)+.47*C(15.*y-12.*x+T*9.2)+.22*S(31.*x+7.*y);
                const double Rad=FMath::Sqrt(FMath::Max(.0,1.-x*x-y*y));
                const double H=(1.-Face)*(1.72*(.741-V))+Face*(y*1.632);
                const double W=(1.371+.261*Face)*x;
                const double Rim=Sq(W)+Sq(H);
                const double Corrugation=Fold*(.019+.064*Spread)*Ease(.01,.37,Rim);
                double Push=.041+(.22+.38*Spread)*Rad;
                if(k==0)Push*=-.62;
                Push+=Corrugation;
                // Turn the bottom of the cap into a shallow sheet. Smooth
                // positive/negative parts keep a continuous tangent at the bend.
                const double Folded=FMath::Sqrt(H*H+.0037);
                const double Rise=.5*(Folded+H);
                const double Run=.5*(Folded-H);
                const double Air=Ease(.0,.42,H);
                const double Depth=(1.-Face)*(Air*Push+3.62*Run+.034)
                                  +Face*(Hit.bTarget?Push:.05+.753*Push+.263*Rad);
                const double High=FMath::Lerp(.018+Rise,H,Face);
                FVector Pos=Hit.Point+R*(Hit.Right*(W+Corrugation*.28)+Hit.Up*(High+Corrugation*.126)+Hit.Front*Depth);
                Pos=Hit.Constrain(Pos);
                const FVector N=Normal(Hit.Front+Hit.Right*(x+.21*Fold)+Hit.Up*(y-.128*Fold));
                if(i && j)M.Quad(M.P.Num()-Cols-2,Cols+1);
                M.Vertex(Pos,N,U,V,k,Gain,Face,Hit.Skim);
            }
        }
    }
}

static void Footprint(FSurface& M,const FStrike& Hit,double T,double Seed,double Gain)
{
    if(Hit.bTarget || T>.581)return;
    const FVector N=Hit.Normal;
    const FVector A=Hit.Tangent,B=N^A;
    const double R=Hit.Height;
    const double F=T*30.;
    constexpr int Segments=52, Rings=7;
    for(int i=0;i<=Segments;++i)
    {
        const double t=double(i)/Segments,a=Tau*t;
        const FVector E=Plane(A,B,a);
        const double Edge=.11*S(a*5.+Seed*Tau)+.049*C(a*9.+F*.31)+.037*S(a*16.-F*.182);
        for(int j=0;j<=Rings;++j)
        {
            const double q=double(j)/Rings;
            const double Rad=q*(1.11+Edge+.64*Ease(.0,.25,T));
            const double Lift=.46+R*(.013+.015*Sq(S(3.*a+q*8.-T*16.)))*Sq(S(q*UE_PI));
            if(i && j)M.Quad(M.P.Num()-Rings-2,Rings+1);
            M.Vertex(Hit.Point+E*Rad*R+N*Lift,Normal(N+E*(.12*C(q*14.-F))),t,q,
                4.,Gain*(1.-.86*Hit.FaceOn)*Fade(.17,.54,T),Seed,T);
        }
    }
}

// A crown grows out of a wet footprint, folds, and finally opens into
// independent filaments. Gravity always acts along world -Z.
static void Crown(FSurface& L,FSurface& Light,const FStrike& Hit,double T,double Gain,double Seed)
{
    const double F=T*30.,R=Hit.Height;
    const FVector N=Hit.Normal;
    const FVector A=Hit.Tangent,B=N^A;
    const FVector O=Hit.Point+N*(.54+.018*R);
    const double Face=Hit.FaceOn;
    const double Strength=Gain*(Hit.bTarget?.93:1.);
    const double Blow=Bell((F-1.2)/1.72);
    const double Skim=Hit.Skim*Bell(F/1.09);
    const double Spread=Ease(-.076,.31,T);
    const double FadeOut=Fade(.201,.674,T);
    const double Scale=1.-.375*Face;
    if(T<.55)
    {
        for(int k=0;k<15;++k)
        {
            const double Phase=Fr(.61803*k+Seed);
            const double Angle=k*2.39996+Seed*Tau;
            const double Size=R*(.42+.71*Phase);
            const double Power=Strength*Fade(.177+.062*Phase,.411+.113*Phase,T)*Ease(.007,.109,T);
            auto Jet=[&](double U,FVector& P,FVector& W)
            {
                const double a=Angle+(.141+.34*Phase)*S(5.*U+Phase)+.331*U+.087*S(12.*U+T*13.);
                const FVector E=Plane(A,B,a);
                const double Extent=Spread*(.26+.78*U);
                const double Width=(.341+.531*Phase)*(.31+Extent)*(.213+.736*U)+.072*S(9.*U+Phase*9.+4.*T);
                const double Speed=(.62+.713*Fr(k*.72+Seed));
                const double Lift=Scale*Speed*(.11+.862*Extent)*(.142+.86*U);
                const double Pull=FMath::Min(490.*Sq(T),R*.956)*U*.39;
                P=Hit.Constrain(O+(E*Width+N*Lift)*Size-Z*Pull+E*(.077*R*S(16.*U+Seed*3.)));
                const double Thickness=(.039+.13*Sq(S(U*UE_PI)))*(.61+.33*Phase+.23*C(a*8.+T*11.+U*12.));
                W=Normal((N^E)+N*(.16+.31*S(a+5.*U)))*Size*Thickness*1.92;
            };
            L.Stream(19,3,5.,Power*.201,Phase,T,Jet);
        }
    }
    // Highlights are short and sparse. Their changing parallax gives the
    // spray a front, a back, and a deliberately hollow centre after the flash.
    FRandomStream Dice(1505+int32(Seed*3511.));
    if(T<.73)
    {
        for(int i=0;i<102;++i)
        {
            const double q=Fr(i*.4287+Seed);
            const double Angle=i*2.39996+Seed*Tau+.381*S(i*23.+Seed);
            const FVector E=Plane(A,B,Angle);
            const double Delay=Dice.FRandRange(-.024f,.049f);
            const double t=FMath::Max(0.,T-Delay);
            const double Speed=Dice.FRandRange(.95f,3.47f);
            const double Height=Dice.FRandRange(.67f,4.52f)*Scale;
            const double Life=Dice.FRandRange(.228f,.73f);
            const double Drag=1.32+.64*q;
            const double Motion=(1.-FMath::Exp(-t*Drag))/Drag;
            const FVector Velocity=R*(N*Height+E*Speed);
            const double Gravity=490.*t*t;
            const FVector Pos=O+Velocity*Motion+E*(.13*q*R)-Z*Gravity;
            const FVector Dir=Velocity*FMath::Exp(-t*Drag)-Z*(980.*t);
            const double Over=(Pos-Hit.Point)|N;
            const double Weight=Strength*Ease(.0,.035,t)*Fade(Life*.41,Life,t)*
                      (Hit.bTarget?1.:Ease(.0,R*.057,Over))*(.21+.79*Sq(C(q*12.6+t*16.)));
            const double Width=R*(.00177+.00553*Sq(q));
            Light.Drop(Pos,Dir,Width*(2.1+4.7*Fade(.084,.37,t)),Width,Weight*.316,q);
            if(i%7==0)
            {
                if(Weight<=.03)
                {
                    L.Collapse(2,7);
                    continue;
                }
                auto Curl=[&](double U,FVector& P,FVector& W)
                {
                    const double Age=FMath::Max(.0,t-.062*(1.-U));
                    const double Move=(1.-FMath::Exp(-Age*Drag))/Drag;
                    P=Hit.Constrain(O+Velocity*Move+E*(.13*q*R)-Z*(490.*Age*Age)+
                        (N^E)*R*.021*S(4.*U+Angle)*S(U*UE_PI));
                    W=(N^E)*R*(.003+.016*S(U*UE_PI));
                };
                L.Stream(7,2,5.,Weight*.541,q,T,Curl);
            }
        }
    }
    const double Vapor=Strength*Fade(.171,.727,T);
    if(Vapor>.0001)
    {
        const double Mist=R*(.405+.439*Spread);
        Light.Cloud(O+N*(R*.181),Mist,2.,Vapor*(.021+.049*Blow),Seed,T,7,N,.481);
        for(int i=0;i<6;++i)
        {
            const double Key=Fr(.416*i+Seed);
            const FVector E=Plane(A,B,Seed*Tau+i*2.39996);
            const double Reach=(.11+.62*Spread)*(.69+.42*Key);
            const FVector P=O+R*(E*Reach+N*(.093+.156*Key));
            Light.Cloud(P,Mist*(.46+.36*Key),2.,Vapor*(.014+.035*Blow),Key,T,5,N,.49+Key*.17);
        }
    }
    if(T<.24)
    {
        const double Pulse=Strength*((.21+.62*Face+.93*Skim)*Bell(F/.531)+1.053*Blow+.077*Bell(F/2.96));
        Light.Cloud(O+N*R*.041,R*(.126+.043*Face),3.,Pulse*(.131+Face*.596+.096*Skim)*Fade(1.01,2.98,F),Seed,T,7);
        Light.Cloud(O+N*R*.047,R*.667,2.,Pulse*(.065-.025*Face+.020*Skim),Seed,T,7);
        if(Face<.999)
        {
            // The first sheet of the grazing hit runs across the floor.
            const double Flash=Strength*(1.-Face)*Bell(F/.78);
            Light.Cloud(O+N*R*.044,R*.115,2.,Flash*.157,Seed,T,6,Hit.Right,6.38);
        }
        if(Skim>.007)
        {
            Light.Cloud(O+N*R*.072,R*.131,2.,Skim*.316*Strength,Seed,T,6,Hit.Right,7.14);
            Light.Cloud(O+N*R*.235,R*.188,2.,Skim*.081*Strength,Seed,T,6,N,2.53);
        }
        for(int i=0;i<22;++i)
        {
            const double Key=Fr(i*.7932+Seed);
            const FVector E=Plane(A,B,i*2.39996+Tau*Seed);
            const FVector Ray=Normal(E*(.44+.58*Key)+N*Fr(.641*i+Seed*.19)*1.23);
            const double Len=R*(.24+.69*Key)*(.63+.49*Spread);
            const double Width=R*(.047+.062*Fr(Key*18.));
            Light.Cloud(O+Ray*(Len*.44),Width,2.,.038*Pulse*FadeOut,Key,T,4,Ray,.51*Len/Width);
        }
    }
}
} // namespace JXWater
