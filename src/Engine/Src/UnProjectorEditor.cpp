#include "EngineClasses.h"
#include "UnRender.h"
#include "UnRenDev.h"
#include "UnRenderUtil.h"

// 0x0012e783, with its helper 0x000768a0 inlined. the frustum in cyan and the box in yellow.
void AProjector::RenderEditorSelected(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data)
{
    {
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
        FLineBatcher Lines(RI, 1);
        const FColor Cyan(0xff, 0xff, 0, 0xff);
        Lines.DrawLine(FrustumVertices[0], FrustumVertices[1], Cyan);
        Lines.DrawLine(FrustumVertices[1], FrustumVertices[2], Cyan);
        Lines.DrawLine(FrustumVertices[2], FrustumVertices[3], Cyan);
        Lines.DrawLine(FrustumVertices[3], FrustumVertices[0], Cyan);
        Lines.DrawLine(FrustumVertices[4], FrustumVertices[5], Cyan);
        Lines.DrawLine(FrustumVertices[5], FrustumVertices[6], Cyan);
        Lines.DrawLine(FrustumVertices[6], FrustumVertices[7], Cyan);
        Lines.DrawLine(FrustumVertices[7], FrustumVertices[4], Cyan);
        Lines.DrawLine(FrustumVertices[0], FrustumVertices[4], Cyan);
        Lines.DrawLine(FrustumVertices[1], FrustumVertices[5], Cyan);
        Lines.DrawLine(FrustumVertices[2], FrustumVertices[6], Cyan);
        Lines.DrawLine(FrustumVertices[3], FrustumVertices[7], Cyan);
        Lines.DrawBox(Box, FColor(0, 0xff, 0xff, 0xff));
    }
    AActor::RenderEditorSelected(SceneNode, RI, Data);
}

void AProjector::PostEditChange()
{
    AActor::PostEditChange();
    Detach(1);
    Attach();
}

void AProjector::PostEditMove()
{
    AActor::PostEditMove();
    if (OldLocation != Location)
    {
        Detach(1);
        Attach();
    }
}
