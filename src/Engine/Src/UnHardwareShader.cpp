#include "EngineClasses.h"
#include "UnRenderResource.h"

// 0x000a0056. the shader constants are only written when GUglyHackFlags bit 3 is set.
void UHardwareShader::Serialize(FArchive& Ar)
{
    if ((GUglyHackFlags & 8) || (UMaterial::Serialize(Ar), (GUglyHackFlags & 8)))
    {
        Ar << StreamMapping;
        for (INT i = 0; i < 96; i++)
        {
            INT Type = VSConstants[i].Type;
            Ar << AR_INDEX(Type);
            VSConstants[i].Type = static_cast<BYTE>(Type);
            Ar.Serialize(&VSConstants[i].Value, 16);
        }
        for (INT i = 0; i < 8; i++)
        {
            INT Type = PSConstants[i].Type;
            Ar << AR_INDEX(Type);
            PSConstants[i].Type = static_cast<BYTE>(Type);
            Ar.Serialize(&PSConstants[i].Value, 16);
        }
    }
    if (Ar.GetResourceObject())
    {
        if (VertexShader)
            VertexShader->Serialize(Ar);
        if (PixelShader)
            PixelShader->Serialize(Ar);
    }
}

UHardwareShader::UHardwareShader()
{
    VertexShader = new FHardwareShaderResource(this, 0);
    PixelShader = new FHardwareShaderResource(this, 0);
}

void UHardwareShader::Destroy()
{
    delete VertexShader;
    delete PixelShader;
    VertexShader = nullptr;
    PixelShader = nullptr;
    UMaterial::Destroy();
}

void UHardwareShader::PostEditChange()
{
    VertexShader->Revision++;
    PixelShader->Revision++;
    NumVSConstants = -2;
    NumPSConstants = -3;
}
