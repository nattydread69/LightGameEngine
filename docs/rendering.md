# Rendering

## The abstraction

The engine describes *what* to draw in engine terms; backends decide *how*.

```cpp
class IRenderer
{
	MeshHandle createMesh(MeshDescription const&);         // primitive shape or custom MeshData
	void destroyMesh(MeshHandle);
	MaterialHandle createMaterial(MaterialDescription const&); // colour, emissive, texture
	void destroyMaterial(MaterialHandle);
	TextureHandle createTexture(TextureDescription const&); // 8-bit image, or raw 16/32-bit float data
	void destroyTexture(TextureHandle);
	void updateMesh(MeshHandle, MeshData const&);          // same vertex and index counts (optional)
	ShaderHandle createShader(ShaderDescription const&);   // application SPIR-V for custom meshes (optional)
	void destroyShader(ShaderHandle);
	void resize(std::uint32_t width, std::uint32_t height);
	void render(RenderScene const&);                       // one frame
	RenderStatistics statistics() const;
};
```

- **Resources** are created once and referenced by `MeshHandle`/`MaterialHandle`: plain
  index + generation values with no GPU pointers. `HandlePool` provides identical
  stale-handle detection in every backend.
- **`RenderScene`** is a per-frame snapshot: a `RenderCamera`, a `RenderEnvironment`
  (clear colour, ambient light), `RenderObject`s (stable id, mesh, material,
  interpolated world transform in double precision), `RenderLight`s (with optional shadow tuning and a pinned shadow centre) and `ScreenText`
  overlays (optionally on a translucent background panel). It holds no GPU data, and `GameEngine` reuses one instance so its vectors are
  not reallocated every frame.
- **Supported primitives:** cube, sphere, cylinder, cone, capsule, hex prism and plane (a flat unit square in XZ facing +Y, drawn by the Vulkan backend as a custom mesh, `unitPlaneMesh()`), all unit-sized and
  centred, scaled by the transform. **Custom meshes** are indexed triangle lists with
  per-vertex position, normal and colour, validated by `validateMeshData()` in every
  backend.

## How a frame is built

1. `GameWorld::extractRenderScene(scene, alpha)` walks `Transform` + `MeshRenderer`
   entities (skipping invisible ones), interpolating each transform between the
   previous and current tick by `alpha`; adds `Light` entities; and copies the active
   camera.
2. `Application::onBuildRenderScene` may append overlays such as HUD text.
3. `IRenderer::render(scene)` consumes the snapshot.

## LightVulkanBackend

`LightVulkanBackend` (`backends/Vulkan`) implements `IRenderer` and `IPlatform` on top
of LightVulkanGraphics' public API (3.2 or later; 3.3 recommended). It owns one `lightGraphics::lightVulkanGraphics`
instance, which in turn owns the GLFW window, the Vulkan device and the swapchain.
Its header exposes engine types only; LightVulkanGraphics and GLFW are behind a pimpl.

### Frame loop

LightVulkanGraphics' `run()` owns the event loop. `LightVulkanBackend::run()` installs
the engine's frame function as the library's update callback, so each iteration is:
poll events (library) → engine frame (input, ticks, `render(scene)`) → `drawFrame()`
(library). Returning `false` from the frame sets GLFW's close flag. The library's
built-in keyboard and mouse camera controls are disabled; the engine owns the camera.

### Mapping engine concepts to LightVulkanGraphics

| Engine | LightVulkanGraphics | Notes |
|---|---|---|
| Primitive mesh + material | instanced "flexible shape" object (`addObject`, `ShapeType::CUBE/SPHERE/...`) | One library object per `RenderObjectId`, kept across frames. Only changed properties are sent (`updateObjectProperties`, `setObjectColor`, `setObjectEmissive`, `setObjectTexturePath`), so static objects cost nothing after their first frame. |
| Object no longer submitted | `setObjectVisible(false)`, slot recycled | No add/remove churn; indices stay stable. |
| Custom mesh | `createStaticMesh` + `drawMesh` with a `VertexColorLit`/`VertexColorUnlit` (or `SceneLit`, `CustomTextured`) material | The material's base colour is baked into the vertex colours, one GPU mesh per (mesh, material) pair, created lazily. Emissive ≥ 0.5 selects the unlit shader. Draw registrations are only rebuilt when the set of custom draws changes, because each `drawMesh` re-sorts the library's draw list. |
| `RenderCamera` | `setCameraLookAt`, `setCameraProjection`, `setCameraOrthoHeight`, `setCameraFov`, `setCameraPlanes` | Camera roll is not representable. |
| `RenderLight` | `clearLights` + `addLight` | Only re-sent when the light list changes. At most `MaxForwardLights` (16). |
| `RenderEnvironment` | `setClearColor`, `setAmbientLight`, optional gradient sky mesh | Background and ambient are only sent on change; the gradient follows the camera. |
| `ScreenText` | `createScreenText`, `updateScreenText`, `setScreenTextVisible` | Pooled per text id; capacity grows by recreating. Positions are in swapchain pixels from the top-left. |
| Material texture | `setObjectTexturePath` (library caches textures by path) | Primitives only. Paths come from `AssetManager::resolve`. |
| Sprite | textured quad: `createTexture2D*`, a `Textured` alpha-blended material, `drawMesh` in the transparent layer | See Sprites below. |

Custom meshes with a negative-determinant scale use a cached winding-reversed mesh so their front faces remain visible. This does not change vertex normals or the original mesh data.

### Sprites

A sprite is a textured quad: a `RenderSprite` in `RenderScene::sprites`, or an entity with a `SpriteRendererComponent` (position from its transform, interpolated like meshes).

- **Textures** are renderer resources: `IRenderer::createTexture(TextureDescription)` from a file path (PNG, JPEG, BMP, TGA) or raw RGBA8 pixels, and `destroyTexture` to release. A sprite whose texture was destroyed is skipped and counted in `RenderStatistics::rejectedSprites`, like a stale mesh.
- **Placement.** `size` is in world units. `pivot` picks which point of the quad sits on `position` ((0.5, 0) is bottom-centre, so a character stands on its position). `SpriteOrientation::Billboard` faces the camera, `Ground` lies flat on the XZ plane with the top of the image towards -Z (the natural choice for top-down games), and `Oriented` uses an explicit rotation. The maths is the shared `computeSpriteTransform`, so every backend and the tests agree.
- **Sprite sheets.** `uvRect` is `(u0, v0, u1, v1)` with `(0, 0)` the top-left of the image. `atlasFrame(columns, rows, index)` returns the rectangle of a frame in reading order; the index wraps, so a plain counter animates. `flipX` and `flipY` mirror the frame, and `tint` multiplies the texture (its alpha fades the sprite).
- **Drawing order.** Sprites are alpha-blended after the opaque scene. They test depth but do not write it, so translucent sprites do not cut holes in each other. They sort by `sortOrder` (higher on top) and then back to front by distance; for flat sprites at the same distance, `sortOrder` is how you layer them.

| Engine | LightVulkanGraphics |
|---|---|
| Texture | `createTexture2D` or `createTexture2DFromImage` (sRGB or linear, mip chain, clamp to edge so sheet cells do not wrap) |
| Sprite material | one per texture and lit/unlit: `ShaderSelection::TexturedUnlit` (or `Textured` when lit), alpha blending on, depth write off, culling off |
| Quad | one baked static mesh per (UV rectangle, tint), shared by every sprite that uses them, released after 240 idle frames |
| Draw | `drawMesh` in `RenderLayer::Transparent` with `sortKey = sortOrder * 1e5 - distance` |

Shading and filtering. Sprites are unlit by default, drawn in their own colours (`RenderSprite::lit` opts in to the library's shading). `TextureDescription::filter` selects linear or nearest sampling (hard texels for pixel art), and `mipmaps = false` stops sheet cells being averaged together. The tint is baked into the quad because LightVulkanGraphics has no per-draw tint.

Versions: sprites need LightVulkanGraphics 3.4. The unlit shader and the nearest filter need 3.5; against 3.4 the backend still draws sprites, but with the library's fixed key-light shading and linear filtering (the engine checks `LVG_HAS_TEXTURED_UNLIT` and `LVG_HAS_TEXTURE_FILTER`).

### Precision: render origin

World positions are doubles; LightVulkanGraphics uses floats. The backend subtracts a
*render origin* (the camera position snapped to a 1024 m grid) from every position before
converting. Precision therefore stays high far from the world origin, while static
objects only need re-uploading when the camera crosses a grid boundary.

### Resource lifetime and deferred destruction

LightVulkanGraphics keeps up to two frames in flight and frees custom-mesh buffers
immediately in `destroyMesh`. When an engine mesh or material is destroyed, the backend:

1. invalidates the engine handle at once (later submissions referencing it are rejected);
2. removes the affected baked GPU meshes from the draw list on the next `render()`;
3. queues them for release and calls `destroyMesh` only once `frames-in-flight + 1`
   frames have been rendered, after the library has waited on the fence of the last
   frame that could reference them.

Instanced primitive objects are never destroyed during play (they are hidden and
recycled), and screen texts are hidden rather than destroyed, so neither can be freed
under the GPU. Everything else is released by LightVulkanGraphics' own `cleanup()` when
the backend is destroyed. No path calls `vkDeviceWaitIdle` per frame.

### Workarounds for LightVulkanGraphics 3.2

Three issues found during integration are fixed in LightVulkanGraphics 3.3.0 (see its
CHANGELOG). The adapter checks the
library version at compile time (`LIGHT_VULKAN_GRAPHICS_VERSION_*`) and applies the
workarounds below only when built against 3.2:

1. **Zero-vertex draw with no instanced objects.** If a frame has custom-mesh draws
   (screen text counts) but no flexible-shape objects, `recordCommandBuffer()` reaches a
   fallback `vkCmdDraw(cmd, 0, …)` with no vertex buffer bound, which crashed the Intel
   driver here. The backend keeps one permanently hidden object so the library always
   takes its normal path.
2. **Depth range.** The library's projections use GLM's OpenGL depth range (−1…1) while
   Vulkan clips to 0…1, so only the far half of the depth range is visible. For
   orthographic cameras that hid everything nearer than (near + far) / 2. The backend
   passes adjusted planes so the requested near…far range lands exactly in the visible
   half: n′ = 2n − f for orthographic, n′ = nf / (2f − n) for perspective. (3.2 also
   lost shadows in the nearer half of each light's shadow volume; the adapter cannot
   correct that.)
3. **Swapchain size.** 3.2 has no swapchain-size query, and on Wayland its swapchain
   keeps the window's *initial* logical size even though GLFW reports a larger HiDPI
   framebuffer. The backend reports the window size, which matches on X11, Windows and
   Wayland until a resize.

With 3.3 the backend uses plain near/far planes, adds no placeholder object, and
reports `VkApp::getSwapchainExtent()`. On Wayland HiDPI displays this means rendering
at native resolution (2880 × 1800 instead of 1440 × 900 on the development machine).

## Lit custom meshes, mesh updates and application shaders

**Scene lighting.** `MaterialDescription::lit` (default off) lights a custom mesh with the scene's lights and ambient light, as primitives are
lit, makes it receive their shadows and, unless it is blended, cast them. Without it custom meshes keep the library's fixed key light; emissive
materials stay unlit. It needs LightVulkanGraphics with `LVG_HAS_SCENE_LIT`; with an older library the flag has no effect.
LightVulkanGraphics centres a directional shadow volume on its primitive objects; when a frame has none and meshes cast shadows, the backend
centres an unpinned volume on what the camera looks at.

**Updating a mesh.** `updateMesh` keeps the handle and replaces vertices and indices; the counts and the presence of UVs must not change. The
backend switches the mesh to a ring of three dynamic GPU meshes, so a frame in flight is never overwritten.

**Application shaders.** `createShader` takes a vertex and a fragment SPIR-V file (LightVulkanGraphics 3.6 or later); a material naming it in
`MaterialDescription::shader` draws custom meshes with it. The interface is LightVulkanGraphics' `ShaderSelection::CustomTextured`:

| What | Where |
|---|---|
| Vertex inputs | locations 0-3: position, normal, colour (times the material's `baseColor`), uv (times `textureTiling`) |
| Camera (vertex stage only) | set 0, binding 0: `mat4 model, view, projection` |
| Model matrix | vertex push constant |
| Lights and ambient | set 0, binding 1, as in `flexible_shape.frag` |
| Shadow maps | set 0, binding 2: `sampler2DArrayShadow` |
| `shaderTextures[i]`, i = 0..7 | set 1, binding i; unset ones read white |
| `shaderParameters` (32 floats) | set 1, binding 8: a 9 x 1 RGBA32F texture, texels 0-7, read with `texelFetch` |
| Render origin | texel 8 of the same texture, xyz |

All positions a shader sees are relative to the render origin (see Precision above): add texel 8 to get world coordinates, for example to tile a
texture over the world. A material is skipped while its shader or one of its textures is destroyed. `MaterialDescription::lit` controls only
whether such a mesh casts shadows. Depth is written unless `customMeshAlphaBlending` is set; back faces are culled.

**Swapchain encoding.** `LightVulkanBackend::swapchainIsSrgb()` says whether colours are encoded on the way to the window.

## NullRenderer

`NullRenderer` implements the same interface without any graphics API. It stores
resource descriptions in the same `HandlePool`s, validates custom mesh data, counts
submitted, drawn and rejected objects, lights and texts per frame, and keeps a copy of
the last scene for assertions. It is not a software rasteriser and does not simulate
GPU behaviour.

## CPU assets to GPU resources

```
assets/textures/arena_floor.png       source asset (relative path)
        │ AssetManager::resolve()      → absolute path, existence checked, no ".."
        ▼
MaterialDescription::texture          CPU-side description
        │ RenderResourceCache::material("arena/floor", …)   created once per key
        ▼
MaterialHandle                        engine identifier, shared by many entities
        │ LightVulkanBackend: setObjectTexturePath()
        ▼
LightVulkanGraphics texture cache     GPU image + descriptor, cached by path
```

`RenderResourceCache` owns the handles it creates and releases them through the
renderer in `release*()` or its destructor. Invalidation is explicit: there is no
reference counting or hot reload.

## Fullscreen

`LightVulkanBackend::setFullscreen(bool)` / `isFullscreen()` switch between fullscreen on the primary monitor (at its current video mode) and the window (`glfwSetWindowMonitor`). Leaving fullscreen restores the windowed position and size the window had before. The swapchain follows through the graphics library's own resize handling; call these on the thread that owns the backend. Call them from the frame callback, once the window is showing: on Wayland a window put on a monitor while it is still hidden reports fullscreen but never takes the monitor's size (a black screen), so there is deliberately no "start fullscreen" config option.

`LightVulkanBackend::setCursorCaptured(bool)` / `isCursorCaptured()` hide the cursor and lock it to the window (`GLFW_CURSOR_DISABLED`) for mouse look, or restore it; `InputState::mouseDelta()` then reports unbounded relative movement. Call them from the frame callback on the thread that owns the backend.

## Post-processing

`LightVulkanBackend::setPostProcess(passes)` draws the scene into an off-screen linear RGBA16F target and runs the application's full-screen fragment shaders over it; each pass may sample the scene colour, the scene depth and earlier passes. An empty list restores direct drawing. Screen text is drawn after the last pass. `supportsPostProcessing()` is false unless LightVulkanGraphics has post-processing and was built with its GUI layer (without it, text is part of the scene and would be processed too).
