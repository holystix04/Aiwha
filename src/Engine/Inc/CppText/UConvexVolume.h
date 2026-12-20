    // a side of the volume and its polygon (name invented)
    struct FFace
    {
        FPlane          Plane;
        TArray<FVector> Vertices;

        // 0x000b18d2
        friend FArchive& operator<<(FArchive& Ar, FFace& F)
        {
            Ar.Serialize(&F.Plane, sizeof(FPlane));
            return Ar << F.Vertices;
        }
    };

    // where two faces meet: the faces, and this edge's vertex in each (name invented)
    struct FEdge
    {
        INT Face[2];
        INT Vertex[2];

        friend FArchive& operator<<(FArchive& Ar, FEdge& E)
        {
            Ar.Serialize(&E, sizeof(FEdge));
            return Ar;
        }
    };

    TArray<FFace>  Faces;
    TArray<FEdge>  Edges;
    FBox           Unknown64;

    // 0x000b1a76
    void Serialize(FArchive& Ar) override;
    // 0x000b1a10
    FBox GetRenderBoundingBox(const AActor* Owner) override { return Unknown64; }
