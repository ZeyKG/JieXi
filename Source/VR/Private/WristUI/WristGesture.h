#pragma once

// The last good transform may keep the emblem visible during a tracking dropout.
// Only an approaching live index can press it. Require withdrawal before rearming.
struct FWristGesture
{
    double LastDialTime=-1000;
    bool Near=false, Locked=true;

    bool Update(double Now,bool Left,bool Front,bool Right,double Distance,float Radius,bool Enabled)
    {
        if(Left)LastDialTime=Front?Now:-1000;
        const bool Valid=Left&&Front&&Right;
        const double Contact=FMath::Min(2.1,double(Radius));
        Near=Valid&&Distance<Contact+3.;
        if(!Valid || !Enabled){Locked=true;return false;}
        if(Distance>Contact+1.8)Locked=false;
        if(Locked || Distance>Contact)return false;
        Locked=true;
        return true;
    }
};
