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
  It asks Direct3D to leave the processor's floating point precision alone (`0x100193b5`), so the engine's x87 code
  keeps what it does not store in double precision: where the port copies such a sum, it does it in `double`.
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
| `Shader` | `SetShaderMaterial` (`0x100114e0`): diffuse, opacity, specular (cubemap or 2D), specularity mask, self illumination and its mask, detail, and the bump mapped env passes. Falls back to more passes when the card has too few stages ("multipass specular", "multipass SelfIllumination") | `Flatten` and `FlattenShaderEnv`: the same inputs in one pass of the fixed function shader, in the order of the PC's stages (see "A material's stages") |
| `Combiner` | `SetSimpleMaterial` (`0x10013360`) with `HandleCombinedMaterial` (`0x1000a310`): the combiner's colour and alpha operations, its mask (a bitmap, the vertex colour, a constant, or either input's alpha), `Modulate2X`/`4X`, `InvertMask` | One pass: `CombineOp`, `AlphaOp`, `MaskSource` |
| `ConstantMaterial`, `BitmapMaterial` | `SetSimpleMaterial` | `Flatten` |
| `TerrainMaterial` | `SetTerrainMaterial` (`0x10013bc0`), by the render method the engine picks. Method 1, with pixel shaders and three layers: a ps.1.1 shader with the weights in one map's red, green and blue. Method 0, one or two opaque layers: one pass of texture stages, each layer times its own weight map. Both sum the layers, multiply 2X by the vertex lighting, and replace on the first pass and add after it, fogged to black. (The shader for four layers exists, but `GetRenderCaps` never reports more than three.) Method 2, a transparent layer: blended by its alpha map | Up to three layers a pass, as the PC, summed by the fixed function shader: method 0 each by its own map's alpha, method 1 by the first map's red, green and blue. Method 2 blends one layer by its alpha map. The port reports pixel shader version 0, so the engine picks method 0, see the gaps |
| `ParticleMaterial` | `SetParticleMaterial` (`0x10006020`), which also draws up to four projectors on particles | `Flatten`, the same blend table; no projectors (see "Gaps") |
| `ProjectorMultiMaterial` | `SetProjectorMultiMaterial` (`0x1000c3d0`): several projectors in the passes the stages allow | One entry each time the material is set |
| `ProjectorMaterial` | `SetProjectorMaterial` (`0x1000df70`): the projected texture, the base material's blending, the gradient, the directional attenuation, backface projection | `ProjectorFB`, `ProjectorBase`, `Gradient`, generated coordinates |
| `HardwareShaderWrapper` | Its `SetupShaderWrapper`, then its shader | The same |
| `HardwareShader` | `SetProgrammableVertexShader` (`0x1001fff0`), `SetShaderConstants` (`0x1001c260`): the material's vs.1.x and ps.1.x text, with the `{NAME}` macros expanded (`ExpandMacros`, `0x1002d300`), assembled by D3DX and created on the device; vertex constants filled from the engine's list of constant kinds | Translated to GLSL (`src/Port/OpenGL/HardwareShaderGlsl.cpp`); the same constant kinds |
| `ShowMaterialAlpha` | Draws the inner material's alpha as colour | Not handled; an editor aid |

Vertex colour, 2X and a `ColorModifier` in `SetShaderMaterial` and `SetSimpleMaterial` (stages set up by `0x1000a310`),
which the port follows:

- The vertex colour is a stage of its own, there only while `EnableLighting` has dynamic or static lighting on: the
  colour doubles there under `Modulate2X`, or in the lightmap's stage. An unlit draw of a texture or a constant shows
  that alone, whatever the vertices hold. With no such stage (a wire shader) the vertex colour shows as it is.
  `ParticleMaterial` always takes the vertex colour, or the global one.
- A bitmap as a shader's `Opacity` replaces the alpha, the vertices' included; `VertexColor` there takes the
  vertices' alpha even in an unlit draw.
- A `ColorModifier` outside the material is one more constant stage after the lighting, doubling again under
  `Modulate2X`. It reads the texture factor, which `SetGlobalColor` (`0x1001f930`) replaces until the next material: so
  the engine gives each decoration the terrain's light where it stands, and each mesh particle its colour. Inside a
  shader's or a combiner's input a `ColorModifier` or `FinalBlend` does nothing; a `TexModifier` keeps its coordinates.

### A material's stages

The set-up functions were read again in full, stage by stage, and the port's one pass does the same sums in the same
order, holding each stage's result to 0 to 1 as the card did. All of this is from the PC's code; there is no picture of
the PC to compare with. What the port had otherwise is under "Checked".

- **Alpha test**: a pixel is kept when its alpha is above the reference, not at it. A texture that is the whole material
  is tested above 127 when masked and above 0 when it has alpha, and writes depth both ways.
- **Combiners** (`0x1000a310`): operation 4 is `Material2` less `Material1`, and 6 is `Material2` plus `Material1` times
  `Material2`'s alpha. The inputs change places when `Material2` is no bitmap or is the inverted mask. The vertex
  lighting multiplies the result under `LightBothMaterials`, and leaves its alpha alone; without it only the first input
  is lit, alpha and all. So a masked shader over a `LightBothMaterials` combiner is not thinned by the vertices' alpha.
- **Self illumination** (`0x100114e0`): with no mask it takes the diffuse's place, unlit. A bitmap mask lays it over the
  lit colour and leaves its own alpha. A mask of another kind makes a pass of its own, which the detail and env stages
  that follow are part of.
- **Opacity** replaces the alpha, whatever it was, and a shader with one draws no detail texture.
- **Env maps** (`0x100105b0`) are the only way a shader's `Specular` is drawn, and only with bump mapping on: with
  `BumpmappingQuality` 0 the engine turns the cubemap manager off (`engine.dll` `0x104b213e`), the driver takes the shader
  as done and nothing reflects. See "Turning reflections on" below. The static diffuse pass takes the shader's `DiffuseEnvMap` and the static
  specular pass its `Specular`; every other pass, and any without its map, takes the manager's. The combined types do
  the static diffuse and then the static specular pass, the second at quality 2 only. The real time diffuse type's env map
  stands for the lighting.
- **A specular mask is inverted by the bump stage** before it: the stage's alpha is one less the bump map's (which has
  none, so 1) plus one less the mask's. A shader with an opacity keeps the alpha as it is. With no mask the reflection is
  added times the vertex lighting, doubled under `SpecularBumpX2`, or plainly under `SpecularInTheDark`. The
  inversion was read twice from the code (both of the stage's arguments are complemented and added) and is not confirmed
  by a picture of the PC. The arena floor of `geo_01c` at bump mapping quality HIGH is where it would show.
- **`ColorModifier` and `FinalBlend`**: of several colour modifiers the innermost's colour counts, and the two-sided flag
  of any; of several final blends the outermost.
- **Projectors** (`0x1000df70`): each fade is a stage that takes one alpha: the vertices' for a static projector, the
  gradient's, the attenuation's, and the surface's own when the projector is static or has `bProjectOnAlpha`.
- **A terrain layer of method 2** (`0x10013bc0`) takes the weight map's alpha, times the texture's when the texture is
  flagged as transparent, and not the vertices'.
- A material that cannot be set up is drawn as one pass of the default texture. None of the game's shaders is one:
  no opacity or mask in the packages is of a kind the driver refuses.

### Turning reflections on

- The menu's "Bumpmapping quality" has three choices, LOW, MEDIUM and HIGH, which write `BumpmappingQuality` 0, 1 and 2
  (`GetBumpmappingQuality` and `SetBumpmappingQuality`) and nothing else. The ini's `Bumpmapping` key is not a property of
  the engine: only the game's exe copies it from one section to another.
- A fresh install shows LOW. All five quality presets have 0, so picking a preset, or the recommended settings, sets it
  back to 0. Only the sections for three named cards differ: `Ven8086_Card2582` and `Ven8086_Card2782` have 1, and
  `Ven1002_Card4A49` has 2.
- Nothing else raises it: besides the menu's native and the loading of the ini, only the console command `BUMP <n>`
  writes it. `windrv.dll` does not.

The final blend of every path is `ApplyFinalBlend` (`0x100045d0`), and the pass list is sent by
`SetMaterialBlending` (`0x1001ed70`). Particle blending, by `ParticleBlending`: none is one/zero, regular is source
alpha, modulated is destination colour times source colour (2X), translucent is one/one, alpha blend is
one/inverse source alpha, darken is zero/inverse source colour, brighten is one/inverse source colour. The port's
table is the same.

`OpacityModifier` sets the opacity of what it wraps (its `Opacity` material, and `bOverrideTexModifier`). Nothing in
the game uses it: the name tables of the packages are plain text, and the only package that names the class is
`engine.u`, which declares it. The driver makes one for itself, to blend a terrain layer that is a `Shader` by its
alpha map (method 2 above); the port gives such a layer its alpha map directly. The port's `Flatten` has no case for
the class and needs none.

## Lighting

- `SetLight` (`0x10025b80`) turns the engine's lights into Direct3D lights: the sun as a directional light at 1.75
  times its colour, and point and spot lights with an attenuation fitted to the engine's falloff at the near and far
  side of the lit object's sphere (at least 0.1 and 0.05 of the radius, at most 0.95 and 0.9 of it, the constant term
  at least 0.01, twice the engine's linear falloff). The port's `FitLight` uses the same constants (it was written
  from the Xbox's, which match). It takes four lights and drops any past them, and `SetShaderLight` (`0x1001a260`), which
  only the hardware shaders read, takes eight; the static meshes and the mesh particles pass every light they have.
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
plain modulate. No material asks for a plain modulate: every "modulate" of the materials (`ApplyFinalBlend`,
`0x100045d0`, the shaders' `OutputBlending`, particles, projectors) is destination times source twice, grey on both.
The PC's one plain modulate pass is the second pass of a shader whose light map did not fit its stages
(`SetShaderMaterial`, `0x100114e0`), which keeps the scene's own fog colour; the port draws those in one pass. So the
white is never used. `ApplyFinalBlend`'s other colours are the port's: black for modes 3 to 8 (alpha modulate,
translucent, darken, brighten, invisible and mode 8), the scene's for opaque and alpha blend.

`SetProjectorMultiMaterial` (`0x1000c3d0`) differs from a single `ProjectorMaterial` in two cases, and the port's
`Flatten` follows it: frame buffer blending 4 modulates 2X with grey fog, as 1 does, where a single projector blends
it premultiplied, and an alpha blended entry (2) fades to black in fog, where a single one takes the scene's colour.

## Textures

- Formats (`FD3DTexture::Cache`): `TEXF_RGBA8` as A8R8G8B8 (A4R4G4B4 when a device check fails, which was not
  worked out); DXT1, DXT3 and DXT5 compressed (`DecompressTextures` expands them); `TEXF_L8` as L8, expanded to
  A8R8G8B8 where the device lacks it; `TEXF_V8U8` (bump offsets) as V8U8. Palettised textures are expanded on
  upload. The port uploads BGRA8, DXT1/3/5, V8U8 and signed RGBA8, expanding the rest itself.
- Mips: all of a texture's mips from its first used one (texture detail drops the top ones), ending where the
  shorter side is one texel. A cubemap's faces keep all their mips too; until they were read a second time the port
  gave them only the first, so a small or far reflection was not filtered.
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
  `UFrameFX` and `UHelmet`, with hardware shaders from `FrameFX.utx` and `HUDTextures`. The PC ledger has every
  function of the two compared, and the port follows the PC; nothing calls `UFrameFX::SetPannerInfo`. The shaders run
  through the port's hardware shader translation.
- Render targets are addressed from 0 to 1, as on the PC. The Xbox's were linear textures addressed in texels, so its
  frame effects put each texture's size in their vertex constants, scaled the helmet glass's coordinates with a
  modifier and gave their blur taps in texels. The PC writes none of that: the same constants are 1 in its packages,
  the helmet glass reads the scene target itself, and the blurs' taps (`UFrameFX::BlurTarget`, `10412d80`, and the
  shadow's, `104fc8a0`) are one over the source's size away.
- A hardware shader's bump size goes into the bump matrix as it is, as on the PC (`d3ddrv.dll` `0x1000dbe0`). The Xbox
  turned it into texels for a render target and stopped at 8, which held back the picture torn by a scavenger droid
  drilling at the visor (`UVisionModeScavDrill`): it now tears as far as the package's settings say.
- Only movie textures (format `0xd`) still have their coordinates divided by their size, in `Flatten` and through
  `Linear` in `SubmitHw` (`u_vts` and `u_ts` in the OpenGL backend).
- The frame targets, the camera's wide view and the 2D layout take their size from the viewport. Before, they took
  the client's windowed size, as the Xbox did, which full screen need not have: the port starts full screen at the
  desktop's size and keeps a 1024x768 window, so the world was drawn at 1024x768 in the 4:3 view and stretched over
  the screen. The menus are laid out over the whole view, as on the PC
  ([pc-menus.md](pc-menus.md), "On a wide screen").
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

A projector on a static mesh draws the mesh's triangles again with this program, over a first pass that a hardware
shader may have drawn with another. The two work out the depth by different sums, which differ by up to dozens of
the depth buffer's steps, so squad shadows broke into stripes or vanished as the view turned. The port draws every
projector pass with a depth bias of at least 1, which the engine itself asks for on the BSP and on skeletal meshes,
and in OpenGL one unit of bias is 64 steps.

## Hardware shaders

Pixel shaders 1.1 to 1.4 (`texbem`, `texbeml`, `texm3x3*`, `texreg2*`, `texkill`, `texld`, `texcrd` and the rest that
D3DX 8 assembles), vertex shaders 1.1. The device's pixel shader version is held to `MaxPixelShaderVersion`
(`Init`, `0x10017c60`). `GetRenderCaps` (`0x10017330`) reports that version to the engine, three simultaneous
terrain layers on any card with pixel shaders (fewer by texture stages without them), and `UseHardwareTL`.
The port reports three terrain layers, as the PC, and pixel shader version 0, where on a modern card the PC reports 14
(Direct3D 8 knows nothing above ps.1.4); see the gaps, item 3. `engine.dll` asks for the caps in two places only: `GenerateTriangles`
(`0x10541250`), for the layers a pass and the method that goes with them, and `ATerrainInfo::Render`, for
`HardwareTL`. No material, script or other engine code branches on the version, so terrain is all that depends on it.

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
| `ATerrainInfo::Render` (`10543500`), `ATerrainInfo::UpdateDecorations` (`1053fd10`) | 10,813 | The Xbox's `RenderTerrain` and `RenderTerrainDecoLayers` (`src/Engine/Src/UnRenderLevel.cpp`), `ATerrainInfo::GenerateDecorations` (`UnTerrain.cpp`). Compared: the same but for wire views, now ported |
| `AFluidSurfaceInfo::Render` (`1040bdd0`), `FillVertexBuffer` (`10408d10`), `SimpleFillVertexBuffer` (`10408b30`), `FillIndexBuffer` (`10407fe0`), `SimpleFillIndexBuffer` (`10407fa0`), `RebuildClampedBitmap` (`10409d20`) | 7,309 | The Xbox's `RenderFluidSurfaceActor` and `FFluidSurfaceVertexStream` (`UnRenderLevel.cpp`). Compared: the same but for wire views, now ported; `RebuildClampedBitmap` is the editor's |
| `UFrameFX::SetPannerInfo` (`104116b0`) | 2,607 | Nothing, and nothing is needed: no code of the PC's calls it |
| `UFrameFX::CreateRenderTarget` (`104122e0`), `UFrameFX::SetWorkingTarget` (`10412100`) | 301 | Ported: `UpdateFrameTarget` and `BeginFrameScene` (`UnRender.cpp`) |
| `FFrameGrid::FillVertexBuffer` (`103a7d30`), `FillIndexBuffer` (`103a7630`) | 3,258 | The Xbox's distortion grid, `FDistortionGrid` (`UnRender.cpp`) |
| `FBspDrawList::Render` (`104b7ca0`), `FBspLightVertexStream::GetStreamData` (`104b60e0`) | 3,331 | The Xbox's BSP drawing in `UnRenderLevel.cpp`. Compared: the same, and the vertex is the PC's |
| The filing of an actor's sections into the static mesh batches (`104c1b10`), and the batches' drawing (`104b2f50`, with the sorted indices of `104b28c0`) | 4,213 | The Xbox's `AddStaticMeshToBatches`, `RenderStaticMeshBatches` and `FSortedBatchIndices` (`UnRenderLevel.cpp`). Compared: the same |
| `UCubemapManager::GetEnvLightmap` (`1032f3a0`), `AActor::GetActorRenderData` (`1032eb30`) | 1,527 | `UCubemapManager::GetEnvmap` (`UnCubemap.cpp`) |
| `FVertexPool` (`1032ef20` and its stream functions `1032d300` to `1032d360`) | 179 | The port's render interface keeps dynamic vertices in its own buffers (`SetDynamicStream`). Pooling skinned vertices only saves buffer changes: speed, not looks |
| Vertex stream classes the PC's driver reads directly: `TVertexStream<FStaticMeshUV>` and `<FStaticMeshUVRaw>`, `FStaticMeshUVRawStream`, `TVertexStream<FLineVertex>`, `FAnimMeshVertexStream`, `FStaticMeshBatchVertexStream::GetRawStreamData` (`1032d7c0` to `1032fad0`, `10358bc0`, `1035a390` to `10363b00`, `103b0600` to `103b42f0`) | 400 | Our source's streams (`FStaticMeshUVStream`, `FSkinVertexStream` and the others), which the port's render interface reads through `GetStreamData` and `GetRawStreamData` |
| `FRenderInterface::SetTransform`, `GetTransform`, `ShowAlpa` (`10356330` to `10356370`), `URenderDevice::TakeScreenshot` (`103565d0`), `UNullRenderDevice::StaticConstructor` and `Exec` (`103ad020`, `103ad0d0`), `FMovie::RenderToNative` (`1046bed0`) | 218 | `FPortRenderInterface` and `UPortRenderDevice`; our `UNullRenderDevice` (`UnNullDrv.cpp`); the port's movie player. `TakeScreenshot` is empty in the port (see the gaps) |
| The canvas (`FCanvasUtil::Flush`, `104c77a0`, `DrawTile`, `104c8a90`), beams (`UBeamEmitter::RenderParticles`, `103dd3f0`) and mesh particles (`10458410`) | 16,030 | Ported: vertices through `SetDynamicStream` and triangle lists through `DrawPrimitive`, where the Xbox writes quads and push buffers |
| The ribbon emitter's stream (`104e1300` to `104e1380`) | 124 | `FRibbonVertexStream` (`UnParticleRender.cpp`). Compared with `104e2740`: the same vertices and draw |
| Scripted portals (`104fa2a0` to `104fa390`, drawn by `UScriptedTexture::execDrawPortal`, `104faeb0`) | 175 | `FScriptedTextureSceneNode` and `FScriptedTextureTarget` (`UnPendingLevel.cpp`). Compared: the same |
| The render interface that passes its calls on (`104fb970` to `104fbb70`) | 260 | It is the shadow bitmap's: `FShadowRenderInterface` (`UnShadowBitmap.cpp`) |
| `FDynamicCubemap` and `FSpecularCubeMapFace` (`1054f950` to `1054fa30`) | 255 | `FDynamicCubemap` and `FDynamicCubemapFace` (`UnTex.cpp`), with the specular and the diffuse face. Only `engine.u` names the class, so the game makes none |
| `FRaw32BitIndexBuffer` (`104c6d90` to `104c7580`) | 88 | Nothing, and nothing is needed: no code of the PC's calls its constructors, so no mesh has 32-bit indices |

Every function of `d3ddrv.dll` is replaced by `UPortRenderDevice` and `FPortRenderInterface`
(`src/Port/Common/UnPortRenderDevice.cpp`) and the OpenGL backend (`src/Port/OpenGL`), compared feature by feature
in the sections above.

## Gaps, most visible first

1. Closed: **PC-only engine render code** (the table above). The terrain, fluid surface, BSP and batched static mesh
   drawing were compared function by function and draw what the Xbox's do. The one difference is in wire views
   (`UViewport::IsWire`, which is real on the PC and always false on the Xbox): projectors, mesh lighting and brushes
   follow it now, and static meshes draw their edges in the colour of the actor's kind (`DrawWireStaticMesh`). The PC
   calls `SetFillMode(0)` for that last one; the port sets `Wireframe` on the material, as the other wire views do.
   The light map scene nodes are the editor's and need nothing.
2. Closed: **multisampling** for the FSAA option and `CopyBackBufferToTarget` (see "The device and the display" and
   "Render targets"). The port takes the level in a window as well as in full screen.
3. **Terrain layers and the pixel shader version.** `Flatten` takes up to three entries of `UTerrainMaterial::Layers`
   and the fixed function shader sums them in one pass, so `GetRenderCaps` reports three layers, as the PC, and the
   port draws up to a third of the terrain passes it did. It reports pixel shader version 0, not the PC's 14: with 14
   the engine weighs three layers by one map the heightmap's size (`CombineLayerWeights`), filled from the layers'
   smaller weight maps by the nearest texel (64 by 64 from 16 by 16 on `yyy_01b`), so the edges between layers are
   filtered from a blockier map than in the one layer a pass the port drew. With 0 the engine keeps each layer's own
   map (method 0), and the summed pass matches the same layers drawn a pass each to within 3 of 255 on `yyy_01b`.
   The summed pass reads a layer's texture only where its weight is above zero; reading all three everywhere made
   `yyy_06c` about a tenth slower than one layer a pass on the UHD 630 (48.8 and 53.0 frames a second, three runs
   each). With the test the two are the same within the spread of runs with other games sharing the card: `yyy_06c`
   46.7 and 47.3, `yyy_01b` 52.5 and 52.9, three runs each (38 to 67). Method 1 is drawn as the PC draws it and can be chosen
   with `AIWHA_TERRAIN_PS=14`; `AIWHA_TERRAIN_LAYERS=1` goes back to one layer a pass.
4. Closed: **`OpacityModifier`** is used by nothing in the game (see "Materials").
5. Closed: **fog colour of plain modulate passes**: there are none (see "Fog").
6. Closed: **screenshots**. `shot` writes a PNG into the user's folder, where the PC wrote a BMP beside the game.
7. Closed: **`SetCubeRenderTarget`** draws into a cube render target's face. Nothing in the port's engine calls it,
   so it has only been checked in the backend.
8. Closed: **render targets addressed from 0 to 1, and the frame effects' targets** (see "Render targets and the frame
   effects"). The targets are the PC's (`UFrameFX::CreateRenderTarget`, `104122e0`): the viewport's size times the
   effect's scale, in format 5. Two things show: the full screen picture is sharper, with the wide view on a wide
   screen, and the view through a visor being drilled is torn much further, without the Xbox's limit of 8 texels.
9. Closed: **the BSP vertex** is the PC's: `0x28` bytes with the surface's normal as a float vector
   (`UModel::BuildRenderData`, `engine.dll` `104605e0`). Nothing in the game's pictures depends on it.
10. Closed: **mesh push buffers.** As on the PC, none are compiled: skeletal sections (`1050eaa0`), mesh particles
    (`10458410`), the occlusion query's cube, beams and the canvas are drawn with `SetIndexBuffer` and `DrawPrimitive`,
    in triangle lists or strips and never in quads. The engine no longer calls `SetupPushPasses`, `BeginPush`,
    `EndPush`, `DrawPrimitiveUP` or `SetUserStream`, so the renderer's code for them and `UnPushBuffer` are gone;
    the interface keeps their declarations, as the shadow bitmap's interface passes them on.
    Skeletal meshes are skinned from the mesh file's own 16-bit weights (`ComputeSkinVerts`,
    `1050bc00`); the Xbox's repacking to bytes was at most 1/255 off.
11. Closed: **lazy mips.** As on the PC, `SerializeMips` (`engine.dll` `10550400`) leaves every mip in its package until
    something reads it, and `UGameEngine::Draw` (`0x1041b6e1`) keeps the loaders, resetting once only the package
    `LoadMap` noted (`0x1041eab1`). A map loads in about half the time (`yyy_01b` 8.5 to 4.1 seconds, `geo_03a` 6.8 to
    4.1, one run each), and precaching its textures takes about 0.3 seconds more. The texture detail setting is
    followed as a texture is uploaded, and no longer decides which mips can be read later. `Flush` drops the uploaded
    textures, as the PC's (`d3ddrv.dll` `0x100168f0`) frees every resource it holds, so a new setting shows at the next
    `flush` or level change. The PC's driver does not look at the setting when it binds a texture: `0x1001a420` uploads
    again only when the texture's revision differs, and the first mip (which the setting moves) is asked for only
    inside the upload (`0x1002dc80`). The menu's texture quality only sets the levels (`SetTextureDetail`) and says it needs a
    restart, as on the PC.
12. Settings that do not apply to OpenGL or that the release leaves off, in the table above.
13. Closed: **projectors on particles** and the "modulated" particle style are used by nothing in the game: none of
    the 4,256 emitters in the packages and maps has `AcceptsProjectors` set or `DrawStyle` 2. The style's alpha and its
    mesh particles follow the PC's stages, unseen. The projectors are not drawn.

## Checked

- The cubemaps' mips and the shorter side's end of a texture's mips: five maps (`ras_02b`, `dm_hangar`, `ctf_engine`,
  `geo_01c`, `yyy_04c`), three frames each at a fixed step, before and after. The two multiplayer maps are the same to the
  bit, `ras_02b` differs by one level of 255, and the other two in small spots by up to 59 (in `geo_01c` along the edges
  of a squad member's armour), nothing the eye finds side by side. The Metal backend has the same change, not run.
- The materials' stages (see "A material's stages"): a camera taken to one spot for each material of `geo_01c`, `geo_05a`,
  `ras_01b`, `ras_02b`, `ras_03a`, `yyy_06a`, `yyy_35a` and `dm_canyon`, before and after, with bump mapping at 0 and, on
  three of the maps, at 2. What changed: the floors of `ras_03a` and `geo_01c` reflect less or, at 0, not at all; the
  `BDDispenser`'s lights show when it is off (`ras_02b`); the tactical screens over the bridge's consoles show
  (`ras_03a`); the hall's lamps are full bright; the tree plates of `yyy_35a` keep their shape. Not seen, as no map toured
  shows one: the subtracting combiners of a hacked console, nested combiners in the arena's spires, projectors on masked
  surfaces, a terrain layer of method 2, and a mesh lit by five lights. The Metal backend has the same change, not compiled.
- The helmet's glass: the PC gives it the scene as its self illumination (`engine.dll` `0x104129e0`), so it is unlit. The
  port gave it as the specular, so the vertices lit the glass, and with bump mapping on it was dimmed again. The HUD's text
  and the visor's lights behind it are brighter on every map.

- The filtering settings: `geo_03a` and `yyy_01b` before and after. Receding floor textures are sharper with the
  -0.5 default bias, as the PC sets it. Checked by eye on frames; the PC's own picture could not be compared.
- `ReduceMouseLag`: from the code. It costs frame rate where the GPU is the limit: three maps run three at a time
  on an Intel UHD 630 averaged 29.8, 47.8 and 31.6 frames a second without it (`geo_03a`, `ras_02a`, `yyy_01b`) and
  27.6, 36.4 and 29.2 with it. `ReduceMouseLag=False` in `Aiwha.ini` turns it off, as on the PC.
- The shadow blur on `geo_04c`: the squad's shadows on the floor look the same with the PC's own taps and targets
  addressed from 0 to 1 as with the adaptation before it. By eye on frames.
- The frame effects before and after the change to 0 to 1: the plain view, bloom at both qualities, the distortion
  grid, FSAA at 4, low-light vision, the sniper scope, the sonic grenade's blast, the static of a dead visor and the
  incapacitated view look alike. The view of a visor being drilled is torn further, as the PC's code has it (these last
  two forced with a temporary change). By eye on frames of `geo_03a` and `ras_02a`; the PC's own picture could not be
  compared.
- Full screen at 1920x1080 with a 1024x768 window size, `geo_03a`: before, the world was drawn at 1024x768 and
  stretched, with figures a third too wide; now it is drawn at the screen's size with more to see at the sides.
  `SETRES` to 1280x720 and to 800x600 in play makes the targets again at each size (`ras_02a`).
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
- Lazy mips: `geo_03a` with every texture detail at `UltraLow` from the start draws coarse textures, and at the default
  the sharp ones, as before. Thirteen maps of the three campaigns, each driven for 45 seconds and on into the
  next map, logged no mip that could not be read.
- The wire view (`rmode 1`) on `yyy_01b`: brushes, terrain, static meshes,
  pawns and weapons in their own colours, and no projectors. By eye; the PC's own picture could not be compared.
- Drawing without push buffers: `geo_03a` before and after at a fixed time step differs only in a few dozen pixels where
  three bones blend at a character's waist. Two of the three effects with beam emitters (`BactaRays` and
  `Holo_Glow_V1_Red`), summoned there, look alike before and after, though the beams cannot be told from the glow around
  them. The thirteen maps, each driven for 45 seconds and on into the next map, draw their characters, turrets, weapons,
  menus and HUD. In six maps no mesh has more than three bones to a vertex. By eye; the PC's own picture could not be
  compared.

- Motion blur: the frame effect keeps `Blur` of the last frame (`FrameFX.Blur`, the player's `Blur` and the vision
  mode's `MotionBlur`, see `UnRender.cpp`). In play the player's `Blur` comes from `AnimateBlur`: stun, electrocution,
  the visor actions and the incapacitated view. With `set PlayerController Blur 200` on `geo_01b`, a fast turn smears
  the door frames sideways and leaves trails behind the weapon; the same turn at 0 is sharp, and a still view at 200 is
  sharp. By eye on frames; the PC's own picture could not be compared.
- Water: the only fluid surface of `dm_detention` and `ctf_detention` is the trash pit's (`FluidSurfaceInfo2`, 55 by
  64, `Trash_Shader`: a reflection cube map as the diffuse, `SwampWater`'s alpha as the opacity). It is drawn every
  frame and its noise runs (heights up to about 5). Its `FluidColor` is not set, so its vertices are black, and their
  alpha comes only from the wave height (`AlphaHeightScale` 10, `AlphaMax` 128; seen up to 53 of 255). The PC uses
  neither here (see "Vertex colour" above): it shows the cube map at full strength with `SwampWater`'s alpha, and the
  waves move only the reflection. The port multiplied both in and did not draw a cube map as a base texture, so the
  pit barely showed; it now draws it as the PC. In the wire view the PC draws the surface too, with lines in the
  vertex colour, which is black in this pit; so does the port.
- Ripples in that pit: a shot reaches it (`TakeDamage` calls `Pling`), but the map gives its shots a radius of 2 units
  (`ShootRadius`) on a grid of 24, and `PlingVertex` (`engine.dll` `10409c50`) moves only vertices inside the radius,
  so about one shot in forty moves one vertex. A touch makes a ripple only for an actor with `bDisturbFluidSurface`,
  which in the game's scripts only `GrenadeProj` sets, so a player falling in makes none. The PC's code is the same.
- The decoration layers of `yyy_35a`, `yyy_35b` and `yyy_35c` (palms, bushes, clusters, vines and plates): with
  `set PortClient DecoLayers False` and back, they go and come back; they stand on the terrain, and the vines hang from
  the inverted terrain above. Two runs of each map, at the start of `yyy_35a` and from one place over the terrain of
  `yyy_35b` and `yyy_35c`, differ in 0.01% to 0.16% of the pixels: the HUD, the weapon, and on `yyy_35a` scattered
  pixels along the edges of the hanging vines, which are in the same places in both. By eye and by count on frames.
- Alt+Enter with Options open, from a window to a 1024x768 full screen on a 3840x2160 desktop: ten runs in a hidden
  compositor all showed the bars at the sides. The one grab without bars seen before did not come back.
- The OpenGL backend on a strict driver: `AIWHA_GL_DEBUG=1` asks for a debug context and logs every `GL_KHR_debug`
  message with its source, type, severity, the frame and the backend call it came from, and checks that no draw reads
  a vertex past the end of its data. Runs: the main menu with its two movies, the first minute of `geo_01c` (the first
  hint menu over the paused level for 50 s, the Escape menu, two resolution changes, full screen and back, and a map
  change), `ras_02a`, `yyy_01b`, `yyy_35a`, and `dm_detention` as a listen server with a client playing on it. On
  Mesa's Intel driver (`MESA_DEBUG=1`) and on llvmpipe the driver gave no message at all, and no draw read past its
  data. AddressSanitizer found one fault, now fixed: the material path's cache of classes read a class that a map
  change had freed. A rare one was found by reading: when a draw's indices filled the ring's part for the frame, the
  part started again at its beginning and could overwrite the vertex work the same draw reused from an earlier one, so
  that draw would be lit and placed wrongly for one frame. Neither could make a draw never return.
