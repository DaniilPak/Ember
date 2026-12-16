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

Demo controls (fly camera, like an editor viewport):

    drag with either mouse button   look around
    W A S D                         fly forward, left, back, right
    Q / E                           fly down / up
    Shift                           three times faster
    scroll                          move forward or back
    right button + scroll           change fly speed
    Space / B                       throw a ball / drop a box
    Esc                             scene menu: arrows and Return, a digit, or a click

## Lighting

![Lighting gallery](docs/lighting.jpg)

The gallery is a closed room lit by sunlight through a roof opening, two glowing tubes and
a moving lamp. Shadows, bounced light and reflections are traced each frame against the
scene's boxes and spheres and averaged over time. Bounced light is kept in a surface cache
(lighting stored on the shapes themselves), so each pixel needs only a couple of rays. `docs/lighting-off.jpg` is the same frame
with tracing off.

Console variables are set with `-set name=value`:

    r.TracedLighting=0            shadow map and flat ambient instead of tracing
    r.Traced.HistoryFrames=32     frames averaged; more is smoother, slower to react
    r.Traced.SamplesPerPixel=1    rays of each kind per pixel per frame
    r.Traced.DenoisePasses=4      clean-up passes
    r.SurfaceCache.TileSize=32    cache texels along one side of a shape
    r.SurfaceCache.Spread=0.5     how much cache texels share bounced light (smoother, blurrier)
    r.ScreenPercentage=100        size lighting is traced at; edges stay full size
                                  (the window uses 50 on high-density displays)
    r.Sun.AngularRadius=1.2       larger gives softer sun shadows
    r.Bloom.Intensity=0.06        glow around bright things
    r.Visualize=1                 world normals (lighting passes get culled)

## Layout

    Engine/Source/Core          math, logging, console variables, platform helpers
    Engine/Source/App           window and input (Cocoa)
    Engine/Source/RHI           graphics interface, Metal and Null backends
    Engine/Source/RenderGraph   frame graph: pass culling, texture lifetimes, pooling
    Engine/Source/Renderer      render scene, meshes, mesh files, deferred renderer, traced lighting
    Engine/Source/Physics       rigid body solver, ray casts
    Engine/Source/Animation     procedural weapon and camera animation, springs, curves, recoil
    Engine/Source/Engine        world, actors, components, tick groups
    Engine/Shaders              Metal shaders
    Content                     exported models (*.emesh)
    Tools                       content exporters (run inside Blender)
    Programs/Demo               demo scenes
    Programs/Tests              tests
    Programs/EmberBuildTool     C# build tool (reads *.module.json, drives ninja)

A module is a folder with a `Name.module.json` that lists its dependencies and frameworks.
The build tool picks up every `.cpp` and `.mm` file under it.

## Circus

Open `Scenes.command` to start with the scene menu visible. Press Esc to reopen it.
Click a row, use the arrow keys and Return, or press a number while the menu is open.

| Key | View | Command line |
| --- | --- | --- |
| 3 | Full cast | `--scene circus` |
| 4 | Empty stage | `--scene circus-empty` |
| 5 | Pomni | `--scene pomni` |
| 6 | Ragatha | `--scene ragatha` |
| 7 | Jax | `--scene jax` |
| 8 | Zooble | `--scene zooble` |

The original gallery and playground use 1 and 2, the FPS range 9; Quit is the last row.
The individual character launchers and `--scene circus --no-cast` still work.

## FPS range

Open `Range.command`, or `./ember run Demo -- --scene range`: a first-person shooting range
with the AK-47 from `~/Desktop/Blender/AK-47 Blender`. The mouse is captured while you play;
Esc opens the menu and lets it go. Ammunition and fire mode are shown in the window title.

    mouse                look
    W A S D              walk; Shift sprints, C crouches, Space jumps
    Q / E                lean
    left / right button  fire / aim down the sights
    R                    reload (an empty magazine also works the charging handle)
    F                    inspect
    V                    automatic or single fire

The weapon's motion is a rewrite of the two Unity packages on the Desktop for Ember
(`Engine/Source/Animation`). Akila's FPS Framework gives the procedural animation system
(poses that ease in and out, waves, sway, kicks, springs, and animations giving way to
one another) and the values of its assault rifle and player: aiming, sprint, walk, breath,
jump, land, crouch, lean, wall avoidance, camera kick. KINEMATION's FPS Animation Framework
gives the recoil (curves per shot, automatic fire, climb, noise, pushback) and the spring
sway that follows movement. Reload, inspect and draw are keyframed weapon motions played
with the rifle's own bolt and magazine.

The rifle is exported from Blender into `Content/Weapons/AK47.emesh`. Ember has no textures
yet, so the exporter samples the model's texture under each face and reduces it to a few
flat materials:

    /Applications/Blender.app/Contents/MacOS/Blender -b ~/Desktop/Blender/"AK-47 Blender"/ak47.blend \
        --python Tools/ExportWeapon.py -- Content/Weapons/AK47.emesh

Scripted runs can drive it too, for screenshots and checks: `--keys` takes `lmb`, `rmb`,
`shift`, held keys and mouse movement (`dx`, `dy`):

    ./ember run Demo -- --scene range --offscreen --frames 90 --keys 40:+rmb,60:+lmb --screenshot Saved/range.png
