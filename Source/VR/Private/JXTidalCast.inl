namespace JXTide
{
// A spreading bow wave, fed by fluid drawn off the departing palm. The tip
// follows the swept centre. The displaced wake keeps moving after a short hit.
static void Cast(FSurface& M,FSurface& L,FVector Lip,FVector Head,FVector Course,
    double T,double SinceTouch,bool bFlying,double Phase,double Gain,FVector ContactNormal)
{
    const FVector Right=Across(Course),Up=Course^Right;
    const double D=FVector::Distance(Head,Lip);
    const double Time=FMath::Min(.49,T);
    const double Loose=Fade(.053,.161,Time)*(.113+.887*Fade(.009,.043,Time));
    const double Size=FMath::Sqrt(191.+Sq(.314*D))*(1.+.064*S(T*12.));
    if(Loose>.001)
    {
        // The foam front is a collapsing annulus with a thick broken upper lip.
        const double Q=1.-FMath::Exp(-Time*15.);
        const double Width=21.1+30.7*Q;
        const FVector Center=Lip+Course*(4.1+36.*Q)+Up*(2.7*Q);
        const int N=78,Steps=13;
        for(int I=0;I<=N;++I)
        {
            const double V=double(I)/N;
            const double A=V*Tau+.35*Time+Phase;
            const FVector Dir=Plane(Right,Up,A);
            const double F=.088*S(A*4.+T*9.)+.069*S(A*7.-17.*T)+.036*C(A*15.+T*26.);
            for(int J=0;J<=Steps;++J)
            {
                const double U=double(J)/Steps;
                const double R=Width*(.095+1.11*U+F*U)*(1.+.16*FMath::Max(0.,Dir|Up));
                const FVector P=Center+Dir*R+Course*(Width*(.23*C(3.92*U+.37*F)+.089*S(A*5.+U*6.+2.*Q)));
                if(I && J)M.Quad(M.P.Num()-Steps-2,Steps+1);
                M.Vertex(P,Normal(Dir*(U-.56)*3.-Course),U,V,4.,Gain*Loose*(.48+.23*(Dir|Up)),Phase,FMath::Max(0.,Time-.013));
            }
        }
        for(int I=0;I<53;++I)
        {
            const double P=Fr(I*.61803),A=I*2.39996+Phase+.114*S(I*16.8);
            const FVector V=Plane(Right,Up,A)*(.59+1.07*P)+Course*(.84+.47*S(A));
            const double Offset=4.1+13.1*Fr(I*.39277+P*.23);
            const FVector Pos=Center+V*Time*118.+Plane(Right,Up,A)*Offset-Z*Time*Time*151.;
            L.Drop(Pos,V-Z*(Time*1.5),.32+.91*P,.031+.061*P,Loose*Ease(.002,.043,Time)*.41,P);
        }
    }
    const double Instant=Fade(.007,.086,T-SinceTouch);
    const double Wet=(bFlying?1.:Fade(-.026,.149,SinceTouch)*(.29+.71*Instant))*Ease(.0,23.,D)*Gain;
    if(Wet<.001)return;
    const FVector WakeDir=Normal(Head-Lip);
    const FVector U=Across(WakeDir),V=WakeDir^U;
    const double Shed=bFlying?0.:Ease(0.,.34,SinceTouch);
    // From the trailing foot to a low curling wave. Each section widens
    // continuously, the upper lip runs ahead, then folds over and sheds foam.
    const double Tail=D*(1.-.88*Shed);
    const double Lead=bFlying?1.:Fade(-.069,.014+.09*Instant,SinceTouch);
    const double Stamp=Phase*Tau;
    // As the launch ring sheds, a second, very thin lip breaks away above
    // the main wave. Its shape evolves independently from the submerged foot.
    const double Lobe=Ease(.009,.04,Time)*Fade(.185,.248,Time)*Lead;
    if(Lobe>.0001)
    {
        const double Along=FMath::Min(.69*D,96.+.413*D);
        const double Extent=Along+40.;
        const double ArcTime=FMath::Clamp(Time*30.-1.,0.,5.);
        const FVector Center=Lip+WakeDir*Along;
        constexpr int Sides=46,Heights=14;
        for(int J=0;J<=Heights;++J)
        {
            const double B=double(J)/Heights;
            for(int I=0;I<=Sides;++I)
            {
                const double A=double(I)/Sides,X0=A-.5;
                const double Turbulence=S(X0*16.+T*13.-B*5.)+.37*C(33.*X0+T*21.+B*8.+Stamp);
                const double Cap=1.068-.49*Sq(X0);
                const double Back=.172*Sq(X0*2.)+.037*Turbulence+.073*B*B;
                const double Lift=B*(.396+.018*Turbulence)+.012*S(X0*21.+B*4.+Stamp);
                const FVector Pos=Center+Extent*(U*X0*Cap+V*Lift-WakeDir*Back);
                const FVector Norm=Normal(-WakeDir-U*X0*.68+V*(B*.53-.23+.1*Turbulence));
                if(I && J)M.Quad(M.P.Num()-Sides-2,Sides+1);
                M.Vertex(Pos,Norm,A,1.-B,10.,Wet*Lobe,Phase,ArcTime);
            }
        }
    }
    const int N=72,Rows=31;
    auto Front=[&](double A,double Q,FVector& Pos,FVector& Norm)
    {
        const double T0=Time*12.+Stamp;
        const double Curl=Ease(.61,.984,Q);
        const double Slope=S(A*5.7+Q*3.1-T0)+.38*C(A*13.7-Q*5.7+T0*1.5)+.15*S(A*31.5+Q*9.1+T0*.9);
        const double Offset=(1.-Q)*Tail;
        const double Veer=.23*S(6.01*Q+T0)+.081*S(13.*Q-2.*T0+4.*A);
        const double Near=S(UE_PI*Q);
        const double Pool=FMath::Min(.31*Size,8.5+.085*D)*Near*(.93+.21*Slope);
        const double Foot=Fade(.058,.507,Q)*(1.-Shed);
        const double Skirt=Foot*(11.7+FMath::Min(.107*Q*D,51.))*(1.+.113*Slope);
        const double Sink=(12.4+FMath::Min(.021*D,46.))*Fade(.045,.319,Q)*(1.-Shed);
        const double R=(FMath::Lerp(11.3,Size,Q)+Pool+Skirt)*(1.+.23*Shed);
        const double Rise=Bell((Q-.827-.013*Slope)/.166);
        const double Arc=.186*Rise-.079-.104*A*A+.051*Slope*(.69+.36*Rise)-.052*Curl-.029*Near;
        const double Crest=(.077*C(Q*7.2+A*4.1-T0)+.22*Sq(Curl))*(1.-Sq(A));
        const double Sweep=R*(.34*A*A+.032*S(A*13.+T0)+.035+Crest)*(1.-.65*Foot);
        Pos=Head-WakeDir*(Offset+Sweep)+U*(R*(A*(1.+.058*Slope+.034*C(13.*Q+T0))+.43*Veer*Near))+V*(R*Arc-Sink*(.871+.29*A*A+.067*Slope));
        Norm=Normal(V*(1.-Curl*1.14)+U*(.44*A+.061*Slope)+WakeDir*(.27*Q+1.12*Curl));
    };
    for(int I=0;I<=N;++I)
    {
        const double F=double(I)/N,A=F*2.-1.;
        for(int J=0;J<=Rows;++J)
        {
            const double Q=double(J)/Rows;
            FVector Pt,Norm;
            Front(A,Q,Pt,Norm);
            double FadeLip=1.-(1.-Lead)*Ease(.217,.695,Q);
            if(!ContactNormal.IsNearlyZero())
            {
                // Wet the receiving surface instead of cutting a hard seam
                // through the wake where its outer flanks meet the floor.
                const double Distance=(Pt-Head)|ContactNormal;
                const double Depth=.016*Size+.38;
                const double Level=.5*(Distance+FMath::Sqrt(Sq(Distance)+4.*Sq(Depth)));
                Pt+=ContactNormal*(Level-Distance);
                FadeLip*=Ease(-.22*Size,.031*Size,Distance);
            }
            if(I && J)M.Quad(M.P.Num()-Rows-2,Rows+1);
            M.Vertex(Pt,Norm,Q,F,3.,Wet*FadeLip,Phase,T);
        }
    }
    // Several parallel whitecaps break at different times, revealing the
    // darker transmitted light between the individual frothing crests.
    for(int I=0;I<8;++I)
    {
        const double P=Fr(I*.61803),A0=I*2.39996+Stamp;
        const double Shift=I%2==0?-.27:.27;
        const double Advance=.826-.34*P*P+.04*S(.71*I+11.*Time);
        const double R=Size*(.067+.071*P);
        auto Roll=[&](double F,FVector& Pos,FVector& W)
        {
            const double E=F*6.9+A0+Time*16.;
            const double A=(F-.5)*(1.14+.17*C(A0))+Shift;
            const double Ripple=S(E)+.45*C(E*2.7)+.18*S(E*5.6);
            FVector N0;
            Front(A,Advance+.049*Ripple,Pos,N0);
            Pos+=N0*(R*(.22+.46*Ripple+.19*S(E*4.)));
            W=Plane(N0,WakeDir,.27+.43*S(E*1.7))*(R*(.54+.38*S(F*UE_PI)+.17*S(E*4.)));
        };
        M.Stream(26,5,8.,Wet*Lead*(.399+.348*P),P,T,Roll);
        for(int J=0;J<4;++J)
        {
            FVector At,W;
            Roll(.176+.219*J+.043*C(A0+2.*J),At,W);
            L.Cloud(At,R*(.93+.44*C(J*2.53+I)),2.,Wet*Lead*(.32+.26*P),P+.23*J,T,4);
        }
    }
    // Long, broken streaks pulled down the flanks, outside the main crest.
    for(int I=0;I<8;++I)
    {
        const double K=Fr(I*.61803),Side=(I%2?1.:-1.);
        auto Rill=[&](double F,FVector& Pos,FVector& W)
        {
            const double T0=Stamp+I*3.11+Time*12.;
            const double R=.35*S(F*7.+T0)+.25*C(F*19.-T0)+.13*S(F*41.+2.*T0);
            const double Q=.026+K*.123+F*(.53+.26*K);
            const double A=Side*(.697+.19*K-.17*F+.106*R);
            FVector N0;
            Front(A,Q,Pos,N0);
            const double Width=(6.2+Size*Q*.071)*(.57+.55*S(UE_PI*F)+.49*R);
            Pos+=N0*(Width*(.42+.89*R));
            W=Normal(U+N0*R)*Width;
        };
        M.Stream(18,4,8.,Wet*(.183+.163*K),K,T,Rill);
    }
    for(int I=0;I<76;++I)
    {
        const double F=Fr(I*.618033+Time*2.7),Q=Fr(I*.2683);
        const double A=(Fr(I*.754877+Stamp)-.5)*1.69;
        FVector Pt,N0;
        Front(A,.94-F*.61,Pt,N0);
        const FVector Drift=U*A+V*(.21+Q);
        const FVector Pos=Pt+Drift*Size*(.059+.41*F)*(1.27-F)+V*Size*(.29*F-.24*F*F);
        const double Weight=.081+.138*Fr(.3281*I);
        L.Drop(Pos,WakeDir-Drift*(Q*.41),Size*(.017+.043*Q),Size*(.001+.0023*Q),Wet*Lead*S(F*UE_PI)*Weight,Q);
    }
    L.Cloud(Head,Size*.73,6.,Wet*Lead*.49,Phase,T,7);
}

// Flow with the contacted surface, including the ceiling and angled barriers.
static void Wash(FSurface& M,FVector Center,FVector N,FVector ToSide,double R,double T,double Gain,double Seed)
{
    if(Gain<.0001)return;
    const FVector U=Normal(ToSide-N*FVector::DotProduct(ToSide,N));
    const FVector V=N^U;
    const int Count=46,Rows=7;
    for(int I=0;I<=Count;++I)
    {
        const double F=double(I)/Count,A=Tau*F;
        const FVector Dir=Plane(U,V,A);
        for(int J=0;J<=Rows;++J)
        {
            const double Q=double(J)/Rows;
            const double Wave=S(5.*A-3.1*T+Q*6.)+.51*C(9.*A+Q*14.-T*7.)+.31*S(17.*A-Q*17.);
            const double Rise=.002+.029*Sq(S(Q*UE_PI))*(.63+.35*Wave);
            const FVector P=Center+R*(Dir*Q*(.93+.104*Wave)+N*Rise);
            if(I && J)M.Quad(M.P.Num()-Rows-2,Rows+1);
            M.Vertex(P,Normal(N+Dir*.18*Wave),Q,F,5.,Gain,Seed,T);
        }
    }
}

struct FContactPose
{
    FVector Ground,Face,Right,Up,Normal;
    double Height;
    bool bTarget;
    // Keep the drop in a stable contact frame. Pitch toward the player on a
    // vertical surface so the back of the eye cannot pass through the wall.
    FContactPose(FVector Hit,FVector N,FVector Path,double H,bool bOnTarget):Normal(N),Height(H),bTarget(bOnTarget)
    {
        const double Upright=N.Z<-.65?-1.:1.;
        const FVector Toward=-Path;
        Up=Z*Upright;
        if(bTarget)
        {
            Face=JXTide::Normal(Toward+N*.31);
            const FVector Vertical=FMath::Abs(Face.Z)<.978?Z:X;
            Up=JXTide::Normal(Vertical-Face*(Vertical|Face));
            Right=Face^Up;
            Ground=Hit+Face*(.45+H*.154);
            return;
        }
        // Viewed straight down or up, a vertical shank would be edge-on.
        // Lean the plume away at steep incidences, retaining a fixed contact.
        if(FMath::Abs(N.Z)>=.65)
        {
            const FVector Side=(Toward-Up*(Toward|Up)).GetSafeNormal(UE_SMALL_NUMBER,-X);
            const double Tip=Ease(.5,.996,FMath::Abs(Up|Toward))*1.173;
            Up=JXTide::Normal(Up-Side*Tip);
        }
        if(FMath::Abs(N.Z)<.65)
        {
            const FVector Vertical=(Up-N*(Up|N)).GetSafeNormal();
            Up=JXTide::Normal(Vertical+N*.089);
        }
        // The horizontal axis remains well-defined even on a vertical shot.
        const FVector Projected=Toward-Up*(Toward|Up);
        Face=Projected.GetSafeNormal(UE_SMALL_NUMBER,Across(Up));
        if(FMath::Abs(N.Z)<.65)
            Face=JXTide::Normal(Face*.64+(N-Up*(N|Up))*.36);
        Right=Face^Up;
        Ground=Hit+N*(.45+H*(FMath::Abs(N.Z)<.65?.103:.013));
    }
    FVector At(double Side,double Lift,double Depth) const
    {
        return Ground+Height*(Right*Side+Up*Lift+Face*Depth);
    }
};

// Two deeply curved fronts split direct spray from the light diffused behind
// it. Both are locked to the impact, never to a view matrix or a screen.
static void Break(FSurface& M,const FContactPose& P,double T,double Gain)
{
    if(T>2.10)return;
    const double Scale=P.Height;
    const double Lift=Ease(.081,.73,T)*Fade(.92,1.19,T);
    const double Shot=Bell(T*3.7)+(T>=1.10?Bell((T-1.10)*3.6):0.);
    const double Depth=FMath::Abs(P.Normal.Z)<.65?.61:1.;
    const int Cols=32,Rows=22;
    for(int Layer=0;Layer<2;++Layer)
    {
        for(int J=0;J<=Rows;++J)
        {
            const double V=double(J)/Rows;
            const double H=(V*960.-28.)/396.;
            const double Waist=1.-Lift*Bell((H-.63)/.46)*.46;
            for(int I=0;I<=Cols;++I)
            {
                const double U=double(I)/Cols,W=2.*U-1.;
                const double Wave=S(6.*W+4.5*H-5.1*T)+.37*C(13.*W-8.*H+7.*T);
                const double Fold=(.079*Wave+.028*C(21.*W+H*12.-9.*T))*Ease(.0,.23,H);
                const double Bow=FMath::Sqrt(FMath::Max(0.,1.-W*W))*Waist;
                const double Wall=1.-Ease(.39,.86,FMath::Abs(P.Normal.Z));
                const double Foot=Wall*Fade(.0,.59,H)*(.197-.111*W*W+.068*Wave);
                const double Z0=FMath::Max(.001,H)-Foot-(P.bTarget?.226:0.);
                const double Throat=Ease(.0,.31,Z0);
                double Forward=Layer==0?-.29*Bow+.081*Wave+Shot*.244*Bow:.19*Bow+Fold;
                Forward+=Layer?.17*Shot*Bow:.02*Lift;
                Forward=Forward*(.31+.69*Throat)*Depth;
                if(FMath::Abs(P.Normal.Z)<.65)Forward=FMath::Max(-.043,Forward+.132);
                FVector Pos=P.At(W*(640./396.)+Fold*(Layer?.31:.13),Z0,Forward);
                const double Behind=(Pos-P.Ground)|P.Normal;
                if(!P.bTarget && Behind<-.05*Scale)Pos+=P.Normal*(-.05*Scale-Behind);
                if(I && J)M.Quad(M.P.Num()-Cols-2,Cols+1);
                M.Vertex(Pos,Normal(P.Face+P.Right*(W*.64)+P.Up*.16*Wave),U,1.-V,
                    Layer,Gain,Wall,T);
            }
        }
    }
}

// The column and wet strands wind around the crown in 3D as the metal
// condenses. Their motion continues briefly while the iron accelerates down.
static void Undertow(FSurface& M,FSurface& L,const FContactPose& P,double T,double Gain,double Phase)
{
    const double Power=Ease(.09,.44,T)*Fade(.67,1.042,T)*Gain;
    if(Power<.0001)return;
    const double H=P.Height;
    const double Advance=Ease(.047,.963,T);
    for(int I=0;I<13;++I)
    {
        const double K=Fr(I*.61803),Side=I%2?-1.:1.;
        const double A=I*2.39996+T*Side*3.26+Phase;
        auto Spiral=[&](double U,FVector& Pos,FVector& W)
        {
            const double F=U*(.72+.28*Advance);
            const double Level=.013+F*(.41+Advance*(.99+.51*K));
            const double Angle=A+F*Side*(2.67+K*3.21)+.23*S(12.*U+T*6.+A);
            const FVector D=Plane(P.Right,P.Face,Angle);
            const double R=(.139+.261*K)*(1.-.54*Bell((Level-.48)/.375)+.22*S(18.*F+I+T*4.));
            Pos=P.At(0.,Level,0.)+D*(H*R);
            const FVector AcrossRibbon=Plane(P.Right,P.Face,Angle+UE_HALF_PI);
            W=Plane(AcrossRibbon,P.Up,1.1+.41*S(11.*U+T*7.2+I))*
                (H*(.039+.094*K)*(.42+.72*S(UE_PI*U))*(.83+.27*S(18.*U+I)));
        };
        M.Stream(22,4,6.,Power*(.147+.174*K),K,T,Spiral);
        FVector At,W;
        Spiral(.92,At,W);
        if(I%2==0)L.Cloud(At,H*(.148+.16*K),2.,Power*.118,K,T,5);
    }
    // Entrained vapour stays on the condensing iron for a few frames
    // after the upward column has lost its kinetic energy.
    for(int I=0;I<11;++I)
    {
        const double K=Fr(I*.61803+.27),A=I*2.39996+T*3.3+Phase;
        const double Level=(.29+.58*Advance)+K*.59-(P.bTarget?.36:0.);
        const FVector At=P.At(C(A)*(.11+.17*K),Level,.153+S(A)*.104);
        L.Cloud(At,H*(.172+.237*K),2.,Power*(.032+.089*K),K,T,5,P.Up,1.22);
    }
    for(int I=0;I<63;++I)
    {
        const double F=Fr(I*.618+T*1.17),K=Fr(I*.2777);
        const double A=I*2.39996+F*3.08+T*1.97;
        const double R=.126+.29*K+.115*C(6.3*F+K);
        const FVector D=Plane(P.Right,P.Face,A);
        const FVector At=P.Ground+H*(P.Up*F*(.41+Advance*1.5)+D*R);
        L.Drop(At,P.Up-D*.41,H*(.016+.034*K),H*(.0014+.0032*K),Power*.219*S(UE_PI*F),K);
    }
}

// Integrate the light carried by the falling water over a short shutter.
// Extrude along the moving iron in the contact frame, independently of the
// camera and of frame rate. No screen-space velocity or global motion blur.
static void Drawdown(FSurface& L,FVector Pivot,FVector Up,FVector Face,double H,double F,double Gain,bool bTarget)
{
    if(F<=105. || F>=108.35 || Gain<.001)return;
    const FVector Right=Face^Up;
    const double Release=Sat((F-105.)/3.);
    const double Span=1.035*(Sq(Release)-Sq(Sat((F-105.67)/3.)))*(bTarget?.71:1.);
    const double Power=Gain*Ease(105.,106.,F)*Fade(107.65,108.35,F);
    if(Power<.001)return;
    // As the stock falls through the vapour the eye is briefly veiled.
    L.Cloud(Pivot+H*(Up*.809+Face*.139),H*.268,7.,Power*.159,.619,F,7,Up,1.06);
    for(int Part=0;Part<3;++Part)
    {
        const int Columns=Part==0?40:8, Rows=6;
        const double Width=Part==0?.453:(Part==1?.062:.239);
        const double Height=Part==0?.161:(Part==1?.679:.076);
        for(int J=0;J<=Rows;++J)
        {
            const double V=double(J)/Rows;
            for(int I=0;I<=Columns;++I)
            {
                const double U=double(I)/Columns,W=2.*U-1.,Flank=FMath::Abs(W);
                const double Base=Part==0?.011+.28*Flank*(.44+.56*Flank):(Part==1?.089:.671);
                const double Lift=Base+V*Height+Span*(V-.42);
                const double Depth=.104+.026*(1.-W*W)+.012*S(V*UE_PI);
                const FVector At=Pivot+H*(Right*(W*Width)+Up*Lift+Face*Depth);
                if(I && J)L.Quad(L.P.Num()-Columns-2,Columns+1);
                L.Vertex(At,Face,U,V,10.,Power,Part,Span/(Height+Span));
            }
        }
    }
}

static void Burst(FSurface& M,FSurface& L,const FContactPose& P,double T,bool bLanding,double Gain,double Seed)
{
    if(T<0. || T>1.4)return;
    const FVector& N=P.Normal;
    const double H=P.Height;
    const double Q=Sat((T+.036)/.55);
    const double Scatter=Fade(.04,bLanding?.69:.71,T);
    const double Flash=FMath::Exp(-T*(bLanding?7.1:9.8));
    const double Strength=Gain*(bLanding?1.14:.91);
    const FVector U=Across(N),V=N^U;
    const double Radius=(.58+.96*Ease(-.08,.39,T))*H;
    // The wet footprint stays on the struck surface, separate from the upright spout.
    const FVector Contact=P.bTarget?P.Ground:P.Ground-N*H*(FMath::Abs(N.Z)<.65?.103:.013);
    Wash(M,Contact,N,U,Radius,T,Strength*(P.bTarget?.54:1.)*Fade(.10,bLanding?1.27:.83,T),Seed+(bLanding?2.:0.));
    if(Scatter>.001)
    {
        // Jagged sheets detach from the base and fall under gravity. Their
        // stretched tips pull into thinner, free-flying spray before collapsing.
        for(int I=0;I<21;++I)
        {
            const double F=Fr(.61803*I+Seed),K=Fr(I*.23751);
            const double A=I*2.39996+Seed;
            const double Speed=(.73+.54*K)*(bLanding?.91:.76);
            const double Rise=(I%5==0?1.31:.43+.47*F)*(bLanding?.93:.69);
            const double Age=Sat(Q+.03*C(I*3.6));
            const double Density=Ease(.0,.19,Age)*Fade(.39+.13*F,.98,Age);
            auto Jet=[&](double J,FVector& Pos,FVector& Width)
            {
                const double A0=A+S(J*5.+F*8.+T*3.)*.136+.174*J;
                const FVector D=Plane(P.Right,P.Face*.57,A0);
                const FVector Orth=Plane(P.Right,P.Face,A0+UE_HALF_PI);
                const double Flight=(J*(1.-.46*Age)+.46*Age)*Age;
                const double Drift=.078+Speed*Flight*(2.67-.97*Flight);
                const double Lift=Rise*Flight*(4.72-4.47*Flight);
                Pos=P.Ground+H*(D*(Drift*(.78+.071*C(J*21.+A)))+P.Up*Lift+N*.087*J);
                Width=Plane(Orth,P.Up,1.01*S(A+J*5.))*
                    (H*(.032+.116*K)*(.53+.55*J)*(.85+.29*C(14.*J+A)));
            };
            M.Stream(17,4,7.,Strength*Density*(.25+.46*F),F,T,Jet);
            FVector At,W;
            Jet(.88,At,W);
            if(I%3==0)L.Cloud(At,H*(.11+.145*F),2.,Strength*Density*.37,F,T,5);
        }
        // Wide optical kick, plus the short highlight at the point of contact.
        L.Cloud(P.At(0.,.049,.076),H*(.53+.67*Q),5.,Strength*Flash*(bLanding?1.31:.19)*(P.bTarget?.73:1.),Seed,T,9);
        if(T<.232)
        {
            const double Reach=H*((bLanding?1.32:1.22)+1.42*T);
            L.Cloud(Contact+N*(.053*H),Reach,9.,Strength*Sq(Flash)*.63,Seed,T,14,N);
        }
        if(bLanding && T<.46)
        {
            // The recoil runs up the lower shank and spills on the wet floor.
            const double Spark=Strength*Fade(.12,.459,T)*(.81+.19*Flash);
            const double Foot=P.bTarget?.29:.123;
            L.Cloud(P.At(0.,.241,Foot),H*.219,5.,Spark*1.61,Seed,T,11,P.Up,2.39);
            L.Cloud(P.At(0.,.326,Foot),H*.128,11.,Spark*1.38,Seed,T,11,P.Up,3.11);
            for(double Side:{-1.,1.})
            {
                const FVector Direction=Normal(P.Up+P.Right*(Side*.62));
                L.Cloud(P.At(Side*.188,.191,Foot),H*.191,11.,Spark*.582,Seed+Side*.31,T,7,Direction,2.04);
            }
            if(!P.bTarget)
                L.Cloud(Contact+N*(.041*H),H*.71,8.,Spark*1.73,Seed,T,11,N,.158);
            // The flukes kick up two low warm reflections, framing the colder
            // column. The exposure also climbs the eye and catches its bevel.
            for(double Sign:{-1.,1.})
            {
                const FVector D=Normal(P.Up+P.Right*(Sign*.289));
                L.Cloud(P.At(.14*Sign,.531,Foot),H*.091,11.,Spark*.371,Seed,T,7,D,3.68);
                L.Cloud(P.At(.269*Sign,.112,Foot),H*.146,11.,Spark*.427,Seed,T,7,P.Right,1.76);
            }
            // Short, chromatically split reflections refract through the
            // moving spray. Keep them tied to the impact in both eyes.
            for(int I=0;I<23;++I)
            {
                const double K=Fr(I*.31417+.678),J=Fr(I*.765243+.039);
                const double Angle=1.19*(K-.5)+.19*S(I*3.13+4.3*T);
                const FVector D=Plane(P.Up,P.Right,Angle);
                const double Dist=.245+.364*J+T*(.62+.43*K);
                const FVector At=P.At(0.,.026,Foot+.061*S(I*2.14))+H*D*Dist;
                const double Weight=Spark*Ease(.013,.156,T)*(.16+.74*J);
                L.Drop(At,D,H*(.215+.46*K),H*(.009+.017*J),Weight,K,14.);
            }
        }
        L.Cloud(Contact+N*(.054*H),H*(.59+Q),6.,Strength*Flash*2.3,Seed,T,7,N,.19);
        for(int I=0;I<165;++I)
        {
            const double F=Fr(.61803399*I+Seed),K=Fr(I*.3639+Seed);
            const double A=I*2.39996+Seed;
            const double Age=(T+.012)*(.74+.62*K);
            const FVector D=Plane(U,V,A);
            const FVector Velocity=H*(N*(.13+3.41*F)+D*(.23+3.32*K)+P.Up*(.13+2.52*Fr(.1743*I)));
            const FVector Fall=P.Up*(H*5.9)+N*(H*.97);
            const FVector Pos=Contact+N*.51+Velocity*Age-Fall*Sq(Age);
            const double Weight=((Pos-Contact)|N)<0.?0.:Strength*(.236+.471*F)*Fade(.07,.46+.14*K,Age)*Scatter;
            L.Drop(Pos,Velocity-2.*Fall*Age,H*(.009+.047*F)*(.43+Scatter),H*(.0014+.0036*K),Weight,K);
        }
    }
    if(!bLanding)return;
    // Residual mist drifts along the surface. Only the second, heavier
    // contact throws a small number of warm, short-lived sparks.
    for(int I=0;I<17;++I)
    {
        const double F=Fr(I*.60393),A=I*2.39996+Seed;
        const double FadeOut=Fade(.154,.742+.374*F,T);
        const FVector At=Contact+Plane(U,V,A)*H*(.16+(1.-FMath::Exp(-T*4.26))*(.63+F*1.06))
            +N*H*(.064+.16*T+.086*F);
        L.Cloud(At,H*(.21+.47*F+.32*T),7.,Gain*FadeOut*Ease(.016,.25,T)*(P.bTarget?.35:.414),F,T,5,N,.66);
    }
    // A soft, low drift crosses the embedded foot as the water recedes.
    for(int I=0;I<3;++I)
    {
        const double K=Fr(.349*I+.316);
        const double FadeOut=Ease(.14,.414,T)*Fade(.39,1.29,T);
        const double Side=(I-1.)*(.206+.26*T);
        const FVector At=P.At(Side,.091+.078*K,.19+.13*K);
        L.Cloud(At,H*(.269+.11*K),7.,Gain*FadeOut*(P.bTarget?.29:.62),K,T,6,P.Right,1.73);
    }
    if(T>1.02)return;
    for(int I=0;I<36;++I)
    {
        const double K=Fr(I*.61803),F=Fr(I*.25995);
        const double Age=T+.023-K*.066;
        const double A=I*2.39996+.21;
        const FVector Velocity=H*(Plane(U,V,A)*(.55+3.92*K)+N*(.056+2.74*F)+P.Up*(I%5==0?5.47:1.92*F));
        const FVector Gravity=P.Up*(H*6.4);
        const FVector Pos=Contact+N*.83+Velocity*Age-Gravity*Sq(Age);
        const double Weight=((Pos-Contact)|N)<0.?0.:Gain*Ease(.0,.045,Age)*Fade(.24,.58+.34*F,Age)*(.54+.83*F);
        L.Drop(Pos,Velocity-Gravity*(2.*Age),H*(.016+.22*Fade(.062,.42,Age))*(.63+.52*F),
            H*(.0047+.0061*K),Weight,K,3.);
    }
}
} // namespace JXTide
