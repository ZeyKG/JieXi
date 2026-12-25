#include "JXWorldProgressSubsystem.h"

bool UJXWorldProgressSubsystem::MarkRepaired(EJXPrototypeArea Area)
{
    if (Area != EJXPrototypeArea::City && Area != EJXPrototypeArea::Grove && Area != EJXPrototypeArea::Astral) return false;
    if (RepairedAreas.Contains(Area)) return false;
    RepairedAreas.Add(Area);
    return true;
}

bool UJXWorldProgressSubsystem::IsRepaired(EJXPrototypeArea Area) const
{
    return RepairedAreas.Contains(Area);
}

void UJXWorldProgressSubsystem::ResetProgress()
{
    RepairedAreas.Empty();
}

bool UJXWorldProgressSubsystem::ClearRepair(EJXPrototypeArea Area)
{
    return RepairedAreas.Remove(Area) > 0;
}
