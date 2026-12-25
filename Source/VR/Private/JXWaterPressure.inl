#include "JXWaterSurface.h"

namespace JXWaterPressure
{
using namespace JXTide;

// The first image is the impact at 215/60 s. Keep its fast opening intact.
// Increase playback speed gradually as the last reflected rings clear.
static double Frame(double Age){return 60.*Age+42.*FMath::Pow(Sat(Age/.8),2.65);}

static void Wave(FSurface& M,FVector O,FVector Course,FVector SurfaceNormal,
                 double Radius,double T,double Gain,double Seed,bool bSmallEnemy)
{
    const double F=Frame(T);
    const FVector Front=Normal(-Course+.112*SurfaceNormal);
    const FVector A=-Across(Front),B=A^Front;
    const double Twist=.153*(Seed-.5);
    const double R=Radius*1.29;
    const double Tail=Fade(62.,90.,F);
    // A fast leading interface travels far beyond the slower body of water.
    // Keep its depth bounded on short hits. The centre is left open.
    if(!bSmallEnemy && F<12.)
    {
        const double Width=F<2.?1.59+F*.758:3.106+1.96*(1.-FMath::Exp(-(F-2.)*.343));
        const double Light=Gain*Fade(5.,11.9,F);
        constexpr int N=96,Cuts=11;
        for(int i=0;i<=N;++i)
        {
            const double U=double(i)/N,Ang=Tau*U+Twist;
            const FVector Axis=Plane(A,B,Ang);
            const double Slope=.009*S(4.*Ang+.13*F)+.006*C(11.*Ang-.16*F)+.004*S(19.*Ang+F*.37);
            for(int j=0;j<=Cuts;++j)
            {
                const double V=double(j)/Cuts;
                const double Theta=.321+1.241*V;
                const double Rad=Width*(S(Theta)+Slope*V);
                const FVector At=O+R*(Axis*Rad+Front*(.102+.95*C(Theta)+Slope*7.));
                if(i && j)M.Quad(M.P.Num()-Cuts-2,Cuts+1);
                M.Vertex(At,Normal(Front*C(Theta)+Axis*S(Theta)),U,V,1.,Light,Seed,F);
            }
        }
    }
    // A buckled, concave water surface carries the measured light field.
    // Radius is parameterized in reference pixels with more samples at the core.
    const int Sectors=bSmallEnemy?40:88,Rows=bSmallEnemy?12:28;
    for(int j=0;j<=Rows;++j)
    {
        const double V=double(j)/Rows,Dist=V*(.51+.49*V);
        for(int i=0;i<=Sectors;++i)
        {
            const double U=double(i)/Sectors,Angle=U*Tau+Twist;
            const FVector Axis=Plane(A,B,Angle);
            const double Rad=2.674*Dist;
            const double Bend=.037*C(Angle*5.+F*.17)+.022*S(Angle*11.-V*5.7+F*.075)+.009*C(Angle*23.+F*.14);
            const double Depth=.22+.43*Bell(Rad/.62)+.18*Bell((Rad-1.31)/.34)
                 +Dist*(.147*C(17.*V-F*.16)+2.15*Bend);
            const FVector At=O+R*(Axis*(Rad+Bend*Dist)+Front*Depth);
            const FVector N=Normal(Front*(1.05-.74*Dist)+Axis*(.66*Dist+Bend));
            if(i && j)M.Quad(M.P.Num()-Sectors-2,Sectors+1);
            M.Vertex(At,N,U,Dist,0.,Gain*Tail,Seed,F);
        }
    }
    // A small enemy needs only the central membrane. Skip the wide
    // outer fronts, delayed splinters and rolling secondary waves.
    if(bSmallEnemy)return;
    // Separate crescent-shaped fronts. Dark folds break the white mass at
    // the centre. The long rippling lip rotates above it, then peels away.
    for(int k=0;k<13;++k)
    {
        const double Key=Fr(.13+.754877*k+.21*Seed),Q=Fr(k*.381966+.35);
        const double Age=F-(1.7+6.*Q),P=Sat(Age/(38.+28.*Key));
        const double Power=Gain*Ease(.0,5.,Age)*Fade(.52,1.,P);
        if(Power<=.0001)continue;
        auto Scroll=[&](double U,FVector& At,FVector& W)
        {
            const double Arc=Twist+2.399963*k+P*(1.14+1.99*Key)+U*(1.153+1.44*Q)+.074*C(6.28*U+F*.113+Key);
            const FVector Axis=Plane(A,B,Arc);
            const double Rad=.143+.687*Key+.293*U+.55*P+.093*S(3.21*Arc+F*.116)+.023*C(14.*Arc);
            const double Depth=.26+.501*Q+.151*C(Arc+F*.076)+.125*S(U*6.23+2.*Key);
            At=O+R*(Axis*Rad+Front*Depth);
            const double H=(.071+.203*Key)*(.765+.31*C(5.18*U+Arc));
            W=Plane(Axis,Front,.36+.91*S(4.*U+Key+F*.103))*R*H*(.043+.95*S(UE_PI*U));
        };
        M.Stream(23,4,2.,Power*(.77+.573*Key),Key,F,Scroll);
    }
    // Staggered, convex packets of reflected waves. The small inner packet
    // runs across the core, the second catches up at the edge. The broad
    // outer echo breaks into isolated highlights well before the end.
    for(int k=0;k<3;++k)
    {
        const double Open=Ease(3.+k*5.,14.+k*9.,F);
        const double Power=Gain*Open*(k==0?.71*Fade(32.,60.,F):k==1?Fade(74.,90.,F):.27*Fade(35.,59.,F));
        if(Power<.0001)continue;
        const double Radius1=k==0?.52+.48*Open:k==1?1.161+.348*Ease(18.,55.,F):1.32+1.094*Open;
        constexpr int N=96,Cuts=8;
        for(int i=0;i<=N;++i)
        {
            const double U=double(i)/N,Angle=Tau*U+Twist;
            const FVector Axis=Plane(A,B,Angle);
            for(int j=0;j<=Cuts;++j)
            {
                const double V=double(j)/Cuts;
                const double Corr=.013*S(Angle*4.+F*.058)+.014*C(Angle*7.-F*.105+V*3.62)+.023*S(Angle*2.+F*.106);
                const double Width=k==0?.29:k==1?.44:.38;
                const double Rad=Radius1+Width*(V-1.)+Corr*(1.-.69*Ease(38.,70.,F));
                const double Depth=.183+.174*(2-k)+.23*C(V*1.73)+.048*C(Angle*4.+V*2.67+F*.085);
                const FVector N0=Normal(Axis*(.61+.41*V)+Front*(1.043-V));
                if(i && j)M.Quad(M.P.Num()-Cuts-2,Cuts+1);
                M.Vertex(O+R*(Axis*Rad+Front*Depth),N0,U,V,3.,Power,k,F);
            }
        }
    }
    // Thin, torn fins cross the light and then scatter out of the eye of
    // the vortex. The contact flank is darker than the rim facing the player.
    if(F>1.1 && F<81.)
    {
        const double Shock=Bell((F-5.)/4.7);
        const double Roll=Bell((F-25.)/13.);
        const double Foam=Bell((F-58.)/10.);
        const double Power=Gain*(Shock+Roll*.484+Foam)*Ease(1.1,3.5,F)*Fade(65.,81.,F);
        for(int k=0;k<21;++k)
        {
            const double Key=Fr(.1583+.618033*k+Seed*.62),Q=Fr(k*.754877+.73);
            const double Base=Twist+k*2.399963+.274*S(k*3.81)+F*(.008+.012*Key);
            const double Rake=.73*S(k*27.2)-.33;
            const double Width=(.021+.117*Sq(Key))*(1.+Roll+Foam*.39);
            const double Extent=(.31+.47*Q+.11*Key)*(.64+.533*Shock+.271*Roll+.28*Foam);
            auto Lip=[&](double U,FVector& At,FVector& W)
            {
                const double Arc=Base+Rake*U*(.671+.517*Roll)+.099*C(U*6.1+F*.164+21.*Key);
                const double Rad=.047+U*Extent+.041*S(5.*U+F*.153+Q*6.);
                const double Depth=.446+Key*.283+.171*C(Arc+U*3.1+F*.121);
                const FVector Axis=Plane(A,B,Arc),Side=Plane(A,B,Arc+UE_HALF_PI);
                At=O+R*(Rad*Axis+Front*Depth);
                const double Pitch=Rake+.771*S(U*6.1+Key*15.+F*.121);
                W=Plane(Side,Front,Pitch)*R*Width*(.017+S(UE_PI*U)*(.83+.25*C(U*14.+Q)));
            };
            M.Stream(12,3,8.,Power*(.61+.683*Q),Key,F,Lip);
        }
    }
    // The impulse has a short off-axis blue-white fork. Smaller splinters
    // follow behind it, with a bright leading tip and a tapering tail.
    if(F<68.)
    {
        constexpr double Leads[]={.027,.823,1.699,2.146,2.801,3.192,3.889,4.357,5.083,5.84};
        for(int k=0;k<123;++k)
        {
            const double Key=Fr(k*.6180339887+Seed),Q=Fr(k*.39921+.083),J=Fr(k*.56984+.51*Seed);
            const double Angle=k<10?Leads[k]+Twist:k*2.399963+Seed*1.3+.518*S(k*2.1);
            const FVector Axis=Plane(A,B,Angle);
            const FVector E=Plane(Axis,Front,.96*(J-.38));
            if(k<26 && F<12.)
            {
                const bool Main=k==0 || k==2 || k==9;
                const double Sharp=Fade(.21+Key,Main?2.89:1.96+2.61*Key,F);
                const double Len=Main?1.519:(.37+1.203*Q)*(1.+.167*F);
                const double W=Main?.293:.134+.233*Sq(Key);
                M.Drop(O+R*E*(Len*.514+.065)+Front*(.376*R),E,Len*R,W*R,
                       Gain*Sharp*(Main?1.26:.193+.473*Sq(Key)),Key,4.);
            }
            const bool Chunk=k<29;
            const bool Needle=!Chunk && k<58;
            const double Age=T-.011-.051*Q-.149*Sq(J)*(Chunk?.153:1.);
            const double Duration=.181+.414*Key;
            const double P=Sat(Age/Duration);
            if(P==0. || P==1.)continue;
            const double Travel=.165+(.61+1.53*Key+.91*Needle)*P*(2.39-1.39*P);
            const double Curl=.056*S(2.74*Q+P*5.81)+.256*J*P;
            const FVector Drift=Plane(A,B,Angle+UE_HALF_PI);
            const FVector Center=O+R*(E*Travel+Drift*Curl+Front*(.309+.25*Q))-Z*(384.*Sq(Age));
            const double Glare=.61+.39*C(k+F*(.36+.46*Q));
            const double Width=Chunk?.015+.032*Sq(Q):Needle?.007+.009*Key:.008+.012*Sq(J);
            const double Length=Chunk?.041+.183*Sq(1.-P):Needle?.043+.775*Sq(1.-P):Width*(1.74+2.41*Key);
            const double Strength=Gain*Ease(0.,.079,P)*Fade(.389,1.,P)*Glare*(.94+2.01*Q);
            const FVector D=Normal(E-Z*(.604*P)+Drift*(Chunk?.27*S(7.*Q+P*13.):.016));
            M.Drop(Center,D,R*Length,R*Width,Strength,J,Chunk?5.:Needle?6.:7.);
        }
    }
}
} // namespace JXWaterPressure
