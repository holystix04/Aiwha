#include <cstring>

#include "EngineClasses.h"
#include "PortProfile.h"
#include "UnEngineGlobals.h"
#include "UnRender.h"
#include "UnRenderUtil.h"

// ---------------------------------------------------------------------------------------------- serializers

// 0x00062166
static FArchive& operator<<(FArchive& Ar, FDecoInfo& D)
{
    return Ar << D.Location << D.Rotation << D.Scale << D.TempScale << D.Color << D.Distance;
}

// 0x0006952e
static FArchive& operator<<(FArchive& Ar, FDecoSectorInfo& D)
{
    return Ar << D.DecoInfo << D.Location << D.Radius;
}

// 0x00069cde
static FArchive& operator<<(FArchive& Ar, FDecorationLayerData& D)
{
    return Ar << D.Sectors;
}

// 0x00062142
static FArchive& operator<<(FArchive& Ar, FNormalPair& N)
{
    return Ar << N.Normal1 << N.Normal2;
}

// ---------------------------------------------------------------------------------------------- terrain sector

// 0x0006b6b9
void UTerrainSector::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (Ar.Ver() < 94)
    {
        FBox OldBox;
        INT  Unused[4];
        Ar << OldBox;
        Ar.Serialize(Unused, sizeof(Unused));
    }
    Ar << Info << Unknown58 << Unknown5C << Unknown60 << Unknown64;
    if (Ar.Ver() < 117)
    {
        // the eight corners of the old box
        BoundingBox = FBox();
        for (INT i = 0; i < 8; i++)
        {
            FVector Corner;
            Ar << Corner;
            BoundingBox += Corner;
        }
    }
    else
    {
        Ar << BoundingBox;
    }
    Ar << Unknown30;
    if (Ar.Ver() < 89)
    {
        UObject* OldObject = nullptr;
        Ar << OldObject;
    }
    if (Ar.Ver() < 117)
    {
        FRawColorStream OldColors;
        Ar << OldColors;
    }
    // the rest is rebuilt after loading and only counted
    if (Ar.IsLoading())
        Unknown80 = INDEX_NONE;
    if (!Ar.IsLoading() && !Ar.IsSaving())
    {
        Ar << Unknown88 << UnknownA0 << UnknownA4 << UnknownA8 << UnknownAC;
        Ar << Projectors << Unknown28 << Unknown80;
    }
}

// 0x0006a0e1. faithful: the array keeps the freed entries.
void UTerrainSector::Destroy()
{
    Super::Destroy();
    for (INT i = 0; i < Projectors.Num(); i++)
    {
        FStaticMeshProjectorRenderInfo* Entry = Projectors[i];
        if (--Entry->RenderInfo->ReferenceCount == 0)
            delete Entry->RenderInfo;
        delete Entry;
    }
}

// 0x0006b65d
UTerrainSector::UTerrainSector(ATerrainInfo* InInfo, INT InOffsetX, INT InOffsetY, INT InQuadsX, INT InQuadsY)
    : Info(InInfo), Unknown58(InQuadsX), Unknown5C(InQuadsY), Unknown60(InOffsetX), Unknown64(InOffsetY), Unknown80(-1)
{
}

void ATerrainInfo::PrecacheLayerWeights()
{
    INT Count = 0;
    for (; Count < 32; Count++)
    {
        FTerrainLayer& Layer = Layers[Count];
        if (!Layer.Texture || !Layer.AlphaMap || Layer.Texture->IsTransparent() || !Cast<UTexture>(Layer.Texture))
            break;
        UTexture* Weight = Layer.LayerWeightMap;
        if (!Weight || Weight->USize != Layer.AlphaMap->USize || Weight->VSize != Layer.AlphaMap->VSize || Weight->Format != 5)
        {
            Weight = static_cast<UTexture*>(UObject::StaticConstructObject(UTexture::StaticClass(), GetOuter(), NAME_None, RF_Public));
            Layer.LayerWeightMap = Weight;
            Weight->Format = 5;
            Weight->Init(Layer.AlphaMap->USize, Layer.AlphaMap->VSize);
            Weight->PostLoad();
            Weight->LODSet = 0;
        }
    }
    if (!Count)
        return;
    Layers[0].LayerWeightMap->Mips[0].DataArray.Load();
    Layers[0].LayerWeightMap->Clear(0xffffffff);
    for (INT i = 1; i < Count; i++)
    {
        Layers[i].LayerWeightMap->Mips[0].DataArray.Load();
        Layers[i].LayerWeightMap->ArithOp(Layers[i].AlphaMap, 4);
        for (INT j = 0; j < i; j++)
            Layers[j].LayerWeightMap->ArithOp(Layers[i].AlphaMap, 5);
    }
}

// 0x00062985. the layer's world to texture matrix.
void ATerrainInfo::CalcLayerTexCoords()
{
    const auto Dot = [](const FVector& A, const FVector& B) { return A.X * B.X + A.Y * B.Y + A.Z * B.Z; };
    for (INT i = 0; i < 32; i++)
    {
        FTerrainLayer& Layer = Layers[i];
        if (!Layer.Texture || !Layer.AlphaMap)
            continue;
        if (Layer.AlphaMap->Format == 0)
        {
            FColor* Colors = &Layer.AlphaMap->Palette->Colors[0];
            for (INT c = 0; c < 256; c++)
                Colors[c].A = Colors[c].R;
        }

        const INT Rotation = static_cast<INT>(Layer.TextureRotation);
        const FLOAT RotSin = GMath.SinTab(Rotation);
        const FLOAT RotCos = GMath.CosTab(Rotation);

        const FVector H0 = ToHeightmap[0];
        const FVector H1 = ToHeightmap[1];
        const FVector H2 = ToHeightmap[2];
        const FVector H3 = ToHeightmap[3];
        const auto Transform = [&](const FVector& V) { return H1 * V.X + H2 * V.Y + H3 * V.Z; };

        const FVector Moved(Dot(H0, H1), Dot(H0, H2), Dot(H0, H3));
        const FVector Pan(Layer.UPan * Layer.UScale, Layer.VPan * Layer.VScale, 0.f);
        const FVector WorldPan(Dot(Pan, ToWorld[1]), Dot(Pan, ToWorld[2]), Dot(Pan, ToWorld[3]));

        FVector Origin = Transform(Moved) + WorldPan;
        FVector XAxis = Transform(FVector(RotCos, RotSin, 0.f)) * (1.f / Layer.UScale);
        FVector YAxis = Transform(FVector(-RotSin, RotCos, 0.f)) * (1.f / Layer.VScale);
        FVector ZAxis = Transform(FVector(0.f, 0.f, 1.f));

        if (Layer.TextureMapAxis == 1)
        {
            Origin = FVector(Origin.Y, Origin.Z, Origin.X);
            XAxis = FVector(XAxis.Z, XAxis.Y, XAxis.X);
            YAxis = FVector(YAxis.Y, YAxis.X, YAxis.Z);
            ZAxis = FVector(ZAxis.X, ZAxis.Z, ZAxis.Y);
        }
        else if (Layer.TextureMapAxis == 2)
        {
            Origin = FVector(Origin.Z, Origin.Y, Origin.X);
            XAxis = FVector(XAxis.Z, XAxis.Y, XAxis.X);
            ZAxis = FVector(ZAxis.Z, ZAxis.Y, ZAxis.X);
        }

        const auto Rotate = [&](FVector V)
        {
            const FLOAT RollS = GMath.SinTab(Layer.LayerRotation.Roll);
            const FLOAT RollC = GMath.CosTab(Layer.LayerRotation.Roll);
            V = FVector(V.X, V.Z * RollS + V.Y * RollC, V.Z * RollC - V.Y * RollS);
            const FLOAT PitchS = GMath.SinTab(Layer.LayerRotation.Pitch);
            const FLOAT PitchC = GMath.CosTab(Layer.LayerRotation.Pitch);
            V = FVector(V.X * PitchC - V.Z * PitchS, V.Y, V.Z * PitchC + V.X * PitchS);
            const FLOAT YawS = GMath.SinTab(Layer.LayerRotation.Yaw);
            const FLOAT YawC = GMath.CosTab(Layer.LayerRotation.Yaw);
            return FVector(V.X * YawC - V.Y * YawS, V.X * YawS + V.Y * YawC, V.Z);
        };
        const FVector BX = Rotate(FVector(1.f, 0.f, 0.f));
        const FVector BY = Rotate(FVector(0.f, 1.f, 0.f));
        const FVector BZ = Rotate(FVector(0.f, 0.f, 1.f));
        const auto Into = [&](const FVector& V) { return FVector(Dot(V, BX), Dot(V, BY), Dot(V, BZ)); };

        FCoords Result;
        Result.Origin = Into(Origin);
        Result.XAxis = Into(XAxis);
        Result.YAxis = Into(YAxis);
        Result.ZAxis = Into(ZAxis);
        Layer.TerrainMatrix = Result.Matrix();
    }
}

_WORD ATerrainInfo::GetHeightmap(INT X, INT Y)
{
    const INT Index = TerrainMap->USize * Y + X;
    const BYTE* Data = TerrainMap->Mips[0].DataArray.GetData();
    if (TerrainMap->Format == 0)
        return static_cast<_WORD>(Data[Index] << 8);
    if (TerrainMap->Format == 10)
        return reinterpret_cast<const _WORD*>(Data)[Index];
    return 0;
}

FVector ATerrainInfo::HeightmapToWorld(const FVector& V) const
{
    const FVector P = V - ToWorld[0];
    return FVector(P | ToWorld[1], P | ToWorld[2], P | ToWorld[3]);
}

// 0x000617ed, the normal only
static FVector TriangleNormal(const FVector& A, const FVector& B, const FVector& C)
{
    return ((B - A) ^ (C - A)).SafeNormal();
}

void ATerrainInfo::UpdateVertices(FLOAT Time, INT StartX, INT StartY, INT EndX, INT EndY)
{
    if (!TerrainMap)
        return;
    const INT Total = HeightmapX * HeightmapY;
    if (Vertices.Num() < Total)
        Vertices.AddZeroed(Total - Vertices.Num());
    if (FaceNormals.Num() < Total)
        FaceNormals.AddZeroed(Total - FaceNormals.Num());
    if (VertexColors.Num() < Total)
    {
        VertexColors.Empty();
        VertexColors.Add(Total);
        for (INT i = 0; i < VertexColors.Num(); i++)
            *reinterpret_cast<DWORD*>(&VertexColors[i]) = 0xffffffff;
    }

    TerrainMap->Mips[0].DataArray.Load();
    for (INT y = StartY; y < EndY; y++)
    {
        for (INT x = StartX; x < EndX; x++)
        {
            FVector& Vertex = Vertices[HeightmapX * y + x];
            Vertex = HeightmapToWorld(FVector(static_cast<FLOAT>(x), static_cast<FLOAT>(y), static_cast<FLOAT>(GetHeightmap(x, y))));
            if (x > 0 && y > 0)
            {
                const FVector& V00 = Vertices[HeightmapX * (y - 1) + x - 1];
                const FVector& V10 = Vertices[HeightmapX * (y - 1) + x];
                const FVector& V01 = Vertices[HeightmapX * y + x - 1];
                FNormalPair& Pair = FaceNormals[HeightmapX * (y - 1) + x - 1];
                if (!GetEdgeTurnBitmap(x - 1, y - 1))
                {
                    Pair.Normal1 = TriangleNormal(V00, V10, Vertex);
                    Pair.Normal2 = TriangleNormal(V00, Vertex, V01);
                }
                else
                {
                    Pair.Normal1 = TriangleNormal(V00, V10, V01);
                    Pair.Normal2 = TriangleNormal(V01, V10, Vertex);
                }
            }
        }
    }
    for (INT i = 0; i < 32; i++)
    {
        if (!Layers[i].Texture || !Layers[i].AlphaMap)
            return;
        Layers[i].AlphaMap->Mips[0].DataArray.Load();
    }
}

FVector ATerrainInfo::GetVertexNormal(INT X, INT Y)
{
    if (FaceNormals.Num() < 1)
        return GetVertexFromStreamData(X, Y)->Normal.Unpack();
    const auto AddPair = [](FVector& Sum, const FNormalPair& Pair) { Sum = Sum + Pair.Normal1 + Pair.Normal2; };
    FVector Sum(0.f, 0.f, 0.f);
    const INT Index = HeightmapX * Y + X;
    AddPair(Sum, FaceNormals[Index]);
    if (X > 0)
        AddPair(Sum, FaceNormals[Index - 1]);
    if (Y > 0)
    {
        const INT Above = HeightmapX * (Y - 1) + X;
        AddPair(Sum, FaceNormals[Above]);
        if (X > 0)
            AddPair(Sum, FaceNormals[Above - 1]);
    }
    const FVector Normal = Sum.SafeNormal();
    return Inverted ? -Normal : Normal;
}

// UnTex.cpp
void* GetStaticTextureRawData(UTexture* Texture, INT MipIndex);

BYTE ATerrainInfo::GetLayerAlpha(INT X, INT Y, INT Layer, UTexture* Texture)
{
    if (!Texture)
    {
        Texture = Layer == INDEX_NONE ? TerrainMap : Layers[Layer].AlphaMap;
        if (!Texture)
            return 0;
    }
    if (Layer != -2)
    {
        X = Texture->USize * X / HeightmapX;
        Y = Texture->VSize * Y / HeightmapY;
    }
    if (X > Texture->USize - 1)
        X = Texture->USize - 1;
    if (Y > Texture->VSize - 1)
        Y = Texture->VSize - 1;
    // pc (engine 0x10533050): the pixels come through the texture's static render interface, which loads a mip still
    // left in the file. the xbox read the mip as it was and found nothing in one not loaded.
    const BYTE* Data = static_cast<const BYTE*>(GetStaticTextureRawData(Texture, 0));
    if (!Data)
        return 0;
    const INT Index = Texture->USize * Y + X;
    if (Texture->Format == 0)
        return Texture->Palette->Colors[Data[Index]].R;
    if (Texture->Format == 5)
        return Data[Index * 4 + 3];
    if (Texture->Format == 9)
        return Data[Index];
    return 0;
}

INT UTerrainSector::GetGlobalVertex(INT X, INT Y)
{
    return (Unknown64 + Y) * Info->HeightmapX + Unknown60 + X;
}

UBOOL UTerrainSector::IsLayerUniform(INT Layer, BYTE Value)
{
    UTexture* Alpha = Info->Layers[Layer].AlphaMap;
    const FLOAT Scale = static_cast<FLOAT>(Alpha->USize) / static_cast<FLOAT>(Info->HeightmapX);
    const INT EndX = appCeil(static_cast<FLOAT>(Unknown58 + Unknown60) * Scale);
    const INT EndY = appCeil(static_cast<FLOAT>(Unknown5C + Unknown64) * Scale);
    for (INT x = appFloor(static_cast<FLOAT>(Unknown60) * Scale); x <= EndX; x++)
        for (INT y = appFloor(static_cast<FLOAT>(Unknown64) * Scale); y <= EndY; y++)
            if (Info->GetLayerAlpha(x, y, -2, Alpha) != Value)
                return 0;
    return 1;
}

// every alpha sample under one of a quad's two triangles; stops when Visit returns true
template <class TVisit>
static UBOOL AnyTriangleSample(ATerrainInfo* Info, UTerrainSector* Sector, UTexture* Alpha, INT X, INT Y, INT Triangle, INT Turned, TVisit Visit)
{
    const auto Sample = [&](INT SX, INT SY) { return Visit(Info->GetLayerAlpha(SX, SY, -2, Alpha)); };
    if (static_cast<FLOAT>(Alpha->USize) == static_cast<FLOAT>(Info->HeightmapX))
    {
        const INT GX = Sector->Unknown60 + X;
        const INT GY = Sector->Unknown64 + Y;
        if (!Turned)
        {
            if (!Triangle)
                return Sample(GX, GY) || Sample(GX, GY + 1) || Sample(GX + 1, GY + 1);
            return Sample(GX, GY) || Sample(GX + 1, GY + 1) || Sample(GX + 1, GY);
        }
        if (!Triangle)
            return Sample(GX, GY) || Sample(GX, GY + 1) || Sample(GX + 1, GY);
        return Sample(GX, GY + 1) || Sample(GX + 1, GY + 1) || Sample(GX + 1, GY);
    }

    const FLOAT Scale = static_cast<FLOAT>(Alpha->USize) / static_cast<FLOAT>(Info->HeightmapX);
    const INT StartX = appFloor(static_cast<FLOAT>(Sector->Unknown60 + X) * Scale);
    const INT StartY = appFloor(static_cast<FLOAT>(Sector->Unknown64 + Y) * Scale);
    const INT Size = appCeil(static_cast<FLOAT>(X + 1 + Sector->Unknown60) * Scale) - StartX;
    for (INT a = 0; a <= Size; a++)
    {
        INT First, Last;
        if (!Turned)
        {
            First = Triangle ? 0 : a;
            Last = Triangle ? a : Size;
        }
        else
        {
            First = Triangle ? Size - a : 0;
            Last = Triangle ? Size : Size - a;
        }
        for (INT b = First; b <= Last; b++)
            if (Sample(a + StartX, b + StartY))
                return 1;
    }
    return 0;
}

UBOOL UTerrainSector::IsTriangleVisible(INT Pass, INT X, INT Y, INT Triangle, INT Turned)
{
    const FTerrainRenderCombination& Combination = Info->RenderCombinations[Unknown28[Pass].Unknown4];
    if (Combination.Unknown8 == 2)
    {
        for (INT l = 0; l < Combination.Unknown0.Num(); l++)
        {
            UTexture* Alpha = Info->Layers[Combination.Unknown0[l]].AlphaMap;
            if (!AnyTriangleSample(Info, this, Alpha, X, Y, Triangle, Turned, [](BYTE Value) { return Value != 0; }))
                continue;
            // drawn unless an opaque layer in a later pass covers it
            for (INT Later = Pass + 1; Later < Unknown28.Num(); Later++)
            {
                const FTerrainRenderCombination& Cover = Info->RenderCombinations[Unknown28[Later].Unknown4];
                for (INT c = 0; c < Cover.Unknown0.Num(); c++)
                {
                    const FTerrainLayer& Layer = Info->Layers[Cover.Unknown0[c]];
                    if (Layer.Texture->IsTransparent())
                        continue;
                    if (!AnyTriangleSample(Info, this, Layer.AlphaMap, X, Y, Triangle, Turned, [](BYTE Value) { return Value != 0xff; }))
                        return 0;
                }
            }
            return 1;
        }
        return 0;
    }

    if (Pass == 0)
        return 1;
    const INT GX = Unknown60 + X;
    const INT GY = Unknown64 + Y;
    for (INT l = 0; l < Combination.Unknown0.Num(); l++)
    {
        UTexture* Weight = Info->Layers[Combination.Unknown0[l]].LayerWeightMap;
        const auto IsBlack = [&](INT SX, INT SY)
        {
            DWORD Pixel = 0;
            const DWORD* Data = reinterpret_cast<const DWORD*>(Weight->Mips[0].DataArray.GetData());
            if (Data && Weight->Format == 5)
                Pixel = Data[Weight->USize * (Weight->VSize * SY / Info->HeightmapY) + Weight->USize * SX / Info->HeightmapX];
            return Pixel == 0xff000000;
        };
        if (!IsBlack(GX, GY) || !IsBlack(GX + 1, GY) || !IsBlack(GX + 1, GY + 1) || !IsBlack(GX, GY + 1))
            return 1;
    }
    return 0;
}

// 0x001612eb
static FLOAT LightFalloff(const FVector& ToLight, const FVector& Normal, FLOAT Distance, FLOAT Radius, FLOAT InnerRadius)
{
    if ((ToLight | Normal) <= 0.f || Radius < Distance)
        return 0.f;
    FLOAT Atten = 1.f - (Distance - InnerRadius) / (Radius - InnerRadius);
    if (Atten < 0.f)
        Atten = 0.f;
    else if (Atten >= 1.f)
        Atten = 1.f;
    FLOAT Value = Atten * 2.f * ((Normal | ToLight) * (1.f / Distance));
    if (Value < 0.f)
        Value = 0.f;
    else if (Value >= 1.f)
        Value = 1.f;
    return Value + Value;
}

FLOAT FDynamicLight::SampleIntensity(const FVector& Point, const FVector& Normal, UBOOL bShadowed) const
{
    const auto Saturate = [](FLOAT V) { return V < 0.f ? 0.f : (V >= 1.f ? 1.f : V); };
    const BYTE Effect = Actor->LightEffect;
    if (Effect == 19)
    {
        const FLOAT Dot = Direction | Normal;
        if (Dot < 0.f && !bShadowed)
            return Dot * -2.f;
        return 0.f;
    }
    const FVector ToLight = Position - Point;
    const FLOAT DistanceSquared = ToLight | ToLight;
    const FLOAT Distance = appSqrt(DistanceSquared);
    if (Effect == 17)
    {
        if (Distance >= Radius || bShadowed)
            return 0.f;
        const FLOAT Value = 1.f - (ToLight.X * ToLight.X + ToLight.Y * ToLight.Y) / (Radius * Radius);
        return (Value > 0.f ? Value : 0.f) * 2.f;
    }
    if (Effect == 13 || Effect == 20)
    {
        if (Distance >= Radius)
            return 0.f;
        if ((Normal | ToLight) > 0.f && !bShadowed)
            return (1.f - Saturate((Distance - InnerRadius) / (Radius - InnerRadius))) * 2.f;
        if (!Actor->ShadowAmbient)
            return 0.f;
        const FLOAT Scale = Radius > 1.f ? Radius : 1.f;
        FLOAT Value = 1.f - (1.f / Scale) * Distance;
        if (Value < 0.f)
            Value = 0.f;
        FLOAT Ambient = Actor->ShadowAmbient * (1.f / 255.f);
        if (Value < Ambient)
            Ambient = Value;
        return ((1.f - Saturate(Value)) * (Value - Ambient) + Ambient) * 2.f;
    }

    const auto Falloff = [&]()
    {
        return Radius < Distance ? 0.f : Saturate(1.f - (Distance - InnerRadius) / (Radius - InnerRadius)) * 2.f;
    };
    if (Actor->LightCone)
    {
        const FLOAT Cone = 1.f - Actor->LightCone * 0.00390625f;
        const FLOAT Dot = Direction | (-ToLight);
        const FLOAT Scale = 1.f / (1.f - Cone);
        const FLOAT Lit = LightFalloff(ToLight, Normal, Distance, Radius, InnerRadius);
        if (Dot <= 0.f || Dot * Dot <= Cone * Cone * DistanceSquared)
            return 0.f;
        const FLOAT Edge = (Dot / Distance) * Scale - Scale * Cone;
        if (!Actor->ShadowAmbient)
            return (Lit > 0.f && !bShadowed) ? Edge * Edge * Lit : 0.f;
        const FLOAT Ambient = Actor->ShadowAmbient * (1.f / 255.f);
        const FLOAT Facing = Normal | ToLight;
        if (Facing >= 0.f && !bShadowed)
        {
            const FLOAT Term = Facing / (Distance * 1.0001f);
            return ((Term - Ambient * Term) + Ambient) * Falloff() * (Edge * Edge);
        }
        return Falloff() * (Edge * Edge) * Ambient;
    }

    if (!Actor->ShadowAmbient)
    {
        if ((Normal | ToLight) > 0.f && !bShadowed)
            return LightFalloff(ToLight, Normal, Distance, Radius, InnerRadius);
        return 0.f;
    }
    const FLOAT Ambient = Actor->ShadowAmbient * (1.f / 255.f);
    const FLOAT Facing = Normal | ToLight;
    if (Facing > 0.f && !bShadowed)
    {
        const FLOAT Term = Facing / (appSqrt(Normal | Normal) * Distance * 1.0001f);
        return ((Term - Ambient * Term) + Ambient) * Falloff();
    }
    return Falloff() * Ambient;
}

void UTerrainSector::StaticLight(UBOOL bForce)
{
    if (!bForce)
    {
        UBOOL bChanged = 0;
        for (INT i = 0; i < Unknown30.Num() && !bChanged; i++)
            
        {
            AActor* Light = static_cast<AActor*>(Unknown30[i].Unknown0);
            bChanged = Light && (Light->bLightChanged || Light->bDynamicLight);
        }
        if (!bChanged)
            return;
    }

    AZoneInfo* Zone = Info->Region.Zone;
    const FLOAT Brightness = Zone->Level->Brightness;
    const FPlane Ambient = FGetHSV(Zone->AmbientHue, Zone->AmbientSaturation, Zone->AmbientBrightness);
    const INT LastVertex = (Unknown5C + 1) * (Unknown58 + 1) + Unknown84;
    FTerrainVertexStream& Stream = Info->VertexStreams[Unknown80];
    const auto ClampByte = [](INT V) { return static_cast<BYTE>(V > 0xff ? 0xff : V); };
    const BYTE B = ClampByte(static_cast<INT>(Ambient.Z * Brightness * 0.5f * 255.f));
    const BYTE G = ClampByte(static_cast<INT>(Ambient.Y * Brightness * 0.5f * 255.f));
    const BYTE R = ClampByte(static_cast<INT>(Brightness * Ambient.X * 0.5f * 255.f));
    for (INT v = Unknown84; v < LastVertex; v++)
        Stream.Vertices[v].Color = FColor(B, G, R, 0xff);

    for (INT l = 0; l < Unknown30.Num(); l++)
    {
        FTerrainSectorUnknown30& Entry = Unknown30[l];
        FDynamicLight Light(static_cast<AActor*>(Entry.Unknown0));
        INT Byte = 0;
        BYTE Bit = 1;
        for (INT v = Unknown84; v < LastVertex; v++)
        {
            FTerrainVertex& Vertex = Stream.Vertices[v];
            const UBOOL bShadowed = !(Entry.Unknown4[Byte] & Bit);
            const FLOAT Intensity = Light.SampleIntensity(Vertex.Position, Vertex.Normal.Unpack(), bShadowed);
            const FColor Add{ FPlane(Light.Color.X * Intensity * 0.5f, Light.Color.Y * Intensity * 0.5f, Light.Color.Z * Intensity * 0.5f, Light.Color.W * Intensity * 0.5f) };
            const auto AddByte = [](BYTE X, BYTE Y) { const INT Sum = X + Y; return static_cast<BYTE>(Sum > 255 ? 255 : Sum); };
            Vertex.Color = FColor(AddByte(Vertex.Color.B, Add.B), AddByte(Vertex.Color.G, Add.G), AddByte(Vertex.Color.R, Add.R), AddByte(Vertex.Color.A, Add.A));
            Bit = static_cast<BYTE>(Bit << 1);
            if (!Bit)
            {
                Byte++;
                Bit = 1;
            }
        }
    }
    Stream.Revision++;

    for (INT y = 0; y <= Unknown5C; y++)
        for (INT x = 0; x <= Unknown58; x++)
            Info->VertexColors[GetGlobalVertex(x, y)] = Stream.Vertices[(Unknown58 + 1) * y + x + Unknown84].Color;
}

INT ATerrainInfo::GetRenderCombination(TArray<INT>& InLayers, INT RenderMethod)
{
    for (INT i = 0; i < RenderCombinations.Num(); i++)
    {
        FTerrainRenderCombination& Combination = RenderCombinations[i];
        if (Combination.Unknown8 != RenderMethod || Combination.Unknown0.Num() != InLayers.Num())
            continue;
        UBOOL bSame = 1;
        for (INT l = 0; l < InLayers.Num() && bSame; l++)
            bSame = InLayers[l] == Combination.Unknown0[l];
        if (bSame)
            return i;
    }
    const INT Index = RenderCombinations.AddZeroed();
    FTerrainRenderCombination& Added = RenderCombinations[Index];
    Added.UnknownC = nullptr;
    Added.Unknown0.Add(InLayers.Num());
    memcpy(Added.Unknown0.GetData(), InLayers.GetData(), InLayers.Num() * sizeof(INT));
    Added.Unknown8 = static_cast<BYTE>(RenderMethod);
    return Index;
}

// a texture's pixel at a heightmap point, or 0 when it is not rgba
static DWORD SampleTexturePixel(ATerrainInfo* Info, UTexture* Texture, INT X, INT Y)
{
    const DWORD* Data = reinterpret_cast<const DWORD*>(Texture->Mips[0].DataArray.GetData());
    if (!Data || Texture->Format != 5)
        return 0;
    return Data[Texture->USize * (Texture->VSize * Y / Info->HeightmapY) + Texture->USize * X / Info->HeightmapX];
}

void ATerrainInfo::GenerateDecorations(INT iSector)
{
    if (!DecoLayerData.Num())
    {
        DecoLayerData.AddZeroed(DecoLayers.Num());
        for (INT l = 0; l < DecoLayers.Num(); l++)
            DecoLayerData[l].Sectors.AddZeroed(Sectors.Num());
    }

    UTerrainSector* Sector = Sectors[iSector];
    const auto RangeRand = [](const FRange& Range) { return (Range.Min - Range.Max) * appSRand() + Range.Max; };
    const auto Vertex = [&](INT X, INT Y) -> const FVector& { return Vertices[Sector->GetGlobalVertex(X, Y)]; };
    for (INT l = 0; l < DecoLayers.Num(); l++)
    {
        FDecorationLayer& Layer = DecoLayers[l];
        FDecoSectorInfo& Out = DecoLayerData[l].Sectors[iSector];
        Out.DecoInfo.Empty();
        Out.Location = Sector->Location;
        Out.Radius = Sector->Radius;
        if (!Layer.StaticMesh || !Layer.DensityMap)
            continue;
        appSRandInit(Layer.Seed);
        INT Count = 0;
        for (INT y = 0; y < Sector->Unknown5C; y++)
        {
            for (INT x = 0; x < Sector->Unknown58; x++)
            {
                const INT GX = Sector->Unknown60 + x;
                const INT GY = Sector->Unknown64 + y;
                if (!Layer.ShowOnInvisibleTerrain && !GetQuadVisibilityBitmap(GX, GY))
                    continue;
                for (INT q = 0; q < Layer.MaxPerQuad; q++)
                {
                    const FLOAT Density = GetLayerAlpha(GX, GY, 0, Layer.DensityMap) * (1.f / 255.f);
                    const FLOAT Roll = appSRand();
                    if (!(Roll < RangeRand(Layer.DensityMultiplier) * Density))
                        continue;
                    const INT Index = Out.DecoInfo.AddZeroed();
                    FDecoInfo& Info = Out.DecoInfo[Index];
                    const FLOAT U = appSRand();
                    const FLOAT V = appSRand();
                    FVector Position;
                    FVector Normal;
                    if (U <= V)
                    {
                        const FVector& Base = Vertex(x, y + 1);
                        const FVector D1 = Vertex(x, y) - Base;
                        const FVector D2 = Vertex(x + 1, y + 1) - Base;
                        Position = Base + D1 * U + D2 * (1.f - V);
                        Normal = (D1 ^ D2).SafeNormal();
                    }
                    else
                    {
                        const FVector& Base = Vertex(x + 1, y);
                        const FVector D1 = Vertex(x, y) - Base;
                        const FVector D2 = Vertex(x + 1, y + 1) - Base;
                        Position = Base + D1 * (1.f - U) + D2 * V;
                        Normal = (D1 ^ D2).SafeNormal();
                    }
                    if (Normal.Z < 0.f)
                        Normal = -Normal;
                    if (Inverted)
                        Normal = -Normal;
                    if (!Layer.AlignToTerrain)
                        Normal = FVector(0.f, 0.f, Inverted ? -1.f : 1.f);

                    FRotator Rotation = Normal.Rotation();
                    Rotation.Pitch -= 0x4000;
                    if (Layer.RandomYaw)
                        Rotation.Yaw = static_cast<INT>(appSRand() * 65535.f);
                    Info.Location = Position + Normal * DecoLayerOffset;
                    Info.Rotation = Rotation;
                    const FLOAT ScaleZ = RangeRand(Layer.ScaleMultiplier.Z);
                    const FLOAT ScaleY = RangeRand(Layer.ScaleMultiplier.Y);
                    const FLOAT ScaleX = RangeRand(Layer.ScaleMultiplier.X);
                    Info.Scale = FVector(ScaleX, ScaleY, ScaleZ);
                    Info.Distance = Count++;
                    const FLOAT ToUnit = 1.f / 255.f;
                    if (Layer.ScaleMap)
                    {
                        const DWORD Pixel = SampleTexturePixel(this, Layer.ScaleMap, GX, GY);
                        Info.Scale.X *= ((Pixel >> 16) & 0xff) * ToUnit;
                        Info.Scale.Y *= ((Pixel >> 8) & 0xff) * ToUnit;
                        Info.Scale.Z *= (Pixel & 0xff) * ToUnit;
                    }
                    if (Layer.DisregardTerrainLighting)
                        *reinterpret_cast<DWORD*>(&Info.Color) = 0xff7f7f7f;
                    else
                        Info.Color = VertexStreams[Sector->Unknown80].Vertices[Sector->Unknown84 + (Sector->Unknown58 + 1) * y + x].Color;
                    if (Layer.ColorMap)
                    {
                        const DWORD Pixel = SampleTexturePixel(this, Layer.ColorMap, GX, GY);
                        Info.Color.R = static_cast<BYTE>(static_cast<INT>(Info.Color.R * (((Pixel >> 16) & 0xff) * ToUnit)));
                        Info.Color.G = static_cast<BYTE>(static_cast<INT>(Info.Color.G * (((Pixel >> 8) & 0xff) * ToUnit)));
                        Info.Color.B = static_cast<BYTE>(static_cast<INT>(Info.Color.B * ((Pixel & 0xff) * ToUnit)));
                    }
                }
            }
        }
    }
}

void UTerrainSector::GenerateTriangles()
{
    if (!Info->TerrainMap)
        return;
    const INT NumVertices = (Unknown5C + 1) * (Unknown58 + 1);
    if (Unknown80 == INDEX_NONE)
    {
        for (INT i = 0; i < Info->VertexStreams.Num(); i++)
            if (Info->VertexStreams[i].Vertices.Num() + NumVertices < 0xffff)
            {
                Unknown80 = i;
                break;
            }
        if (Unknown80 == INDEX_NONE)
        {
            Unknown80 = Info->VertexStreams.Add();
            new (&Info->VertexStreams[Unknown80]) FTerrainVertexStream();
        }
        Unknown84 = static_cast<_WORD>(Info->VertexStreams[Unknown80].Vertices.Num());
        Info->VertexStreams[Unknown80].Vertices.Add(NumVertices);
    }

    BoundingBox = FBox();
    FTerrainVertexStream& Stream = Info->VertexStreams[Unknown80];
    FTerrainVertex* Out = &Stream.Vertices[Unknown84];
    for (INT y = 0; y <= Unknown5C; y++)
    {
        for (INT x = 0; x <= Unknown58; x++, Out++)
        {
            const INT Global = GetGlobalVertex(x, y);
            BoundingBox += Info->Vertices[Global];
            Out->Position = Info->Vertices[Global];
            const FVector Normal = Info->GetVertexNormal(Unknown60 + x, Unknown64 + y);
            Out->Normal = FPackedNormal(Normal.X, Normal.Y, Normal.Z);
            Out->Color = Info->VertexColors[Global];
            Out->U = (static_cast<FLOAT>(Unknown60 + x) + 0.5f) / static_cast<FLOAT>(Info->HeightmapX);
            Out->V = (static_cast<FLOAT>(Unknown64 + y) + 0.5f) / static_cast<FLOAT>(Info->HeightmapY);
        }
    }
    Stream.Revision++;

    TArray<INT> UsedLayers;
    for (INT i = 0; i < 32; i++)
    {
        if (!Info->Layers[i].AlphaMap || !Info->Layers[i].Texture)
            break;
        // skipped when it is empty, or an opaque layer above covers it
        UBOOL bHidden = IsLayerUniform(i, 0);
        INT Next = i;
        while (!bHidden)
        {
            UBOOL bTransparent;
            do
            {
                Next++;
                if (Next > 31 || !Info->Layers[Next].AlphaMap || !Info->Layers[Next].Texture)
                    goto Used;
                bTransparent = Info->Layers[Next].Texture->IsTransparent();
            } while (bTransparent);
            bHidden = IsLayerUniform(Next, 0xff);
        }
        continue;
    Used:
        UsedLayers.AddItem(i);
    }

    const INT MaxLayers = Info->Level->XLevel->Engine->GRenDev ? Info->Level->XLevel->Engine->GRenDev->GetRenderCaps()->MaxSimultaneousTerrainLayers : 1;
    Unknown28.Empty();

    const auto LayerTexture = [&](INT Slot) { return Cast<UTexture>(Info->Layers[UsedLayers[Slot]].Texture); };
    const auto AddPass = [&](TArray<INT>& Layers, INT RenderMethod)
    {
        const INT Index = Unknown28.AddZeroed();
        new (&Unknown28[Index]) FTerrainSectorUnknown28();
        Unknown28[Index].Unknown4 = Info->GetRenderCombination(Layers, RenderMethod);
        Layers.Empty();
    };

    TArray<INT> Current;
    UBOOL bHadBlend = 0;
    for (INT l = 0; l < UsedLayers.Num(); l++)
    {
        UTexture* Texture = LayerTexture(l);
        if (!bHadBlend && Texture && !Texture->IsTransparent() && !GSwapRedBlue)
        {
            while (l < UsedLayers.Num())
            {
                UTexture* Candidate = LayerTexture(l);
                if (!Candidate || Candidate->IsTransparent())
                {
                    l--;
                    break;
                }
                Current.AddItem(UsedLayers[l]);
                if (MaxLayers <= Current.Num())
                    break;
                l++;
                if (UsedLayers.Num() <= l)
                    break;
            }
            if (Current.Num())
            {
                const INT Method = (Current.Num() >= 3 && Info->Level->XLevel->Engine->GRenDev->GetRenderCaps()->PixelShaderVersion) ? 1 : 0;
                AddPass(Current, Method);
            }
        }
        else
        {
            Current.AddItem(UsedLayers[l]);
            AddPass(Current, 2);
            bHadBlend = 1;
        }
    }

    for (INT p = 0; p < Unknown28.Num(); p++)
    {
        FTerrainSectorUnknown28& Pass = Unknown28[p];
        Pass.Unknown8.Empty();
        Pass.Unknown10 = 0;
        const auto Add = [&](INT A, INT B, INT C)
        {
            Pass.Unknown8.AddItem(static_cast<_WORD>(A));
            Pass.Unknown8.AddItem(static_cast<_WORD>(B));
            Pass.Unknown8.AddItem(static_cast<_WORD>(C));
            Pass.Unknown10++;
        };
        for (INT y = 0; y < Unknown5C; y++)
        {
            for (INT x = 0; x < Unknown58; x++)
            {
                const INT GX = Unknown60 + x;
                const INT GY = Unknown64 + y;
                if (!Info->GetQuadVisibilityBitmap(GX, GY))
                    continue;
                const INT V0 = (Unknown58 + 1) * y + Unknown84 + x;
                const INT V1 = V0 + 1;
                const INT V2 = (y + 1) * (Unknown58 + 1) + Unknown84 + 1 + x;
                const INT V3 = V2 - 1;
                if (!Info->GetEdgeTurnBitmap(GX, GY))
                {
                    if (p == 0 || IsTriangleVisible(p, x, y, 0, 0))
                        Add(V0, V3, V2);
                    if (p == 0 || IsTriangleVisible(p, x, y, 1, 0))
                        Add(V0, V2, V1);
                }
                else
                {
                    if (p == 0 || IsTriangleVisible(p, x, y, 0, 1))
                        Add(V0, V3, V1);
                    if (p == 0 || IsTriangleVisible(p, x, y, 1, 1))
                        Add(V3, V2, V1);
                }
            }
        }
        Pass.Unknown14 = Pass.Unknown8.Num();
        if (!Pass.Unknown14)
        {
            Unknown28.Remove(p);
            p--;
            continue;
        }
        Pass.Unknown18 = 0x7fffffff;
        Pass.Unknown1C = 0;
        for (INT i = 0; i < Pass.Unknown14; i++)
        {
            const INT Index = Pass.Unknown8[i];
            if (Index < Pass.Unknown18)
                Pass.Unknown18 = Index;
            if (Index > Pass.Unknown1C)
                Pass.Unknown1C = Index;
        }
    }

    Unknown88.Indices.Empty(Unknown5C * Unknown58 * 6);
    UnknownA0 = 0;
    for (INT y = 0; y < Unknown5C; y++)
    {
        for (INT x = 0; x < Unknown58; x++)
        {
            const INT GX = Unknown60 + x;
            const INT GY = Unknown64 + y;
            if (!Info->GetQuadVisibilityBitmap(GX, GY))
                continue;
            const INT V0 = (Unknown58 + 1) * y + Unknown84 + x;
            const INT V1 = V0 + 1;
            const INT V2 = (y + 1) * (Unknown58 + 1) + Unknown84 + 1 + x;
            const INT V3 = V2 - 1;
            const INT List[2][6] = { { V0, V3, V2, V0, V2, V1 }, { V0, V3, V1, V3, V2, V1 } };
            const INT* Order = List[Info->GetEdgeTurnBitmap(GX, GY) ? 1 : 0];
            for (INT i = 0; i < 6; i++)
                Unknown88.Indices.AddItem(static_cast<_WORD>(Order[i]));
            UnknownA0 += 2;
        }
    }
    UnknownA4 = Unknown88.Indices.Num();
    UnknownA8 = 0x7fffffff;
    UnknownAC = 0;
    for (INT i = 0; i < UnknownA4; i++)
    {
        const INT Index = Unknown88.Indices[i];
        if (Index < UnknownA8)
            UnknownA8 = Index;
        if (Index > UnknownAC)
            UnknownAC = Index;
    }
    Unknown88.Revision++;

    const FVector A = Info->Vertices[Info->HeightmapX * Unknown64 + Unknown60];
    const FVector B = Info->Vertices[(Unknown5C + Unknown64) * Info->HeightmapX + Unknown60];
    const FVector C = Info->Vertices[Unknown58 + Info->HeightmapX * Unknown64 + Unknown60];
    Location = A + (B - A) * 0.5f + (C - A) * 0.5f;
    Radius = (A - Location).Size();

    INT iSector;
    if (Info->Sectors.FindItem(this, iSector))
        Info->GenerateDecorations(iSector);
    Unknown28.Shrink();
    Unknown88.Indices.Shrink();
}

void ATerrainInfo::UpdateSectors(INT StartX, INT StartY, INT EndX, INT EndY, UBOOL bUpdateLighting)
{
    for (INT i = 0; i < Sectors.Num(); i++)
    {
        UTerrainSector* Sector = Sectors[i];
        if (Sector->Unknown60 <= EndX && Sector->Unknown64 <= EndY
            && StartX <= Sector->Unknown60 + Sector->Unknown58 && StartY <= Sector->Unknown64 + Sector->Unknown5C)
        {
            if (bUpdateLighting)
                Sector->StaticLight(1);
            Sector->GenerateTriangles();
        }
    }
    QuadVisibilityBitmap.Shrink();
    EdgeTurnBitmap.Shrink();
    QuadDomMaterialBitmap.Shrink();
    RenderCombinations.Shrink();
    VertexStreams.Shrink();
}

void ATerrainInfo::CombineLayerWeights()
{
    for (INT c = 0; c < RenderCombinations.Num(); c++)
    {
        FTerrainRenderCombination& Combination = RenderCombinations[c];
        if (Combination.Unknown8 != 1)
            continue;
        UTexture* Combined = static_cast<UTexture*>(UObject::StaticConstructObject(UTexture::StaticClass(), GetOuter(), NAME_None, RF_Public));
        Combination.UnknownC = Combined;
        Combined->Format = 5;
        Combined->Init(HeightmapX, HeightmapY);
        Combined->PostLoad();
        Combined->Clear(0);
        Combined->LODSet = 0;
        const INT Count = Combination.Unknown0.Num();
        if (Count >= 4 && Count <= 5)
            Combined->ArithOp(Layers[Combination.Unknown0[3]].LayerWeightMap, 9);
        else if (Count > 5 || Count < 1)
        {
            GError->Logf(TEXT("CombineLayerWeights: invalid number of passes %d"), Count);
            continue;
        }
        if (Count >= 3)
            Combined->ArithOp(Layers[Combination.Unknown0[2]].LayerWeightMap, 8);
        if (Count >= 2)
            Combined->ArithOp(Layers[Combination.Unknown0[1]].LayerWeightMap, 7);
        Combined->ArithOp(Layers[Combination.Unknown0[0]].LayerWeightMap, 6);
    }

    // the xbox zeroes matches before freeing, and each entry matches itself, so nothing is freed
    for (INT i = 0; i < 32; i++)
        Layers[i].AlphaMap = nullptr;
    for (INT i = 0; i < DecoLayers.Num(); i++)
    {
        DecoLayers[i].DensityMap = nullptr;
        DecoLayers[i].ColorMap = nullptr;
        DecoLayers[i].ScaleMap = nullptr;
    }
}

void ATerrainInfo::Update(FLOAT Time, INT StartX, INT StartY, INT EndX, INT EndY, UBOOL bUpdateLighting)
{
    if (!EndX)
        EndX = HeightmapX;
    if (!EndY)
        EndY = HeightmapY;
    PrecacheLayerWeights();
    CalcLayerTexCoords();
    UpdateVertices(Time, StartX, StartY, EndX, EndY);
    UpdateSectors(StartX, StartY, EndX, EndY, bUpdateLighting);
    CombineLayerWeights();
    if (TerrainMap)
        delete TerrainMap;
    TerrainMap = nullptr;
    OldTerrainMap = nullptr;
    FaceNormals.Empty();
    Vertices.Empty();
    for (INT i = 0; i < 32; i++)
        if (Layers[i].LayerWeightMap)
            Layers[i].LayerWeightMap->ArithOp(Layers[i].LayerWeightMap, 9);
}

// 0x0006b831. drops the entries whose object didn't load.
void UTerrainSector::PostLoad()
{
    Super::PostLoad();
    for (INT i = 0; i < Unknown30.Num(); )
    {
        if (Unknown30[i].Unknown0)
            i++;
        else
            Unknown30.Remove(i);
    }
}

// ---------------------------------------------------------------------------------------------- terrain info

// 0x0006a259
void ATerrainInfo::PostLoad()
{
    Super::PostLoad();

    const FVector Centre(HeightmapX / 2, HeightmapY / 2, 32767.f);
    const FVector Origin = HeightmapToWorld(Centre);
    if ((Location - Origin).SizeSquared() > 5.f)
    {
        GWarn->Logf(TEXT("Terrain origin is incorrect"));
        GWarn->Logf(TEXT("Resetting terrain origin to (%f, %f, %f)"), Origin.X, Origin.Y, Origin.Z);
        Location = Origin;
    }

    if (OldHeightmap.Num() != 0)
    {
        const FName MapName(*FString::Printf(TEXT("%sHeightMap"), GetName()), FNAME_Add);
        TerrainMap = CastChecked<UTexture>(UObject::StaticConstructObject(UTexture::StaticClass(), Level->GetOuter(), MapName));
        TerrainMap->Format = 10;
        TerrainMap->Init(HeightmapX, HeightmapY);
        TerrainMap->PostLoad();
        memcpy(TerrainMap->Mips[0].DataArray.GetData(), OldHeightmap.GetData(), HeightmapX * HeightmapY * sizeof(_WORD));
        OldHeightmap.Empty();
    }

    // faithful: X * Y / 32 words with no rounding up
    const INT BitmapWords = HeightmapX * HeightmapY / 32;
    if (QuadVisibilityBitmap.Num() != BitmapWords)
    {
        QuadVisibilityBitmap.Empty();
        QuadVisibilityBitmap.AddZeroed(BitmapWords);
        memset(QuadVisibilityBitmap.GetData(), 0xff, BitmapWords * sizeof(INT));
    }
    if (EdgeTurnBitmap.Num() != BitmapWords)
    {
        EdgeTurnBitmap.Empty();
        EdgeTurnBitmap.AddZeroed(BitmapWords);
    }

    JustLoaded = 1;

    if (QuadDomMaterialBitmap.Num() != 0)
    {
        GWarn->Logf(TEXT("DomMaterialBitmap not empty."));
        QuadDomMaterialBitmap.Empty();
    }
    QuadDomMaterialBitmap.AddZeroed(HeightmapX * HeightmapY);

    INT NumLayers = 0;
    while (NumLayers < 32 && Layers[NumLayers].Texture && Layers[NumLayers].AlphaMap)
        NumLayers++;

    for (INT Y = 0; Y < HeightmapY - 1; Y++)
    {
        for (INT X = 0; X < HeightmapX - 1; X++)
        {
            BYTE Alpha[4][32];
            Alpha[0][0] = Alpha[1][0] = Alpha[2][0] = Alpha[3][0] = 1;
            for (INT i = 1; i < NumLayers; i++)
            {
                Alpha[0][i] = GetLayerAlpha(X, Y, i, nullptr);
                Alpha[1][i] = GetLayerAlpha(X + 1, Y, i, nullptr);
                Alpha[2][i] = GetLayerAlpha(X, Y + 1, i, nullptr);
                Alpha[3][i] = GetLayerAlpha(X + 1, Y + 1, i, nullptr);
                // each layer hides the ones under it, in byte arithmetic
                for (INT j = 0; j < i; j++)
                    for (INT k = 0; k < 4; k++)
                        Alpha[k][j] = static_cast<BYTE>((1 - Alpha[k][i]) * Alpha[k][j]);
            }

            UMaterial* Dominant = nullptr;
            DWORD Best = 0;
            for (INT i = 0; i < NumLayers; i++)
            {
                const DWORD Sum = Alpha[0][i] + Alpha[1][i] + Alpha[2][i] + Alpha[3][i];
                if (Best < Sum)
                {
                    Best = Sum;
                    Dominant = Layers[i].Texture;
                }
            }
            QuadDomMaterialBitmap[X + HeightmapX * Y] = Dominant;
        }
    }
}

// 0x0006c7d4. CT's name.
void ATerrainInfo::SetupSectors()
{
    if (!TerrainMap)
    {
        HeightmapX = 0;
        HeightmapY = 0;
        SectorsX = 0;
        SectorsY = 0;
    }
    else
    {
        const UBOOL bFirstSetup = HeightmapX == 0 && HeightmapY == 0;
        HeightmapX = TerrainMap->USize;
        HeightmapY = TerrainMap->VSize;
        SectorsX = HeightmapX / Clamp(TerrainSectorSize, 2, 256);
        SectorsY = HeightmapY / Clamp(TerrainSectorSize, 2, 256);

        if (bFirstSetup)
        {
            const INT BitmapWords = HeightmapX * HeightmapY / 32;
            if (QuadVisibilityBitmap.Num() < BitmapWords)
            {
                const INT Extra = BitmapWords - QuadVisibilityBitmap.Num();
                const INT First = QuadVisibilityBitmap.AddZeroed(Extra);
                memset(&QuadVisibilityBitmap[First], 0xff, Extra * sizeof(INT));
            }
            if (EdgeTurnBitmap.Num() < BitmapWords)
                EdgeTurnBitmap.AddZeroed(BitmapWords - EdgeTurnBitmap.Num());
        }
    }

    if (Sectors.Num() == SectorsX * SectorsY)
        return;

    const INT BitmapWords = HeightmapX * HeightmapY / 32;
    if (QuadVisibilityBitmap.Num() != BitmapWords)
    {
        QuadVisibilityBitmap.Empty();
        QuadVisibilityBitmap.AddZeroed(BitmapWords);
        memset(QuadVisibilityBitmap.GetData(), 0xff, BitmapWords * sizeof(INT));
    }
    if (EdgeTurnBitmap.Num() != BitmapWords)
    {
        EdgeTurnBitmap.Empty();
        EdgeTurnBitmap.AddZeroed(BitmapWords);
    }

    Sectors.Empty();
    VertexStreams.Empty();
    RenderCombinations.Empty();

    for (INT Y = 0; Y < SectorsY; Y++)
    {
        for (INT X = 0; X < SectorsX; X++)
        {
            const INT QuadsX = X < SectorsX - 1 ? TerrainSectorSize : TerrainSectorSize - 1;
            const INT QuadsY = Y < SectorsY - 1 ? TerrainSectorSize : TerrainSectorSize - 1;
            Sectors.AddItem(new (this) UTerrainSector(this, TerrainSectorSize * X, TerrainSectorSize * Y, QuadsX, QuadsY));
        }
    }
}

// 0x000701eb
void ATerrainInfo::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Sectors << Vertices << SectorsX << SectorsY << FaceNormals;
    if (Ar.Ver() < 83)
    {
        TArray<FQuat> OldQuats;
        Ar << OldQuats;
    }
    Ar.Serialize(ToWorld, sizeof(ToWorld));
    Ar.Serialize(ToHeightmap, sizeof(ToHeightmap));
    if (Ar.Ver() < 76)
        Ar << OldHeightmap;
    Ar << HeightmapX << HeightmapY;
    if (Ar.Ver() > 74 && Ar.Ver() < 82)
    {
        // sixteen old layer records
        for (INT i = 0; i < 16; i++)
        {
            INT     Unused;
            FString UnusedString;
            for (INT j = 0; j < 7; j++)
                Ar << Unused;
            Ar << UnusedString;
        }
    }
    if (Ar.IsLoading())
        OldTerrainMap = TerrainMap;
    if (Ar.Ver() == 86 || Ar.Ver() == 87)
        Ar << QuadVisibilityBitmap;
    if (Ar.Ver() < 115)
    {
        for (INT i = 0; i < DecoLayers.Num(); i++)
        {
            DecoLayers[i].LitDirectional = 0;
            DecoLayers[i].DisregardTerrainLighting = 0;
        }
    }
    if (Ar.Ver() < 119)
    {
        for (INT i = 0; i < DecoLayers.Num(); i++)
            DecoLayers[i].RandomYaw = 0;
    }
    if (Ar.Ver() >= 117)
        Ar << VertexColors;
    if (!Ar.IsSaving() && !Ar.IsLoading())
    {
        Ar << SelectedVertices << DecoLayerData << ShowGrid << OldTerrainMap << Projectors << Primitive;
        Ar << VertexStreams << PaintedColor << RenderCombinations << CollapsedLayers;
    }
}

// ---------------------------------------------------------------------------------------------- collision

UBOOL ATerrainInfo::GetQuadVisibilityBitmap(INT X, INT Y)
{
    const INT Index = Y * HeightmapX + X;
    return (QuadVisibilityBitmap[Index >> 5] & (1 << (Index & 31))) != 0;
}

UBOOL ATerrainInfo::GetEdgeTurnBitmap(INT X, INT Y)
{
    const INT Index = Y * HeightmapX + X;
    return (EdgeTurnBitmap[Index >> 5] & (1 << (Index & 31))) != 0;
}

UMaterial* ATerrainInfo::GetQuadDomMaterialBitmap(INT X, INT Y)
{
    if (QuadDomMaterialBitmap.Num() <= 0)
        return nullptr;
    return QuadDomMaterialBitmap[Y * HeightmapX + X];
}

FTerrainVertex* ATerrainInfo::GetVertexFromStreamData(INT X, INT Y)
{
    UTerrainSector* Sector = Sectors[(Y / TerrainSectorSize) * SectorsX + X / TerrainSectorSize];
    const INT Index = (Y - Sector->Unknown64) * (Sector->Unknown58 + 1) + Sector->Unknown84 - Sector->Unknown60 + X;
    return &VertexStreams[Sector->Unknown80].Vertices[Index];
}

// one triangle of a quad for LineCheckWithQuad (inlined twice on the xbox). the plane goes
// through PlanePoint.
static UBOOL LineCheckTriangle(ATerrainInfo* Terrain, INT X, INT Y, const FVector& A, const FVector& B, const FVector& C,
    const FVector& PlanePoint, FCheckResult& Result, const FVector& End, const FVector& Start, const FVector& Extent, DWORD TraceFlags)
{
    const FLOAT  Sign = Terrain->Inverted ? -1.f : 1.f;
    const FVector Normal = (Terrain->Inverted ? (C - A) ^ (B - A) : (B - A) ^ (C - A)).SafeNormal();
    const FVector Dir = End - Start;
    if ((Dir | Normal) >= -0.0001f)
        return 0;

    const FLOAT   T = ((PlanePoint | Normal) - (End | Normal)) / ((Start - End) | Normal);
    const FVector Hit = End + (Start - End) * T;
    if (Result.Actor && (Hit - Start).SizeSquared() >= (Result.Location - Start).SizeSquared())
        return 0;
    const FLOAT OneOverLengthSquared = 1.f / Dir.SizeSquared();
    const FLOAT Time = ((Hit - Start) | Dir) * OneOverLengthSquared;
    if (Time < 0.f || Time > 1.f)
        return 0;

    // inside all three edges, with Extent.X of slack scaled by each edge's length
    const FVector SideNormal = Normal * Sign;
    const FVector EdgeAB = (B - A) ^ SideNormal;
    if ((Hit | EdgeAB) - (A | EdgeAB) > Extent.X)
        return 0;
    const FVector EdgeBC = (C - B) ^ SideNormal;
    if ((Hit | EdgeBC) - (B | EdgeBC) > Extent.X)
        return 0;
    const FVector EdgeCA = (A - C) ^ SideNormal;
    if ((Hit | EdgeCA) - (C | EdgeCA) > Extent.X)
        return 0;

    Result.Location = Hit;
    Result.Normal = Normal;
    Result.Time = ((Result.Location - Start) | Dir) * OneOverLengthSquared;
    // pull back half a unit along the line
    Result.Time = Clamp(Result.Time - 0.5f * appInvSqrt(Dir.SizeSquared()), 0.f, 1.f);
    Result.Location = Start + Dir * Result.Time;
    Result.Material = (TraceFlags & 0x1000) ? Terrain->GetQuadDomMaterialBitmap(X, Y) : nullptr;
    Result.Actor = Terrain;
    if (Terrain->Owner)
    {
        const FCoords Coords = Terrain->Owner->ToWorld();
        const FVector N = Result.Normal;
        Result.Normal = FVector(N | Coords.XAxis, N | Coords.YAxis, N | Coords.ZAxis);
    }
    return 1;
}

UBOOL ATerrainInfo::LineCheckWithQuad(INT X, INT Y, FCheckResult& Result, const FVector& End, const FVector& Start, const FVector& Extent, DWORD TraceFlags, UBOOL bHiddenQuads)
{
    if (bDeleteMe)
        return 0;
    if (!bHiddenQuads && !GetQuadVisibilityBitmap(X, Y))
        return 0;

    const UBOOL bTurned = GetEdgeTurnBitmap(X, Y);
    // corners (X, Y), (X + 1, Y), (X + 1, Y + 1), (X, Y + 1)
    FVector V[4];
    if (Vertices.Num() <= 0)
    {
        V[0] = GetVertexFromStreamData(X, Y)->Position;
        V[1] = GetVertexFromStreamData(X + 1, Y)->Position;
        V[2] = GetVertexFromStreamData(X + 1, Y + 1)->Position;
        V[3] = GetVertexFromStreamData(X, Y + 1)->Position;
    }
    else
    {
        V[0] = Vertices[Y * HeightmapX + X];
        V[1] = Vertices[Y * HeightmapX + X + 1];
        V[2] = Vertices[(Y + 1) * HeightmapX + X + 1];
        V[3] = Vertices[(Y + 1) * HeightmapX + X];
    }
    // the extent's height raises the surface (lowers it when inverted)
    const FLOAT Lift = Extent.Z * (Inverted ? -1.f : 1.f);
    for (INT i = 0; i < 4; i++)
        V[i].Z += Lift;

    // (0, 1, 2) and (0, 2, 3), or (0, 1, 3) and (3, 1, 2) when the diagonal is turned. the second triangle wins when closer.
    UBOOL bHit = 0;
    if (LineCheckTriangle(this, X, Y, V[0], V[1], bTurned ? V[3] : V[2], V[0], Result, End, Start, Extent, TraceFlags))
        bHit = 1;
    if (bTurned ? LineCheckTriangle(this, X, Y, V[3], V[1], V[2], V[2], Result, End, Start, Extent, TraceFlags)
                : LineCheckTriangle(this, X, Y, V[0], V[2], V[3], V[2], Result, End, Start, Extent, TraceFlags))
        bHit = 1;
    return bHit;
}

// whether the line from Start along Direction crosses Box, with 0.1 units of slack on the hit point (inlined on the xbox)
static UBOOL LineBoxAxis(FLOAT Min, FLOAT Max, FLOAT Start, FLOAT Direction, FLOAT OneOverDirection, FLOAT& Time, UBOOL& bStartIsOutside)
{
    if (Start < Min)
    {
        if (Direction <= 0.f)
            return 0;
        Time = (Min - Start) * OneOverDirection;
        bStartIsOutside = 1;
    }
    else if (Start > Max)
    {
        if (Direction >= 0.f)
            return 0;
        Time = (Max - Start) * OneOverDirection;
        bStartIsOutside = 1;
    }
    else
    {
        Time = 0.f;
    }
    return 1;
}

static UBOOL LineBoxIntersection(const FBox& Box, const FVector& Start, const FVector& Direction, const FVector& OneOverDirection)
{
    FVector Time;
    UBOOL   bStartIsOutside = 0;
    if (!LineBoxAxis(Box.Min.X, Box.Max.X, Start.X, Direction.X, OneOverDirection.X, Time.X, bStartIsOutside)
        || !LineBoxAxis(Box.Min.Y, Box.Max.Y, Start.Y, Direction.Y, OneOverDirection.Y, Time.Y, bStartIsOutside)
        || !LineBoxAxis(Box.Min.Z, Box.Max.Z, Start.Z, Direction.Z, OneOverDirection.Z, Time.Z, bStartIsOutside))
        return 0;
    if (!bStartIsOutside)
        return 1;
    const FLOAT MaxTime = Max(Time.X, Max(Time.Y, Time.Z));
    if (MaxTime < 0.f || MaxTime > 1.f)
        return 0;
    const FVector Hit = Start + Direction * MaxTime;
    return Hit.X > Box.Min.X - 0.1f && Hit.X < Box.Max.X + 0.1f && Hit.Y > Box.Min.Y - 0.1f && Hit.Y < Box.Max.Y + 0.1f
        && Hit.Z > Box.Min.Z - 0.1f && Hit.Z < Box.Max.Z + 0.1f;
}

UBOOL ATerrainInfo::LineCheck(FCheckResult& Result, const FVector& End, const FVector& Start, const FVector& Extent, DWORD TraceFlags, UBOOL bHiddenQuads)
{
    FPortZone PortZone(PZ_LineTerrain);
    const FVector HEnd = WorldToHeightmap(End);
    const FVector HStart = WorldToHeightmap(Start);
    const FLOAT   ExtentX = Abs(Extent | ToHeightmap[1]);
    const FVector HDir = (HEnd - HStart).SafeNormal();

    FMemMark Mark(GMem);
    // zero extent lines skip whole sectors whose box they miss: 0 untested, 1 missed, 2 crossed
    BYTE*   SectorHits = nullptr;
    FVector Dir, OneOverDir;
    if (Extent.IsZero())
    {
        SectorHits = GMem.PushBytes(SectorsX * SectorsY, 16);
        memset(SectorHits, 0, SectorsX * SectorsY);
        Dir = End - Start;
        OneOverDir = FVector(1.f / Dir.X, 1.f / Dir.Y, 1.f / Dir.Z);
    }
    auto CheckQuad = [&](INT X, INT Y) -> UBOOL
    {
        if (SectorHits)
        {
            const INT Index = (Y / TerrainSectorSize) * SectorsX + X / TerrainSectorSize;
            if (!SectorHits[Index])
                SectorHits[Index] = LineBoxIntersection(Sectors[Index]->BoundingBox, Start, Dir, OneOverDir) ? 2 : 1;
            if (SectorHits[Index] == 1)
                return 0;
        }
        return LineCheckWithQuad(X, Y, Result, End, Start, Extent, TraceFlags, bHiddenQuads);
    };

    // the line in the heightmap's plane, lengthened by the extent at both ends
    const FLOAT StartX = HStart.X - HDir.X * ExtentX;
    const FLOAT EndX = HEnd.X + HDir.X * ExtentX;
    const FLOAT StartY = HStart.Y - HDir.Y * ExtentX;
    const FLOAT EndY = HEnd.Y + HDir.Y * ExtentX;
    const INT   MaxX = HeightmapX - 2;
    const INT   MaxY = HeightmapY - 2;
    UBOOL       bHit = 0;
    if ((StartX < 0.f && EndX < 0.f) || (StartY < 0.f && EndY < 0.f) || ((FLOAT)MaxX < StartX && (FLOAT)MaxX < EndX)
        || ((FLOAT)MaxY < StartY && (FLOAT)MaxY < EndY))
    {
        Mark.Pop();
        return 1;
    }

    Result.Actor = nullptr;
    const INT X0 = Clamp((INT)StartX, 0, MaxX);
    const INT X1 = Clamp((INT)EndX, 0, MaxX);
    if (X0 != X1)
    {
        // step along X, testing each column's quads the line (widened by the extent) passes over. stops once past
        // the first hit by more than the extent.
        const FLOAT Slope = (EndY - StartY) / (EndX - StartX);
        const FLOAT Offset = EndY - Slope * EndX;
        const INT   Step = X0 <= X1 ? 1 : -1;
        INT         HitX = 0;
        for (INT X = X0; Step * X <= Step * X1; X += Step)
        {
            FLOAT YA = (FLOAT)X * Slope + Offset;
            FLOAT YB = (FLOAT)(X + 1) * Slope + Offset;
            if (YB < YA)
                Exchange(YA, YB);
            const INT YMin = Clamp((INT)(YA - ExtentX), 0, MaxY);
            const INT YMax = Clamp((INT)(YB + ExtentX), 0, MaxY);
            for (INT Y = YMin; Y <= YMax; Y++)
            {
                if (CheckQuad(X, Y))
                {
                    if (!bHit)
                        HitX = X;
                    bHit = 1;
                }
            }
            if (bHit && ExtentX < (FLOAT)Abs(HitX - X))
                break;
        }
    }
    else
    {
        const INT Y0 = Clamp((INT)StartY, 0, MaxY);
        const INT Y1 = Clamp((INT)EndY, 0, MaxY);
        if (Y0 != Y1)
        {
            // the same along Y
            const FLOAT Slope = (EndX - StartX) / (EndY - StartY);
            const FLOAT Offset = EndX - Slope * EndY;
            const INT   Step = Y0 <= Y1 ? 1 : -1;
            INT         HitY = 0;
            for (INT Y = Y0; Step * Y <= Step * Y1; Y += Step)
            {
                FLOAT XA = (FLOAT)Y * Slope + Offset;
                FLOAT XB = (FLOAT)(Y + 1) * Slope + Offset;
                if (XB < XA)
                    Exchange(XA, XB);
                const INT XMin = Clamp((INT)(XA - ExtentX), 0, MaxX);
                const INT XMax = Clamp((INT)(XB + ExtentX), 0, MaxX);
                for (INT X = XMin; X <= XMax; X++)
                {
                    if (CheckQuad(X, Y))
                    {
                        if (!bHit)
                            HitY = Y;
                        bHit = 1;
                    }
                }
                if (bHit && ExtentX < (FLOAT)Abs(HitY - Y))
                    break;
            }
        }
        else
        {
            bHit = CheckQuad(X0, Y0);
        }
    }
    Mark.Pop();
    return !bHit;
}

UBOOL ATerrainInfo::PointCheck(FCheckResult& Result, const FVector& Location, const FVector& Extent, UBOOL bHiddenQuads)
{
    const UBOOL bMissed = LineCheck(Result, FVector(Location.X, Location.Y, Location.Z - Extent.Z),
        FVector(Location.X, Location.Y, Location.Z + Extent.Z), FVector(Extent.X, Extent.Y, 0.f), 0, bHiddenQuads);
    if (!bMissed)
        Result.Location.Z += Extent.Z;
    return bMissed;
}

// 0x00062350
void ATerrainInfo::CalcCoords()
{
    const FLOAT ScaleZ = TerrainScale.Z * (1.f / 256.f);
    const FVector Start(0.f - Location.X / TerrainScale.X,
                        (-1.f / TerrainScale.Y) * Location.Y,
                        (Location.Z / TerrainScale.Z) * -256.f);

    ToWorld[0] = Start;
    ToWorld[1] = FVector(TerrainScale.X, 0.f, 0.f);
    ToWorld[2] = FVector(0.f, TerrainScale.Y, 0.f);
    ToWorld[3] = FVector(0.f, 0.f, ScaleZ);

    if (TerrainMap)
    {
        ToWorld[0].X += static_cast<FLOAT>(HeightmapX / 2);
        ToWorld[0].Y += static_cast<FLOAT>(HeightmapY / 2);
        ToWorld[0].Z += 32767.f;
    }

    const FCoords Coords(ToWorld[0], ToWorld[1], ToWorld[2], ToWorld[3]);
    const FCoords Inverse = Coords.Inverse();
    ToHeightmap[0] = Inverse.Origin;
    ToHeightmap[1] = Inverse.XAxis;
    ToHeightmap[2] = Inverse.YAxis;
    ToHeightmap[3] = Inverse.ZAxis;
}

template <class T>
static void ClearArray(T& Array)
{
    std::memset(static_cast<void*>(&Array), 0, sizeof(Array));
}

// 0x0006ff9a. the script arrays are zeroed as their xbox TArray constructors did.
ATerrainInfo::ATerrainInfo()
{
    ClearArray(DecoLayers);
    ClearArray(DecoLayerData);
    ClearArray(Sectors);
    ClearArray(Vertices);
    ClearArray(FaceNormals);
    ClearArray(SelectedVertices);
    ClearArray(QuadVisibilityBitmap);
    ClearArray(EdgeTurnBitmap);
    ClearArray(QuadDomMaterialBitmap);
    ClearArray(RenderCombinations);
    ClearArray(VertexStreams);
    ClearArray(VertexColors);
    ClearArray(PaintedColor);
    ClearArray(OldHeightmap);
    CalcCoords();
}

// 0x00061a96
void ATerrainInfo::Destroy()
{
    if (Level && Level->XLevel)
        ListZoneTerrains(Level->XLevel);
    Super::Destroy();
}

// 0x00070194
void ATerrainInfo::PostEditChange()
{
    Super::PostEditChange();
    ListZoneTerrains(Level->XLevel);
    DecoLayerData.Empty();
    RenderCombinations.Empty();
    SetupSectors();
    CalcCoords();
    Update(0.f, 0, 0, 0, 0, 0);
}
