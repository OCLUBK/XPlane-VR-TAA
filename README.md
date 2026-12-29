# VR TAA for X-Plane 12

Temporal anti-aliasing inside the headset.

![Illustration: jagged edges without TAA, smooth edges with VR TAA](docs/cover.png)

**[Download the plugin](https://github.com/OCLUBK/XPlane-VR-TAA/releases/latest)** (`XPTAA-VR-TAA-1.3.zip`). The green Code button gives you the source code, not the plugin.

## What it does

VR TAA smooths the jagged edges and shimmer you see in VR: panel edges and text, wing struts, fences, buildings, runway lines and distant trees. Each new frame is blended with the previous ones, so fine detail settles down instead of crawling as you move your head.

It works in the cockpit and in flight. The plugin tracks both your head and the aircraft, so the scenery outside is lined up from frame to frame as you fly instead of smearing.

- On/off and sharpness in a floating panel that stays open in VR
- Changes apply instantly and are saved
- Commands you can assign to a button or key
- Optional: works with VectorXR and OFXR Bridge frame generation. If one of them is switched on when X-Plane starts, TAA runs first and the generated frames are made from the cleaned-up image. Neither is required, and there is nothing to set up.

## New in 1.3

- Sharper fine detail. Lines thinner than a pixel, such as power lines, antennas, fences and distant runway markings, could fade or disappear in 1.2. They now hold up much better, though they can still soften a little in fast movement.
- Why it happened: a very thin line falls between the pixels in some frames. When that happened, the step that prevents ghosting took it for something that had moved away and erased it. The plugin now recognises thin lines and keeps them.
- Shorter trails behind moving objects while your head or the aircraft is moving.
- Your old sharpness setting may now be too strong. This version keeps more detail on its own, so try turning the sharpness down if the picture looks harsh or small panel text shimmers. I went from 97% to about 45% myself. You can change it in the VR panel while you fly.
- It costs about the same GPU time. Version 1.2 is still available if you prefer it.

## New in 1.2

- Clearer view through a spinning rotor. In some helicopters, such as the EC135, sky and scenery seen through the rotor could smear when you moved your head.
- Why it happened: the rotor is drawn as a nearly invisible disc that covers the upper part of the view. The plugin took that disc for a solid surface a few metres away, so it lined up the sky and scenery behind it as if they were that close. It now checks how the picture behind such parts really moves. This should also help with other see-through parts that cause the same problem.
- The coloured debug modes now switch off when X-Plane starts, so they can't be left on by accident.
- The fix uses a little more GPU time. It is on by default. If something in your cockpit looks worse than before, set `glass = 0` in `XPTAA\taa\taa.ini` to go back to the 1.1 behaviour (add the line if you kept your old file), and please tell me which aircraft it was.

## New in 1.1

- Works with VectorXR. In 1.0, VectorXR loaded first and TAA had no effect.
- X-Plane's depth is passed on to VectorXR, which uses it to keep the cockpit steady in generated frames.

## Why I made it

I fly in VR, and I wanted proper temporal anti-aliasing in the headset. I tried the add-ons I could find, but on my setup none of them gave me TAA inside the headset itself. So I set out to build something that does only that, and does it for both eyes.

## What it costs

In my tests at 4152 x 3334 per eye on an RTX 4090, it takes about 1.4 to 2.2 ms of GPU time per frame and about 420 MB of video memory. Slower cards will take longer.

## Requirements

- Windows and X-Plane 12, in VR through OpenXR
- "Enable Depth Reprojection" turned ON in X-Plane's VR graphics settings. TAA needs the depth information and does nothing without it.
- FXAA turned OFF is recommended
- X-Plane must NOT be run as administrator, because OpenXR ignores add-on layers then

## Install

1. Close X-Plane.
2. Copy the `XPTAA` folder from the zip into `X-Plane 12\Resources\plugins`.
3. Set the two graphics settings above.
4. Start X-Plane, switch to VR and open Plugins > VR TAA > Show / hide panel.
5. The status line should say "running" ("running, with VectorXR" or "running, with OFXR" if you use one of those).

Updating: copy the new folder over the old one. To keep your settings, don't overwrite `XPTAA\taa\taa.ini`.

To uninstall, delete the folder and change the two settings back.

## Known limits

- Propellers, traffic, moving needles and clouds can leave faint trails, because their own movement isn't tracked.
- In outside views, only head movement is tracked, so scenery may look softer while the aircraft is moving.
- While the plugin is loaded, depth is used for TAA (and by VectorXR, if you use it) and not passed on to the headset software. If you rely on depth-based reprojection in your headset software, you will lose it.
- Use VectorXR or OFXR Bridge, not both at the same time. Running both is untested.
- If you use VectorXR's own sharpening as well, turn one of the two down, or the picture can look harsh.
- One user reported good results with X-Plane's own sharpening off and this plugin's sharpness at 100%. That was before version 1.3, which needs less, so start lower.
- The fix for see-through parts goes by how the picture moves, so it can miss plain areas such as clear sky, and may occasionally pick wrong on cockpit parts.
- VR only. It does nothing on the monitor.

## Tested on

**By me:** X-Plane 12.4.4, a Pimax headset with Pimax's OpenXR, an RTX 4090 and Windows 11, with OFXR Bridge 0.5.1. Version 1.3 has been tested in the default Cessna 172, and 1.2 in the EC135 as well. VectorXR 0.22.0 was only tested with version 1.1 (a short flight).

**Reported working by users:**

- Steam Frame with an RTX 3090
- Quest 3 with VectorXR
- Quest 3 with Virtual Desktop and an RTX 4070 Ti
- Pimax Light

**Being looked into:** one user with an HP Reverb G2 (Oasis driver, SteamVR) and an RX 7900 XTX saw blurry scenery when moving their head in the EC135 helicopter. They tried a test version of 1.2 and found it much better. The rotor disc explains part of the blur, but the full cause isn't confirmed.

I have no reports yet of AMD cards working fully well, and quad-view/foveated rendering is untested. This is still an early release, so reports are welcome, good or bad.

## Feedback

Please open an issue with your headset, graphics card, aircraft, X-Plane version and what the status line says. If something goes wrong, attach `XPTAA\taa\taa.log` and X-Plane's `Log.txt`. Log.txt can contain your Windows user name, so check it first.

## Support the project

Built by a simmer, free for every simmer. If it made your skies clearer, help keep it flying. Thank you! ✈️

**[Buy me a coffee](https://buymeacoffee.com/oclubk)**

## How it works, for the curious

It is a normal X-Plane plugin plus a small OpenXR layer that the plugin loads for X-Plane only, with no registry changes. The layer shifts each frame by less than a pixel, then uses X-Plane's depth, your head position and the aircraft's movement to line up earlier frames with the new one before blending. With VectorXR or OFXR, the plugin only changes the loading order inside X-Plane; their own files are not modified. It also checks the aircraft movement against the picture and ignores it if the two don't match.

## Building from source

You need the Visual Studio 2022 C++ Build Tools. Run `src\build.ps1`, then copy:

- `bin\XPTAA.xpl` to `XPTAA\64\win.xpl`
- `bin\taa.dll` to `XPTAA\taa\taa.dll`
- `bin\taa.ini` to `XPTAA\taa\taa.ini`

`src\test.ps1` runs the tests without a headset or X-Plane. The plugin test uses the OpenXR loader from SteamVR's default folder. The VectorXR checks run if VectorXR is installed and switched on. The OFXR check runs if you put its manifest, with a full library path, in `test\order\XR_APILAYER_OFXRBridge.json`.

| File | What it does |
|---|---|
| `src/plugin.cpp` | X-Plane plugin: menu, panel, aircraft movement, OpenXR setup |
| `src/layer.cpp` | OpenXR layer: jitter, blending, submission |
| `src/world.h` | Lines the scenery up while the aircraft moves |
| `src/taa.hlsl` | Shaders |

## License

MIT License: free to use, modify and share, including in your own projects. Just keep the license notice with it. See [LICENSE.txt](LICENSE.txt). The OpenXR headers in `include/openxr` are from Khronos, under their own license (Apache-2.0 OR MIT).

VectorXR and OFXR Bridge are separate projects by their own authors, and this plugin is not affiliated with them. Please report problems with the combination here, not to them.

This plugin was developed with the help of Claude, an AI assistant, and tested by me in the headset.
