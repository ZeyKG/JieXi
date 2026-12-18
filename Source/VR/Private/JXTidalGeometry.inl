#include "JXWaterSurface.h"

namespace JXTide
{

// The initial flash falls at f57. Four successive twelve-frame peaks at
// f70/82/94/106 define the resting cycle. Hand phase is deterministic.
static double CrestAge(double T,double Gather,double Sign,int Cycle)
{
    const double Offset=(Sign>0?.077:0.)+Fr(Cycle*.618)*.021+(Cycle==1?.124:0.);
    return FMath::Max(0.,T-Gather)+Offset;
}

// A narrow undercurrent, then two broad crests passing behind and in
// front of the hand. The moving tips guide the incoming droplets. Use the
// same hand-local path at both refill speeds and tighten it for rapid shots.
static void GatherWater(FSurface& M,FSurface& L,const FVector& Pole,const FVector& A,const FVector& B,
    double R,double T,double Sign,double Gain,bool bQuick)
{
    const double Flash=Bell((T-.774)/.099);
    const double Lead=Ease(.0,.085,T)*Fade(.634,.751,T);
    const double Spin=Ease(.14,.391,T)*Fade(.811,1.,T);
    const double Lift=Ease(.079,.389,T)*Fade(.657,1.,T);
    const double Extent=(bQuick?.415:.846)*Lift;
    auto Around=[&](double Angle){return Plane(A*-Sign,B,Angle);};
    if(Lead>.0001)
    {
        // Braided tails trace the first small, fast curl into the palm.
        for(int I=0;I<3;++I)
        {
            const double Key=I*.341;
            const double Base=2.238-Ease(.052,.477,T)*2.47-.34*T-Key*.263-(I==2?2.921:0.);
            const double Light=Gain*Lead*(I==2?Ease(.21,.46,T)*.719:1.);
            auto Inward=[&](double U,FVector& P,FVector& W)
            {
                const double Angle=Base+U*(.394+T*.47)+.048*S(11.*U+Key);
                const FVector D=Around(Angle),Side=Around(Angle+UE_HALF_PI);
                const double Dist=.082+Key*.19+.31*T+U*(.451+.341*T);
                const double Depth=.124+.61*Ease(.0,.57,U)+.177*S(U*3.91+Key*1.31);
                P=(D*Dist+Pole*Depth)*R;
                W=Plane(Side,Pole,4.*U+Key)*R*(.021+.065*U)*(.68+.51*S(10.*U+Key*4.));
            };
            M.Stream(15,3,11.,Light*2.21,Key,T,Inward);
            for(int J=0;J<13;++J)
            {
                const double K=Fr(J*.754877+Key),V=Fr(K-3.7*T);
                FVector At,W,Next,Temp;
                Inward(V,At,W);Inward(V+.011,Next,Temp);
                L.Drop(At+W*(K*1.31-.59),Next-At,R*(.052+.191*K),R*(.0033+.0067*K),
                       Light*(.39+1.87*K)*S(UE_PI*V),K);
            }
        }
    }
    // Widening crests catch light first on their outer edges. Aerated
    // patches only become visible near the short compression flash.
    if(Spin>.0001)
    {
        for(int I=0;I<6;++I)
        {
            const double K=Fr(.61803399*I),Side=I%2?1.:-1.;
            const double Start=(I%2?-.66:2.02)+.176*I+T*(3.92+.31*K)-1.197;
            const double Light=Gain*Spin*(I<2?1.26:(I<4?.67:.417));
            auto Fold=[&](double U,FVector& P,FVector& W)
            {
                const double Q=Start+(.97+.74*K)*U;
                const double Twist=.161*S(4.7*Q-.54*I-7.*T)+.087*S(14.*Q-5.8*T+I)+.031*S(33.*Q+T*11.);
                const FVector Out=Around(Q);
                const double Tilt=Side*(.563*S(.971*Q+I+T*3.47)+.51*Twist);
                const double Rad=.993+Extent*(.83+.36*K)+.18*Twist+.093*S(Q*3.68+I);
                P=Plane(Out,Pole,Tilt)*R*Rad;
                W=Plane(Pole,Out,.74+1.04*Twist+.77*S(3.11*Q+I))*
                  R*(.194+.149*K+.099*Flash)*(.613+.37*S(UE_PI*U)+.31*Twist);
            };
            M.Stream(29,5,11.,Light*(1.06+.36*Flash),K,T,Fold);
            for(int J=0;J<16;++J)
            {
                const double Q=Fr(J*.61803399+K),V=Fr(.671*J+.49*K+T*1.76);
                FVector At,W,Next,Temp;
                Fold(V,At,W);Fold(V+.01,Next,Temp);
                const double Glint=S(UE_PI*V)*Light;
                L.Drop(At+W*(2.33*Q-.91),Next-At,R*(.027+.183*Q),R*(.0028+.0077*Q),Glint*(.23+.974*Q),Q);
                if(J%3==0)
                    L.Cloud(At+W*.161,R*(.132+.21*Q),2.,Glint*Flash*(.222+.564*Q),Q,T,5,Normal(Next-At),1.74);
            }
        }
    }
    // A single, short radial flash. The centre stays pinned to the palm.
    L.Cloud(FVector::ZeroVector,R*1.148,12.,Gain*Ease(0.,.19,T)*Fade(.726,.938,T),.1,T,14);
    if(T>.62)
    {
        for(int I=0;I<62;++I)
        {
            const double K=Fr(I*.7548777),J=Fr(I*.382966);
            const double Rip=Fr(1.917*I+.49*C(2.63*I));
            const double Angle=I*2.399963+.573*S(I*3.17)+.28*C(2.318*I);
            const FVector D=Around(Angle),W=Around(Angle+UE_HALF_PI);
            const double F=Sat((T-.693-Rip*.091)*(2.71+1.48*K));
            // Distribute the initial impulse on a sphere centred on the
            // palm. Off-axis views must not reveal a second, displaced core.
            const double Depth=.949*(Fr(I*.439817+.23*C(I*2.357))*2.-1.);
            const FVector Ray=D*FMath::Sqrt(1.-Sq(Depth))+Pole*Depth;
            const double Range=.047+1.31*F+F*F*(.51+.827*Rip);
            const FVector At=R*Range*(Ray+W*(.174*(J-.5)));
            const double Light=Gain*Ease(.674,.782+.041*Rip,T)*Fade(.843+.055*K,.996,T);
            const FVector Velocity=Normal(Ray+W*(K-.49)*.31);
            const double Size=.0052+.016*J;
            L.Drop(At,Velocity,R*(.068+.194*K)*(.66+.583*Rip),R*Size,Light*(.971+1.86*K),J,13.);
            if(I%3==0)
                L.Drop(At+R*W*Size*2.12,Velocity+W*.071,R*(.027+.076*Rip),R*Size*.63,Light*.87,Rip);
        }
    }
}

// A pair of opposite flowing caps. The coordinate along each meridian follows
// a different breaker, with lips lifting off the fist near the equator.
static void Palm(FSurface& M,FSurface& L,double T,double Gather,double Sign,double Strength,int Cycle)
{
    const double Intro=Sat(T/Gather);
    M.bHoldLayout=L.bHoldLayout=Intro>=1.;
    const double Age=CrestAge(T,Gather,Sign,Cycle);
    const double Q=Ease(.0,.59,Intro);
    const double Hold=Ease(.881,1.,Intro);
    const double Burst=Bell((Intro-.774)/.108);
    const double Surge=Bell((Fr(Age/.4+.5)-.5)*4.1);
    const double Phase=Age*3.17+Intro*2.75+Sign*.9+Cycle*.53;
    const double R=16.25*(.83+.17*Q);
    const double Power=Strength*Hold*(.79+.24*Surge+.084*C(Age*7.85));
    const FVector Pole=Normal(FVector(-.698,-Sign*.50,-.523));
    const FVector A=Normal(Y-Pole*Pole.Y),B=Pole^A;
    if(Hold>0.)
    {
#if WITH_JX_PICO_ROOM_SCENE
        // sin(a+b) and cos(a+b). Longitude is constant for the two palm meshes.
        // Keep the original end sample, including the UV seam, for both hands.
        struct FWave
        {
            double X=1.,Y=0.;
            FWave()=default;
            explicit FWave(double Angle):X(C(Angle)),Y(S(Angle)){}
            double Sine(const FWave& Offset) const {return Y*Offset.X+X*Offset.Y;}
            double Cosine(const FWave& Offset) const {return X*Offset.X-Y*Offset.Y;}
        };
        struct FRingWaves
        {
            FWave Base[53],Five[53],Eleven[53],Six[53],Thirteen[53];
            explicit FRingWaves(int Steps)
            {
                for(int I=0;I<=Steps;++I)
                {
                    const double Angle=Tau*(double(I)/Steps);
                    Base[I]=FWave(Angle);
                    Five[I]=FWave(Angle*5.);
                    Eleven[I]=FWave(Angle*11.);
                    Six[I]=FWave(Angle*6.);
                    Thirteen[I]=FWave(Angle*13.);
                }
            }
        };
        static const FRingWaves Rings[]={FRingWaves(52),FRingWaves(32)};
#endif
        for(int K=1;K>=0;--K)
        {
            const double Side=K?-1.:1.;
            const int N=K?32:52, Rows=K?9:15;
            for(int J=0;J<=Rows;++J)
            {
                const double F=double(J)/Rows;
                const double Arc=F*(K?2.08:2.13);
#if WITH_JX_PICO_ROOM_SCENE
                const FRingWaves& Ring=Rings[K];
                const double Shift=Sign*(.32*Phase+.17*S(4.*F+Age*3.))+K*1.6;
                const FWave Turn(Shift),TipA(Shift*5.+Age*5.2+2.*F),TipB(Shift*11.-Age*4.8+7.*F);
                const FWave CurlA(6.*Shift-Phase*2.+F*7.),CurlB(13.*Shift+T*7.-F*12.);
#endif
                for(int I=0;I<=N;++I)
                {
                    const double V=double(I)/N;
#if WITH_JX_PICO_ROOM_SCENE
                    const FVector D=A*Ring.Base[I].Cosine(Turn)+B*Ring.Base[I].Sine(Turn);
                    const double Tip=Ring.Five[I].Sine(TipA)+.57*Ring.Eleven[I].Sine(TipB);
                    const double Curl=.071*Ring.Six[I].Sine(CurlA)+.04*Ring.Thirteen[I].Sine(CurlB);
#else
                    const double Angle=Tau*V+Sign*(.32*Phase+.17*S(4.*F+Age*3.))+K*1.6;
                    const FVector D=Plane(A,B,Angle);
                    const double Tip=S(Angle*5.+Age*5.2+2.*F)+.57*S(Angle*11.-Age*4.8+7.*F);
                    const double Curl=.071*S(6.*Angle-Phase*2.+F*7.)+.04*S(13.*Angle+T*7.-F*12.);
#endif
                    const double Crest=Bell((F-.54-.038*Tip)/.31);
                    const double Lift=Surge*(.076+.053*Tip)*Crest;
                    const double Phi=Arc+F*Curl;
                    const FVector N0=D*S(Phi)+Side*Pole*C(Phi);
                    const double Radius=R*(.786+.21*F+.082*F*Tip+Lift+.063*Burst);
                    const FVector P=N0*Radius+D*(.46*Tip*F);
                    const double Flux=Power*(K?.81:1.04)*Fade(.59,.95,F);
                    if(I && J)M.Quad(M.P.Num()-N-2,N+1);
                    M.Vertex(P,Normal(N0+D*(Tip*.13)),F,V,0.,Flux,K*.351+Sign*.044,K?1.:0.);
                }
            }
        }
    }

    // After the first pulse, the surface folds continue to circle the forearm.
    for(int I=0;I<10;++I)
    {
        const double F=Fr(.61803399*I),Phi=I*2.39996+Phase*Sign;
        const double Start=Phi+Sign*(Intro-1.)*3.9;
        const FQuat Tilt(Plane(X,Y,I*3.7),(.36+F*.83)*S(Phi*.37+I)+.14);
        const double Gain=Hold*(.23+.19*S(Phase+I*3.8))*(I<4?1.15:.65);
        auto Sweep=[&](double U,FVector& P,FVector& W)
        {
            const double Angle=Start+U*(1.02+.92*F);
            const double E=5.*Angle-Phase*2.24+I;
            const double Ripple=.5*S(E)+.23*C(E*2.8+Phi)+.19*S(E*4.53+3.6);
            const FVector D=Plane(X,Y,Angle);
            const double Radius=R*(.91+.212*F+.057*Ripple+.46*(1.-Hold)+.085*Burst);
            P=Tilt.RotateVector(D*Radius+Z*(2.67*S(E*.63)+.63*Ripple+1.73*C(Phi)));
            const double Width=R*(.063+.109*F+.16*(1.-Hold))*(.16+.88*S(U*UE_PI))*(1.+.32*Ripple);
            W=Tilt.RotateVector(Plane(Z,D,E*.76+Ripple*.8)*Width);
        };
        M.Stream(25,4,1.,Strength*Gain,F,Age,Sweep);
    }
    if(Intro<1.)GatherWater(M,L,Pole,A,B,R,Intro,Sign,Strength,Gather<.4);
    if(Power>.0001)
    {
        // Narrow currents branch from the palm and disperse into the outer
        // foam. Their paths twist independently across the front and back.
        // The pole is fixed in the forearm frame, never aligned to the viewer.
        for(int I=0;I<19;++I)
        {
            const double K=Fr(.61803399*I+.318);
            const double A0=I*2.39996+.212*Sign*Phase;
            const double E=Age*(5.+K*2.66)+I*7.21;
            const double Q0=Fr(Age/.4+.14*C(I*6.98)+.29*K);
            const double Crest=Bell((Q0-.51)/.247);
            const double Reach=.827+.46*K+.113*S(E)+.14*Surge;
            const double Bright=.404+.56*Crest+.189*Surge+.249*Burst;
            const double Side=I%5==4?-1.:1.;
            auto Branch=[&](double U,FVector& Pos,FVector& W)
            {
                const double F=U*Reach;
                const double Wobble=S(5.1*F-E)+.26*C(11.1*F+1.37*E)+.12*S(16.9*F-2.13*E);
                const double A1=A0+Sign*(.067*Wobble+.061*F+.152*S(E*.418));
                const FVector Across0=Plane(A,B,A1),Tangent=Plane(A,B,A1+UE_HALF_PI);
                const double Arc=.026+F+.032*S(E+3.9*U);
                const FVector D=Plane(Pole*Side,Across0,Arc);
                const double Thick=.81+.178*F+.034*Wobble+.034*Surge;
                Pos=D*(R*Thick)+Tangent*(R*.009*C(E+F*13.));
                const double Width=(.024+.066*U)*(.77+.37*K)*(.75+.27*C(F*27.-E));
                W=Plane(Tangent,D,.42*S(E+F*8.))*R*Width;
            };
            M.Stream(23,4,9.,Power*Bright*(.51+.63*K),K,Q0,Branch);
        }
        // Freshly torn jets start in the wet surface and curl out into open air.
        for(int I=0;I<32;++I)
        {
            const double P=Fr(I*.7548777);
            const double V=Fr(Age*(1.31+P*.87)+I*.381966);
            const double Angle=I*2.39996+.21*Phase;
            const double Visibility=Power*Ease(0.,.22,V)*Fade(.55,1.,V);
            const double Rake=.74*S(I*4.73)+.31*C(Phase*2.26+I);
            auto Tear=[&](double U,FVector& Pos,FVector& W)
            {
                const double Rho=V*(.52+.48*U);
                const double Curl=Angle+Sign*(.24*U+.13*Rho+.04*S(U*13.+I+6.*Age));
                const FVector D=Plane(A,B,Curl),Tangent=Plane(A,B,Curl+UE_HALF_PI);
                const double Arc=.35+.72*U+V+Rake*.89;
                const FVector N=Plane(Pole,D,Arc);
                Pos=N*(R*(.79+.075*P+(.34+.264*P)*Rho+.053*S(U*8.+I*.56)+.088*Surge));
                W=Plane(Tangent,Plane(Pole,D,Arc+UE_HALF_PI),U*2.+Angle+Age*4.)*
                    (R*(.045+.094*P)*(.31+.75*U)*(.76+.31*S(19.*U+I)));
            };
            M.Stream(10,3,2.,Visibility*(.396+.619*P),P,V,Tear);
            FVector Head,W;
            Tear(.91,Head,W);
            if(I%2==0)L.Cloud(Head,R*(.115+.16*P),2.,Visibility*(.213+.53*Surge),P,V,4);
        }
        for(int I=0;I<121;++I)
        {
            const double H=Fr(I*.754877666),V=Fr(Age*(1.71+H)+I*.26795);
            const double K=I*2.39996+.17*Phase;
            const FVector D=Plane(A,B,K);
            const FVector N=Normal(D+Pole*(Fr(.618*I)*2.38-1.19));
            const FVector Vel=N+Plane(A,B,K+UE_HALF_PI)*(.31+H*.68);
            const FVector P=N*R*.82+Vel*R*V*(.28+.74*H)-X*(V*V*2.95);
            const double Visibility=Power*Ease(0.,.17,V)*Fade(.32,1.,V);
            L.Drop(P,Vel,R*(.012+.049*H),R*(.0027+.0067*H),Visibility*(.268+.46*Surge),H);
        }
    }
    // The exterior of this scattering volume encloses the entire clenched hand.
    // The specular point is computed from its chord, centred at the palm.
    const double Core=Strength*Ease(.731,.977,Intro)*(.89+.09*C(Age*17.)+.144*Surge+Burst*.97);
    L.Cloud(FVector::ZeroVector,R*1.148,0.,Core,.52+.313*Sign,2.*Fr(Age*.5),16);
    // Bubbles shed irregular foam clusters in little knots between separate
    // tendrils. The advancing front travels one meridian in twelve frames.
    for(int I=0;I<13 && Power>.0;++I)
    {
        const double A0=I*2.39996+.212*Sign*Phase;
        const double K=Fr(I*.618);
        const double F=Fr(Age/.4+.51+.083*C(3.*A0)+K*.083);
        const double Pulse=Power*Ease(.12,.41,F)*Fade(.593,.947,F);
        const FVector D=Plane(A,B,A0),Side=Plane(A,B,A0+UE_HALF_PI);
        const double Arc=.29+F*1.39;
        const FVector V=Plane(Pole,D,Arc);
        const FVector At=V*(R*(.822+.341*F+.053*C(A0*3.+Age*8.)));
        // A plume follows each spoke. Its foot is tenuous, the rolling
        // tip is brightest, then curls sideways and evaporates.
        const FVector Out=Normal(Plane(Pole,D,Arc+UE_HALF_PI)+V*.39);
        L.Cloud(At,R*(.104+.127*K),2.,Pulse*(.51+.64*K),K,F,5,Out,1.29);
        L.Cloud(At+Side*(.116*R)-Out*(.061*R),R*(.079+.111*K),2.,Pulse*.56,K+.21,F,4,Side,1.17);
        L.Cloud(At-Out*(.19*R),R*(.077+.139*K),2.,Pulse*.292,K+.397,F,4,Out,1.67);
        for(int J=0;J<4;++J)
        {
            const double Q0=Fr(.34*J+K);
            const FVector W=D*(Q0-.5)+Side*(Fr(Q0*5.3)-.5)+V*.13;
            L.Drop(At+W*R*.42,V+W,R*(.018+.023*K),R*.0052,Pulse*.66,Q0);
        }
    }
    L.Cloud(FVector::ZeroVector,R*1.58,6.,Core*.876,.24,Age,9);
}

} // namespace JXTide
