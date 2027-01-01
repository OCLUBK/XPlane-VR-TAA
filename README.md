# VR TAA for X-Plane 12

Temporal anti-aliasing inside the headset.

![VR TAA for X-Plane 12: the new panel over an X-Plane sunset, and a simulated comparison of a wing strut with jagged edges and smooth edges](docs/cover.png)

**[Download the plugin](https://github.com/OCLUBK/XPlane-VR-TAA/releases/latest)** (`XPTAA-VR-TAA-1.7.zip`). The green Code button gives you the source code, not the plugin.

## What it does

VR TAA smooths the jagged edges and shimmer you see in VR: panel edges and text, wing struts, fences, buildings, runway lines and distant trees. Each new frame is blended with the previous ones, so fine detail settles down instead of crawling as you move your head.

It works in the cockpit and in flight. The plugin tracks both your head and the aircraft, so the scenery outside is lined up from frame to frame as you fly instead of smearing.

VR only: it changes what you see in the headset. The monitor picture stays exactly as X-Plane draws it when you fly without VR, and none of X-Plane's own settings are changed.

- On/off, sharpness and picture controls in a floating panel that stays open in VR, with a simple and an advanced mode, separate settings for the cockpit and the scenery outside, separate picture settings for day and night, ready-made pictures, and pictures for single aircraft
- Changes apply instantly and are saved
- Commands you can assign to a button or key
- Optional: works with VectorXR and OFXR Bridge frame generation. If one of them is switched on when X-Plane starts, TAA runs first and the generated frames are made from the cleaned-up image. Neither is required, and there is nothing to set up.

## New in 1.7

A new panel: simple if you want quick changes, advanced if you want full control.

![The VR TAA 1.7 panel in Simple and Advanced mode, with numbered explanations of every control](docs/panel-guide.png)

- Simple and Advanced. Simple has three things: on/off, a look and one sharpness slider. Advanced has everything. You switch at the top of the panel, and it remembers your choice. The first time it opens in Simple, unless your cockpit and outside already have separate settings.
- Easier to use with a VR pointer. In Advanced you press a tile, such as Shadows, and two long sliders appear: one for the cockpit, one for outside. Buttons are bigger, - and + buttons make small changes easy, and a white outline shows what you are pointing at.
- Colors you can see in the headset. Cockpit is amber and outside is blue, on a lighter background instead of almost black.
- Each setting has its own Link button. You can link brightness and keep vibrance separate, for example. In 1.6, one button linked everything. "Link all" on the Look tile links the five picture settings together.
- Presets are now called looks, and there is a new one: Original, which keeps X-Plane's own colors. In Simple, a look and the sharpness count for both the cockpit and outside.
- Fixed: VR didn't start at all if X-Plane was run as administrator with the plugin installed, or if `taa.dll` was missing or damaged, for example because a virus scanner removed it. VR now starts, but without TAA, and the panel says why. TAA itself still needs X-Plane to run normally.
- Fixed: in rare cases a changed setting wasn't saved, or settings you had added to `taa.ini` by hand were lost, if another program had the file open at that moment. The plugin now waits and tries again.
- Fixed: closing the panel while holding a slider lost that change the next time you started X-Plane.
- Fixed: if the plugin couldn't write its files when X-Plane started, the status only said "waiting for VR". It now tells you to restart X-Plane.
- TAA itself is the same as in 1.6, so with the same settings the picture and the GPU cost don't change.

## New in 1.6

Tweak your cockpit separately from the scenery outside, all from one view. Both sets of sliders sit next to each other in one floating panel, so you can easily balance the two in VR while you look at the result.

- Separate settings for the cockpit and the scenery outside. Sharpness, brightness, contrast, shadows, highlights and vibrance each have a Cockpit and an Outside slider. For example, you can have crisp gauges and softer scenery, or a brighter cockpit without washing out the sky.
- New panel with both sides next to each other, each with its own ready-made pictures, and wider sliders that are easier to grab in VR.
- "Linked" button. While it's on, both sides move together, like in 1.5.1. Press it to set them separately. If you press it again, Outside takes over the Cockpit values.
- Separate settings also work with Day, Night and Auto, and with "This aircraft".
- The plugin tells the two apart by distance: up to 2.5 m from you is cockpit, from 6 m is outside, and in between it blends. So a wing or a long nose can count as outside. If the two sides are set very differently, you may see the blend on parts of the aircraft.
- With the two sides linked, the picture and the cost are the same as in 1.5.1. Different sharpness costs about 0.1 to 0.15 ms of GPU time in my tests. Different pictures cost about 0.4 ms and about 50 MB of video memory.
- "Reset both pictures" sets the picture sliders on both sides back to 0. Sharpness stays as it is.

## New in 1.5.1

- Fixed: the FXAA, FSR and MSAA hint in the panel, and the same line in the report, could show an old setting. This happened if you changed it before entering VR, or if VR shares X-Plane's normal graphics settings. The picture was not affected.
- If X-Plane is in VR but not set to OpenXR, the status line now tells you to choose OpenXR in X-Plane's VR Hardware settings, instead of "waiting for VR". SteamVR headsets work too, but X-Plane itself has to be set to OpenXR.
- "Save report" now includes X-Plane's own log lines about FXAA, FSR and MSAA.
- TAA itself is the same as in 1.5, so the picture and the GPU cost don't change.

## New in 1.5

- Day and Night picture settings. The picture sliders now have two sets of values, one for day and one for night, and you change whichever is in use. If you keep your old settings file, your current values become Day and Night starts as a copy of them. Sharpness is shared by both.
- Auto switches between the two by the position of the sun: to Night when it is about 3 degrees below the horizon, and back to Day when it comes up again. The picture fades over about three seconds. You can also assign the command `XPTAA/day_night` to a button or key.
- Pictures per aircraft. Choose "This aircraft only" in the panel, and the sliders change just the aircraft you are in, for day and night. It starts from your shared picture, and the plugin switches by itself when you change aircraft. "All aircraft" goes back to the shared picture. Sharpness, and the choice of Day, Night or Auto, are the same for every aircraft.
- Three ready-made pictures: Natural, Vivid and Bright cockpit. Use one as it is or as a starting point for the sliders. Press the same button again to get back what you had before.
- Hints in the panel when X-Plane's VR settings have FXAA on, which blurs the picture, or FSR on with MSAA off, which can bring jagged edges back.
- X-Plane's menus and loading screens keep their own colors. Your picture settings fade in when you are in the aircraft.
- Better outside views. Until now only your head was tracked there, so scenery could look soft while the aircraft moved. TAA now follows X-Plane's camera and the aircraft as well. If what it reads doesn't match the picture, it goes back to the old way by itself.
- "Save report" button for problem reports. It puts your headset, graphics card, settings and the important log lines in one file, `XPTAA\VR-TAA-report.txt`, and takes out your Windows user name and computer name. Nothing is sent anywhere. Please have a quick look at the file before you post it.
- While X-Plane is running, change the picture settings in the panel. The panel now overrides the picture values in `taa.ini`.
- In my tests it costs about the same GPU time as 1.4. If an outside view looks worse than before, set `outside = 0` in `XPTAA\taa\taa.ini` (add the line if you kept your old file), restart X-Plane, and please tell me which view and aircraft it was. Version 1.4 is still available if you prefer it.

## New in 1.4

- Picture controls in the VR panel: Brightness, Contrast, Shadows, Highlights and Vibrance. You see the change while you drag, and it's saved when you let go.
- Shadows brightens dark areas such as a dim cockpit and mostly leaves the sky alone. Highlights tones down bright sky and clouds.
- Everything starts at 0, which gives the same picture as 1.3. "Reset picture" puts all five back to 0 and leaves your sharpness alone.
- They change the whole picture in the headset, not the monitor, and only while TAA is on. If another add-on or script changes X-Plane's gamma or colours, the two add up, so you may want to switch that one off.
- Less wasted work on some headsets. Your lenses can't show the corners of the image. If your headset software says which parts are hidden, TAA now skips them, which saves some GPU time. If it doesn't say, nothing changes.
- Please note: Pimax's own OpenXR doesn't provide that information, so I couldn't test this in a headset when 1.4 came out. I have since tried it briefly through SteamVR's OpenXR, and the edges looked clean. If the edges of your view look rough or jagged, set `mask = 0` in `XPTAA\taa\taa.ini` (add the line if you kept your old file), restart X-Plane, and please tell me which headset you have.
- In my tests the picture controls made no measurable difference to GPU time. Version 1.3 is still available if you prefer it.

## New in 1.3

- Sharper fine detail. Lines thinner than a pixel, such as power lines, antennas, fences and distant runway markings, could fade or disappear in 1.2. They now hold up much better, though they can still soften a little in fast movement.
- Why it happened: a very thin line falls between the pixels in some frames. When that happened, the step that prevents ghosting took it for something that had moved away and erased it. The plugin now recognises thin lines and keeps them.
- Shorter trails behind moving objects while your head or the aircraft is moving.
- Your old sharpness setting may now be too strong. This version keeps more detail on its own, so try turning the sharpness down if the picture looks harsh or small panel text shimmers. I went from 97% to about 20% myself. You can change it in the VR panel while you fly.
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

In my tests at 4152 x 3334 per eye on an RTX 4090, it takes about 1.4 to 3 ms of GPU time per frame and about 420 MB of video memory. Slower cards will take longer.

## Requirements

- Windows and X-Plane 12, in VR through OpenXR (in X-Plane's VR Hardware settings, choose OpenXR, not SteamVR)
- "Enable Depth Reprojection" turned ON in X-Plane's VR graphics settings. TAA needs the depth information and does nothing without it.
- FXAA turned OFF is recommended
- Tip for the cleanest picture: if your graphics card can handle it, try turning both FSR and MSAA OFF in X-Plane's VR graphics settings and let TAA do the smoothing. FSR draws the scene smaller and enlarges it, which can bring jagged edges back before TAA sees the picture. On my setup, FSR on with MSAA off gave jaggies, FSR with MSAA X2 gave none, and both off gave none and looked slightly better. FSR off means more work for the graphics card, so if your FPS drops too much, turn FSR back on and use MSAA X2. You may want a little more sharpness with FSR off.
- X-Plane must NOT be run as administrator, because OpenXR ignores add-on layers then. VR still works, but without TAA.

## Install

1. Close X-Plane.
2. Copy the `XPTAA` folder from the zip into `X-Plane 12\Resources\plugins`.
3. Set the two graphics settings above.
4. Start X-Plane, switch to VR and open Plugins > VR TAA > Show / hide panel.
5. The status line should say "running" ("running, with VectorXR" or "running, with OFXR" if you use one of those).

Updating: copy the new folder over the old one. To keep your settings, including the picture controls, don't overwrite `XPTAA\taa\taa.ini`. Pictures for single aircraft are kept either way.

To uninstall, delete the folder and change the two settings back.

## Known limits

- Propellers, traffic, moving needles and clouds can leave faint trails, because their own movement isn't tracked.
- In outside views, a camera that moves unevenly can still make the picture a little softer. In my X-Plane, the wingman view jumps in VR with TAA on or off, so TAA doesn't cause that and can't fix it.
- X-Plane's start menu, loading screens and Settings keep their own colors, but small windows you open in flight, such as the map, may still show your picture settings.
- While the plugin is loaded, depth is used for TAA (and by VectorXR, if you use it) and not passed on to the headset software. If you rely on depth-based reprojection in your headset software, you will lose it.
- Use VectorXR or OFXR Bridge, not both at the same time. Running both is untested.
- If you use VectorXR's own sharpening as well, turn one of the two down, or the picture can look harsh.
- One user reported good results with X-Plane's own sharpening off and this plugin's sharpness at 100%. That was before version 1.3, which needs less, so start lower.
- The fix for see-through parts goes by how the picture moves, so it can miss plain areas such as clear sky, and may occasionally pick wrong on cockpit parts.
- Skipping the hidden parts of the image (new in 1.4) has only had a short test in a headset: my Pimax through SteamVR's OpenXR. The edges looked clean, and it skipped about 1% of the image. Other headsets may differ.

## Tested on

**By me:** X-Plane 12.4.4, a Pimax headset with Pimax's OpenXR, an RTX 4090 and Windows 11, with OFXR Bridge 0.5.1. I also ran 1.6 briefly through SteamVR's OpenXR, without OFXR. Versions 1.3 to 1.7 have been tested in the default Cessna 172, 1.5 in the default Cirrus SF50 as well, and 1.2 in the EC135. Earlier test versions of 1.5 also flew in the Thranda F33 Bonanza and the vFlyteAir Cessna 150, and test versions of 1.6 in the Thranda F33 Bonanza and the LevelUp 737-700. VectorXR 0.22.0 was only tested with version 1.1 (a short flight).

**Reported working by users:**

- Steam Frame with an RTX 3090
- Quest 3 with VectorXR
- Quest 3 with Virtual Desktop and an RTX 4070 Ti
- Pimax Light
- A Pimax Dream Air SLAM through SteamVR with VectorXR and an RTX 4090 (version 1.5)

**Being looked into:** one user with an HP Reverb G2 (Oasis driver, SteamVR) and an RX 7900 XTX saw blurry scenery when moving their head in the EC135 helicopter. They tried a test version of 1.2 and found it much better. The rotor disc explains part of the blur, but the full cause isn't confirmed.

I have no reports yet of AMD cards working fully well, and quad-view rendering is untested. X-Plane's own eye-tracked foveated rendering gave me a grey, smoky look away from where I was looking, with TAA on or off, so I leave it off. This is still an early release, so reports are welcome, good or bad.

## Feedback

Please open an issue with your headset, graphics card, aircraft, X-Plane version and what the status line says. If something goes wrong, press "Save report" in the panel and attach `XPTAA\VR-TAA-report.txt`. It leaves out your Windows user name and computer name, but have a quick look before you post it.

## Support the project

Built by a simmer, free for every simmer. If it made your skies clearer, help keep it flying. Thank you! ✈️

**[Buy me a coffee](https://buymeacoffee.com/oclubk)**

## How it works, for the curious

It is a normal X-Plane plugin plus a small OpenXR layer that the plugin loads for X-Plane only, with no registry changes. The layer shifts each frame by less than a pixel, then uses X-Plane's depth, your head position and the movement of the aircraft (and of the camera in outside views) to line up earlier frames with the new one before blending. With VectorXR or OFXR, the plugin only changes the loading order inside X-Plane; their own files are not modified. It also checks that movement against the picture and ignores it if the two don't match.

## Building from source

You need the Visual Studio 2022 C++ Build Tools. Run `src\build.ps1`, then copy:

- `bin\XPTAA.xpl` to `XPTAA\64\win.xpl`
- `bin\taa.dll` to `XPTAA\taa\taa.dll`
- `bin\taa.ini` to `XPTAA\taa\taa.ini`

`src\test.ps1` runs the tests without a headset or X-Plane. The plugin test uses the OpenXR loader from SteamVR's default folder. Tests named `blocked` check that VR still starts when something is in the way; the administrator one only runs from an administrator window. The VectorXR checks run if VectorXR is installed and switched on. The OFXR check runs if you put its manifest, with a full library path, in `test\order\XR_APILAYER_OFXRBridge.json`.

| File | What it does |
|---|---|
| `src/plugin.cpp` | X-Plane plugin: menu, panel, aircraft movement, OpenXR setup |
| `src/layer.cpp` | OpenXR layer: jitter, blending, submission |
| `src/world.h` | Lines the scenery and the aircraft up while they move, also in outside views |
| `src/taa.hlsl` | Shaders |

## License

MIT License: free to use, modify and share, including in your own projects. Just keep the license notice with it. See [LICENSE.txt](LICENSE.txt). The OpenXR headers in `include/openxr` are from Khronos, under their own license (Apache-2.0 OR MIT).

VectorXR and OFXR Bridge are separate projects by their own authors, and this plugin is not affiliated with them. Please report problems with the combination here, not to them.

The picture controls and skipping the hidden parts of the image were inspired by OpenXR Toolkit by Matthieu Bucchianeri and Jean-Luc Dupiot. No code was copied from it.

This plugin was developed with the help of Claude, an AI assistant, and tested by me in the headset.
