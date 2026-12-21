#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <cstring>

#include "Core.h"
#include "Karma.h"
#include "PCSort.h"

// ---------------------------------------------------------------------------------------------- reading values

namespace
{
    // 0x001cea60. moves past spaces and one comma. nonzero when the separator is wrong or nothing follows it.
    INT SkipSeparator(char* Str, char** Next)
    {
        while (isspace(static_cast<unsigned char>(*Str)))
            Str++;
        *Next = Str;
        if (!*Str)
            return 0;
        if (*Str != ',')
            return 1;
        do
            Str++;
        while (isspace(static_cast<unsigned char>(*Str)));
        *Next = Str;
        return *Str == 0;
    }

    // 0x001cf5e0. Unknown10 comma-separated floats at Unknown0C.
    INT ReadReals(MeXMLInput* Input, MeXMLHandler* Handler, void* Data)
    {
        const INT Line = Input->Line;
        const INT Column = Input->Column;
        FLOAT* Out = reinterpret_cast<FLOAT*>(static_cast<BYTE*>(Data) + Handler->Unknown0C);
        char Text[1024];
        INT Result = MeXMLReadText(Input, Text, sizeof(Text));
        if (Result)
            return Result;
        DWORD Count = 0;
        char* Ch = Text;
        if (*Ch)
        {
            while (Count < static_cast<DWORD>(Handler->Unknown10))
            {
                char* End;
                Out[Count++] = static_cast<FLOAT>(strtod(Ch, &End));
                if (End == Ch || SkipSeparator(End, &Ch))
                {
                    snprintf(Input->Error, sizeof(Input->Error), "line %d, char %d: MeReal array data invalid\n", Line, Column);
                    return 2;
                }
                if (!*Ch)
                    break;
            }
        }
        if (Count < static_cast<DWORD>(Handler->Unknown10))
        {
            snprintf(Input->Error, sizeof(Input->Error), "line %d, char %d: expected %d MeReals, found %d\n", Line, Column, Handler->Unknown10, Count);
            return 2;
        }
        return 0;
    }

    // 0x001cf4c0
    INT ReadReal(MeXMLInput* Input, MeXMLHandler* Handler, void* Data)
    {
        FLOAT* Out = reinterpret_cast<FLOAT*>(static_cast<BYTE*>(Data) + Handler->Unknown0C);
        const INT Line = Input->Line;
        const INT Column = Input->Column;
        char Text[1024];
        INT Result = MeXMLReadText(Input, Text, sizeof(Text));
        if (Result)
            return Result;
        char* End;
        *Out = static_cast<FLOAT>(strtod(Text, &End));
        if (End == Text)
        {
            snprintf(Input->Error, sizeof(Input->Error), "line %d, char %d: Expected MeReal, found %s\n", Line, Column, Text);
            return 2;
        }
        while (isspace(static_cast<unsigned char>(*End)))
            End++;
        if (*End)
        {
            snprintf(Input->Error, sizeof(Input->Error), "line %d, char %d: found garbage after data\n", Line, Column);
            return 2;
        }
        return 0;
    }

    // 0x001cf3a0
    INT ReadInt(MeXMLInput* Input, MeXMLHandler* Handler, void* Data)
    {
        INT* Out = reinterpret_cast<INT*>(static_cast<BYTE*>(Data) + Handler->Unknown0C);
        const INT Line = Input->Line;
        const INT Column = Input->Column;
        char Text[1024];
        INT Result = MeXMLReadText(Input, Text, sizeof(Text));
        if (Result)
            return Result;
        char* End;
        *Out = static_cast<INT>(strtol(Text, &End, 0));
        if (End == Text)
        {
            snprintf(Input->Error, sizeof(Input->Error), "line %d, char %d: Expected int, found %s\n", Line, Column, Text);
            return 2;
        }
        while (isspace(static_cast<unsigned char>(*End)))
            End++;
        if (*End)
        {
            snprintf(Input->Error, sizeof(Input->Error), "line %d, char %d: found garbage after data\n", Line, Column);
            return 2;
        }
        return 0;
    }

    MeXMLHandler ElementHandler(const char* Tag, MeXMLElementFn Fn)
    {
        MeXMLHandler Handler = {};
        Handler.Tag = Tag;
        Handler.Handler = reinterpret_cast<void*>(Fn);
        return Handler;
    }

    MeXMLHandler ValueHandler(const char* Tag, MeXMLDataFn Fn, size_t Offset, INT Count = 0, MeXMLPostFn Post = nullptr)
    {
        MeXMLHandler Handler = {};
        Handler.Tag = Tag;
        Handler.Type = 1;
        Handler.Handler = reinterpret_cast<void*>(Fn);
        Handler.Unknown0C = static_cast<INT>(Offset);
        Handler.Unknown10 = Count;
        Handler.Post = Post;
        return Handler;
    }

    MeXMLHandler EndHandler()
    {
        MeXMLHandler Handler = {};
        Handler.Type = 2;
        return Handler;
    }

    // ------------------------------------------------------------------------------------------ elements

    // 0x001cccf0. adds the vertex just read to the list, doubling it when full.
    INT AddPrimitiveVertex(MeXMLElement* Element, void* Data, void* Context)
    {
        MeXMLPrimitive* Primitive = static_cast<MeXMLPrimitive*>(Data);
        FLOAT* Vertex = Primitive->Vertices + Primitive->VertexCount * 3;
        Vertex[0] = Primitive->Vertex[0];
        Vertex[1] = Primitive->Vertex[1];
        Vertex[2] = Primitive->Vertex[2];
        if (++Primitive->VertexCount >= Primitive->VertexCapacity)
        {
            Primitive->VertexCapacity *= 2;
            Primitive->Vertices = static_cast<FLOAT*>(MeMemory.Resize(Primitive->Vertices, Primitive->VertexCapacity * 3 * static_cast<INT>(sizeof(FLOAT))));
        }
        return 0;
    }

    // 0x001ccd50
    void DestroyPrimitive(void* Data)
    {
        MeMemory.Destroy(static_cast<MeXMLPrimitive*>(Data)->Vertices);
        MeMemory.Destroy(Data);
    }

    // 0x001ccd70
    INT ReadPrimitive(MeXMLElement* Element, void* Context)
    {
        MeXMLHandler Handlers[] = {
            ValueHandler("RADIUS", ReadReal, offsetof(MeXMLPrimitive, Dims)),
            ValueHandler("HEIGHT", ReadReal, offsetof(MeXMLPrimitive, Dims) + sizeof(FLOAT)),
            ValueHandler("DIMS", ReadReals, offsetof(MeXMLPrimitive, Dims), 3),
            ValueHandler("VERTEX", ReadReals, offsetof(MeXMLPrimitive, Vertex), 3, AddPrimitiveVertex),
            ValueHandler("TM", ReadReals, offsetof(MeXMLPrimitive, TM), 16),
            EndHandler(),
        };
        MeXMLPrimitive* Primitive = static_cast<MeXMLPrimitive*>(MeMemory.CreateZeroed(sizeof(MeXMLPrimitive)));
        Primitive->VertexCount = 0;
        Primitive->VertexCapacity = 1;
        Primitive->Vertices = static_cast<FLOAT*>(MeMemory.Create(3 * sizeof(FLOAT)));
        MeXMLNode* Node = MeXMLNodeCreate(MEXML_Primitive, Element, Primitive, DestroyPrimitive, Element->Attributes);
        MeXMLNodeAddChild(Node, static_cast<MeXMLNode*>(Context));
        return MeXMLParseElements(Element, Handlers, Primitive, Node);
    }

    // 0x001ccf00
    INT ReadGeometry(MeXMLElement* Element, void* Context)
    {
        MeXMLHandler Handlers[] = { ElementHandler("PRIMITIVE", ReadPrimitive), EndHandler() };
        MeXMLNode* Node = MeXMLNodeCreate(MEXML_Geometry, Element, nullptr, nullptr, Element->Attributes);
        MeXMLNodeAddChild(Node, static_cast<MeXMLNode*>(Context));
        return MeXMLParseElements(Element, Handlers, nullptr, Node);
    }

    // 0x001ccf90
    INT ReadDynamics(MeXMLElement* Element, void* Context)
    {
        MeXMLHandler Handlers[] = {
            ValueHandler("MASS_OFFSET", ReadReals, offsetof(MeXMLDynamics, MassOffset), 3),
            ValueHandler("MASS", ReadReal, offsetof(MeXMLDynamics, Mass)),
            ValueHandler("DENSITY", ReadReal, offsetof(MeXMLDynamics, Density)),
            ValueHandler("INERTIA", ReadReals, offsetof(MeXMLDynamics, Inertia), 6),
            ValueHandler("LIN_DAMP", ReadReal, offsetof(MeXMLDynamics, LinearDamping)),
            ValueHandler("ANG_DAMP", ReadReal, offsetof(MeXMLDynamics, AngularDamping)),
            ValueHandler("FAST_SPIN", ReadReals, offsetof(MeXMLDynamics, FastSpin), 3),
            ValueHandler("USE_FAST_SPIN", ReadInt, offsetof(MeXMLDynamics, UseFastSpin)),
            EndHandler(),
        };
        MeXMLDynamics* Dynamics = static_cast<MeXMLDynamics*>(MeMemory.CreateZeroed(sizeof(MeXMLDynamics)));
        MeXMLNode* Node = MeXMLNodeCreate(MEXML_Dynamics, Element, Dynamics, MeMemory.Destroy, Element->Attributes);
        MeXMLNodeAddChild(Node, static_cast<MeXMLNode*>(Context));
        Dynamics->Density = 1.f;
        Dynamics->Mass = 1.f;
        Dynamics->FastSpin[1] = 1.f;
        Dynamics->Inertia[0] = 0.4f;
        Dynamics->Inertia[3] = 0.4f;
        Dynamics->Inertia[5] = 0.4f;
        Dynamics->AngularDamping = 0.f;
        Dynamics->LinearDamping = 0.f;
        Dynamics->FastSpin[0] = 0.f;
        Dynamics->FastSpin[2] = 0.f;
        Dynamics->UseFastSpin = 0;
        return MeXMLParseElements(Element, Handlers, Dynamics, Node);
    }

    // 0x001cd200
    INT ReadModel(MeXMLElement* Element, void* Context)
    {
        MeXMLHandler Handlers[] = { ElementHandler("DYNAMICS", ReadDynamics), EndHandler() };
        MeXMLNode* Node = MeXMLNodeCreate(MEXML_Model, Element, nullptr, nullptr, Element->Attributes);
        MeXMLNodeAddChild(Node, static_cast<MeXMLNode*>(Context));
        return MeXMLParseElements(Element, Handlers, nullptr, Node);
    }

    // 0x001cd290
    INT ReadJoint(MeXMLElement* Element, void* Context)
    {
        MeXMLHandler Handlers[] = {
            ValueHandler("POS1", ReadReals, offsetof(MeXMLJoint, Pos1), 3),
            ValueHandler("POS2", ReadReals, offsetof(MeXMLJoint, Pos2), 3),
            ValueHandler("PRIMARY_AXIS1", ReadReals, offsetof(MeXMLJoint, PrimaryAxis1), 3),
            ValueHandler("PRIMARY_AXIS2", ReadReals, offsetof(MeXMLJoint, PrimaryAxis2), 3),
            ValueHandler("ORTHOGONAL_AXIS1", ReadReals, offsetof(MeXMLJoint, OrthogonalAxis1), 3),
            ValueHandler("ORTHOGONAL_AXIS2", ReadReals, offsetof(MeXMLJoint, OrthogonalAxis2), 3),
            ValueHandler("HINGE_MAX_FORCE", ReadReal, offsetof(MeXMLJoint, Unknown8C)),
            ValueHandler("HINGE_DES_VEL", ReadReal, offsetof(MeXMLJoint, UnknownA4)),
            ValueHandler("STEERING_MAX_FORCE", ReadReal, offsetof(MeXMLJoint, Unknown90)),
            ValueHandler("STEERING_DES_VEL", ReadReal, offsetof(MeXMLJoint, UnknownA8)),
            ValueHandler("STEERING_LOCK", ReadInt, offsetof(MeXMLJoint, UnknownB8)),
            ValueHandler("SUSP_HIGH_LIMIT", ReadReal, offsetof(MeXMLJoint, Unknown48)),
            ValueHandler("SUSP_LOW_LIMIT", ReadReal, offsetof(MeXMLJoint, Unknown4C)),
            ValueHandler("SUSP_STIFFNESS", ReadReal, offsetof(MeXMLJoint, Unknown54)),
            ValueHandler("SUSP_SOFTNESS", ReadReal, offsetof(MeXMLJoint, Unknown58)),
            ValueHandler("SUSP_DAMPING", ReadReal, offsetof(MeXMLJoint, Unknown6C)),
            ValueHandler("SUSP_REF", ReadReal, offsetof(MeXMLJoint, UnknownAC)),
            ValueHandler("HIGH_LIMIT", ReadReal, offsetof(MeXMLJoint, Unknown48)),
            ValueHandler("LOW_LIMIT", ReadReal, offsetof(MeXMLJoint, Unknown4C)),
            ValueHandler("HIGH_STIFFNESS", ReadReal, offsetof(MeXMLJoint, Unknown54)),
            ValueHandler("LOW_STIFFNESS", ReadReal, offsetof(MeXMLJoint, Unknown58)),
            ValueHandler("LIMITED", ReadInt, offsetof(MeXMLJoint, Limited)),
            ValueHandler("MOTORIZED", ReadInt, offsetof(MeXMLJoint, Motorized)),
            ValueHandler("DES_VEL", ReadReal, offsetof(MeXMLJoint, UnknownA4)),
            ValueHandler("MAX_FORCE", ReadReal, offsetof(MeXMLJoint, Unknown8C)),
            ValueHandler("L0", ReadReal, offsetof(MeXMLJoint, Unknown8C)),
            ValueHandler("L1", ReadReal, offsetof(MeXMLJoint, Unknown90)),
            ValueHandler("L2", ReadReal, offsetof(MeXMLJoint, Unknown94)),
            ValueHandler("A0", ReadReal, offsetof(MeXMLJoint, Unknown98)),
            ValueHandler("A1", ReadReal, offsetof(MeXMLJoint, Unknown9C)),
            ValueHandler("A2", ReadReal, offsetof(MeXMLJoint, UnknownA0)),
            ValueHandler("HALF_ANGLE", ReadReal, offsetof(MeXMLJoint, Unknown48)),
            ValueHandler("STIFFNESS", ReadReal, offsetof(MeXMLJoint, Unknown54)),
            ValueHandler("CONE_TYPE", ReadInt, offsetof(MeXMLJoint, ConeType)),
            ValueHandler("CONE_HALF_ANGLE_X", ReadReal, offsetof(MeXMLJoint, Unknown48)),
            ValueHandler("CONE_HALF_ANGLE_Y", ReadReal, offsetof(MeXMLJoint, Unknown4C)),
            ValueHandler("CONE_STIFFNESS", ReadReal, offsetof(MeXMLJoint, Unknown54)),
            ValueHandler("CONE_DAMPING", ReadReal, offsetof(MeXMLJoint, Unknown6C)),
            ValueHandler("TWIST_TYPE", ReadInt, offsetof(MeXMLJoint, TwistType)),
            ValueHandler("TWIST_HALF_ANGLE", ReadReal, offsetof(MeXMLJoint, Unknown50)),
            ValueHandler("TWIST_STIFFNESS", ReadReal, offsetof(MeXMLJoint, Unknown58)),
            ValueHandler("TWIST_DAMPING", ReadReal, offsetof(MeXMLJoint, Unknown70)),
            ValueHandler("ROTATION_ENABLED", ReadInt, offsetof(MeXMLJoint, UnknownB8)),
            ValueHandler("STIFFNESS", ReadReal, offsetof(MeXMLJoint, Unknown54)),
            ValueHandler("DAMPING", ReadReal, offsetof(MeXMLJoint, Unknown6C)),
            ValueHandler("LINEAR_STIFF_X", ReadReal, offsetof(MeXMLJoint, Unknown54)),
            ValueHandler("LINEAR_STIFF_Y", ReadReal, offsetof(MeXMLJoint, Unknown58)),
            ValueHandler("LINEAR_STIFF_Z", ReadReal, offsetof(MeXMLJoint, Unknown5C)),
            ValueHandler("LINEAR_DAMP_X", ReadReal, offsetof(MeXMLJoint, Unknown6C)),
            ValueHandler("LINEAR_DAMP_Y", ReadReal, offsetof(MeXMLJoint, Unknown70)),
            ValueHandler("LINEAR_DAMP_Z", ReadReal, offsetof(MeXMLJoint, Unknown74)),
            ValueHandler("ANGULAR_STIFF_X", ReadReal, offsetof(MeXMLJoint, Unknown60)),
            ValueHandler("ANGULAR_STIFF_Y", ReadReal, offsetof(MeXMLJoint, Unknown60) + sizeof(FLOAT)),
            ValueHandler("ANGULAR_STIFF_Z", ReadReal, offsetof(MeXMLJoint, Unknown60) + 2 * sizeof(FLOAT)),
            ValueHandler("ANGULAR_DAMP_X", ReadReal, offsetof(MeXMLJoint, Unknown78)),
            ValueHandler("ANGULAR_DAMP_Y", ReadReal, offsetof(MeXMLJoint, Unknown78) + sizeof(FLOAT)),
            ValueHandler("ANGULAR_DAMP_Z", ReadReal, offsetof(MeXMLJoint, Unknown78) + 2 * sizeof(FLOAT)),
            EndHandler(),
        };
        MeXMLJoint* Joint = static_cast<MeXMLJoint*>(MeMemory.CreateZeroed(sizeof(MeXMLJoint)));
        MeXMLNode* Node = MeXMLNodeCreate(MEXML_Joint, Element, Joint, MeMemory.Destroy, Element->Attributes);
        MeXMLNodeAddChild(Node, static_cast<MeXMLNode*>(Context));
        return MeXMLParseElements(Element, Handlers, Joint, Node);
    }

    // 0x001ce0f0
    INT ReadPart(MeXMLElement* Element, void* Context)
    {
        MeXMLHandler Handlers[] = { ValueHandler("TM", ReadReals, offsetof(MeXMLPart, TM), 16), EndHandler() };
        MeXMLPart* Part = static_cast<MeXMLPart*>(MeMemory.CreateZeroed(sizeof(MeXMLPart)));
        MeXMLNode* Node = MeXMLNodeCreate(MEXML_Part, Element, Part, MeMemory.Destroy, Element->Attributes);
        MeXMLNodeAddChild(Node, static_cast<MeXMLNode*>(Context));
        return MeXMLParseElements(Element, Handlers, Part, Node);
    }

    // 0x001ce190. its contents are only attributes.
    INT ReadNoCollision(MeXMLElement* Element, void* Context)
    {
        MeXMLHandler Handlers[] = { EndHandler() };
        MeXMLNode* Node = MeXMLNodeCreate(MEXML_NoCollision, Element, nullptr, nullptr, Element->Attributes);
        MeXMLNodeAddChild(Node, static_cast<MeXMLNode*>(Context));
        return MeXMLParseElements(Element, Handlers, nullptr, Node);
    }

    // 0x001ce1f0
    INT ReadAsset(MeXMLElement* Element, void* Context)
    {
        MeXMLHandler Handlers[] = {
            ElementHandler("GEOMETRY", ReadGeometry),
            ElementHandler("MODEL", ReadModel),
            ElementHandler("JOINT", ReadJoint),
            ElementHandler("PART", ReadPart),
            ElementHandler("NO_COLLISION", ReadNoCollision),
            EndHandler(),
        };
        MeXMLInputGetUserData(MeXMLElementGetInput(Element));
        MeXMLNode* Node = MeXMLNodeCreate(MEXML_Asset, Element, nullptr, nullptr, Element->Attributes);
        MeXMLNodeAddChild(Node, static_cast<MeXMLNode*>(Context));
        return MeXMLParseElements(Element, Handlers, nullptr, Node);
    }
}

// 0x001ce360
INT MeAssetDBXMLReadKarma(MeXMLElement* Element, void* Context)
{
    MeXMLHandler Handlers[] = { ElementHandler("ASSET", ReadAsset), EndHandler() };
    return MeXMLParseElements(Element, Handlers, nullptr, Context);
}

namespace
{
    // reads up to three comma-separated floats; the rest stay as they were
    void ReadOffset(const char* Text, FLOAT* Offset)
    {
        char* Ch = const_cast<char*>(Text);
        for (INT i = 0; *Ch && i < 3; i++)
        {
            char* End;
            Offset[i] = static_cast<FLOAT>(strtod(Ch, &End));
            if (Ch != End)
                SkipSeparator(End, &Ch);
        }
    }

    // 0x001cc400
    MeFPrimitive* CreatePrimitive(MeFGeometry* Geometry, MeXMLNode* Node)
    {
        const MeXMLPrimitive* Data = static_cast<MeXMLPrimitive*>(Node->Data);
        const char* Id = MeXMLNodeGetAttribute(Node, "id");
        const char* Type = MeXMLNodeGetAttribute(Node, "type");
        if (!Type)
            return nullptr;
        MeFPrimitive* Primitive;
        if (!strcmp(Type, "sphere"))
        {
            Primitive = MeFPrimitiveCreate(Id, 1);
            MeFPrimitiveSetRadius(Primitive, Data->Dims[0]);
        }
        else if (!strcmp(Type, "box"))
        {
            Primitive = MeFPrimitiveCreate(Id, 2);
            MeFPrimitiveSetDims(Primitive, Data->Dims[0], Data->Dims[1], Data->Dims[2]);
        }
        else if (!strcmp(Type, "cylinder") || !strcmp(Type, "sphyl"))
        {
            Primitive = MeFPrimitiveCreate(Id, !strcmp(Type, "cylinder") ? 3 : 4);
            MeFPrimitiveSetRadius(Primitive, Data->Dims[0]);
            MeFPrimitiveSetHeight(Primitive, Data->Dims[1]);
        }
        else if (!strcmp(Type, "plane"))
        {
            Primitive = MeFPrimitiveCreate(Id, 5);
        }
        else if (!strcmp(Type, "convex"))
        {
            Primitive = MeFPrimitiveCreate(Id, 6);
            for (INT i = 0; i < Data->VertexCount; i++)
                MeFPrimitiveAddVertex(Primitive, Data->Vertices + i * 3);
        }
        else
        {
            return nullptr;
        }
        if (Primitive)
            MeFPrimitiveSetTM(Primitive, Data->TM);
        return Primitive;
    }

    // 0x001ce3d0
    MeFGeometry* CreateGeometry(MeFAsset* Asset, MeXMLNode* Node)
    {
        MeFGeometry* Geometry = MeFGeometryCreate(MeXMLNodeGetAttribute(Node, "id"));
        for (MeXMLList* Entry = Node->Children; Entry; Entry = Entry->Next)
        {
            MeXMLNode* Child = static_cast<MeXMLNode*>(Entry->Item);
            if (Child->Type == MEXML_Primitive)
            {
                if (MeFPrimitive* Primitive = CreatePrimitive(Geometry, Child))
                    MeFGeometryInsertPrimitive(Geometry, Primitive);
            }
        }
        if (const char* Graphic = MeXMLNodeGetAttribute(Node, "graphic"))
            MeFGeometrySetGraphic(Geometry, Graphic);
        if (const char* Scale = MeXMLNodeGetAttribute(Node, "scale"))
            MeFGeometrySetScale(Geometry, static_cast<FLOAT>(strtod(Scale, nullptr)));
        if (const char* Text = MeXMLNodeGetAttribute(Node, "graphic_offset"))
        {
            FLOAT Offset[3] = {};
            ReadOffset(Text, Offset);
            MeFGeometrySetGraphicOffset(Geometry, Offset[0], Offset[1], Offset[2]);
        }
        return Geometry;
    }

    // 0x001cc570. the type comes from the type attribute, or from whether there is geometry and dynamics.
    MeFModel* CreateModel(MeFAsset* Asset, MeXMLNode* Node)
    {
        INT Type = 1;
        MeFGeometry* Geometry = nullptr;
        const char* Id = MeXMLNodeGetAttribute(Node, "id");
        if (const char* GeometryName = MeXMLNodeGetAttribute(Node, "geometry"))
            Geometry = MeFAssetLookupGeometry(Asset, GeometryName);
        MeXMLList* Children = Node->Children;
        const char* TypeName = MeXMLNodeGetAttribute(Node, "type");
        if (!TypeName)
        {
            if (!Geometry)
            {
                if (!Children)
                    return nullptr;
                Type = 1;
            }
            else
            {
                Type = Children ? 0 : 2;
            }
        }
        else if (!strcmp(TypeName, "dynamics_only"))
        {
            Type = 1;
        }
        else if (!strcmp(TypeName, "geometry_only"))
        {
            Type = 2;
        }
        else if (!strcmp(TypeName, "dynamics_and_geometry"))
        {
            Type = 0;
        }
        MeFModel* Model = MeFModelCreate(Id, Type);
        if (Children)
        {
            // the first child is taken to be the DYNAMICS
            const MeXMLDynamics* Dynamics = static_cast<MeXMLDynamics*>(static_cast<MeXMLNode*>(Children->Item)->Data);
            MeFModelSetMassOffset(Model, Dynamics->MassOffset);
            MeFModelSetMass(Model, Dynamics->Mass);
            MeFModelSetDensity(Model, Dynamics->Density);
            const FLOAT* I = Dynamics->Inertia;
            const FLOAT Inertia[9] = { I[0], I[1], I[2], I[1], I[3], I[4], I[2], I[4], I[5] };
            MeFModelSetInertiaTensor(Model, Inertia);
            MeFModelSetLinearDamping(Model, Dynamics->LinearDamping);
            MeFModelSetAngularDamping(Model, Dynamics->AngularDamping);
            MeFModelSetFastSpinAxis(Model, Dynamics->FastSpin[0], Dynamics->FastSpin[1], Dynamics->FastSpin[2]);
            MeFModelSetUseFastSpinAxis(Model, Dynamics->UseFastSpin);
        }
        if (Geometry)
            MeFModelSetGeometry(Model, Geometry);
        return Model;
    }

    // 0x001cc700
    MeFPart* CreatePart(MeFAsset* Asset, MeXMLNode* Node)
    {
        const MeXMLPart* Data = static_cast<MeXMLPart*>(Node->Data);
        const char* Id = MeXMLNodeGetAttribute(Node, "id");
        MeFModel* Model = MeFAssetLookupModel(Asset, MeXMLNodeGetAttribute(Node, "model"));
        if (!Model)
            return nullptr;
        MeFPart* Part = MeFPartCreate(Id, Model, Data->TM);
        if (const char* Graphic = MeXMLNodeGetAttribute(Node, "graphic"))
            MeFPartSetGraphic(Part, Graphic);
        if (const char* Scale = MeXMLNodeGetAttribute(Node, "scale"))
            MeFPartSetScale(Part, static_cast<FLOAT>(strtod(Scale, nullptr)));
        if (const char* Parent = MeXMLNodeGetAttribute(Node, "parent"))
            MeFPartSetParent(Part, Parent);
        if (const char* Text = MeXMLNodeGetAttribute(Node, "graphic_offset"))
        {
            FLOAT Offset[3] = {};
            ReadOffset(Text, Offset);
            MeFPartSetGraphicOffset(Part, Offset[0], Offset[1], Offset[2]);
        }
        return Part;
    }

    // 0x001cc810
    MeFJoint* CreateJoint(MeFAsset* Asset, MeXMLNode* Node)
    {
        const MeXMLJoint* D = static_cast<MeXMLJoint*>(Node->Data);
        const char* Id = MeXMLNodeGetAttribute(Node, "id");
        const char* Type = MeXMLNodeGetAttribute(Node, "type");
        if (!Type)
            return nullptr;
        const char* Part1 = MeXMLNodeGetAttribute(Node, "part1");
        if (!Part1)
            return nullptr;
        MeFJoint* Joint;
        if (!strcmp(Type, "ballandsocket"))
        {
            Joint = MeFJointCreate(Id, 3);
        }
        else if (!strcmp(Type, "hinge") || !strcmp(Type, "prismatic"))
        {
            Joint = MeFJointCreate(Id, !strcmp(Type, "hinge") ? 2 : 7);
            MeFJointSetReal(Joint, 0, D->Unknown48);
            MeFJointSetReal(Joint, 1, D->Unknown4C);
            MeFJointSetReal(Joint, 3, D->Unknown54);
            MeFJointSetReal(Joint, 4, D->Unknown58);
            MeFJointSetInt(Joint, 15, D->Limited);
            MeFJointSetInt(Joint, 16, D->Motorized);
            MeFJointSetReal(Joint, 23, D->UnknownA4);
            MeFJointSetReal(Joint, 17, D->Unknown8C);
        }
        else if (!strcmp(Type, "carwheel"))
        {
            Joint = MeFJointCreate(Id, 1);
            MeFJointSetReal(Joint, 23, D->UnknownA4);
            MeFJointSetReal(Joint, 17, D->Unknown8C);
            MeFJointSetReal(Joint, 24, D->UnknownA8);
            MeFJointSetReal(Joint, 18, D->Unknown90);
            MeFJointSetInt(Joint, 28, D->UnknownB8);
            MeFJointSetReal(Joint, 9, D->Unknown6C);
            MeFJointSetReal(Joint, 0, D->Unknown48);
            MeFJointSetReal(Joint, 1, D->Unknown4C);
            MeFJointSetReal(Joint, 25, D->UnknownAC);
            MeFJointSetReal(Joint, 3, D->Unknown54);
            MeFJointSetReal(Joint, 4, D->Unknown58);
        }
        else if (!strcmp(Type, "conelimit"))
        {
            Joint = MeFJointCreate(Id, 4);
            MeFJointSetReal(Joint, 0, D->Unknown48);
            MeFJointSetReal(Joint, 3, D->Unknown54);
        }
        else if (!strcmp(Type, "universal"))
        {
            Joint = MeFJointCreate(Id, 5);
        }
        else if (!strcmp(Type, "rpro"))
        {
            Joint = MeFJointCreate(Id, 6);
            MeFJointSetReal(Joint, 17, D->Unknown8C);
            MeFJointSetReal(Joint, 18, D->Unknown90);
            MeFJointSetReal(Joint, 19, D->Unknown94);
            MeFJointSetReal(Joint, 20, D->Unknown98);
            MeFJointSetReal(Joint, 21, D->Unknown9C);
            MeFJointSetReal(Joint, 22, D->UnknownA0);
        }
        else if (!strcmp(Type, "skeletal"))
        {
            Joint = MeFJointCreate(Id, 8);
            MeFJointSetEnum(Joint, 26, D->ConeType);
            MeFJointSetReal(Joint, 0, D->Unknown48);
            MeFJointSetReal(Joint, 1, D->Unknown4C);
            MeFJointSetReal(Joint, 3, D->Unknown54);
            MeFJointSetReal(Joint, 9, D->Unknown6C);
            MeFJointSetEnum(Joint, 27, D->TwistType);
            MeFJointSetReal(Joint, 2, D->Unknown50);
            MeFJointSetReal(Joint, 4, D->Unknown58);
            MeFJointSetReal(Joint, 10, D->Unknown70);
            MeFJointSetInt(Joint, 28, D->UnknownB8);
        }
        else if (!strcmp(Type, "angular3"))
        {
            Joint = MeFJointCreate(Id, 9);
            MeFJointSetInt(Joint, 28, D->UnknownB8);
            MeFJointSetReal(Joint, 3, D->Unknown54);
            MeFJointSetReal(Joint, 9, D->Unknown6C);
        }
        else if (!strcmp(Type, "spring6"))
        {
            Joint = MeFJointCreate(Id, 10);
            MeFJointSetReal(Joint, 3, D->Unknown54);
            MeFJointSetReal(Joint, 4, D->Unknown58);
            MeFJointSetReal(Joint, 5, D->Unknown5C);
            MeFJointSetReal(Joint, 6, D->Unknown60[0]);
            MeFJointSetReal(Joint, 7, D->Unknown60[1]);
            MeFJointSetReal(Joint, 8, D->Unknown60[2]);
            MeFJointSetReal(Joint, 9, D->Unknown6C);
            MeFJointSetReal(Joint, 10, D->Unknown70);
            MeFJointSetReal(Joint, 11, D->Unknown74);
            MeFJointSetReal(Joint, 12, D->Unknown78[0]);
            MeFJointSetReal(Joint, 13, D->Unknown78[1]);
            MeFJointSetReal(Joint, 14, D->Unknown78[2]);
        }
        else
        {
            return nullptr;
        }
        if (Joint)
        {
            const FLOAT* Pos[2] = { D->Pos1, D->Pos2 };
            const FLOAT* Primary[2] = { D->PrimaryAxis1, D->PrimaryAxis2 };
            const FLOAT* Orthogonal[2] = { D->OrthogonalAxis1, D->OrthogonalAxis2 };
            for (INT i = 0; i < 2; i++)
            {
                MeFJointSetPosition(Joint, i, Pos[i][0], Pos[i][1], Pos[i][2]);
                MeFJointSetPrimaryAxis(Joint, i, Primary[i][0], Primary[i][1], Primary[i][2]);
                MeFJointSetOrthogonalAxis(Joint, i, Orthogonal[i][0], Orthogonal[i][1], Orthogonal[i][2]);
            }
            const char* Part2 = MeXMLNodeGetAttribute(Node, "part2");
            MeFJointSetPart(Joint, Part1, 0);
            if (Part2)
                MeFJointSetPart(Joint, Part2, 1);
        }
        return Joint;
    }

    // 0x001ce4d0. geometry first, so models can find it, then models, parts, joints and collision pairs.
    MeFAsset* CreateAssetFromNode(MeAssetDB* DB, void* PartIDs, MeXMLNode* Node)
    {
        const char* Id = MeXMLNodeGetAttribute(Node, "id");
        if (!Id)
            return nullptr;
        MeFAsset* Asset = MeFAssetCreate(Id, PartIDs ? MeIDPoolRequestID(static_cast<MeIDPool*>(PartIDs)) : 0);
        for (MeXMLList* Entry = Node->Children; Entry; Entry = Entry->Next)
        {
            MeXMLNode* Child = static_cast<MeXMLNode*>(Entry->Item);
            if (Child->Type == MEXML_Geometry)
            {
                if (MeFGeometry* Geometry = CreateGeometry(Asset, Child))
                    MeFAssetInsertGeometry(Asset, Geometry);
            }
        }
        for (MeXMLList* Entry = Node->Children; Entry; Entry = Entry->Next)
        {
            MeXMLNode* Child = static_cast<MeXMLNode*>(Entry->Item);
            if (Child->Type == MEXML_Model)
            {
                if (MeFModel* Model = CreateModel(Asset, Child))
                    MeFAssetInsertModel(Asset, Model);
            }
        }
        for (MeXMLList* Entry = Node->Children; Entry; Entry = Entry->Next)
        {
            MeXMLNode* Child = static_cast<MeXMLNode*>(Entry->Item);
            if (Child->Type == MEXML_Part)
            {
                if (MeFPart* Part = CreatePart(Asset, Child))
                    MeFAssetInsertPart(Asset, Part);
            }
        }
        for (MeXMLList* Entry = Node->Children; Entry; Entry = Entry->Next)
        {
            MeXMLNode* Child = static_cast<MeXMLNode*>(Entry->Item);
            if (Child->Type == MEXML_Joint)
            {
                if (MeFJoint* Joint = CreateJoint(Asset, Child))
                    MeFAssetInsertJoint(Asset, Joint);
            }
        }
        for (MeXMLList* Entry = Node->Children; Entry; Entry = Entry->Next)
        {
            MeXMLNode* Child = static_cast<MeXMLNode*>(Entry->Item);
            if (Child->Type == MEXML_NoCollision)
            {
                MeFPart* Part1 = MeFAssetLookupPart(Asset, MeXMLNodeGetAttribute(Child, "part1"));
                MeFPart* Part2 = MeFAssetLookupPart(Asset, MeXMLNodeGetAttribute(Child, "part2"));
                if (Part1 && Part2)
                    MeFPartSetCollision(Part1, Part2, 0);
            }
        }
        if (const char* Graphic = MeXMLNodeGetAttribute(Node, "graphic"))
            MeFAssetSetGraphic(Asset, Graphic);
        if (const char* Scale = MeXMLNodeGetAttribute(Node, "scale"))
            MeFAssetSetScale(Asset, static_cast<FLOAT>(strtod(Scale, nullptr)));
        if (const char* RefPart = MeXMLNodeGetAttribute(Node, "ref_part"))
            MeFAssetSetRefPart(Asset, RefPart);
        if (const char* MassScale = MeXMLNodeGetAttribute(Node, "mass_scale"))
            MeFAssetSetMassScale(Asset, static_cast<FLOAT>(strtod(MassScale, nullptr)));
        if (const char* LengthScale = MeXMLNodeGetAttribute(Node, "length_scale"))
            MeFAssetSetLengthScale(Asset, static_cast<FLOAT>(strtod(LengthScale, nullptr)));
        return Asset;
    }

    // a joint property and the element it is written as (name invented)
    struct MeXMLJointValue
    {
        const char* Tag;
        INT         Property;
        // 0 real, 1 int, 2 enum
        INT         Kind;
    };

    // the joint type writers 0x001cb170 (rpro), 0x001cb2d0 (hinge and prismatic), 0x001cb490 (car wheel), 0x001cb6f0
    // (cone limit), 0x001cb770 (skeletal), 0x001cb960 (angular3) and 0x001cba20 (spring6) each write a fixed list of
    // properties, skipping any the joint does not have.
    void WriteJointValues(MeXMLOutput* Output, INT Depth, MeFJoint* Joint, const MeXMLJointValue* Values, INT Count)
    {
        for (INT i = 0; i < Count; i++)
        {
            const MeXMLJointValue& V = Values[i];
            if (V.Kind == 0)
            {
                FLOAT Real = 0.f;
                if (!MeFJointGetReal(Joint, V.Property, &Real))
                    continue;
                MeXMLOutputOpenElement(Output, Depth, V.Tag);
                MeXMLOutputWriteValue(Output, "%.7g", static_cast<double>(Real));
                continue;
            }
            INT Int = 0;
            if (!(V.Kind == 1 ? MeFJointGetInt(Joint, V.Property, &Int) : MeFJointGetEnum(Joint, V.Property, &Int)))
                continue;
            MeXMLOutputOpenElement(Output, Depth, V.Tag);
            MeXMLOutputWriteValue(Output, "%d", Int);
        }
    }

    const MeXMLJointValue RPROValues[] = { { "L0", 17, 0 }, { "L1", 18, 0 }, { "L2", 19, 0 }, { "A0", 20, 0 }, { "A1", 21, 0 }, { "A2", 22, 0 } };
    const MeXMLJointValue LimitValues[] = { { "HIGH_LIMIT", 0, 0 }, { "LOW_LIMIT", 1, 0 }, { "HIGH_STIFFNESS", 3, 0 }, { "LOW_STIFFNESS", 4, 0 },
        { "LIMITED", 15, 1 }, { "MOTORIZED", 16, 1 }, { "DES_VEL", 23, 0 }, { "MAX_FORCE", 17, 0 } };
    const MeXMLJointValue CarWheelValues[] = { { "HINGE_MAX_FORCE", 17, 0 }, { "HINGE_DES_VEL", 23, 0 }, { "STEERING_MAX_FORCE", 18, 0 },
        { "STEERING_DES_VEL", 24, 0 }, { "STEERING_LOCK", 28, 1 }, { "SUSP_HIGH_LIMIT", 0, 0 }, { "SUSP_LOW_LIMIT", 1, 0 },
        { "SUSP_STIFFNESS", 3, 0 }, { "SUSP_SOFTNESS", 4, 0 }, { "SUSP_DAMPING", 9, 0 }, { "SUSP_REF", 25, 0 } };
    const MeXMLJointValue ConeLimitValues[] = { { "HALF_ANGLE", 0, 0 }, { "STIFFNESS", 3, 0 } };
    const MeXMLJointValue SkeletalValues[] = { { "CONE_TYPE", 26, 2 }, { "CONE_HALF_ANGLE_X", 0, 0 }, { "CONE_HALF_ANGLE_Y", 1, 0 },
        { "CONE_STIFFNESS", 3, 0 }, { "CONE_DAMPING", 9, 0 }, { "TWIST_TYPE", 27, 2 }, { "TWIST_HALF_ANGLE", 2, 0 },
        { "TWIST_STIFFNESS", 4, 0 }, { "TWIST_DAMPING", 10, 0 } };
    const MeXMLJointValue Angular3Values[] = { { "ROTATION_ENABLED", 28, 1 }, { "STIFFNESS", 3, 0 }, { "DAMPING", 9, 0 } };
    const MeXMLJointValue Spring6Values[] = { { "LINEAR_STIFF_X", 3, 0 }, { "LINEAR_STIFF_Y", 4, 0 }, { "LINEAR_STIFF_Z", 5, 0 },
        { "LINEAR_DAMP_X", 9, 0 }, { "LINEAR_DAMP_Y", 10, 0 }, { "LINEAR_DAMP_Z", 11, 0 }, { "ANGULAR_STIFF_X", 6, 0 },
        { "ANGULAR_STIFF_Y", 7, 0 }, { "ANGULAR_STIFF_Z", 8, 0 }, { "ANGULAR_DAMP_X", 12, 0 }, { "ANGULAR_DAMP_Y", 13, 0 },
        { "ANGULAR_DAMP_Z", 14, 0 } };

    template <INT N>
    void WriteJointValues(MeXMLOutput* Output, INT Depth, MeFJoint* Joint, const MeXMLJointValue (&Values)[N])
    {
        WriteJointValues(Output, Depth, Joint, Values, N);
    }

    void WriteVector(MeXMLOutput* Output, INT Depth, const char* Tag, const FLOAT* V)
    {
        MeXMLOutputOpenElement(Output, Depth, Tag);
        MeXMLOutputWriteValue(Output, "%.7g,%.7g,%.7g", static_cast<double>(V[0]), static_cast<double>(V[1]), static_cast<double>(V[2]));
    }

    void WriteReal(MeXMLOutput* Output, INT Depth, const char* Tag, FLOAT Value)
    {
        MeXMLOutputOpenElement(Output, Depth, Tag);
        MeXMLOutputWriteValue(Output, "%.7g", static_cast<double>(Value));
    }

    void WriteMatrix(MeXMLOutput* Output, INT Depth, const FLOAT* M)
    {
        MeXMLOutputOpenElement(Output, Depth, "TM");
        MeXMLOutputWriteValue(Output, "%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g",
            double(M[0]), double(M[1]), double(M[2]), double(M[3]), double(M[4]), double(M[5]), double(M[6]), double(M[7]),
            double(M[8]), double(M[9]), double(M[10]), double(M[11]), double(M[12]), double(M[13]), double(M[14]), double(M[15]));
    }

    // 0x001cab90, with the dimension writers 0x001caa70 (box), 0x001caac0 (cylinder and sphyl) and 0x001cab10 (convex).
    // the xbox leaves the depth of an unknown type's TM uninitialized; the port uses the geometry's.
    INT WritePrimitive(MeXMLOutput* Output, INT Depth, MeFPrimitive* Primitive)
    {
        char Text[1024];
        const INT Len = snprintf(Text, sizeof(Text), "PRIMITIVE id=\"%s\"", Primitive->Name);
        char* End = Text + Len;
        const size_t Room = sizeof(Text) - Len;
        INT D = Depth;
        switch (Primitive->Type)
        {
        case 1:
            snprintf(End, Room, " type=\"sphere\"");
            D = MeXMLOutputOpenElement(Output, Depth, Text);
            WriteReal(Output, D, "RADIUS", Primitive->Dims[0]);
            break;
        case 2:
            snprintf(End, Room, " type=\"box\"");
            D = MeXMLOutputOpenElement(Output, Depth, Text);
            WriteVector(Output, D, "DIMS", Primitive->Dims);
            break;
        case 3:
        case 4:
            snprintf(End, Room, Primitive->Type == 3 ? " type=\"cylinder\"" : " type=\"sphyl\"");
            D = MeXMLOutputOpenElement(Output, Depth, Text);
            WriteReal(Output, D, "RADIUS", Primitive->Dims[0]);
            WriteReal(Output, D, "HEIGHT", Primitive->Dims[1]);
            break;
        case 5:
            snprintf(End, Room, " type=\"plane\"");
            D = MeXMLOutputOpenElement(Output, Depth, Text);
            break;
        case 6:
            snprintf(End, Room, " type=\"convex\"");
            D = MeXMLOutputOpenElement(Output, Depth, Text);
            for (INT i = 0; i < Primitive->VertexCount; i++)
                WriteVector(Output, D, "VERTEX", Primitive->Vertices + i * 3);
            break;
        }
        WriteMatrix(Output, D, Primitive->TM);
        return D;
    }

    // 0x001cc090
    INT WriteGeometry(MeXMLOutput* Output, INT Depth, MeFGeometry* Geometry)
    {
        char Text[1024];
        const INT Len = snprintf(Text, sizeof(Text), "GEOMETRY id=\"%s\"", Geometry->Name);
        if (Geometry->Graphic)
            snprintf(Text + Len, sizeof(Text) - Len, " graphic=\"%s\" scale=\"%.7g\" graphic_offset=\"%.7g,%.7g,%.7g\"", Geometry->Graphic,
                double(Geometry->Scale), double(Geometry->GraphicOffset[0]), double(Geometry->GraphicOffset[1]), double(Geometry->GraphicOffset[2]));
        const INT D = MeXMLOutputOpenElement(Output, Depth, Text);
        MeFAssetIterator It = Geometry->Primitives->Next;
        while (MeFPrimitive* Primitive = static_cast<MeFPrimitive*>(MeFAssetIteratorGetNext(&It)))
            WritePrimitive(Output, D, Primitive);
        return D;
    }

    // 0x001cadb0. only a model with dynamics gets a DYNAMICS element.
    INT WriteModel(MeXMLOutput* Output, INT Depth, MeFModel* Model)
    {
        char Text[1024];
        INT Len = snprintf(Text, sizeof(Text), "MODEL id=\"%s\"", Model->Name);
        const char* Type = Model->Type == 1 ? " type=\"dynamics_only\"" : Model->Type == 2 ? " type=\"geometry_only\"" : " type=\"dynamics_and_geometry\"";
        Len += snprintf(Text + Len, sizeof(Text) - Len, "%s", Type);
        if (Model->Geometry)
            snprintf(Text + Len, sizeof(Text) - Len, " geometry=\"%s\"", Model->Geometry);
        const INT D = MeXMLOutputOpenElement(Output, Depth, Text);
        if (Model->Type != 0 && Model->Type != 1)
            return D;
        const INT Dyn = MeXMLOutputOpenElement(Output, D, "DYNAMICS");
        WriteReal(Output, Dyn, "MASS", Model->Mass);
        WriteReal(Output, Dyn, "DENSITY", Model->Density);
        WriteVector(Output, Dyn, "MASS_OFFSET", Model->MassOffset);
        FLOAT I[9];
        MeFModelGetInertiaTensor(Model, I);
        MeXMLOutputOpenElement(Output, Dyn, "INERTIA");
        MeXMLOutputWriteValue(Output, "%.7g,%.7g,%.7g,%.7g,%.7g,%.7g", double(I[0]), double(I[3]), double(I[6]), double(I[4]), double(I[7]), double(I[8]));
        WriteReal(Output, Dyn, "LIN_DAMP", Model->LinearDamping);
        WriteReal(Output, Dyn, "ANG_DAMP", Model->AngularDamping);
        WriteVector(Output, Dyn, "FAST_SPIN", Model->FastSpin);
        MeXMLOutputOpenElement(Output, Dyn, "USE_FAST_SPIN");
        MeXMLOutputWriteValue(Output, "%d", Model->UseFastSpin);
        return D;
    }

    // 0x001cb010
    INT WritePart(MeXMLOutput* Output, INT Depth, MeFPart* Part)
    {
        char Text[1024];
        INT Len = snprintf(Text, sizeof(Text), "PART id=\"%s\" model=\"%s\"", Part->Name, Part->Model);
        if (Part->Graphic)
            Len += snprintf(Text + Len, sizeof(Text) - Len, " graphic=\"%s\" scale=\"%.7g\" graphic_offset=\"%.7g,%.7g,%.7g\"", Part->Graphic,
                double(Part->Scale), double(Part->GraphicOffset[0]), double(Part->GraphicOffset[1]), double(Part->GraphicOffset[2]));
        if (Part->Parent)
            snprintf(Text + Len, sizeof(Text) - Len, " parent=\"%s\"", Part->Parent);
        const INT D = MeXMLOutputOpenElement(Output, Depth, Text);
        WriteMatrix(Output, D, MeFPartGetTransformPtr(Part));
        return D;
    }

    // 0x001cbcc0. the xbox leaves the depth of an unknown type uninitialized; the port uses the asset's.
    INT WriteJoint(MeXMLOutput* Output, INT Depth, MeFJoint* Joint)
    {
        char Text[1024];
        INT Len = snprintf(Text, sizeof(Text), "JOINT id=\"%s\"", Joint->Name);
        Len += snprintf(Text + Len, sizeof(Text) - Len, " part1=\"%s\"", Joint->Parts[0]);
        if (MeFJointGetPart(Joint, 1))
            Len += snprintf(Text + Len, sizeof(Text) - Len, " part2=\"%s\"", Joint->Parts[1]);
        static const char* const Types[] = { nullptr, " type=\"carwheel\"", " type=\"hinge\"", " type=\"ballandsocket\"", " type=\"conelimit\"",
            " type=\"universal\"", " type=\"rpro\"", " type=\"prismatic\"", " type=\"skeletal\"", " type=\"angular3\"", " type=\"spring6\"" };
        INT D = Depth;
        if (Joint->Type >= 1 && Joint->Type <= 10)
        {
            snprintf(Text + Len, sizeof(Text) - Len, "%s", Types[Joint->Type]);
            D = MeXMLOutputOpenElement(Output, Depth, Text);
            switch (Joint->Type)
            {
            case 1: WriteJointValues(Output, D, Joint, CarWheelValues); break;
            case 2:
            case 7: WriteJointValues(Output, D, Joint, LimitValues); break;
            case 4: WriteJointValues(Output, D, Joint, ConeLimitValues); break;
            case 6: WriteJointValues(Output, D, Joint, RPROValues); break;
            case 8: WriteJointValues(Output, D, Joint, SkeletalValues); break;
            case 9: WriteJointValues(Output, D, Joint, Angular3Values); break;
            case 10: WriteJointValues(Output, D, Joint, Spring6Values); break;
            }
        }
        FLOAT V[3];
        MeFJointGetPosition(Joint, 0, V);
        WriteVector(Output, D, "POS1", V);
        MeFJointGetPosition(Joint, 1, V);
        WriteVector(Output, D, "POS2", V);
        MeFJointGetPrimaryAxis(Joint, 0, V);
        WriteVector(Output, D, "PRIMARY_AXIS1", V);
        MeFJointGetPrimaryAxis(Joint, 1, V);
        WriteVector(Output, D, "PRIMARY_AXIS2", V);
        MeFJointGetOrthogonalAxis(Joint, 0, V);
        WriteVector(Output, D, "ORTHOGONAL_AXIS1", V);
        MeFJointGetOrthogonalAxis(Joint, 1, V);
        WriteVector(Output, D, "ORTHOGONAL_AXIS2", V);
        return D;
    }

    // the asset's lists sorted by name: 0x00190d90 geometries, 0x00190de0 models, 0x00190e80 joints (names invented)
    template <typename T>
    void GetSortedByName(MeFAssetNode* List, T** Out, INT Count)
    {
        T** P = Out;
        for (MeFAssetNode* Node = List->Next; Node->Item; Node = Node->Next)
            *P++ = static_cast<T*>(Node->Item);
        PCQsort(Out, Count, sizeof(T*), [](const void* A, const void* B) { return strcmp(*static_cast<char* const*>(A), *static_cast<char* const*>(B)); });
    }

    // 0x001cc160. writes an asset as xml inside the element at Depth; returns the asset element's depth. the attribute
    // text is passed to the element writer as its format, as on the xbox.
    INT WriteAsset(MeXMLOutput* Output, MeFAsset* Asset, INT Depth)
    {
        char Text[1024];
        INT Len = snprintf(Text, sizeof(Text), "ASSET id=\"%s\"", Asset->Id);
        if (Asset->RefPart)
            Len += snprintf(Text + Len, sizeof(Text) - Len, " ref_part=\"%s\"", Asset->RefPart);
        if (Asset->Graphic)
            Len += snprintf(Text + Len, sizeof(Text) - Len, " graphic=\"%s\" scale=\"%.7g\"", Asset->Graphic, double(Asset->Scale));
        snprintf(Text + Len, sizeof(Text) - Len, " mass_scale=\"%.7g\" length_scale=\"%.7g\"", double(Asset->MassScale), double(Asset->LengthScale));
        const INT D = MeXMLOutputOpenElement(Output, Depth, Text);

        TArray<MeFGeometry*> Geometries;
        Geometries.AddZeroed(Asset->GeometryCount);
        GetSortedByName(Asset->Geometries, Geometries.GetData(), Asset->GeometryCount);
        for (INT i = 0; i < Asset->GeometryCount; i++)
            WriteGeometry(Output, D, Geometries[i]);

        TArray<MeFModel*> Models;
        Models.AddZeroed(Asset->ModelCount);
        GetSortedByName(Asset->Models, Models.GetData(), Asset->ModelCount);
        for (INT i = 0; i < Asset->ModelCount; i++)
            WriteModel(Output, D, Models[i]);

        TArray<MeFPart*> Parts;
        Parts.AddZeroed(Asset->PartCount);
        MeFAssetGetPartsSortedByName(Asset, Parts.GetData());
        for (INT i = 0; i < Asset->PartCount; i++)
            WritePart(Output, D, Parts[i]);
        for (INT i = 0; i < Asset->PartCount; i++)
        {
            for (INT j = i + 1; j < Asset->PartCount; j++)
            {
                if (MeFPartIsCollisionEnabled(Parts[i], Parts[j]))
                    continue;
                snprintf(Text, sizeof(Text), "NO_COLLISION part1=\"%s\" part2=\"%s\"", Parts[i]->Name, Parts[j]->Name);
                MeXMLOutputOpenElement(Output, D, Text);
            }
        }

        TArray<MeFJoint*> Joints;
        Joints.AddZeroed(Asset->JointCount);
        GetSortedByName(Asset->Joints, Joints.GetData(), Asset->JointCount);
        for (INT i = 0; i < Asset->JointCount; i++)
            WriteJoint(Output, D, Joints[i]);
        return D;
    }
}

MeAssetDBXMLFormat MeAssetDBXML = { 1, 1, "1.0", MeAssetDBXMLReadKarma, CreateAssetFromNode, WriteAsset };
