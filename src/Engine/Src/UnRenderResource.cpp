#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRenderLevel.h"
#include "UnRenderUtil.h"

QWORD GRenderResourceCount = 0;

// 0x0003ef5d, pc (engine 0x104c0de0)
void URenderResource::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Revision;
}

// 0x0003eef4. counts the resource's memory through the render device, which only some archives ask for.
void FRenderResource::Serialize(FArchive& Ar)
{
    UObject* Object = Ar.GetResourceObject();
    if (!Object || !GEngine || !GEngine->GRenDev)
        return;
    const FMemCount Count = GEngine->GRenDev->GetResourceMemory(this, Object);
    if (Count.Num)
        Ar.CountBytes('R', Count);
    else
        Ar.CountBytes('U', FMemCount{1, 0, 0});
}

FActorRenderData::~FActorRenderData()
{
    for (INT i = 0; i < 4; i++)
        if (Queries[i])
            Queries[i]->Actor = nullptr;
}

FProjectorRenderInfo::~FProjectorRenderInfo()
{
    for (INT i = 0; i < 4; i++)
    {
        if (Queries[i])
        {
            Queries[i]->Actor = nullptr;
            // port only: the xbox leaves this pointing at freed memory
            Queries[i]->Projector = nullptr;
        }
    }
    delete FrustumStream;
    FrustumStream = nullptr;
}
