#pragma once

// writes objects out as text or binary. only the T3D text path exists on the xbox.
// pc (core 0x1017f9b0, 0x1017fa30): neither class is transient
class UExporter : public UObject
{
    DECLARE_CLASS(UExporter, UObject, CLASS_Abstract, UObject)
public:
    UExporter() : bText(0) {}
    void StaticConstructor();
    void Serialize(FArchive& Ar) override;

    virtual UBOOL ExportText(UObject* Object, const TCHAR* Type, FOutputDevice& Out, FFeedbackContext* Warn) { return 0; }
    virtual UBOOL ExportBinary(UObject* Object, const TCHAR* Type, FArchive& Ar, FFeedbackContext* Warn) { return 0; }

    static UExporter* FindExporter(UObject* Object, const TCHAR* FileType);
    static void ExportToOutputDevice(UObject* Object, UExporter* Exporter, FOutputDevice& Out, const TCHAR* FileType, INT Indent);

    UClass*         SupportedClass = nullptr;
    TArray<FString> Formats;
    INT             TextIndent = 0;
    BITFIELD        bText : 1;
};

class UObjectExporterT3D : public UExporter
{
    DECLARE_CLASS(UObjectExporterT3D, UExporter, 0, UObject)
public:
    UObjectExporterT3D() {}
    void StaticConstructor();
    UBOOL ExportText(UObject* Object, const TCHAR* Type, FOutputDevice& Out, FFeedbackContext* Warn) override;
};
