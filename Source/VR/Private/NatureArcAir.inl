// Included by NatureArc.cpp after the procedural mesh builder.
void ANatureArc::UpdateAir(float Dt,float Charge,bool Changed)
{
    for(FPlume& Puff:Plumes) Puff.Age+=Dt;
    Plumes.RemoveAll([](const FPlume& Puff){ return Puff.Age>=Puff.Life; });
    if(!bEnergized) return;

    // A short leader, a weaker return stroke and the slower light scattered
    // in the surrounding gas. The air stream never advances the beam seed.
    PulseTime+=Dt;
    PulseWait-=Dt;
    const bool Strike=bHasContact && (Changed || PulseWait<=0.f);
    if(Strike)
    {
        PulseTime=0.f;
        PulseSize=Changed?1.f:AirStream.FRandRange(.43f,1.08f);
        PulseWait=AirStream.FRandRange(.19f,.43f);
    }
    const float Surge=Charge<1.f?FMath::Exp(-FMath::Square((Charge-.335f)*12.f)):0.f;
    const float Shot=PulseSize*(FMath::Exp(-PulseTime*24.f)+.38f*FMath::Exp(-FMath::Square((PulseTime-.084f)*39.f)));
    const float Scatter=PulseSize*(1.f-FMath::Exp(-PulseTime*54.f))*FMath::Exp(-PulseTime*9.f);
    Flash=FlashStrength*(.97f*Surge+Shot);
    Dispersal=FlashStrength*(1.65f*Scatter+.76f*Surge);
    // The palm leads the next return stroke. Its flicker has an independent
    // phase so the scene never pulses uniformly from one end to the other.
    const float Cycle=Elapsed*6.49f+.126f*FMath::Sin(Elapsed*10.3f)+.074f*FMath::Sin(Elapsed*23.f);
    const float Flicker=FMath::Exp(-6.6f*FMath::Square(FMath::Sin(UE_PI*Cycle)));
    HandFlash=FlashStrength*(Surge*1.14f+FMath::SmoothStep(.39f,.48f,Charge)*
        (Flicker*(.73f+.28f*FMath::Cos(Elapsed*16.f))+.12f*Shot));

    HandTimer-=Dt;
    ImpactTimer-=Dt;
    const FVector Start=GetActorLocation();
    // Near the hand, entrained vapour travels with the moving source.
    // Leave only a short wake and never drag a contact plume off its wall.
    const FVector HandMotion=Start-PreviousHand;
    for(FPlume& P:Plumes)
    {
        if(P.bHand) P.Origin+=HandMotion*(.972-.105*P.Age/P.Life);
        else if(P.bStream) P.Origin+=HandMotion*.58;
        else if(bHasContact)
        {
            const double D2=FVector::DistSquared(P.Origin,Contact.ImpactPoint);
            P.LocalLight=FMath::Lerp(P.LocalLight,float(.30+.70/(1.+D2/6400.)),1.f-FMath::Exp(-Dt*22.f));
        }
    }
    PreviousHand=Start;
    bShedVapour=false;
    const FVector Aim=bUsePoint?(AimPoint-Start).GetSafeNormal():GetActorForwardVector();
    auto Emit=[&](bool Hand,FVector Where,FVector N,float Unit,float Energy)
    {
        if(Plumes.Num()>=26 || N.IsNearlyZero()) return;
        FVector U,V;
        N.FindBestAxisVectors(U,V);
        const double Angle=AirStream.FRandRange(0.f,2.f*UE_PI);
        const FVector Side=U*FMath::Cos(Angle)+V*FMath::Sin(Angle);
        const FVector Roll=N.Cross(Side);
        const float Spread=FMath::Clamp(SmokeSpread,.25f,2.f);
        FPlume& P=Plumes.AddDefaulted_GetRef();
        P.bHand=Hand;
        P.Origin=Where+(N*AirStream.FRandRange(4.f,14.f)+Side*AirStream.FRandRange(1.f,12.f))*Unit;
        P.Velocity=(N*AirStream.FRandRange(52.f,167.f)+Side*AirStream.FRandRange(102.f,273.f)
            +FVector::UpVector*(Hand?36.:86.))*(Unit*Spread);
        P.Roll=Roll*(AirStream.FRandRange(-19.f,19.f)*Unit*Spread);
        P.Life=Hand?AirStream.FRandRange(.32f,.53f):AirStream.FRandRange(.52f,.83f);
        P.Age=0.f;
        P.Phase=AirStream.FRand();
        P.Energy=Energy*AirStream.FRandRange(.72f,1.18f);
        P.Radius=Unit*AirStream.FRandRange(65.f,105.f)*Spread;
    };
    if(Charge>.04f && (HandTimer<=0.f || Strike))
    {
        const float Power=(.82f+.66f*Surge+.15f*HandFlash)*FMath::SmoothStep(.04f,.25f,Charge);
        Emit(true,Start,Aim,.078f,Power);
        if(Surge>.28f || Strike) Emit(true,Start+Aim*4.,Aim,.088f,.88f*Power);
        bShedVapour=bHasContact;
        HandTimer=AirStream.FRandRange(.057f,.085f);
    }
    if(bHasContact && (ImpactTimer<=0.f || Strike))
    {
        const float Scale=FMath::Clamp(float(Contact.Distance/570.),.43f,1.45f);
        const int32 Count=Strike?3:1;
        for(int32 K=0;K<Count;++K)
            Emit(false,Contact.ImpactPoint,Contact.ImpactNormal,Scale,Strike?1.08f:.82f);
        ImpactTimer=AirStream.FRandRange(.081f,.134f);
    }
}

void ANatureArc::DrawAir(NatureArc::FMesh& Mesh) const
{
    for(const FPlume& P:Plumes)
    {
        const float T=P.Age/P.Life;
        const float Rise=1.f-FMath::Exp(-T*3.1f);
        const float Entry=FMath::SmoothStep(0.f,.12f,T);
        const float Decay=1.f-FMath::SmoothStep(.13f,1.f,T);
        const float Envelope=Entry*Decay*Decay;
        const float Light=P.bHand?.78f+.57f*HandFlash+.32f*Dispersal:.69f+.42f*Flash+.48f*Dispersal;
        const float Density=SmokeDensity*Envelope*P.Energy*Light*P.LocalLight;
        const float Drag=(1.f-FMath::Exp(-4.f*P.Age))*.25f;
        const FVector Pos=P.Origin+P.Velocity*Drag+P.Roll*(FMath::Sin(5.9f*T)*Rise)
            +FVector::UpVector*(P.Radius*.41f*T*T);
        Mesh.Glow(Pos,P.Radius*(.22f+.95f*Rise),Density,(P.bHand||P.bStream?8.f:6.f)+T,FVector::ZeroVector,P.Phase);
        if(!P.bHand || T>.86f) continue;
        // Pin sparks follow short ballistic arcs and cool independently.
        const FVector G=FVector::DownVector*(P.Radius*9.7f);
        const FVector V=P.Velocity*1.74+P.Roll*5.;
        const FVector Fleck=P.Origin+V*P.Age+.5*G*P.Age*P.Age;
        const float Twinkle=.16f+.84f*FMath::Square(FMath::Sin(P.Phase*19.f+T*11.f));
        const float Bright=Envelope*(.39f+.51f*HandFlash)*Twinkle*P.Energy;
        Mesh.Glint(Fleck,(V+G*P.Age)*.009,.12,Bright);
    }
}
