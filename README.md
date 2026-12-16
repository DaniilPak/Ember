# Ember

A small game engine that borrows its architecture from Unreal Engine 5 and none of its
code. C++20 runtime, C# build tool, macOS + Metal for now.

`docs/UE5-Study.md` explains, subsystem by subsystem, what was taken from UE5 and what was
left out.

## Build and run

Needs Xcode command line tools, `ninja` and the .NET SDK.

    ./ember build                 # everything (Development config)
    ./ember test                  # build and run the tests
    ./ember run Demo              # lighting gallery in a window
    ./ember run Demo -- --scene playground     # physics playground
    ./ember run Demo -- --offscreen --frames 120 --screenshot Saved/frame.png
    ./ember build -c Debug

Demo controls: drag to orbit, scroll to zoom, Space throws a ball, B drops a box, Esc quits.

## Lighting

![Lighting gallery](docs/lighting.jpg)

The gallery is a closed room lit by sunlight through a roof opening, two glowing tubes and
a moving lamp. Shadows, bounced light and reflections are traced each frame against the
scene's boxes and spheres and averaged over time. `docs/lighting-off.jpg` is the same frame
with tracing off.

Console variables are set with `-set name=value`:

    r.TracedLighting=0            shadow map and flat ambient instead of tracing
    r.Traced.Bounces=3            surfaces a bounced-light ray may visit
    r.Traced.HistoryFrames=32     frames averaged; more is smoother, slower to react
    r.Traced.SamplesPerPixel=1    rays of each kind per pixel per frame
    r.Traced.DenoisePasses=3      clean-up passes
    r.ScreenPercentage=100        render size (the window uses 50 on high-density displays)
    r.Sun.AngularRadius=1.2       larger gives softer sun shadows
    r.Bloom.Intensity=0.06        glow around bright things
    r.Visualize=1                 world normals (lighting passes get culled)

## Layout

    Engine/Source/Core          math, logging, console variables, platform helpers
    Engine/Source/App           window and input (Cocoa)
    Engine/Source/RHI           graphics interface, Metal and Null backends
    Engine/Source/RenderGraph   frame graph: pass culling, texture lifetimes, pooling
    Engine/Source/Renderer      render scene, meshes, deferred renderer, traced lighting
    Engine/Source/Physics       rigid body solver
    Engine/Source/Engine        world, actors, components, tick groups
    Engine/Shaders              Metal shaders
    Programs/Demo               demo scene
    Programs/Tests              tests
    Programs/EmberBuildTool     C# build tool (reads *.module.json, drives ninja)

A module is a folder with a `Name.module.json` that lists its dependencies and frameworks.
The build tool picks up every `.cpp` and `.mm` file under it.
