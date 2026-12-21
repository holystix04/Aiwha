// the particle emitter draws (slot 0x9c of each UParticleEmitter subclass)
#include "EngineClasses.h"
#include "UnRender.h"
#include "UnEngineGlobals.h"
#include "UnRenderUtil.h"
#include "UnRenderLevel.h"
#include "PortProfile.h"

namespace
{
    // FParticle::Flags
    enum { PTF_Active = 1 };

    // EParticleCoordinateSystem
    enum { PTCS_Independent = 0, PTCS_Relative = 1, PTCS_Absolute = 2 };

    // the ParticleMaterial setup every emitter draw shares
    void SetupParticleMaterial(UParticleEmitter* Emitter, FLevelSceneNode* SceneNode, INT BlendBetweenSubdivisions, INT RenderTwoSided)
    {
        UParticleMaterial* Mat = Emitter->Owner->ParticleMaterial;
        Mat->ParticleBlending = Emitter->DrawStyle;
        // lighting-only view mode draws untextured
        Mat->BitmapMaterial = SceneNode->Viewport->Actor->RendMap == 7 ? nullptr : Emitter->Texture;
        Mat->BlendBetweenSubdivisions = BlendBetweenSubdivisions;
        Mat->UseTFactor = 0;
        Mat->RenderTwoSided = RenderTwoSided;
        Mat->AlphaTest = Emitter->AlphaTest;
        Mat->AlphaRef = Emitter->AlphaRef;
        Mat->AcceptsProjectors = Emitter->AcceptsProjectors;
        Mat->ZTest = Emitter->ZTest;
        Mat->ZWrite = Emitter->ZWrite;
        // pc (engine 0x1051ece0): UViewport::IsWire. the xbox's (0x00070cad) always returns 0.
        Mat->Wireframe = ViewportIsWire(SceneNode->Viewport);
    }

    // 0x00038273. the render map shows dynamic lights.
    UBOOL ViewportHasDynamicLights(UViewport* Viewport)
    {
        APlayerController* Actor = Viewport->Actor;
        return Actor && (Actor->RendMap == 5 || Actor->RendMap == 7 || Actor->RendMap == 8 || Actor->RendMap == 30
            || (Actor->RendMap == 16 && Actor->Misc1 != 0));
    }

    INT CountActiveParticles(UParticleEmitter* Emitter)
    {
        INT Count = 0;
        for (INT i = 0; i < Emitter->ActiveParticles; i++)
            if (Emitter->Particles[i].Flags & PTF_Active)
                Count++;
        return Count;
    }

    // 0x00151302, vtable 0x003dd054
    class FSparkVertexStream : public FVertexStream
    {
    public:
        struct FVertex
        {
            FVector Position;
            FColor  Color;
            FLOAT   U;
            FLOAT   V;
        };

        FSparkVertexStream(USparkEmitter* InEmitter, INT InNumParticles) : Emitter(InEmitter), NumParticles(InNumParticles)
        {
            CacheId = MakeCacheId(RRT_VertexStream);
            Revision = 0;
        }

        INT GetStride() override { return sizeof(FVertex); }
        // 0x00151324
        INT GetSize() override { return Emitter->VerticesPerParticle * NumParticles * sizeof(FVertex); }
        // 0x0014eaf4
        INT GetComponents(FVertexComponent* Components) override
        {
            Components[0] = { CT_Float3, FVF_Position };
            Components[1] = { CT_Color, FVF_Diffuse };
            Components[2] = { CT_Float2, FVF_TexCoord0 };
            return 3;
        }
        // 0x00151338. one line per segment, each end placed by S = S0 + V*t + A*t*t.
        void GetStreamData(void* Dest) override
        {
            FVertex* Vertex = static_cast<FVertex*>(Dest);
            const FLOAT Step = 1.f / Emitter->NumSegments;
            for (INT i = 0; i < Emitter->ActiveParticles; i++)
            {
                const FParticle& Particle = Emitter->Particles[i];
                if (!(Particle.Flags & PTF_Active))
                    continue;
                const FParticleSparkData& Spark = Emitter->SparkData[i];
                const FColor Color = RenderColor(Particle.Color);
                for (INT Segment = 0; Segment < Emitter->NumSegments; Segment++)
                {
                    FLOAT Start = Particle.Time - Segment * Spark.TimeBetweenSegments;
                    if (Start <= 0.f)
                        Start = 0.f;
                    FLOAT End = Particle.Time - (Segment + 1) * Spark.TimeBetweenSegments;
                    if (End <= 0.f)
                        End = 0.f;
                    const FLOAT V = Segment * Step;
                    Vertex->Position = Spark.StartLocation + Spark.StartVelocity * Start + Emitter->Acceleration * Start * Start;
                    Vertex->Color = Color;
                    Vertex->U = 0.f;
                    Vertex->V = V;
                    Vertex++;
                    Vertex->Position = Spark.StartLocation + Spark.StartVelocity * End + Emitter->Acceleration * End * End;
                    Vertex->Color = Color;
                    Vertex->U = 1.f;
                    Vertex->V = V;
                    Vertex++;
                }
            }
        }

    private:
        USparkEmitter* Emitter;
        INT NumParticles;
    };

    // the sprite vertex format, 0x20 bytes
    struct FSpriteVertex
    {
        FVector Position;
        FColor  Color;
        FLOAT   U;
        FLOAT   V;
        FLOAT   U2;
        FLOAT   V2;
    };

    // 0x00153ab7, vtable 0x003dd0b0
    class FSpriteVertexStream : public FVertexStream
    {
    public:
        FSpriteVertexStream(USpriteEmitter* InEmitter, INT InNumParticles, FLevelSceneNode* InSceneNode)
            : Emitter(InEmitter), NumParticles(InNumParticles), SceneNode(InSceneNode)
        {
            CacheId = MakeCacheId(RRT_VertexStream);
            Revision = 0;
        }

        INT GetStride() override { return sizeof(FSpriteVertex); }
        // 0x00153ae0
        INT GetSize() override { return NumParticles * 4 * sizeof(FSpriteVertex); }
        // 0x00153a4d
        INT GetComponents(FVertexComponent* Components) override
        {
            Components[0] = { CT_Float3, FVF_Position };
            Components[1] = { CT_Color, FVF_Diffuse };
            Components[2] = { CT_Float2, FVF_TexCoord0 };
            Components[3] = { CT_Float2, FVF_TexCoord1 };
            return 4;
        }
        // 0x00153ae7
        void GetStreamData(void* Dest) override { Emitter->FillVertices(Dest, SceneNode); }

    private:
        USpriteEmitter* Emitter;
        INT NumParticles;
        FLevelSceneNode* SceneNode;
    };

    // pc (engine 0x1051e910, vtable 0x1067a268): two triangles for each sprite's four corners
    class FSpriteIndexBuffer : public FIndexBuffer
    {
    public:
        FSpriteIndexBuffer(INT InNumParticles) : NumParticles(InNumParticles)
        {
            CacheId = MakeCacheId(RRT_IndexBuffer);
            Revision = 0;
        }

        // pc (engine 0x1051e980)
        INT GetSize() override { return NumParticles * 6 * sizeof(_WORD); }
        INT GetIndexSize() override { return sizeof(_WORD); }
        // pc (engine 0x1051e9a0)
        void GetContents(void* Data) override
        {
            _WORD* Index = static_cast<_WORD*>(Data);
            for (INT i = 0; i < NumParticles; i++)
            {
                const _WORD First = static_cast<_WORD>(i * 4);
                *Index++ = First;
                *Index++ = First + 1;
                *Index++ = First + 2;
                *Index++ = First;
                *Index++ = First + 2;
                *Index++ = First + 3;
            }
        }

    private:
        INT NumParticles;
    };

    // the rows of a pure rotation dotted with V, world back to the emitter's frame
    FVector WorldToRelative(const FMatrix& Rotation, const FVector& V)
    {
        return FVector(V.X * Rotation.M[0][0] + V.Y * Rotation.M[0][1] + V.Z * Rotation.M[0][2],
            V.X * Rotation.M[1][0] + V.Y * Rotation.M[1][1] + V.Z * Rotation.M[1][2],
            V.X * Rotation.M[2][0] + V.Y * Rotation.M[2][1] + V.Z * Rotation.M[2][2]);
    }

    FVector NormalizedOrSame(const FVector& V)
    {
        const FLOAT SizeSquared = V | V;
        return SizeSquared != 0.f ? V * (1.f / appSqrt(SizeSquared)) : V;
    }

    // 0x0015187a. a coordinate axis that is not close to Direction.
    FVector SpriteAxisNotAlong(const FVector& Direction)
    {
        if (Abs(Direction.X) > 0.57f)
            return FVector(0.f, 1.f, 0.f);
        if (Abs(Direction.Y) > 0.57f)
            return FVector(0.f, 0.f, 1.f);
        return FVector(1.f, 0.f, 0.f);
    }

    // rotates V around a unit Axis by the angle whose sine and cosine are given
    FVector RotateAroundAxis(const FVector& V, const FVector& Axis, FLOAT Sin, FLOAT Cos)
    {
        const FLOAT T = 1.f - Cos;
        return FVector(
            (Axis.X * Axis.X * T + Cos) * V.X + (Axis.X * Axis.Y * T - Sin * Axis.Z) * V.Y + (Axis.X * Axis.Z * T + Sin * Axis.Y) * V.Z,
            (Axis.Y * Axis.Y * T + Cos) * V.Y + (Axis.Y * Axis.Z * T - Sin * Axis.X) * V.Z + (Axis.X * Axis.Y * T + Sin * Axis.Z) * V.X,
            (Axis.Z * Axis.Z * T + Cos) * V.Z + (Axis.Y * Axis.Z * T + Sin * Axis.X) * V.Y + (Axis.X * Axis.Z * T - Sin * Axis.Y) * V.X);
    }

    // 0x001540d8, vtable 0x003dd0dc
    class FTrailIndexBuffer : public FIndexBuffer
    {
    public:
        FTrailIndexBuffer(UTrailEmitter* InEmitter, INT InNumIndices) : Emitter(InEmitter), NumIndices(InNumIndices)
        {
            CacheId = MakeCacheId(RRT_IndexBuffer);
            Revision = 0;
        }

        // 0x00154137
        INT GetSize() override { return NumIndices * sizeof(_WORD); }
        INT GetIndexSize() override { return sizeof(_WORD); }
        // 0x0015413d. each trail point is a pair of vertices, so each segment is two triangles.
        void GetContents(void* Data) override
        {
            _WORD* Index = static_cast<_WORD*>(Data);
            _WORD Next = 0;
            const INT Sheets = Emitter->UseCrossedSheets ? 2 : 1;
            for (INT i = 0; i < Emitter->ActiveParticles; i++)
            {
                if (!(Emitter->Particles[i].Flags & PTF_Active) || Emitter->TrailInfo[i].NumPoints <= 1)
                    continue;
                for (INT Sheet = 0; Sheet < Sheets; Sheet++)
                {
                    for (INT Point = 0; Point < Emitter->TrailInfo[i].NumPoints - 1; Point++)
                    {
                        const _WORD First = static_cast<_WORD>(Next * 2);
                        Index[0] = First;
                        Index[1] = First + 1;
                        Index[2] = First + 2;
                        Index[3] = First + 2;
                        Index[4] = First + 1;
                        Index[5] = First + 3;
                        Index += 6;
                        Next++;
                    }
                    Next++;
                }
            }
        }

    private:
        UTrailEmitter* Emitter;
        INT NumIndices;
    };

    // 0x0015438f, vtable 0x003dd0f8
    class FTrailVertexStream : public FVertexStream
    {
    public:
        typedef FSparkVertexStream::FVertex FVertex;

        FTrailVertexStream(UTrailEmitter* InEmitter, INT InNumVertices, FLevelSceneNode* InSceneNode)
            : Emitter(InEmitter), NumVertices(InNumVertices), SceneNode(InSceneNode)
        {
            CacheId = MakeCacheId(RRT_VertexStream);
            Revision = 0;
        }

        INT GetStride() override { return sizeof(FVertex); }
        // 0x001543b8
        INT GetSize() override { return NumVertices * sizeof(FVertex); }
        // 0x0014eaf4
        INT GetComponents(FVertexComponent* Components) override
        {
            Components[0] = { CT_Float3, FVF_Position };
            Components[1] = { CT_Color, FVF_Diffuse };
            Components[2] = { CT_Float2, FVF_TexCoord0 };
            return 3;
        }
        // 0x001543c2. builds one or two crossed ribbons along each particle's point history, newest point first.
        void GetStreamData(void* Dest) override
        {
            FVertex* Vertex = static_cast<FVertex*>(Dest);
            const FVector ViewOrigin = SceneNode->ViewOrigin;
            const INT Sheets = Emitter->UseCrossedSheets ? 2 : 1;
            const INT MaxPoints = Emitter->MaxPointsPerTrail;
            for (INT i = 0; i < Emitter->ActiveParticles; i++)
            {
                if (!(Emitter->Particles[i].Flags & PTF_Active) || Emitter->TrailInfo[i].NumPoints <= 1)
                    continue;
                const INT NumPoints = Emitter->TrailInfo[i].NumPoints;
                for (INT Sheet = 0; Sheet < Sheets; Sheet++)
                {
                    INT Cursor = Emitter->TrailInfo[i].TrailIndex;
                    const auto PointAt = [&](INT Index) -> const FParticleTrailData& { return Emitter->TrailData[MaxPoints * i + Index]; };
                    FVector Current = PointAt(Cursor).Location;
                    FLOAT Size = PointAt(Cursor).Size;
                    FColor Color = RenderColor(PointAt(Cursor).Color);
                    Cursor--;
                    if (Cursor < 0)
                        Cursor += MaxPoints;
                    FVector Previous(0.f, 0.f, 0.f);
                    FVector Next = PointAt(Cursor).Location;

                    for (INT Point = 0; Point < NumPoints; Point++)
                    {
                        FVector Direction;
                        if (Point == 0)
                            Direction = NormalizedOrSame(Next - Current);
                        else if (Point == NumPoints - 1)
                            Direction = NormalizedOrSame(Current - Previous);
                        else
                            Direction = NormalizedOrSame(((Next - Current) + (Current - Previous)) * 0.5f);

                        const FVector ToPoint = NormalizedOrSame(Current - ViewOrigin);
                        // the Xbox also builds camera axes from Deproject here, and never reads them
                        FVector Side = NormalizedOrSame(FVector(Direction.Z * 0.f - Direction.Y, Direction.X - Direction.Z * 0.f, Direction.Y * 0.f - Direction.X * 0.f));

                        INT Angle = 0;
                        UBOOL bRotate = 0;
                        if (!Emitter->UseCrossedSheets)
                        {
                            Angle = static_cast<INT>((ToPoint | Side) * static_cast<FLOAT>(Emitter->MaxTrailTwistAngle));
                            bRotate = 1;
                        }
                        else if (Sheet)
                        {
                            Angle = 16384;
                            bRotate = 1;
                        }
                        if (bRotate)
                            Side = NormalizedOrSame(RotateAroundAxis(Side, Direction, GMath.SinTab(Angle), GMath.SinTab(Angle + 0x4000)));

                        const FVector Half = Side * Size;
                        const FLOAT U = static_cast<FLOAT>(Point) / static_cast<FLOAT>(NumPoints);
                        Vertex->Position = Current + Half;
                        Vertex->Color = Color;
                        Vertex->U = U;
                        Vertex->V = 1.f;
                        Vertex++;
                        Vertex->Position = Current - Half;
                        Vertex->Color = Color;
                        Vertex->U = U;
                        Vertex->V = 0.f;
                        Vertex++;

                        Previous = Current;
                        Current = Next;
                        Size = PointAt(Cursor).Size;
                        Color = RenderColor(PointAt(Cursor).Color);
                        Cursor--;
                        if (Cursor < 0)
                            Cursor += MaxPoints;
                        Next = PointAt(Cursor).Location;
                    }
                }
            }
        }

    private:
        UTrailEmitter* Emitter;
        INT NumVertices;
        FLevelSceneNode* SceneNode;
    };

    // pc (engine 0x103dad90): the dynamic noise steps of one particle's beam, rolled once per particle and used
    // by all its sheets. whole noise periods are consumed from the time banked by the tick. the xbox's (0x001467f1)
    // rolls them again for every sheet, so its later sheets mostly get none.
    INT BeamNoiseSteps(UBeamEmitter* Emitter)
    {
        INT NoiseSteps = 1;
        const FLOAT Period = Emitter->DynamicTimeBetweenNoiseRange.GetRand();
        if (Period != 0.f)
        {
            NoiseSteps = static_cast<INT>(Emitter->TimeSinceLastDynamicNoise / Period);
            Emitter->TimeSinceLastDynamicNoise = fmodf(Emitter->TimeSinceLastDynamicNoise, Period);
        }
        return NoiseSteps;
    }

    // 0x001488b7, vtable 0x003dcf54. the Xbox stream only names the vertex format; this one also fills it.
    class FBeamVertexStream : public FVertexStream
    {
    public:
        typedef FSparkVertexStream::FVertex FVertex;

        FBeamVertexStream(UBeamEmitter* InEmitter, INT InNumParticles, const FVector& InViewOrigin)
            : Emitter(InEmitter), NumParticles(InNumParticles), ViewOrigin(InViewOrigin)
        {
            CacheId = MakeCacheId(RRT_VertexStream);
            Revision = 0;
        }

        INT GetStride() override { return sizeof(FVertex); }
        // 0x001488e0 uses VerticesPerParticle; every drawn sheet writes this many
        INT GetSize() override { return NumParticles * Emitter->SheetsUsed * Emitter->HighFrequencyPoints * 2 * sizeof(FVertex); }
        // 0x0014eaf4
        INT GetComponents(FVertexComponent* Components) override
        {
            Components[0] = { CT_Float3, FVF_Position };
            Components[1] = { CT_Color, FVF_Diffuse };
            Components[2] = { CT_Float2, FVF_TexCoord0 };
            return 3;
        }
        void GetStreamData(void* Dest) override
        {
            BYTE* Out = static_cast<BYTE*>(Dest);
            for (INT i = 0; i < NumParticles; i++)
            {
                if (!(Emitter->Particles[i].Flags & PTF_Active))
                    continue;
                const INT NoiseSteps = BeamNoiseSteps(Emitter);
                for (INT Sheet = 0; Sheet < Emitter->SheetsUsed; Sheet++)
                    Out += Emitter->FillBeamSheet(Out, Sheet, i, ViewOrigin, NoiseSteps) * sizeof(FVertex);
            }
        }

    private:
        UBeamEmitter* Emitter;
        INT NumParticles;
        FVector ViewOrigin;
    };

    class FBeamIndexBuffer : public FIndexBuffer
    {
    public:
        FBeamIndexBuffer(UBeamEmitter* InEmitter, INT InNumParticles) : Emitter(InEmitter), NumParticles(InNumParticles)
        {
            CacheId = MakeCacheId(RRT_IndexBuffer);
            Revision = 0;
        }

        // pc (engine 0x103dccb0)
        INT GetSize() override { return Emitter->IndicesPerParticle * NumParticles * sizeof(_WORD); }
        INT GetIndexSize() override { return sizeof(_WORD); }
        // pc (engine 0x103dccd0). each beam point is a pair of vertices, so each segment is two triangles.
        void GetContents(void* Data) override
        {
            _WORD* Index = static_cast<_WORD*>(Data);
            _WORD* End = Index + Emitter->IndicesPerParticle * NumParticles;
            INT Active = 0;
            for (INT i = 0; i < NumParticles; i++)
            {
                if (!(Emitter->Particles[i].Flags & PTF_Active))
                    continue;
                for (INT Sheet = 0; Sheet < Emitter->SheetsUsed; Sheet++)
                {
                    for (INT Point = 0; Point < Emitter->HighFrequencyPoints - 1; Point++)
                    {
                        const _WORD First = static_cast<_WORD>(Active * Emitter->VerticesPerParticle + (Emitter->HighFrequencyPoints * Sheet + Point) * 2);
                        *Index++ = First;
                        *Index++ = First + 1;
                        *Index++ = First + 2;
                        *Index++ = First + 1;
                        *Index++ = First + 3;
                        *Index++ = First + 2;
                    }
                }
                Active++;
            }
            // port: a beam that is not among the first particles leaves its share unwritten. the pc draws whatever was there.
            while (Index < End)
                *Index++ = 0;
        }

    private:
        UBeamEmitter* Emitter;
        INT NumParticles;
    };

    class FRibbonVertexStream : public FVertexStream
    {
    public:
        TArray<FSparkVertexStream::FVertex> Vertices;

        FRibbonVertexStream()
        {
            CacheId = MakeCacheId(RRT_VertexStream);
            Revision = 0;
        }

        INT GetStride() override { return sizeof(FSparkVertexStream::FVertex); }
        INT GetSize() override { return Vertices.Num() * sizeof(FSparkVertexStream::FVertex); }
        INT GetComponents(FVertexComponent* Components) override
        {
            Components[0] = { CT_Float3, FVF_Position };
            Components[1] = { CT_Color, FVF_Diffuse };
            Components[2] = { CT_Float2, FVF_TexCoord0 };
            return 3;
        }
        void GetStreamData(void* Dest) override { memcpy(Dest, Vertices.GetData(), Vertices.Num() * sizeof(FSparkVertexStream::FVertex)); }
    };
}

// 0x000c5415
INT UParticleEmitter::RenderParticles(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, FRenderInterface* RI)
{
    Inactive = 0;
    return 0;
}

// 0x001515a2
INT USparkEmitter::RenderParticles(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, FRenderInterface* RI)
{
    UParticleEmitter::RenderParticles(Data, SceneNode, Lights, RI);
    if (!Texture)
        return 0;
    const INT NumParticles = CountActiveParticles(this);
    if (!NumParticles)
        return 0;

    FSparkVertexStream Stream(this, NumParticles);
    if (CoordinateSystem == PTCS_Relative)
        RI->SetTransform(TT_LocalToWorld, Owner->LocalToWorld());
    else
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    SetupParticleMaterial(this, SceneNode, 0, 1);
    RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
    RI->SetMaterial(Owner->ParticleMaterial, nullptr, nullptr, nullptr);
    const INT BaseVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
    RI->SetIndexBuffer(nullptr, 0);
    RI->DrawPrimitive(PT_LineList, BaseVertex, PrimitivesPerParticle * NumParticles, INDEX_NONE, INDEX_NONE);
    return NumParticles;
}

// 0x00153b01
INT USpriteEmitter::RenderParticles(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, FRenderInterface* RI)
{
    UParticleEmitter::RenderParticles(Data, SceneNode, Lights, RI);
    if (!Texture)
        return 0;
    const INT NumParticles = CountActiveParticles(this);
    if (!NumParticles)
        return 0;

    FSpriteVertexStream Stream(this, NumParticles, SceneNode);
    if (CoordinateSystem == PTCS_Relative)
        RI->SetTransform(TT_LocalToWorld, Owner->LocalToWorld());
    else
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    SetupParticleMaterial(this, SceneNode, BlendBetweenSubdivisions && !UseRandomSubdivision, 1);
    RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
    RI->SetMaterial(Owner->ParticleMaterial, nullptr, nullptr, nullptr);
    // pc (engine 0x1051ece0): the corners go through a dynamic vertex stream and index buffer as a triangle list. the
    // xbox wrote them into the push buffer as quads.
    FSpriteIndexBuffer Indices(NumParticles);
    const INT BaseVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
    const INT BaseIndex = RI->SetDynamicIndexBuffer(&Indices, BaseVertex);
    RI->DrawPrimitive(PT_TriangleList, BaseIndex, NumParticles * 2, 0, NumParticles * 4 - 1);
    return NumParticles;
}

// 0x001519b0. UseDirectionAs: 0 faces the camera, 1 and 4 stretch along the velocity facing the camera, 2 stretches
// along the velocity, 3 lies flat on the projection normal. the 5th case leaves the previous particle's axes.
void USpriteEmitter::FillVertices(void* Dest, FLevelSceneNode* SceneNode)
{
    FPortZone PortZone(PZ_ParticleFill);
    FSpriteVertex* Vertex = static_cast<FSpriteVertex*>(Dest);

    FVector ViewOrigin = SceneNode->ViewOrigin;
    FVector AxisA(SceneNode->CameraToWorld.M[1][0], SceneNode->CameraToWorld.M[1][1], SceneNode->CameraToWorld.M[1][2]);
    FVector AxisB(SceneNode->CameraToWorld.M[0][0], SceneNode->CameraToWorld.M[0][1], SceneNode->CameraToWorld.M[0][2]);
    FVector ViewAxis = FVector(SceneNode->CameraToWorld.M[2][0], SceneNode->CameraToWorld.M[2][1], SceneNode->CameraToWorld.M[2][2]) * -1.f;

    const FMatrix Rotation = FRotationTranslationMatrix(Owner->Rotation, FVector(0.f, 0.f, 0.f));
    if (CoordinateSystem == PTCS_Relative)
    {
        ViewOrigin = WorldToRelative(Rotation, ViewOrigin - Owner->Location);
        AxisA = WorldToRelative(Rotation, AxisA);
        AxisB = WorldToRelative(Rotation, AxisB);
        ViewAxis = WorldToRelative(Rotation, ViewAxis);
    }

    FVector Normal = RealProjectionNormal;
    if ((UseDirectionAs == 3 || UseDirectionAs == 4) && Owner)
        Normal = FVector(Normal.X * Rotation.M[0][0] + Normal.Y * Rotation.M[1][0] + Normal.Z * Rotation.M[2][0],
            Normal.X * Rotation.M[0][1] + Normal.Y * Rotation.M[1][1] + Normal.Z * Rotation.M[2][1],
            Normal.X * Rotation.M[0][2] + Normal.Y * Rotation.M[1][2] + Normal.Z * Rotation.M[2][2]);

    const FLOAT StepU = 1.f / TextureUSubdivisions;
    const FLOAT StepV = 1.f / TextureVSubdivisions;
    const INT NumSubdivisions = TextureUSubdivisions * TextureVSubdivisions;
    // this case skips the second texture coordinate
    const UBOOL bNoSubdivisions = UseDirectionAs == 0 && TextureUSubdivisions == 0 && TextureVSubdivisions == 0;

    FVector R(0.f, 0.f, 0.f);
    FVector Up(0.f, 0.f, 0.f);
    for (INT i = 0; i < ActiveParticles; i++)
    {
        const FParticle& Particle = Particles[i];
        if (!(Particle.Flags & PTF_Active))
            continue;

        FVector SpinAxis = ViewAxis;
        switch (UseDirectionAs)
        {
        case 0:
            R = AxisA * Particle.Size.X;
            Up = AxisB * Particle.Size.X;
            break;
        case 1:
        case 4:
        {
            const FVector Direction = NormalizedOrSame(Particle.Location - Particle.OldLocation);
            const FVector Side = NormalizedOrSame(Direction ^ (Particle.Location - ViewOrigin));
            R = Direction * Particle.Size.Y;
            Up = Side * Particle.Size.X;
            break;
        }
        case 2:
        case 3:
        {
            const FVector Direction = UseDirectionAs == 2 ? NormalizedOrSame(Particle.Location - Particle.OldLocation) : Normal;
            R = (Direction ^ SpriteAxisNotAlong(Direction)) * Particle.Size.Y;
            Up = NormalizedOrSame(Direction ^ R) * Particle.Size.X;
            SpinAxis = Direction;
            break;
        }
        }

        if (SpinParticles)
        {
            // 0x001519b0 rounds in the default mode, then masks to the 16 bit angle
            const FLOAT Spin = Particle.SpinsPerSecond.X;
            const INT Angle = Spin >= 0.f
                ? appRound(Particle.Time * Spin + Particle.StartSpin.X) & 0xffff
                : 0xffff - (appRound(Particle.StartSpin.X - Particle.Time * Spin) & 0xffff);
            const FLOAT Sin = GMath.SinTab(Angle);
            const FLOAT Cos = GMath.SinTab(Angle + 0x4000);
            R = RotateAroundAxis(R, SpinAxis, Sin, Cos);
            Up = RotateAroundAxis(Up, SpinAxis, Sin, Cos);
        }

        // first texture frame, then the next one for blending
        FLOAT U0 = 0.f, U1 = 1.f, V0 = 0.f, V1 = 1.f;
        FLOAT NextU0 = 0.f, NextU1 = 1.f, NextV0 = 0.f, NextV1 = 1.f;
        FColor Color = RenderColor(Particle.Color);
        if (TextureUSubdivisions && TextureVSubdivisions)
        {
            if (Particle.Subdivision != INDEX_NONE)
            {
                V0 = (Particle.Subdivision % TextureVSubdivisions) * StepV;
                V1 = Min(V0 + StepV, 1.f);
                U0 = (Particle.Subdivision / TextureVSubdivisions) * StepU;
                U1 = Min(U0 + StepU, 1.f);
            }
            else if (Particle.MaxLifetime != 0.f)
            {
                const FLOAT Ratio = Particle.Time / Particle.MaxLifetime;
                const FLOAT RelativeTime = Ratio >= 0.f ? Min(Ratio, 1.f) : 0.f;
                INT Frames = NumSubdivisions;
                INT Frame = 0;
                if (UseSubdivisionScale)
                {
                    while (Frame < SubdivisionScale.Num() && !(RelativeTime <= SubdivisionScale[Frame]))
                        Frame++;
                }
                else if (SubdivisionEnd == 0)
                {
                    Frame = appFloor(static_cast<FLOAT>(NumSubdivisions) * RelativeTime);
                }
                else
                {
                    Frames = Max(SubdivisionEnd - SubdivisionStart, 1);
                    Frame = SubdivisionStart + appFloor(static_cast<FLOAT>(Frames) * RelativeTime);
                }
                if (Frame < 0)
                    Frame = 0;
                else if (Frame >= NumSubdivisions - 1)
                    Frame = NumSubdivisions - 1;

                V0 = (Frame % TextureVSubdivisions) * StepV;
                V1 = Min(V0 + StepV, 1.f);
                U0 = (Frame / TextureVSubdivisions) * StepU;
                U1 = Min(U0 + StepU, 1.f);

                if (BlendBetweenSubdivisions)
                {
                    Frame++;
                    if (Frame == Frames)
                    {
                        NextV0 = V0;
                        NextV1 = V1;
                        NextU0 = U0;
                        NextU1 = U1;
                    }
                    else
                    {
                        NextV0 = (Frame % TextureVSubdivisions) * StepV;
                        NextV1 = NextV0 + StepV;
                        NextU0 = (Frame / TextureVSubdivisions) * StepU;
                        NextU1 = NextU0 + StepU;
                    }
                    // the blend fraction rides in the vertex alpha
                    const FLOAT Exact = static_cast<FLOAT>(Frames) * RelativeTime;
                    Color.A = static_cast<BYTE>(static_cast<INT>((Exact - appFloor(Exact)) * 255.f));
                }
            }
        }
        if (bNoSubdivisions)
            NextU0 = NextU1 = NextV0 = NextV1 = 0.f;

        Vertex[0].Position = Particle.Location - R - Up;
        Vertex[0].Color = Color;
        Vertex[0].U = U0;
        Vertex[0].V = V1;
        Vertex[0].U2 = NextU0;
        Vertex[0].V2 = NextV1;

        Vertex[1].Position = Particle.Location - R + Up;
        Vertex[1].Color = Color;
        Vertex[1].U = U1;
        Vertex[1].V = V1;
        Vertex[1].U2 = NextU1;
        Vertex[1].V2 = NextV1;

        Vertex[2].Position = Particle.Location + R + Up;
        Vertex[2].Color = Color;
        Vertex[2].U = U1;
        Vertex[2].V = V0;
        Vertex[2].U2 = NextU1;
        Vertex[2].V2 = NextV0;

        Vertex[3].Position = Particle.Location + R - Up;
        Vertex[3].Color = Color;
        Vertex[3].U = U0;
        Vertex[3].V = V0;
        Vertex[3].U2 = NextU0;
        Vertex[3].V2 = NextV0;

        Vertex += 4;
    }
}

// 0x00149823
INT UMeshEmitter::RenderParticles(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, FRenderInterface* RI)
{
    static UColorModifier* GColorModifier = nullptr;
    static UShader* GWireShader = nullptr;

    UParticleEmitter::RenderParticles(Data, SceneNode, Lights, RI);
    if (!StaticMesh)
        return 0;

    const UBOOL bLit = UseMeshBlendMode && !ViewportIsWire(SceneNode->Viewport) && ViewportHasDynamicLights(SceneNode->Viewport);
    RI->EnableLighting(bLit, 0, bLit, nullptr, SceneNode->Viewport->Actor->RendMap == 7, FSphere(&BoundingBox.Min, 2), 0);
    if (bLit)
    {
        Owner->bUnlit = 0;
        RI->SetAmbientLight(Data->AmbientColor);
        INT LightIndex = 0;
        for (; Lights; Lights = Lights->Next)
            RI->SetLight(LightIndex++, Lights->Value, 1.f);
    }

    FVertexStream* Streams[9] = { &StaticMesh->VertexStream };
    INT NumStreams = 1;
    for (INT i = 0; i < StaticMesh->UVStreams.Num(); i++)
        Streams[NumStreams++] = &StaticMesh->UVStreams[i];
    RI->SetVertexStreams(VS_FixedFunction, Streams, NumStreams);
    RI->SetIndexBuffer(&StaticMesh->IndexBuffer, 0);

    UMaterial* DefaultMat = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
    INT NumDrawn = 0;
    for (INT SectionIndex = 0; SectionIndex < StaticMesh->Sections.Num(); SectionIndex++)
    {
        const FStaticMeshSection& Section = StaticMesh->Sections[SectionIndex];
        if (!Section.NumTriangles)
            continue;

        UMaterial* Material;
        if (Owner->Skins.Num() < 1)
        {
            Material = Texture;
            if (!Material)
                Material = StaticMesh->Materials[SectionIndex].Material;
        }
        else
        {
            Material = Owner->GetSkin(SectionIndex);
            if (!Material)
                Material = StaticMesh->Materials[SectionIndex].Material;
        }
        if (!Material)
            Material = DefaultMat;

        // materials with a cached type or hardware shaders draw as they are, per particle
        UBOOL bUseMaterial = 0;
        if (Material)
        {
            if (Material->CachedType & 0x300)
                bUseMaterial = 1;
            else if (Material->CachedType == 0 && (Material->IsA(UHardwareShaderWrapper::StaticClass()) || Material->IsA(UHardwareShader::StaticClass())))
                bUseMaterial = 1;
        }

        if (!bUseMaterial)
        {
            UMaterial* Use = nullptr;
            if (!UseMeshBlendMode)
            {
                SetupParticleMaterial(this, SceneNode, 0, RenderTwoSided);
                UParticleMaterial* Mat = Owner->ParticleMaterial;
                Mat->BitmapMaterial = SceneNode->Viewport->Actor->RendMap == 7 ? nullptr : Cast<UBitmapMaterial>(Material);
                Mat->UseTFactor = 1;
                Mat->CachedType |= 0x40;
                Use = Mat;
            }
            else
            {
                if (!GColorModifier)
                {
                    GColorModifier = static_cast<UColorModifier*>(UObject::StaticConstructObject(UColorModifier::StaticClass()));
                    GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GColorModifier));
                }
                if (ViewportIsWire(SceneNode->Viewport))
                {
                    if (!GWireShader)
                    {
                        GWireShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
                        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GWireShader));
                        GWireShader->Wireframe = 1;
                    }
                    Use = GWireShader;
                }
                else
                {
                    Use = Material;
                    if (UseParticleColor)
                    {
                        if (GColorModifier->Material != Material)
                        {
                            GColorModifier->Material = Material;
                            GColorModifier->MaterialCacheFlags = 0x40000000;
                        }
                        Use = GColorModifier;
                    }
                }
            }
            RI->SetMaterial(Use, nullptr, nullptr, nullptr);
        }

        for (INT i = 0; i < ActiveParticles; i++)
        {
            FParticle& Particle = Particles[i];
            if (!(Particle.Flags & PTF_Active))
                continue;
            NumDrawn++;

            FRotator Spin(0, 0, 0);
            if (SpinParticles)
            {
                Spin.Yaw = static_cast<INT>(Particle.SpinsPerSecond.X * Particle.Time + Particle.StartSpin.X);
                Spin.Pitch = static_cast<INT>(Particle.SpinsPerSecond.Y * Particle.Time + Particle.StartSpin.Y);
                Spin.Roll = static_cast<INT>(Particle.SpinsPerSecond.Z * Particle.Time + Particle.StartSpin.Z);
            }

            FMatrix Matrix = FTranslationMatrix(-Owner->PrePivot) * FScaleMatrix(Particle.Size);
            if (SpinParticles)
                Matrix = Matrix * FRotationTranslationMatrix(Spin, FVector(0.f, 0.f, 0.f));
            Matrix = Matrix * FTranslationMatrix(Particle.Location);
            if (CoordinateSystem == PTCS_Relative)
                Matrix = Matrix * FRotationTranslationMatrix(Owner->Rotation, FVector(0.f, 0.f, 0.f)) * FTranslationMatrix(Owner->Location);
            RI->SetTransform(TT_LocalToWorld, Matrix);

            if (bUseMaterial)
                RI->SetMaterial(Material, nullptr, nullptr, nullptr);
            else
                RI->SetGlobalColor(Particle.Color);

            // pc (engine 0x10458410): always from the index buffer. the xbox replays the section's push buffer.
            RI->DrawPrimitive(Section.IsStrip ? PT_TriangleStrip : PT_TriangleList, Section.FirstIndex, Section.NumPrimitives, Section.MinVertexIndex, Section.MaxVertexIndex);
        }
    }
    return NumDrawn;
}

// 0x001488f4. writes each sheet straight into the push buffer. the particle loop stops at the
// active count rather than ActiveParticles, as on the Xbox.
INT UBeamEmitter::RenderParticles(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, FRenderInterface* RI)
{
    UParticleEmitter::RenderParticles(Data, SceneNode, Lights, RI);
    if (!Texture)
        return 0;
    const INT NumParticles = CountActiveParticles(this);
    if (!NumParticles)
        return 0;

    if (CoordinateSystem == PTCS_Relative)
        RI->SetTransform(TT_LocalToWorld, Owner->LocalToWorld());
    else
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    SetupParticleMaterial(this, SceneNode, BlendBetweenSubdivisions && !UseRandomSubdivision, 1);
    RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
    RI->SetMaterial(Owner->ParticleMaterial, nullptr, nullptr, nullptr);

    FVector ViewOrigin = SceneNode->ViewOrigin;
    if (CoordinateSystem == PTCS_Relative)
        ViewOrigin = WorldToRelative(FRotationTranslationMatrix(Owner->Rotation, FVector(0.f, 0.f, 0.f)), ViewOrigin - Owner->Location);

    // pc (engine 0x103dd3f0): one dynamic vertex stream and index buffer for every beam, drawn a sheet's worth at a time.
    // the xbox writes each sheet into the push buffer as a strip of quads.
    FBeamVertexStream Stream(this, NumParticles, ViewOrigin);
    FBeamIndexBuffer Indices(this, NumParticles);
    const INT BaseVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
    const INT BaseIndex = RI->SetDynamicIndexBuffer(&Indices, BaseVertex);
    for (INT Sheet = 0; Sheet < SheetsUsed; Sheet++)
        RI->DrawPrimitive(PT_TriangleList, IndicesPerParticle * NumParticles / SheetsUsed * Sheet + BaseIndex,
            PrimitivesPerParticle * NumParticles / SheetsUsed, 0, VerticesPerParticle * NumParticles - 1);
    return NumParticles;
}

// 0x00147c22
void UBeamEmitter::FindBeamEndActors()
{
    if (!Owner)
        return;
    HitActors.Empty();
    HitActors.AddZeroed(BeamEndPoints.Num());
    ULevel* Level = Owner->XLevel;
    for (INT i = 0; i < BeamEndPoints.Num(); i++)
    {
        HitActors[i] = nullptr;
        for (INT j = 0; j < Level->Actors.Num(); j++)
        {
            if (Level->Actors[j] && Level->Actors[j]->Tag == BeamEndPoints[i].ActorTag)
            {
                HitActors[i] = Level->Actors[j];
                break;
            }
        }
    }
}

// 0x001467f1. each point adds a pair of vertices across the beam. sheets after the first are turned around the beam.
INT UBeamEmitter::FillBeamSheet(void* Dest, INT Sheet, INT ParticleIndex, const FVector& ViewOrigin, INT NoiseSteps)
{
    FSparkVertexStream::FVertex* Vertex = static_cast<FSparkVertexStream::FVertex*>(Dest);
    const FParticle& Particle = Particles[ParticleIndex];
    const FColor Color = RenderColor(Particle.Color);

    FParticleBeamData* Points = &HFPoints[HighFrequencyPoints * ParticleIndex];
    FVector Previous = Points[0].Location * 2.f - Points[1].Location;
    for (INT i = 0; i < HighFrequencyPoints; i++)
    {
        FParticleBeamData& Point = Points[i];
        const FLOAT PointIndex = static_cast<FLOAT>(i);
        if (NoiseSteps && PointIndex > DynamicHFNoisePointsRange.Min && PointIndex < DynamicHFNoisePointsRange.Max)
        {
            const FLOAT NoiseZ = DynamicHFNoiseRange.Z.GetRand();
            const FLOAT NoiseY = DynamicHFNoiseRange.Y.GetRand();
            const FLOAT NoiseX = DynamicHFNoiseRange.X.GetRand();
            Point.Location = Point.Location + FVector(NoiseX, NoiseY, NoiseZ) * static_cast<FLOAT>(NoiseSteps);
        }

        const FVector Segment = Point.Location - Previous;
        FVector Side = NormalizedOrSame(Segment ^ (Previous - ViewOrigin));
        if (Sheet)
        {
            const INT Angle = (0x8000 / SheetsUsed) * Sheet;
            Side = RotateAroundAxis(Side, NormalizedOrSame(Segment), GMath.SinTab(Angle), GMath.SinTab(Angle + 0x4000));
        }
        Side = Side * Particle.Size.X;

        const FLOAT U = Point.T * BeamTextureUScale;
        Vertex->Position = Point.Location + Side;
        Vertex->Color = Color;
        Vertex->U = U;
        Vertex->V = 0.f;
        Vertex++;
        Vertex->Position = Point.Location - Side;
        Vertex->Color = Color;
        Vertex->U = U;
        Vertex->V = BeamTextureVScale;
        Vertex++;

        Previous = Point.Location;
    }
    return HighFrequencyPoints * 2;
}

// 0x0015514a
INT UTrailEmitter::RenderParticles(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, FRenderInterface* RI)
{
    UParticleEmitter::RenderParticles(Data, SceneNode, Lights, RI);
    if (!Texture)
        return 0;

    INT NumActive = 0, NumVertices = 0, NumPrimitives = 0, NumIndices = 0;
    for (INT i = 0; i < ActiveParticles; i++)
    {
        if ((Particles[i].Flags & PTF_Active) && TrailInfo[i].NumPoints > 1)
        {
            const INT Points = TrailInfo[i].NumPoints;
            NumActive++;
            NumVertices += Points * 2;
            NumPrimitives += Points * 2 - 2;
            NumIndices += Points * 6 - 6;
        }
    }
    if (!NumActive || !NumVertices || !NumIndices)
        return 0;
    if (UseCrossedSheets)
    {
        NumPrimitives *= 2;
        NumVertices *= 2;
        NumIndices *= 2;
    }

    FTrailVertexStream Stream(this, NumVertices, SceneNode);
    FTrailIndexBuffer Indices(this, NumIndices);
    RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    SetupParticleMaterial(this, SceneNode, 0, 1);
    RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
    RI->SetMaterial(Owner->ParticleMaterial, nullptr, nullptr, nullptr);
    const INT BaseVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
    const INT BaseIndex = RI->SetDynamicIndexBuffer(&Indices, BaseVertex);
    RI->DrawPrimitive(PT_TriangleList, BaseIndex, NumPrimitives, 0, NumVertices - 1);
    return NumActive;
}

// 0x0014d488
FLOAT URibbonEmitter::GetWidthScale(FLOAT RelativeTime)
{
    return UseSizeScale ? Particles[0].Size.X : 1.f;
}

// 0x0014d428
FLOAT URibbonEmitter::GetPointWidthScale(FLOAT RelativeTime, INT PointIndex)
{
    return 1.f;
}

// 0x0014d4a5, slot 0xa0. samples the next ribbon point from the owner, or from the bones of the owner's owner.
void URibbonEmitter::GetNewRibbonPoint(FVector* Location, FVector* Axis, FLOAT* Width)
{
    if (!Owner)
        return;

    AActor* OwnerOwner = Owner->Owner;
    UBOOL bFromBones = bUseBones && OwnerOwner && OwnerOwner->Mesh && OwnerOwner->Mesh->IsA(USkeletalMesh::StaticClass()) && BoneNameStart != NAME_None;

    AActor* Frame = Owner;
    if (OwnerOwner && (GetPointAxisFrom == 3 || GetPointAxisFrom == 4))
        Frame = OwnerOwner;

    const FMatrix OwnerRotation = FRotationTranslationMatrix(Owner->Rotation, FVector(0.f, 0.f, 0.f));
    *Width = RibbonWidth;

    const auto AxisFromMode = [&]() -> FVector
    {
        switch (GetPointAxisFrom)
        {
        case 0: return FVector(OwnerRotation.M[0][0], OwnerRotation.M[0][1], OwnerRotation.M[0][2]);
        case 1: return FVector(OwnerRotation.M[1][0], OwnerRotation.M[1][1], OwnerRotation.M[1][2]);
        case 2: return FVector(OwnerRotation.M[2][0], OwnerRotation.M[2][1], OwnerRotation.M[2][2]);
        case 5: return AxisNormal.SafeNormal();
        default: return FVector(0.f, 0.f, 1.f);
        }
    };
    const auto ApplyRotationOffset = [&]()
    {
        if (!RotationOffset.IsZero())
            *Axis = FRotationTranslationMatrix(RotationOffset, FVector(0.f, 0.f, 0.f)).TransformNormal(*Axis);
    };
    const auto BoneOrigin = [](const FMatrix& Bone) { return FVector(Bone.M[3][0], Bone.M[3][1], Bone.M[3][2]); };
    // relative points go through the frame's rotation, on the Xbox as well as here.
    const auto ToFrame = [&]()
    {
        const FMatrix FrameRotation = FRotationTranslationMatrix(Frame->Rotation, FVector(0.f, 0.f, 0.f));
        *Location = FrameRotation.TransformNormal(*Location);
        *Axis = FrameRotation.TransformNormal(*Axis);
    };

    if (bFromBones)
    {
        USkeletalMeshInstance* Instance = Cast<USkeletalMeshInstance>(OwnerOwner->Mesh->MeshGetInstance(OwnerOwner));
        if (!Instance)
            return;

        const INT StartBone = Instance->MatchRefBone(BoneNameStart);
        const INT EndBone = Instance->MatchRefBone(BoneNameEnd);
        if (StartBone < 0)
        {
            GLog->Logf(TEXT("WARNING: Can't find start bone %s, reverting to PAXIS_AxisNormal and disabling bone tracking"), *BoneNameStart);
            bUseBones = 0;
            GetPointAxisFrom = 5;
        }
        if (GetPointAxisFrom == 3 && StartBone >= 0 && EndBone < 0)
        {
            GLog->Logf(TEXT("WARNING: Can't find end bone %s, reverting to PAXIS_StartBoneDirection"), *BoneNameEnd);
            GetPointAxisFrom = 4;
        }

        if (GetPointAxisFrom == 3 && StartBone >= 0 && EndBone >= 0)
        {
            const FMatrix Start = Instance->GetBoneCoords(StartBone, 0);
            const FMatrix End = Instance->GetBoneCoords(EndBone, 0);
            const FVector Diff = BoneOrigin(End) - BoneOrigin(Start);
            const FVector Offset = Start.TransformNormal(StartBoneOffset);

            *Axis = Diff.SafeNormal();
            if (CoordinateSystem == PTCS_Relative)
            {
                if (bUseBoneDistance)
                    *Width = Diff.Size();
                const FMatrix FrameRotation = FRotationTranslationMatrix(Frame->Rotation, FVector(0.f, 0.f, 0.f));
                *Location = FrameRotation.TransformNormal(Offset) + BoneOrigin(Start) - Frame->Location;
                ToFrame();
                ApplyRotationOffset();
                return;
            }

            ApplyRotationOffset();
            if (bUseBoneDistance)
                *Width = Diff.Size();
            // the offset is skipped for any system past absolute.
            if (CoordinateSystem != PTCS_Independent && CoordinateSystem != PTCS_Absolute)
                *Location = BoneOrigin(Start);
            else
                *Location = Offset + BoneOrigin(Start);
            return;
        }

        if ((GetPointAxisFrom == 4 && StartBone >= 0) || bUseBones)
        {
            const FMatrix Start = Instance->GetBoneCoords(StartBone, 0);
            const FVector Offset = Start.TransformNormal(StartBoneOffset);
            if (GetPointAxisFrom == 4)
                *Axis = FVector(Start.M[0][0], Start.M[0][1], Start.M[0][2]).SafeNormal();
            else
                *Axis = AxisFromMode();

            if (CoordinateSystem == PTCS_Relative)
            {
                *Location = Offset + BoneOrigin(Start) - Frame->Location;
                ToFrame();
            }
            else
                *Location = Offset + BoneOrigin(Start);
            ApplyRotationOffset();
            return;
        }
    }

    *Axis = AxisFromMode();
    *Location = Owner->Location + StartLocationOffset;
    if (CoordinateSystem == PTCS_Relative)
        *Location = *Location - Frame->Location;
    ApplyRotationOffset();
}

// 0x0014fba2
INT URibbonEmitter::RenderParticles(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, FRenderInterface* RI)
{
    Inactive = 0;
    const INT NumPoints_ = RibbonPoints.Num();
    if (NumPoints_ < 2 || !Particles.Num() || !(Particles[0].Flags & PTF_Active))
        return 0;

    FRibbonVertexStream Stream;
    Stream.Vertices.AddZeroed(NumPoints_ * 2);
    FRawIndexBuffer IndexBuffer;
    IndexBuffer.Indices.AddZeroed(NumPoints_ * 6);

    const FColor Color = RenderColor(Particles[0].Color);
    const FLOAT SampleBlend = (!(SampleTimer >= 0.f) ? 0.f : Min(SampleTimer, RealSampleRate)) / RealSampleRate;
    const FLOAT RelativeTime = Particles[0].MaxLifetime != 0.f ? Particles[0].Time / Particles[0].MaxLifetime : 0.f;
    const FLOAT WidthScale = GetWidthScale(RelativeTime);

    INT NumDrawn = 0;
    FVector LastA(0.f, 0.f, 0.f);
    FVector LastB(0.f, 0.f, 0.f);
    for (INT Sheet = 0; Sheet < SheetsUsed; Sheet++)
    {
        const FLOAT Pi = 3.14159274f;
        const INT Angle = static_cast<INT>((Pi / SheetsUsed) * static_cast<FLOAT>(Sheet) * 65536.f * (1.f / (2.f * Pi)));
        FLOAT SheetWidth = WidthScale;
        if (bUseSheetScale && SheetScale.Num())
            SheetWidth = SheetScale[Sheet % SheetScale.Num()] * WidthScale;

        FSparkVertexStream::FVertex* Vertex = Stream.Vertices.GetData();
        FLOAT LengthA = 0.f;
        FLOAT LengthB = 0.f;
        for (INT Point = 0; Point < NumPoints_; Point++)
        {
            const FLOAT PointScale = GetPointWidthScale(RelativeTime, Point + 1);
            const UBOOL bMoreSamples = !bSamplePoints || NumPoints_ != NumPoints;
            const UBOOL bBlendEnds = !(bMoreSamples
                && ((bSamplePoints && KillPending == 0) || !bDecayPointsWhenStopped)
                && (!bSamplePoints || !bDecayPoints || !bDecaying));
            const UBOOL bAdding = bSamplePoints && !bDecaying && NumPoints > NumPoints_;

            const FRibbonPoint& Sample = RibbonPoints[Point];
            const FLOAT Width = Sample.Width * PointScale * SheetWidth;
            FVector Axis = Sample.AxisNormal;

            if (SheetsUsed > 1)
            {
                FVector Direction;
                if (Point < 2)
                {
                    Direction = NormalizedOrSame(RibbonPoints[Point + 1].Location - Sample.Location);
                    if (Direction.IsZero() && NumPoints_ > 2)
                        Direction = NormalizedOrSame(RibbonPoints[Point + 2].Location - Sample.Location);
                }
                else
                {
                    Direction = NormalizedOrSame(Sample.Location - RibbonPoints[Point - 1].Location);
                }
                if (!Direction.IsZero())
                    Axis = RotateAroundAxis(Axis, Direction, GMath.SinTab(Angle), GMath.SinTab(Angle + 0x4000));
            }

            // the texture U along the ribbon, blended forward while samples are still arriving or decaying
            FLOAT U = 0.f;
            UBOOL bFirstSegment = 0;
            if (Point != 0)
            {
                const INT Last = NumPoints_ - 1;
                if (Point == Last)
                {
                    U = 1.f;
                }
                else if (!bLengthBasedTextureU)
                {
                    FLOAT Step;
                    FLOAT Position;
                    if ((bBlendEnds && bDecaying) || bAdding)
                    {
                        Step = 1.f / Last;
                        if (!bDecaying)
                        {
                            Step = (1.f / NumPoints_ - Step) * SampleBlend + Step;
                            Position = Point + SampleBlend;
                        }
                        else
                        {
                            Step = (1.f / (NumPoints_ - 2) - Step) * SampleBlend + Step;
                            Position = static_cast<FLOAT>(Point);
                        }
                    }
                    else
                    {
                        Step = 1.f / Last;
                        Position = Point + SampleBlend;
                    }
                    U = Step * Position;
                    if (!(U >= 0.f))
                        U = 0.f;
                    else if (U >= 1.f)
                        U = 1.f;
                }
                bFirstSegment = Point == 1 && !bDecaying;
            }
            const UBOOL bLastSegment = Point == NumPoints_ - 1 && !bAdding;

            FVector A = Sample.Location + Axis * Width * (1.f - PointOriginOffset);
            if (bBlendEnds && (bFirstSegment || bLastSegment))
                A = (LastA - A) * SampleBlend + A;
            if (Point > 0)
            {
                const FVector Delta = A - LastA;
                LengthA += appSqrt(Delta | Delta);
            }
            Vertex->Position = A;
            Vertex->Color = Color;
            Vertex->U = RibbonTextureUScale * U;
            Vertex->V = 0.f;
            LastA = A;
            Vertex++;

            FVector B = Sample.Location - Axis * Width * PointOriginOffset;
            if (bBlendEnds && (bFirstSegment || bLastSegment))
                B = (LastB - B) * SampleBlend + B;
            if (Point > 0)
            {
                const FVector Delta = B - LastB;
                LengthB += appSqrt(Delta | Delta);
            }
            Vertex->Position = B;
            Vertex->Color = Color;
            Vertex->U = RibbonTextureUScale * U;
            Vertex->V = RibbonTextureVScale;
            LastB = B;
            Vertex++;
        }

        if (bLengthBasedTextureU && NumPoints_ * 2 - 2 > 2)
        {
            // rewrites the inner U values from the accumulated length of each edge
            FSparkVertexStream::FVertex* V = Stream.Vertices.GetData();
            const FLOAT InvLengthA = 1.f / LengthA;
            const FLOAT InvLengthB = 1.f / LengthB;
            FLOAT TotalA = 0.f;
            FLOAT TotalB = 0.f;
            const INT Count = ((NumPoints_ * 2 - 5) >> 1) + 1;
            for (INT i = 0; i < Count; i++, V += 2)
            {
                const FVector DeltaA = V[0].Position - V[2].Position;
                const FVector DeltaB = V[1].Position - V[3].Position;
                TotalA += appSqrt(DeltaA | DeltaA) * InvLengthA;
                TotalB += appSqrt(DeltaB | DeltaB) * InvLengthB;
                V[2].U = RibbonTextureUScale * TotalA;
                V[3].U = RibbonTextureUScale * TotalB;
            }
        }

        _WORD* Index = IndexBuffer.Indices.GetData();
        const INT NumSegments = NumPoints_ - 1;
        for (INT i = 0; i < NumSegments; i++, Index += 6)
        {
            const _WORD First = static_cast<_WORD>(i * 2);
            Index[0] = First;
            Index[1] = First + 1;
            Index[2] = First + 2;
            Index[3] = First + 1;
            Index[4] = First + 3;
            Index[5] = First + 2;
        }
        if (NumSegments <= 0)
            continue;

        AActor* TransformActor = Owner;
        if (Owner->Owner && (GetPointAxisFrom == 3 || GetPointAxisFrom == 4))
            TransformActor = Owner->Owner;
        if (CoordinateSystem == PTCS_Relative)
            RI->SetTransform(TT_LocalToWorld, FRotationTranslationMatrix(TransformActor->Rotation, TransformActor->Location));
        else
            RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
        SetupParticleMaterial(this, SceneNode, BlendBetweenSubdivisions && !UseRandomSubdivision, 1);
        RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
        RI->SetMaterial(Owner->ParticleMaterial, nullptr, nullptr, nullptr);
        const INT BaseVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
        const INT BaseIndex = RI->SetDynamicIndexBuffer(&IndexBuffer, BaseVertex);
        // the Xbox's max index is one vertex short of the last pair, and is kept
        RI->DrawPrimitive(PT_TriangleList, BaseIndex, NumSegments * 2, 0, NumSegments * 2 - 1);
        NumDrawn += NumSegments;
    }
    return NumDrawn;
}
