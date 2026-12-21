# The PC renderer and the port's

The PC game draws through `d3ddrv.dll`. The port replaces that DLL with its own render device,
`UPortRenderDevice` and `FPortRenderInterface` in `src/Port/Common/UnPortRenderDevice.cpp`, which draws through the
OpenGL 4.5 backend in `src/Port/OpenGL`. The port's renderer began as the macOS one, written for the Xbox
version's data, so where it follows an original it follows the Xbox driver (addresses like `0x0026d37a` in its
comments). This file lists what the PC's renderer does, what the port does instead, and the gaps between them.

Everything here was read from the PC's own code with Ghidra, unless it says otherwise. Addresses are `d3ddrv.dll`'s
(`pc (d3ddrv 0x...)`), or `engine.dll`'s where marked. "Checked" means the port was run on the maps that use the
feature with `tools/smoke_maps.py` and its frames were looked at; nothing has been compared with the original game
running, since it cannot run here, so a "checked" frame is one that looks right, not one shown to match.

## What `d3ddrv.dll` is

- A Direct3D 8 driver (it loads `d3d8.dll`), which calls itself "internal version SB3". It links D3DX 8's shader
  assembler for the hardware shaders' text, and zlib and libpng.
- `UD3DRenderDevice` (`StaticConstructor` `0x10014970`) owns the device: picking the adapter and display mode
  (`FindBestMatchingMode` `0x10018c90` inside `SetRes`), creating and resetting the device, gamma, the resource cache,
  hit testing (`PushHit`, `PopHit`), screenshots and `ReadPixels`, and the console commands of `Exec` (`0x10016c10`).
- `FD3DRenderInterface` is the `FRenderInterface` the engine draws through. `SetMaterial` (`0x10027510`) turns a
  material into a list of passes, each a set of texture stages with their colour and alpha operations, a frame
  buffer blend and a fog colour. `FD3DDeferredState::Init` (`0x10028450`) keeps the device's render, texture stage
  and sampler states and sends only what changed. `PushState` and `PopState` (`0x10026b70`) save and restore it.
- Resources: `FD3DTexture::Cache` (`0x1002dc80`), static and dynamic vertex streams and index buffers
  (`0x1002a380`, `0x1002d610`, `0x1002c270`, `0x1002d990`), the fixed function vertex declaration
  (`FD3DFixedVertexShader`, `0x1002f2a0`) and the hardware shaders (`FD3DVertexShader`, `FD3DPixelShader`).

The scene itself (BSP, static meshes, skeletal meshes, terrain, particles, projectors, the HUD and the frame
effects) is `engine.dll`'s, which calls the render interface. Most of it is the same code as the Xbox's and is in
`src/Engine`. A few PC-only parts are listed under "PC-only engine code" below.

## Materials

`SetMaterial` first runs the material's `PreSetMaterial` and fallback, then takes the first of these that matches.
Each matcher looks through any `ColorModifier`, `TexModifier`, `OpacityModifier` and `FinalBlend` wrapped around the
material and collects them (`0x100099f0` and its nine siblings):

| Material | PC path | Port |
|---|---|---|
| `Shader` | `SetShaderMaterial` (`0x100114e0`): diffuse, opacity, specular (cubemap or 2D), specularity mask, self illumination and its mask, detail, and the bump mapped env passes. Falls back to more passes when the card has too few stages ("multipass specular", "multipass SelfIllumination") | `Flatten` and `FlattenShaderEnv`: the same inputs in one pass of the fixed function shader |
| `Combiner` | `SetSimpleMaterial` (`0x10013360`) with `HandleCombinedMaterial` (`0x1000a310`): the combiner's colour and alpha operations, its mask (a bitmap, the vertex colour, a constant, or either input's alpha), `Modulate2X`/`4X`, `InvertMask` | One pass: `CombineOp`, `AlphaOp`, `MaskSource` |
| `ConstantMaterial`, `BitmapMaterial` | `SetSimpleMaterial` | `Flatten` |
| `TerrainMaterial` | `SetTerrainMaterial` (`0x10013bc0`): with pixel shaders, three layers a pass (ps.1.1, weights in a map's red, green and blue) or four (ps.1.4, red to alpha), each layer times its weight, summed and multiplied 2X by the vertex lighting. Otherwise one layer a pass | One layer a pass, weighted by its alpha map: the first pass replaces, the others add, or blend for render method 2 |
| `ParticleMaterial` | `SetParticleMaterial` (`0x10006020`) | `Flatten`, the same blend table |
| `ProjectorMultiMaterial` | `SetProjectorMultiMaterial` (`0x1000c3d0`): several projectors in the passes the stages allow | One entry each time the material is set |
| `ProjectorMaterial` | `SetProjectorMaterial` (`0x1000df70`): the projected texture, the base material's blending, the gradient, the directional attenuation, backface projection | `ProjectorFB`, `ProjectorBase`, `Gradient`, generated coordinates |
| `HardwareShaderWrapper` | Its `SetupShaderWrapper`, then its shader | The same |
| `HardwareShader` | `SetProgrammableVertexShader` (`0x1001fff0`), `SetShaderConstants` (`0x1001c260`): the material's vs.1.x and ps.1.x text, with the `{NAME}` macros expanded (`ExpandMacros`, `0x1002d300`), assembled by D3DX and created on the device; vertex constants filled from the engine's list of constant kinds | Translated to GLSL (`src/Port/OpenGL/HardwareShaderGlsl.cpp`); the same constant kinds |
| `ShowMaterialAlpha` | Draws the inner material's alpha as colour | Not handled; an editor aid |

The final blend of every path is `ApplyFinalBlend` (`0x100045d0`), and the pass list is sent by
`SetMaterialBlending` (`0x1001ed70`). Particle blending, by `ParticleBlending`: none is one/zero, regular is source
alpha, modulated is destination colour times source colour (2X), translucent is one/one, alpha blend is
one/inverse source alpha, darken is zero/inverse source colour, brighten is one/inverse source colour. The port's
table is the same.

`OpacityModifier` sets the opacity of what it wraps (its `Opacity` material, and `bOverrideTexModifier`). The port's
`Flatten` has no case for it and draws the inner material without that opacity.

## Lighting

- `SetLight` (`0x10025b80`) turns the engine's lights into Direct3D lights: the sun as a directional light at 1.75
  times its colour, and point and spot lights with an attenuation fitted to the engine's falloff at the near and far
  side of the lit object's sphere (at least 0.1 and 0.05 of the radius, at most 0.95 and 0.9 of it, the constant term
  at least 0.01, twice the engine's linear falloff). The port's `FitLight` uses the same constants (it was written
  from the Xbox's, which match).
- `SetAmbientLight` (`0x1001f760`), `EnableLighting` (`0x1001f800`) and `SetGlobalColor` (`0x1001f930`) set the
  ambient, the lighting switch with its light map and lit sphere, and the texture factor colour. The port does the
  same in its fixed function vertex program.
- Light maps reach the renderer as textures (`Uploading Lightmap`), drawn in their own stage at the second texture
  coordinates. `UseCompressedLightmaps` is a property of the engine's `URenderDevice`, read the same way in both.

## Fog

`SetDistanceFog` (`0x1001faa0`) keeps the colour and the start and end. When start and end are within 1 unit, the
start moves to the end less 1 (not below 0). Without w-fog or range fog the distances are divided by the far
clipping plane for z-fog. The card's caps pick vertex, z, w or range fog. Each pass may carry its own fog colour
(`0x10020cf0`): black for additive passes and grey (127) for passes that modulate 2X, such as the detail pass
(`0x10010360`) and projectors, so fog does not brighten or darken what is under them.

The port fogs in its fragment shader by distance, black for additive blends, grey for modulate 2X, and white for a
plain modulate. The PC has no white override that was found; where a plain modulate pass gets its fog colour on
the PC has not been checked.

## Textures

- Formats (`FD3DTexture::Cache`): `TEXF_RGBA8` as A8R8G8B8 (A4R4G4B4 when a device check fails, which was not
  worked out); DXT1, DXT3 and DXT5 compressed (`DecompressTextures` expands them); `TEXF_L8` as L8, expanded to
  A8R8G8B8 where the device lacks it; `TEXF_V8U8` (bump offsets) as V8U8. Palettised textures are expanded on
  upload. The port uploads BGRA8, DXT1/3/5, V8U8 and signed RGBA8, expanding the rest itself.
- Mips: all of a texture's mips from its first used one (texture detail drops the top ones).
- Filtering (`SetRes`, `0x10018c90`, on every texture stage): linear minification and magnification, or
  anisotropic when `LevelOfAnisotropy` is above 1 (held to the card's maximum); the mip filter is linear with
  `UseTrilinear`, otherwise point; the mip LOD bias is `DetailTexMipBias` on detail texture stages
  (`0x10010360`) and `DefaultTexMipBias` on every other stage (`SetMaterialBlending`, where a stage's unset bias
  of -100 becomes the default). The Steam release's `System.ini` has trilinear on, anisotropy 1, a default bias of
  -0.5 (sharper) and a detail bias of 0.8 (softer detail textures). The port does the same.
- Cubemaps: the specular cubemaps of shaders, uploaded per face (`Uploading Cubemap`), and `FSpecularCubeMapFace`
  (`0x1000bba0`) for the cubemap manager's generated faces. `SetCubeRenderTarget` (`0x1001be90`) renders into a
  cubemap's face. The port's render interface has one too: it draws into a face of a cube render target of the
  backend's (`CreateCubeRenderTarget`, `SetCubeRenderTargetFace`), with the cube map's own depth, and from then on the
  cube map is sampled as drawn. The port's engine code never calls it; whether the PC's `engine.dll` does has not been
  checked. A backend check (each face cleared to its own colour and read back) was its only test.

## Render targets and the frame effects

- `SetRenderTarget` (`0x1001bb80`) draws into a texture with its own or the shared depth buffer, and
  `CopyBackBufferToTarget` (`0x1001a340`) copies the whole back buffer into a target. The frame effects use the
  copy when FSAA is on: the scene is drawn multisampled into the back buffer and copied into `GFrameSceneAA` for the
  effects (`ResolveFrameSceneAA` in `src/Engine/Src/UnRender.cpp`). The port does the same: `CopyBackBufferToTarget`
  resolves the multisampled frame and copies it into the target, scaled when the sizes differ, and
  `SetAntiAliasing`, which the engine turns on for the world and off after the shadows, turns `GL_MULTISAMPLE` on
  and off as the PC's multisample antialiasing render state did.
- The frame effects themselves (bloom, blur, the glow extraction, the accumulation used for motion blur, the world
  and shield distortions, the vision modes with low-light vision, the scope and helmet glass) are `engine.dll`'s
  `UFrameFX` and `UHelmet`, with hardware shaders from `FrameFX.utx` and `HUDTextures`. In the PC ledger these are
  `review` rows (the same functions as the Xbox's with differences to read), plus `UFrameFX::SetPannerInfo`, which
  is `new`. The port runs the Xbox's versions, which draw through its hardware shader translation.
- Render targets are addressed in texels in the port, as the Xbox's linear textures were: a hardware shader
  stage whose texture is a render target or a movie has its coordinates divided by the texture's size
  (`Linear` in `FillHwConstants`, `u_vts` and `u_ts` in the OpenGL backend), and the Xbox's frame effects put
  each texture's size in their vertex constants to match. The PC's Direct3D 8 has no such textures and addresses
  everything from 0 to 1. Where PC code has already been ported, it is adapted: the shadow blur
  (`UShadowBitmapMaterial::BlurShadow`, `engine.dll` `104fc8a0`) takes its taps one source texel away in texture
  coordinates and writes no sizes, so the port writes the sizes and taps of one texel in texels, which samples the
  same places.
- Addressing render targets from 0 to 1 in the backend would not remove that adaptation without changing frames:
  every other hardware shader that reads a render target is the Xbox's frame effects and helmet code, which put
  texel sizes in their constants and rely on the division. The renderer cannot tell the shadow blur's draws from
  theirs except by a flag the blur would have to set, which is an adaptation of the same size in another place. The
  switch belongs with the port of the PC's `UFrameFX` and `UHelmet` (gap 8), when every reader moves at once.
- `Init` reads `CanDoDistortionEffects` from `[WinDrv.WindowsClient]`: 1 lets the vision modes use their full
  distortion shaders (`URenderDevice` `0x60`), -1 forbids them, anything else leaves what the card's caps decided.
  The port always allows them and does not read the key, which the release's ini does not set.

## Vertex and index streams

Static streams are cached once per revision; dynamic ones go into a growing dynamic vertex buffer
(`FD3DDynamicVertexStream::AddVertices`) and index buffer, discarded when full. `UseNPatches` and
`TesselationFactor` turn on N-patch tessellation of streams (`0x1002a380`); `CheckForOverflow` checks the dynamic
buffers' sizes; `AvoidHitches` changes how the resource manager frees memory when a buffer or texture cannot be made.
`UseHardwareTL` and `UseHardwareVS` pick software or hardware vertex processing. The port keeps static streams in GL
buffers by revision and copies dynamic ones into a persistently mapped ring of three frames.

## The port's fixed function programs

The PC's fixed function draws were Direct3D's own. The port draws them with one GLSL program that does every
material's work (`GFixedFragment` in `src/Port/OpenGL/OpenGLGfx.cpp`), and compiles it once for each set of its
flags that a draw uses, with the flags as constants. The compiler then leaves out what the draw does not use, and
above all a draw without an alpha test has no `discard`, which on Intel's GPUs keeps every draw that has one from
testing depth before it shades. The frames are the same: in a paused `geo_03a` with the two programs on alternate
frames (`AIWHA_GL_UBER=ab`), the pixels that stay still differ in 7 of 786,432 places, by 1 in 255. A map makes a
few dozen of these programs, each compiled the first time its draw is seen (Mesa keeps them on disk for the next
run). `AIWHA_GL_UBER=1` draws with the general program alone.

## Hardware shaders

Pixel shaders 1.1 to 1.4 (`texbem`, `texbeml`, `texm3x3*`, `texreg2*`, `texkill`, `texld`, `texcrd` and the rest that
D3DX 8 assembles), vertex shaders 1.1. The device's pixel shader version is held to `MaxPixelShaderVersion`
(`Init`, `0x10017c60`). `GetRenderCaps` (`0x10017330`) reports that version to the engine, three simultaneous
terrain layers on any card with pixel shaders (fewer by texture stages without them), and `UseHardwareTL`.
The port reports pixel shader version 0 and one terrain layer, so the engine builds its terrain for one layer a
pass and takes no pixel shader path for it.

## The device and the display

| Setting (`[D3DDrv.D3DRenderDevice]`, the port's `[PortDrv.PortRenderDevice]`) | What the PC does with it | Port |
|---|---|---|
| `UseTrilinear` | Linear mip filter on every stage, else point | Done |
| `LevelOfAnisotropy` | Anisotropic filtering above 1, held to the card's maximum | Done (held to GL's maximum) |
| `DefaultTexMipBias` | Mip LOD bias of every stage but detail ones | Done |
| `DetailTexMipBias` | Mip LOD bias of detail texture stages | Done |
| `ReduceMouseLag` | Issues an event at `Unlock` and waits for it at the next `Lock`, so the CPU is at most one frame ahead of the GPU | Done: the frame's fence is waited for before the next frame starts |
| `UseVSync` | Present interval one in full screen | Done (PR #19), in a window as well |
| `UseTripleBuffering` | Two back buffers in full screen | Not applicable: the swap chain is the driver's |
| `DesiredRefreshRate`, `OverrideDesktopRefreshRate` | Refresh rate of the full screen mode | Not applicable: the port never changes the display mode |
| `AdapterNumber` | Which display adapter | Not applicable: the GL context's |
| `UsePrecaching` | Whether `Flush` precaches the level's resources | Not read |
| `UseCubemaps` | Turns cubemaps off | Always on |
| `UseHardwareTL`, `UseHardwareVS` | Vertex processing in hardware | Always hardware |
| `MaxPixelShaderVersion` | Caps the pixel shader version | Not read: the port reports version 0 (see above) and translates every version |
| `UseNPatches`, `TesselationFactor` | N-patches | Not done; off in the release's ini |
| `DecompressTextures` | DXT textures decompressed on upload | Not done; off by default |
| `CheckForOverflow`, `AvoidHitches`, `VideoResetAttempts`, `StateCachingDisabled` | Buffer checks, resource freeing, device resets, redundant state filtering | Not applicable |
| `UseXBoxFSAA` | Declared, read nowhere | Nothing to do |

`Use16bit`, `Use16bitTextures`, `UseStencil`, `UseCompressedLightmaps`, `DetailTextures`, `HighDetailActors`,
`SuperHighDetailActors` and `TerrainLOD` are properties of the engine's `URenderDevice`, read by both from the same
section.

Gamma: `UpdateGamma` (`0x10016ac0`) sets the display's ramp; the port applies the same curve to the shown frame
(PR #19). `TakeScreenshot` and `ReadPixels` (`0x100157b0`) save the back buffer. The port's read the frame last drawn
(resolved when it is multisampled, without the gamma it is shown with, as the PC's back buffer had none), and the
`shot` command, which the release's `User.ini` binds to Print Screen, writes it as a PNG into the user's folder:
`ScreenShots/Shot00000.png` and on, or the name given after `shot`. The PC wrote a BMP beside the game; the port
writes nothing into the game's folders.

The FSAA level is the client's `FSAA`, which the PC applies only in full screen, as multisampling. The port
multisamples the frame the game draws with that many samples (`SetSamples`, at the next frame) when the driver takes
the count for both the colour and the depth format, in a window as well, since the port's full screen is a window
over the desktop. `DoesSupportFSAA` answers for the counts the driver takes, so the graphics menu's FSAA list (which
asks for 1 to 16) offers those, typically 2X, 4X and 8X; `AA <n>` on the console sets it too.

Fill mode: a shader's or particle material's `Wireframe`, which the engine's wire views set on their materials, draws
the triangles' edges as lines, as Direct3D's wireframe fill mode did.

## PC-only engine code

These `engine.dll` functions have no Xbox counterpart and belong to the PC's renderer. The ones the `engine.dll`
review (PR #25) recorded as `replaced` point here; the rest are still `new` in the ledger. The last column says
which of the port's code does that job. It does not say the two do it the same way, which has only been compared
where this document says so.

| Function (`engine.dll`) | Bytes | What the port uses instead |
|---|---:|---|
| `FPointLightMapSceneNode` (`10462b80`, `GetViewFrustum` `10464f80`), `FDirectionalLightMapSceneNode` (`10465580`, `104679d0`), `FLightMapSceneNode` (`10462290`, `FilterActor` `104629a0`, `Render` `104629d0`), `CalculateLeafLights` (`10469090`), `CalculateSurfaceLights` (`10469160`), `CalculateNodeLights` (`10469450`), `CreateLightMapTexture` (`10469a80`), `SetupSurfaceLightMap` (`10469bb0`) | 25,000 | Nothing, and the game needs nothing: they are the editor's BSP lighting build, reached only from `UModel::Illuminate` (`1046a960`, editor-only, PR #25). The game draws the light maps built into its maps |
| `ATerrainInfo::Render` (`10543500`), `ATerrainInfo::UpdateDecorations` (`1053fd10`) | 10,813 | The Xbox's `RenderTerrain` and `RenderTerrainDecoLayers` (`src/Engine/Src/UnRenderLevel.cpp`), `ATerrainInfo::GenerateDecorations` (`UnTerrain.cpp`) |
| `AFluidSurfaceInfo::Render` (`1040bdd0`), `FillVertexBuffer` (`10408d10`), `SimpleFillVertexBuffer` (`10408b30`), `FillIndexBuffer` (`10407fe0`), `SimpleFillIndexBuffer` (`10407fa0`), `RebuildClampedBitmap` (`10409d20`) | 7,309 | The Xbox's `RenderFluidSurfaceActor` and `FFluidSurfaceVertexStream` (`UnRenderLevel.cpp`) |
| `UFrameFX::SetPannerInfo` (`104116b0`) | 2,607 | The panners set up in `UpdateFrameFX` (`UnRender.cpp`) |
| `UFrameFX::CreateRenderTarget` (`104122e0`), `UFrameFX::SetWorkingTarget` (`10412100`) | 301 | The Xbox's `UpdateFrameTarget` and `SetFrameTarget` (`UnRender.cpp`). They differ: see the gaps |
| `FFrameGrid::FillVertexBuffer` (`103a7d30`), `FillIndexBuffer` (`103a7630`) | 3,258 | The Xbox's distortion grid, `FDistortionGrid` (`UnRender.cpp`) |
| `FBspDrawList::Render` (`104b7ca0`), `FBspLightVertexStream::GetStreamData` (`104b60e0`) | 3,331 | The Xbox's BSP drawing in `UnRenderLevel.cpp`, with its own BSP vertex (see the gaps) |
| `RenderBatchedStaticMesh` (`104c1b10`) | 1,394 | The Xbox's `RenderStaticMeshBatches` (`UnRenderLevel.cpp`) |
| `UCubemapManager::GetEnvLightmap` (`1032f3a0`), `AActor::GetActorRenderData` (`1032eb30`) | 1,527 | `UCubemapManager::GetEnvmap` (`UnCubemap.cpp`) |
| `FVertexPool` (`1032ef20` and its stream functions `1032d300` to `1032d360`) | 179 | The port's render interface keeps dynamic vertices in its own buffers (`SetDynamicStream`) |
| Vertex stream classes the PC's driver reads directly: `TVertexStream<FStaticMeshUV>` and `<FStaticMeshUVRaw>`, `FStaticMeshUVRawStream`, `TVertexStream<FLineVertex>`, `FAnimMeshVertexStream`, `FStaticMeshBatchVertexStream::GetRawStreamData` (`1032d7c0` to `1032fad0`, `10358bc0`, `1035a390` to `10363b00`, `103b0600` to `103b42f0`) | 400 | Our source's streams (`FStaticMeshUVStream`, `FSkinVertexStream` and the others), which the port's render interface reads through `GetStreamData` and `GetRawStreamData` |
| `FRenderInterface::SetTransform`, `GetTransform`, `ShowAlpa` (`10356330` to `10356370`), `URenderDevice::TakeScreenshot` (`103565d0`), `UNullRenderDevice::StaticConstructor` and `Exec` (`103ad020`, `103ad0d0`), `FMovie::RenderToNative` (`1046bed0`) | 218 | `FPortRenderInterface` and `UPortRenderDevice`; our `UNullRenderDevice` (`UnNullDrv.cpp`); the port's movie player. `TakeScreenshot` is empty in the port (see the gaps) |

Every function of `d3ddrv.dll` is replaced by `UPortRenderDevice` and `FPortRenderInterface`
(`src/Port/Common/UnPortRenderDevice.cpp`) and the OpenGL backend (`src/Port/OpenGL`), compared feature by feature
in the sections above.

## Gaps, most visible first

1. **PC-only engine render code** (the table above): not read yet. The terrain, fluid surface, BSP and batched
   static mesh drawing may change what those surfaces look like on the PC. The light map scene nodes are the
   editor's and need nothing.
2. Closed: **multisampling** for the FSAA option and `CopyBackBufferToTarget` (see "The device and the display" and
   "Render targets"). The port takes the level in a window as well as in full screen.
3. **Terrain in one layer a pass**, and render caps of pixel shader version 0 and one terrain layer where the PC
   reports its card's version and three layers. The sum is the same up to rounding, but the PC's engine and
   `SetTerrainMaterial` take a different path, and the port draws up to three times the terrain passes.
4. **`OpacityModifier`** is ignored. No campaign package was found to name the class by a plain text search, but
   compressed packages would not show it.
5. **Fog colour of plain modulate passes**: white in the port; not confirmed on the PC.
6. Closed: **screenshots**. `shot` writes a PNG into the user's folder, where the PC wrote a BMP beside the game.
7. Closed: **`SetCubeRenderTarget`** draws into a cube render target's face. Nothing in the port's engine calls it,
   so it has only been checked in the backend.
8. **Texel addressing of render targets, and the frame effects' targets** (above). It works while the frame
   effects are the Xbox's. The PC's `UFrameFX::CreateRenderTarget` (`104122e0`) makes each target the viewport's
   size times the effect's scale, in format 5 with multisampling when the frame effects have FSAA, and pushes
   state `0x80000000` to clear it; the Xbox's, which the port runs, takes the client's windowed size, format `0xd`
   (a linear texture, which is what the renderer keys its texel addressing on) and `0x8000000e`. When the PC's
   `UFrameFX` and `UHelmet` are ported, the targets, the renderer and the effects should move to the PC's 0 to 1
   coordinates together, and the shadow blur's adaptation should go; addressing targets from 0 to 1 before then
   would only move the adaptation (see "Render targets"). Motion blur's targets already follow the PC (the
   viewport's size, PR #25).
9. **The BSP vertex.** The PC's is `0x28` bytes and keeps the surface's plane normal as a float vector, where ours
   keeps a packed normal (`UModel::BuildRenderData`, `104605e0`, PR #25). The light map coordinates match. Only
   lighting that reads the BSP's normals would differ, which is not known to happen in the game's materials.
10. **Mesh push buffers.** The PC compiles no push buffers for skeletal and static meshes (`engine.dll`
    `10512860` and `105260a0` for the compiles, `104fde20` and `105216d0` for the frees, recorded as `changed` by
    the `engine.dll` review). The port's push buffer is its own copy of a section's indices, made at load from the
    same index buffer and read back by its renderer (`FPortRenderInterface::SetupPushPasses`), so it draws the same
    triangles on the PC's data. It stays, marked `port:` where it is compiled, until the PC's mesh drawing
    (`USkeletalMeshInstance::Render`, `1050eaa0`, and `RenderStaticMesh`, `104c3510`, both `review` rows) is ported
    and the renderer draws sections from their index buffers.
11. **Lazy mips.** The PC's `SerializeMips` (`engine.dll` `10550400`) leaves every mip lazy, so a mip is read from
    its package when it is first used, and that needs the package's loader. The PC's `UGameEngine::Draw` keeps the
    loaders: at the end of a frame (`0x1041b6e1`) it resets only the package that `LoadMap` noted (`0x1041eab1`,
    a level saved inside another package, the same condition as in our `LoadMap`), once, and forgets it. Ours
    resets every loader after every frame, as the Xbox does. The right port is both together: `Draw` resetting only
    that package, then `SerializeMips` as the PC's. Not done here, because `UGameEngine::Draw` is a `review` row the
    `engine.dll` reviewer has yet to read; the texture detail setting should be checked after it. Fonts already
    leave their textures' mips as the textures' own `Serialize` loads them, as on the PC (PR #25); while that is the
    Xbox's `SerializeMips` they are loaded at once, so the two agree, but the per-frame reset has to go first.
12. Settings that do not apply to OpenGL or that the release leaves off, in the table above.

## Checked

- The filtering settings: `geo_03a` and `yyy_01b` before and after. Receding floor textures are sharper with the
  -0.5 default bias, as the PC sets it. Checked by eye on frames; the PC's own picture could not be compared.
- `ReduceMouseLag`: from the code. It costs frame rate where the GPU is the limit: three maps run three at a time
  on an Intel UHD 630 averaged 29.8, 47.8 and 31.6 frames a second without it (`geo_03a`, `ras_02a`, `yyy_01b`) and
  27.6, 36.4 and 29.2 with it. `ReduceMouseLag=False` in `Aiwha.ini` turns it off, as on the PC.
- The shadow blur on `geo_04c`: after the PC's taps came in (PR #21) the squad's shadows on the floor were gone;
  with the adaptation above they are back, a little sharper than with the Xbox's taps. Checked by eye on frames.
- Low-light vision on `ras_03c` and `yyy_04c`, the briefing holograms of `geo_01briefing`: draw, nothing plainly
  wrong.
- FSAA: `AA 4` on `geo_03a` multisamples the frame with 4 samples and smooths its edges; in the graphics menu with
  VSync on, the FSAA list is offered and changing it makes the frame again with 2, 4 or 8 samples. By eye on frames.
- `shot` and the Print Screen key write PNGs into `ScreenShots` in the user's folder. `rmode 1` draws the skeletal
  meshes as wire where the engine sets `Wireframe`.
- The fixed function programs for each set of flags, against the general program: see "The port's fixed function
  programs". On an Intel UHD 630, with two other games sharing the GPU, `yyy_06c` ran at 17.2, 23.7 and 24.3 frames a
  second before and 39.2, 38.3 and 43.2 after, and `ras_02a` at 29.0 and 33.0 before and 68.3 and 48.3 after (70 s
  of game time from the map's start, `ReduceMouseLag` on).
