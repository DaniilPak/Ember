# What Ember takes from UE5

Notes from reading Unreal Engine 5.8.4 (`~/Desktop/UnrealEngine`). Paths are relative to
`Engine/Source/Runtime/`. Ember copies no code; each section says what UE does, what Ember
keeps and what it leaves out.

## Language split

UE: the runtime is C++, the build and automation tools are C# (`Programs/UnrealBuildTool`),
and every module describes itself in a `*.Build.cs` file.

Ember: the same split. The runtime is C++20 (Objective-C++ only where it touches Cocoa or
Metal). `Programs/EmberBuildTool` is C#: it reads each module's `*.module.json`, writes a
ninja file and runs it.

## Frame graph (UE: RDG)

Read: `RenderCore/Private/RenderGraphBuilder.cpp`, `RenderCore/Public/RenderGraphPass.h`,
`RenderCore/Private/RenderGraphResourcePool.cpp`.

What UE does:
- A frame is built as a list of passes. Each pass declares the textures and buffers it
  reads and writes before any GPU work happens.
- Textures created through the graph are only descriptions. Memory is assigned at execute
  time, for the span between the first and last pass that uses the texture, so two
  textures whose spans don't overlap can share memory.
- `Compile()` marks every pass as culled, then walks back from the passes whose output
  leaves the graph (external or extracted resources) and un-culls everything they depend
  on. Each resource remembers its last producer, which is how a pass finds its dependencies.
- `Execute()` begins and ends render passes itself and inserts the state transitions
  between passes.

Ember keeps: declare-then-execute passes, virtual textures, last-producer dependencies,
culling from the outputs, pooled textures reused inside a frame, graph-owned render pass
begin/end. See `Engine/Source/RenderGraph`.

Ember leaves out: buffers, async compute, parallel pass execution, pass merging and
explicit state transitions (Metal tracks those itself; a D3D12 or Vulkan backend would add
them in `RenderGraph::Execute`).

## Graphics interface (UE: RHI)

Read: `RHI/Public`, `NullDrv/Public/NullRHI.h`.

UE puts one interface over every graphics API and ships a null backend for running
without a GPU. Ember does the same at small scale: `rhi::Device` and `rhi::CommandList`
with a Metal backend and a Null backend. The Null backend lets the frame graph tests run
headless.

## Game world and render scene

Read: `Engine/Public/PrimitiveSceneProxy.h`, `Renderer/Private/ScenePrivate.h`,
`RenderCore/Public/RenderingThread.h`.

What UE does: the renderer never reads game objects. Each visible component creates a
proxy that lives in the render scene (`FScene`). The game thread changes it only by
queueing render commands, and dirty transforms are sent once at the end of the frame.

Ember keeps: `RenderScene` holds proxies, components talk to it only through
`RenderCommandQueue`, and transforms are sent once per frame.

Not done yet: the queue is drained on the same thread. The boundary is in place so a
render thread can be added without touching gameplay code.

## Deferred renderer

Read: `Renderer/Private/DeferredShadingRenderer.cpp`, `ShadowDepthRendering.cpp`,
`LightRendering.cpp`.

UE's frame order, reduced to what Ember implements: shadow depths, base pass into the
GBuffer, lighting from the GBuffer, tonemap. Ember's lighting is one directional light
with a filtered shadow map, up to 16 point lights, a GGX surface model and sky ambient.

Left out: Lumen, MegaLights, Nanite, virtual shadow maps, translucency, temporal
anti-aliasing. These are the next rendering milestones, in cheaper forms.

## Tick groups

Read: `Engine/Classes/Engine/EngineBaseTypes.h` (`ETickingGroup`),
`Engine/Private/TickTaskManager.cpp`, `Engine/Private/LevelTick.cpp`.

What UE does: every actor and component owns a tick function assigned to a group. The
groups run in a fixed order around the physics step: PrePhysics, StartPhysics,
DuringPhysics, EndPhysics, PostPhysics, PostUpdateWork. Things spawned mid-frame are
picked up by a catch-up pass.

Ember keeps: the four gameplay groups in the same order, with physics stepped between
PrePhysics and PostPhysics and results copied into actors before PostPhysics runs.

Left out: tick prerequisites, tick intervals, parallel ticking.

## Physics (UE: Chaos)

Read: `Experimental/Chaos/Private/Chaos/PBDRigidsEvolutionGBF.cpp`
(`AdvanceOneTimeStepImpl`), `Chaos/Collision/PBDCollisionSolver.h`,
`Chaos/Island/IslandGroupManager.cpp`, `Experimental/Chaos/Private/PBDRigidsSolver.cpp`.

What Chaos does in one step:
1. Integrate forces into velocities and predict new positions.
2. Detect collisions at the predicted positions: broad phase, then contact manifolds
   whose points are stored relative to each body.
3. Group touching bodies into islands.
4. Solve positions: several passes that push contact points apart and track the total
   push per point. Static friction is solved here too, limited by that push.
5. Solve velocities: restitution and sliding friction.
6. Put islands that have stopped moving to sleep.

Two details in `Chaos/Collision/PBDCollisionContainerSolver.cpp` turned out to matter
(`PBDCollisionSolverSettings.h` holds the defaults):
- Friction is only solved in the last 4 of the position passes, at half stiffness. Ember's
  first version solved it in every pass and a six-box stack rocked itself over.
- Shock propagation: in the last 3 position passes, the body of each pair that is closer
  to the ground is made heavier, so corrections travel up a stack and stay there.

The game runs physics at a fixed step and blends between the last two results for
rendering.

Ember keeps that whole loop with its own code: predict, sweep-and-prune broad phase,
box and sphere manifolds stored in body space, position solve with accumulated push,
friction kept inside the friction cone, shock propagation, velocity solve, islands by
union-find, sleeping, fixed step with interpolation. See `Engine/Source/Physics`.

Left out: joints, convex hulls and triangle meshes, continuous collision for fast
objects, a physics thread, the projection phase.

## Console variables

Read: `Core/Public/HAL/IConsoleManager.h`.

UE registers named, typed variables from anywhere in the code and lets them be changed
from the console, config files or the command line. Ember keeps the registry
(`TCVar<T>`), text commands and `-set name=value` on the command line. There is no
in-game console window yet because there is no text rendering.

## Dynamic lighting (Lumen)

Read: `Renderer/Private/Lumen/` (`LumenScreenProbeGather.cpp`, `LumenReflections.cpp`,
`LumenSurfaceCache.cpp`, `LumenSceneDirectLighting.cpp`) and `Shaders/Private/Lumen/`.

What UE does:
- Keeps a simplified copy of the scene to trace rays against: distance fields per mesh and
  for the whole scene, or the hardware ray tracing scene. Rays never touch full-detail
  triangles in the software path.
- Caches lighting on that simplified scene (the surface cache), so a ray that hits a wall
  can read "how bright is this wall" instead of lighting it from scratch.
- Gathers bounced light at screen probes placed every few pixels, picks ray directions
  where light is likely to come from, then filters in space and over time.
- Traces reflections separately, with their own spatial and temporal denoiser.
- Glowing materials light the scene through the same rays; no light object needed.

What Ember keeps:
- A simplified scene for rays: here simply the boxes and spheres themselves, tested
  exactly, under a tree of bounding boxes rebuilt each frame so a ray tests only a few of
  them (`TraceCommon.metal`, `BuildTraceTree`).
- A surface cache (`SurfaceCache.metal`): every shape owns six tiles of a texture atlas, one
  per side, holding the light arriving there. Each frame every texel aims at the lights
  and sends one ray off at random; where that ray lands it reads the cache again, so
  any number of bounces builds up over a few frames for the price of one ray. Texels share
  bounced light with their neighbours, which stands in for Lumen's radiosity probes.
- Final gather per pixel (`TracedLighting.metal`): one ray for bounced light, answered by
  the cache where it lands, and one for reflections. Dull surfaces skip the reflection ray
  and reuse the bounced-light ray, as Lumen does above a roughness limit.
- Reflections of things on screen read last frame's finished image, which is sharper than
  the cache. Off screen they take the cache plus a fresh sun shadow ray.
- Averaging over time by reprojecting last frame, and a spatial clean-up pass that only
  mixes pixels on the same surface (`Denoise.metal`).
- Glowing shapes that light the scene. Rays aim at them on purpose, which is far less
  noisy than waiting to hit them by chance.
- Soft shadows from the size of the light: a shadow ray goes to a random point on the sun
  disc or the bulb.
- Lighting traced at a lower resolution than the geometry (`r.ScreenPercentage`), brought
  back up by matching each pixel to low-resolution results on its own surface
  (`Upsample.metal`).
- Reflections and highlights averaged over a few frames only, the matte part over many.
  Without the split a moving lamp smears across every mirror, or mirrors sparkle.

What Ember leaves out:
- No screen probes: every lighting pixel traces its own rays, so cost grows with
  resolution.
- The cache has one fixed resolution per shape (`r.SurfaceCache.TileSize`), so a large
  wall gets coarse texels; Lumen sizes cards by distance.
- A cache row belongs to a shape's position in the list: removing a shape shifts the rows
  after it, which then take a moment to settle again.
- No distance fields or triangle tracing: only boxes and spheres are visible to rays.
- No motion vectors: lighting on moving objects and their shadows trails behind by up to
  `r.Traced.HistoryFrames` frames.

