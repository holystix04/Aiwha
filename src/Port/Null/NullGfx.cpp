// a graphics backend that draws nothing. handles are real and distinct, so the render device's caches and their
// clean-up run as they do with a gpu.
#include "PortGfx.h"

namespace port::gfx {

namespace {

struct FHandle
{
    int Unused = 0;
};

struct FTarget : FHandle
{
    FHandle Color;
};

bool bFullscreen;

}

void Open(int, int) {}
void Resize(int, int) {}
void SetFullscreen(bool fullscreen) { bFullscreen = fullscreen; }
bool IsFullscreen() { return bFullscreen; }
void SetVSync(bool) {}
void SetGamma(float) {}
void SetSampling(const Sampling&) {}
bool FramesAheadAvailable() { return false; }
void SetFramesAhead(int) {}
void ReleaseFreed() {}
bool SupportsSamples(int) { return false; }
int MaxTerrainLayers() { return 1; }
void SetSamples(int) {}
void SetAntiAliasing(bool) {}
void CopyBackBuffer(void*) {}
void BackBufferSize(int& width, int& height) { width = height = 0; }
bool ReadBackBuffer(void*, int, int) { return false; }

void BeginFrame() {}
void SetViewport(int, int, int, int) {}
void Clear(bool, float, float, float, float, bool, float, bool, unsigned) {}
void EndFrame(bool) {}

void* CreateTexture(Format, int, int, int) { return new FHandle; }
void UploadTexture(void*, int, int, int, const void*, int) {}
void* CreateCubeTexture(Format, int, int) { return new FHandle; }
void UploadCubeFace(void*, int, int, int, const void*, int) {}
void DestroyTexture(void* texture) { delete static_cast<FHandle*>(texture); }

void* CreateBuffer(const void*, int) { return new FHandle; }
void DestroyBuffer(void* buffer) { delete static_cast<FHandle*>(buffer); }

// a material whose program is missing falls back to the fixed function path
void* CreateHwProgram(const char*, const char*, const char*, unsigned, unsigned) { return nullptr; }
void DrawHw(const HwDrawState&, Prim, const float*, int, int, const uint32_t*, int, void*, void*) {}
int HwProgramInputCount(void*) { return 0; }
bool SupportsHwStreams() { return false; }
void DrawHwStreams(const HwDrawState&, Prim, const Stream*, int, const HwInput*, int, int, int, const uint32_t*, int, void*) {}

void* CreateRenderTarget(int, int) { return new FTarget; }
void ResizeRenderTarget(void*, int, int) {}
void DestroyRenderTarget(void* target) { delete static_cast<FTarget*>(target); }
void SetRenderTarget(void*) {}
void* RenderTargetColor(void* target) { return target ? &static_cast<FTarget*>(target)->Color : nullptr; }
void* CreateCubeRenderTarget(int) { return new FTarget; }
void SetCubeRenderTargetFace(void*, int) {}
void Draw(const DrawState&, const Geometry&) {}

// with nothing drawn, every query reports one sample, so nothing is culled as hidden
void BeginQuery(int) {}
void EndQuery() {}
bool QueryResult(int, unsigned& samples)
{
    samples = 1;
    return true;
}

void* FrameAlloc(int) { return nullptr; }
void RunJob(void (*fn)(void*), void* arg) { fn(arg); }
void WaitJobs() {}

}
