# SCCT-Repack

THIS IS EXPERIMENTAL TOOL ONLY!

Current version can reliably replace textures and sounds.</br>
Static meshes can be edited, including topology changes (subdivision, added/removed faces); test edited meshes in game.

Unpack and pack Splinter Cell Chaos Theory archives from the command line:

- **UMD** — `dynamic-pc.umd` (game data archive)
- **UTX** — textures (PNG)
- **USX** — static meshes (OBJ, BIN)
- **UAX** — sound cues (JSON; WAV / OGG on stock UE2)
- **UKX** — skeletal meshes / animations (JSON, BIN)
- **SM0 / LM0 + SS0 / LS0** — Dare Audio banks (PCM / UBI IMA / OGG)

Decoded exports:

- **UTX Texture** → **PNG** plus a `.bin` template. Unmodified PNGs pack back as the original serial bytes (fonts/UI stay intact). Edited PNGs are recooked (DXT1/DXT3/DXT5/RGBA8/…)
- **USX StaticMesh** → **OBJ** (v2: positions, UVs, normals, vertex colors, one group per material section) plus a `.bin` template. Pack rebuilds the vertex / index / wireframe / section streams from the OBJ (any topology, up to 65535 vertices); collision stays on the template. See [StaticMesh OBJ](#staticmesh-obj)
- **UAX Sound** → **JSON** Dare cue records (`cue_id`, `bank_id`, optional streamed `.bin` name, extra bytes). These are play/stop events, not WAV samples
- **UKX MeshAnimation** → **JSON** (bones, sequence names/frames/rate/notifies, motion-chunk headers; compressed analog keys stay as `analog_hex`). Skeletal meshes and notifies stay as engine serial `.bin`
- **SM0 / SS0** → **WAV** (PCM16 and UBI IMA) or **OGG**. Keep `MAPS.SM0` next to the `*.SS0` files (or `MAPS.LM0` next to `*.LS0`). If the map is not in that folder, unpack/pack asks for the path (or takes `--map`). Unpacking a map writes streams from every companion SS0. Unmodified WAV/OGG files pack back as the original stream bytes; edited PCM/IMA/OGG is recooked (internal SM0 PCM must keep the same byte size)

Keep each StaticMesh `.bin` next to its `.obj`; packing reads both.

Requires Python 3.10+ and Pillow, or a compiled EXE.

For compiling remaster DLL MinGW-w64 i686 g++ and windres are needed.

## Splinter Cell Chaos Theory Remastered

With use of SCCT-Repack I was able to prepare some quality improvements for Splinter Cell Chaos Theory:

- With [Enhanced SCCT](https://github.com/Joshhhuaaa/EnhancedSCCT) installed (`System\plugins\EnhancedSCCT.asi`, detected automatically), the fixes Enhanced SCCT also makes are left to it and turned off in the remaster (`HighFpsForcedTickrate` soft body fix, the 4K Bink video texture and the Direct3D device kept on alt-tab).
  - Additonaly in `Remaster.ini` there is new `[Mods]` section to override some of Enhanced SCCT features:
    - `OverrideBloomAndPyramid=1` forces to use remastered glow and bloom (`[Bloom]` and `[Pyramid]`).
    - `VisionNoiseRateScale=3` makes the night vision, thermal and EMF grain change three times as often as Enhanced SCCT's 30 times per second. This lowers perceived amount of noise during vision modes.
- Support for UMD archives >8GB instead of roughly 2GB.
- AI 4x upscaled albedo textures with various models (Remacri, HDCube, UltraSharp, AoMR).
- New high resolution (4x) normal (PBRnxt) and specular (FrankenMap MMG) maps mixed with original ones for a look faithful to the original.
- New static meshes in all levels that are using either CC0/CC4 free models or game ones but decimated, smoothed and with baked normals for best quality. Includes also meshes built-in into level geometry like arched windows, cables or ropes. Overall updated 3621 meshes (~38% of all).
- Remastered bloom (progressive mip-chain bloom) without blocky artifacts or shimmering when the camera moves, at any resolution.
- New high resolution pyramid mips for high quality vision modes.
  - Thermal vision heat glow follows the pyramid size, so hot objects get less blooming at higher sizes (`ReduceThermalBlooming=1` in `[Pyramid]`, default; `0` keeps the original wide heat glow).
- Soft shadows blurred at full resolution: no flickering when the camera moves, no halos or blocky edges around characters (Shader Model 3, all shadow qualities).
- High FPS physics fix (`HighFpsForcedTickrate=35` in `Remaster.ini`).
  - Fixes ropes / hanging objects that are swaying too fast due to too high tickrate.
  - Possibly also solves issues with NPC pathfinding on high FPS.
- Alt-tab / resolution change resets the Direct3D device instead of recreating it, so the Shader Model 3 shaders are not cached again ("Caching shaders").
- Bink videos support up to 4K (stock is 640×480).
  - Upscaled Bink videos (4K or 1080p) are available in installer and described in [installation details](#installation-of-remastered-version).
- Localization support (includes all retail and fan translations).
  - You can pick separate languages for in-game text, audio and subtitles (`[Localization]` options in `Remaster.ini`).
  - Custom fonts are supported.
  - If given text / audio / lipsync is NOT localized it will fallback to english (int) language.
  - If given speaker name is NOT localized it will fallback to english (int) language version.
  - Requires additional files download described in [installation details](#installation-of-remastered-version).

  | Language   | Code | Type     | Text / Subtitles | Audio  | Lipsync | Video transcript | Barks transcript | Font     |
  | :--------: | :--: | :------: | :--------------: | :----: | :-----: | :--------------: | :--------------: | :------: |
  | Czech      | cze  | fan      | YES              | NO     | NO      | AI<sup>3</sup>   | AI<sup>3</sup>   | custom   |
  | German     | deu  | built-in | YES              | YES    | YES     | AI<sup>2</sup>   | AI<sup>2</sup>   | built-in |
  | Spanish    | esp  | built-in | YES              | YES    | YES     | AI<sup>2</sup>   | AI<sup>2</sup>   | built-in |
  | French     | fra  | built-in | YES              | YES    | YES     | AI<sup>2</sup>   | AI<sup>2</sup>   | built-in |
  | Hungarian  | hun  | fan      | YES<sup>1</sup>  | NO     | NO      | AI<sup>3</sup>   | AI<sup>3</sup>   | built-in |
  | English    | int  | built-in | YES              | YES    | YES     | AI<sup>2</sup>   | AI<sup>2</sup>   | built-in |
  | Italian    | ita  | built-in | YES              | YES    | YES     | AI<sup>2</sup>   | AI<sup>2</sup>   | built-in |
  | Polish     | pol  | retail   | YES              | YES    | YES     | AI<sup>2</sup>   | AI<sup>2</sup>   | custom   |
  | Portuguese | prt  | fan      | YES              | NO     | NO      | AI<sup>3</sup>   | AI<sup>3</sup>   | built-in |
  | Russian    | rus  | retail   | YES              | YES    | NO      | AI<sup>2</sup>   | AI<sup>2</sup>   | custom   |
  | Slovak     | svk  | fan      | YES<sup>1</sup>  | NO     | NO      | AI<sup>3</sup>   | AI<sup>3</sup>   | custom   |

  <sup>1</sup> - Some of guards conversations were translated with AI from English text as they were missing<br>
  <sup>2</sup> - Transcript from audio files with use of [Whisper](https://github.com/openai/whisper) AI<br>
  <sup>3</sup> - AI translated from english audio transcript as audio is not available for this language

- REMASTER tab in the game settings menu (with Enhanced SCCT: second tab row, next to ENHANCED; without it: the fourth tab of the first row). SAVE writes `Remaster.ini` and applies the changes at once. Some settings stay in `Remaster.ini` only.
  - The remaster's own texts (new menu entries, the REMASTER page) are translated for every supported language in `System\Localization\Remastered.<lang>` (UTF-8, `Key=Text`; a missing key falls back to `Remastered.int`).
  - Its sections: GAMEPLAY (goggles light colour, Blacklist indicators, reactive shoulder light, skip PRESS ANY KEY), SUBTITLES, GRAPHICS (pyramid size, reflection quality, improved ocean, footprints), CAMERA and COLOR CORRECTION.
- Customizable dialog subtitles overlay for all supported languages (`DisplayDialogs=1` in `Remaster.ini`).
  - Conversation lines are displayed at the bottom of the screen, synced to the spoken audio.
  - Configurable speaker name display, text language, color, size, position and backdrop.
  - Echelon comms are disabled by default `DialogShowEchelonComms=0` as they are displayed in comms box anyway.
  - BINK videos transcript subtitles: `DialogShowVideos=1` in `Remaster.ini`.
    - Video subtitles have **separate font settings** with prefix `DialogVideo` in `Remaster.ini`.
    - Requires additional files download described in [installation details](#installation-of-remastered-version).
  - NPC barks / callouts subtitles: `DialogShowBarks=1` in `Remaster.ini`.
    - Requires additional files download described in [installation details](#installation-of-remastered-version).
  - Subtitles only for conversations spoken in a native language (the game's USE NATIVE LANGUAGES option): `DisplayOnlyNativeDialogs=1` in `Remaster.ini`. NPC barks in a native language are shown too; Echelon comms, interrogations and English barks are not. Video subtitles still follow `DialogShowVideos`.
  - In-game subtitles are hidden while the minimal HUD is on (`MinimalHUD`, REALISTIC, I AM A SPLINTER CELL); set `AllowInGameSubtitlesOnMinimalHud=1` in `Remaster.ini` to show them. Video subtitles are not affected.

https://github.com/user-attachments/assets/85f0b06d-1161-422d-8518-6895ae9627e9
- Added depth of field that uses linearized depth to blur out-of-focus objects and supports autofocus feature - configurable in `Remaster.ini`.
  - Always on in first person mode (`ApplyDoFToFirstPersonMode`), at half the strength by default (`FPPDoFStrengthMultiplier`; aiming keeps the full strength).
  - Can be enabled in TPP and FPP views while aiming (`ApplyDoFToAiming` in `Remaster.ini`) and in the camera views - EEV, sticky cameras and the optic cable (`ApplyDoFToCameras`).
  - With MSAA on, the scene keeps it: the game's multisampled depth is resolved for the blur (NvAPI on NVIDIA, RESZ on AMD / Intel; not on AMD's newer amdxn32 driver, which crashes in it). Where the driver cannot do that, the scene is drawn without MSAA while depth of field is on and [SMAA](https://github.com/iryoku/smaa) (1x, Ultra preset, edges found from both colour and depth) anti-aliases it instead.
- Configurable field of view (`FieldOfView` in `Remaster.ini`: horizontal degrees on a 16:9 screen, 70 - 120, the game's own is 91 - 75 at 4:3, widened by Enhanced SCCT; also in the REMASTER settings tab). Zooming (binoculars, sniper scope) still works.
- Colour correction of the 3D view (`[ColorCorrection]` in `Remaster.ini`, also on the REMASTER settings tab): exposure, gamma, contrast, saturation and temperature, before the HUD, menus and subtitles. Each view has its own values: the normal view, night vision (`NightVision*`), thermal vision (`ThermalVision*`) and EMF vision (`EMFVision*`); on the settings page the arrows under the preview picture pick the view to set.
- Real reflections on flat ground surfaces: wet ground, puddles, pools and polished floors that showed the game's baked cubemaps reflect the scene around them. Their resolution is `ReflectionQuality` in `[Effects]` (100 / 75 / 50 / 25 % of the screen's, default 50).
- Improved ocean on Lighthouse, Cargo Ship and Battery (`ImprovedOcean` in `[Effects]`, default 1; also on the REMASTER tab's GRAPHICS page): the flat sea is replaced by a simulated one (Tessendorf's FFT waves on a thread of their own, moving swells, foam that builds on breaking crests and drifts with the waves), lit by the level's sky (its colour, the moon's or the sun's glitter path) and with animated caustics on Lighthouse. On Lighthouse the sea also mirrors the sky box's backdrop (mountains, clouds, lightning) as flat water would, whatever the reflection quality. Frozen in the screenshot mode and the pause menu.

https://github.com/user-attachments/assets/79e14e15-0cb7-4de0-b83e-34f0724041d3

https://github.com/user-attachments/assets/dc9044ad-352a-4409-b14f-470d21715286
- Footprints (`Footprints` in `[Effects]`: 0 OFF, 1 ON, 2 ON WITH HEAT, the default; also on the REMASTER tab's GRAPHICS page): Sam and the NPCs leave footprints in soft ground surfaces, placed where each foot is planted and pressed into the ground. Footprints can carry over dirt, mud or water leaving traces on hard ground surfaces. When heat is enabled (default option) the footprints are also visible for short time in thermal vision and decay over time.
- Option to disable cargo ship camera sway (to do that set `DisableCargoShipSway=1` in `Remaster.ini`).
- Option to disable the fish-eye warp effect (to do that set `DisableFishEyeVision=1` in `Remaster.ini`).
- Option to modify pistol / rifle accuracy:
  - by setting focused reticle spread (weapon base accuracy) (`PistolAccuracyBase` / `RifleAccuracyBase` in `Remaster.ini`),
  - by adjusting reticle movement penalty multipliers (`PistolMoveSpeedPenaltyMult` / `RifleMoveSpeedPenaltyMult` in `Remaster.ini`),
  - by adjusting reticle settle time multipliers (`PistolReticleSettleMult` / `RifleReticleSettleMult` in `Remaster.ini`).
- Custom loadouts in the mission briefing (`EnableCustomLoadouts` in `Remaster.ini`). With it picked, the equipped-gear list edits the kit in two tabs (the last row switches): WEAPONS (SC pistol ammo, launcher, foregrip, sniper and shotgun attachments with their ammo, wall mines, BRING SC-20K: YES by default; NO leaves the rifle and everything it needs behind) and GADGETS (sticky camera and shocker, airfoil rounds, gas, frag, flash and smoke grenades). Left click an item adds one, right click removes one. CUSTOM is always the last entry, after the loadouts another mod lists (Enhanced SCCT). It is not offered on Enhanced SCCT's ELITE difficulty: there the ELITE loadout itself becomes the "no items" kit (see below), with BRING SC-20K: YES by default.
  <p align="center">
    <img src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/loadout.gif?raw=true" width="80%">
    <br>
    <b>Custom loadout (interactive)</b>
  </p>
- Option to display current mission statistics - same screen that is displayed after end of the level (`EnableOpsatStatistics` in `Remaster.ini`).
- OPSAT menu centering (`EnableOpsatCentering` in `Remaster.ini`): the OPSAT main menu is moved up to the middle of its panel vertically.
- Bathhouse vent fix (`FixBathhouseVentEnemySpotted` in `Remaster.ini`): in Bathhouse, the night vision guard below the vent room seeing Sam crawl in the vent no longer counts as TIMES IDENTIFIED AS INTRUDER (the guard still reacts the same way).
- Smoke is now visible in front of mirrors, glass and lights (`FixParticleSorting` in `Remaster.ini`).
- Seoul 2's moon in night vision (`FixMoonInNightVision` in `Remaster.ini`): the moon in Seoul 2's night sky also shows in night vision, with a soft glow around it.
- Seoul 2 as its own mission: once Bathhouse is unlocked, the mission list shows SEOUL 2 after SEOUL. It will start with all objectives from Seoul 1 filled and ghost statistics.
- Reactive shoulder light (`EnableReactiveShoulderLight` in `Remaster.ini`), as in Double Agent v1: the radio light on Sam's shoulder keeps its colour while he is hidden, turns yellow while he is lit enough for the guards to see him and red once he has been identified as an intruder, an alarm has been raised or a body has been found (the statistics that lower the mission rating). Red stays until the end of the level. Not used on I AM A SPLINTER CELL.
- Goggles light colour (`GogglesLightColor` in `Remaster.ini`, also on the REMASTER tab's GAMEPLAY page), as in ThirteenAG's Widescreen Fix: Sam's goggle and suit lights in any colour instead of green (`Default` or RRGGBB; on the page: DEFAULT, CUSTOM or one of the Widescreen Fix's colours - topaz, Voron red, navy, pink, violet, white, gold, amber, ghost blue - which sets CUSTOM's R, G, B sliders, with the three goggle lights shown in that colour; moving a slider picks CUSTOM) (the shoulder light too while the reactive shoulder light is not orange or red).
- Blacklist indicators (`BlacklistIndicators` in `Remaster.ini`), as in the Widescreen Fix: the suit lights glow in the shadows and fade the more visible Sam is, as in Splinter Cell: Blacklist (`2`: the other way round). Not used on I AM A SPLINTER CELL.
- Option to skip PRESS ANY KEY TO CONTINUE once a level has loaded (`SkipPressAnyKeyToContinue` in `Remaster.ini`), as in the Widescreen Fix.
- Minimal HUD (`MinimalHUD` in `Remaster.ini`): only the reticle, the interaction box (top right), mission countdowns and the gadget selection while Ctrl is held stay on screen.
- Added proper first person camera mode for whole game.
  - All Sam's actions were verified in FPP view and updated for immersive feel.
  - Movement was adjusted in FPP (sidestepping, aiming, move on pipes, corner peek).
  - FPP view can be enabled for any difficulty in Remaster.ini with EnableFirstPersonMode=1.
  - Co-op always uses the original camera: both games simulate both players in step, so a first person camera on one side only ends the session (a desync).
  - Saves are mostly compatible between TPP and FPP ones. There could be initial camera cut to new perspective though.
- Screenshot mode (`EnableScreenshotMode` in `Remaster.ini`): press F2 in a level (or the key set in `ScreenshotModeKey`, or bound on the REMASTER tab: click SCREENSHOT MODE KEY and press a key) to freeze the game and take pictures with a free camera. Not available in co-op (it would break the session).
  - The HUD, menus and subtitles are hidden; game input (pause menu, quick save / load, actions) is blocked until the mode ends.
  - Camera: focal length (field of view), digital zoom, roll, vision mode (normal, night vision, thermal, EMF; the game's own vision keys work too), the goggles' fish-eye effect (starting as the `DisableFishEyeVision` setting is), ISO (brightness and film grain), camera speed.
  - Depth of field: aperture (f/1.4 - f/22) and a focus point (click the picture, or the middle).
  - Color: filters (black & white, sepia, noir, cold, warm, vintage), exposure, contrast, saturation, temperature, tint, vignette.
  - Controls: right mouse + mouse to look, WASD to move, Q / E down / up, Shift / Ctrl faster / slower, wheel for the camera speed, Tab for the next tab, H to hide the panel, Enter for a screenshot, Esc or the screenshot mode key to go back to the game.
  - Screenshots are saved as PNG (without the panel) in `System\Screenshots`.
  - The panel opens in the bottom right corner (drag it by its title or its help text), keeps its size and place at any resolution and is translated for every supported language.
- Added new difficulties (`EnableCustomDifficulties` in `Remaster.ini`), listed after the difficulties another mod adds (Enhanced SCCT's ELITE):
  - HARDCORE
    - based on EXPERT
    - saving is disabled
    - custom loadout is changed to "no items"
    - "no items" has a BRING SC-20K row (NO by default): with NO, Sam starts with the SC pistol only, and SC-20K ammo and launcher rounds stay on the ground
  - REALISTIC
    - based on HARDCORE
    - minimal HUD is enforced
    - limited hack time to 40% of expert
    - limited OCP charges to 10
      - charge level is visible by light indicator on SC pistol as it goes darker with every shot
      - when light turns orange it means that SC pistol has no more charges
    - alarms/bodies found/cameras spotting are counted as intruder detected
    - guards fighting with Sam are also counted as intruder detected
    - mission statistics in OPSAT can be opened only 3 times per level (uses left are shown in the menu, the entry is removed after the last one)
  - I AM A SPLINTER CELL
    - based on REALISTIC
    - FPP camera is enforced
    - limited hack time to 25% of expert
    - limited OCP charges to 5
    - mission statistics in OPSAT are disabled
    - reactive shoulder light is disabled (the light keeps its own colour)
    - Blacklist indicators are disabled
- Split-screen co-op (requires Enhanced SCCT and set SPLIT SCREEN row of the co-op CREATE GAME page: OFF, VERTICAL or HORIZONTAL).
  - Creating a co-op game with it on puts the game (player 1: keyboard and mouse) in its half of the monitor and starts a second copy of the game (player 2: controller only) in the other half, which joins at once (through Enhanced SCCT's join, with or without Steam running). Until player 2's game shows, the screen behind player 1's window is black.
  - Player 2 plays as the profile "Player 2" (made when missing, in its own save folder next to the game's); its game starts with its own Enhanced SCCT settings (windowed, controller input in the background) and logs to `Remaster_P2.log`.
  - Player 2's game never takes the focus (but for a moment while it starts) and reads no mouse or keyboard, so the keyboard and mouse stay with player 1; player 1's game takes no controller input meanwhile.
  - Music plays in player 1's game only; a sound both games play (a spoken line, rain, a shot...) plays once: in the game of the player nearer to it, or in player 1's game when it has no position (`SharedSounds`: `0` = off).
  - The menus' background video fills each half (cut at the sides).
  - Subtitles (and video transcripts) are shown once, by player 1's game, at the bottom middle of the whole screen, for the lines either player hears; player 2's game shows none.
  - Backing out of the co-op session or closing player 2's game ends the split screen: player 2's game is closed and player 1's window goes back to fullscreen, borderless or windowed as it was.
- <a name="models"></a>Updated Sam and NPC models and textures.
  - Requires download of UMD_Remastered.zip in installer.
  - Sam models (GLB and FBX) can be downloaded for further modification [HERE](https://downloads.scct-remaster.workers.dev/Files/SamModels.zip).

https://github.com/user-attachments/assets/ca4c7205-b2ec-4776-8145-eb5db40d1d36

Modification was tested on Steam and Ubisoft Connect version but should work with any DRM version.

### Installation of remastered version

- Just download and run `remaster_installer.exe` from [Releases](https://github.com/dwojtasik/SCCT-Repack/releases/latest).

  <p align="center">
    <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/installer.jpg" width="60%">
    <br>
    <b>Installer screen</b>
  </p>

  - In case of Windows Security virus detection in [Enhanced SCCT](https://github.com/Joshhhuaaa/EnhancedSCCT) *.7z archive, installer will prompt to add temporary exception:

    <p align="center">
      <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/installer_virus.jpg" width="40%">
      <br>
      <b>Virus exception prompt</b>
    </p>
- If ThirteenAG's Widescreen Fix is found in the game while Enhanced SCCT or the remaster patch is being installed, the installer lists its files and asks to remove them first. Enhanced SCCT already includes the fix, and the fix's own ASI loaders (`System\msvfw32.dll`, `System\msacm32.dll`) take the game's file calls: Enhanced SCCT's settings then show raw text names (`<?int?Localization\Enhanced...?>`) and the REMASTER tab is missing.
- Files that can be installed with installer:
  - [Enhanced SCCT](https://github.com/Joshhhuaaa/EnhancedSCCT) - A major patch for Splinter Cell: Chaos Theory, fixing bugs and adding gameplay improvements.
  - Remastered and large UMD files support patches from this repository.
  - `UMD_Remastered.zip` with updated static meshes, textures and synced vertex streams in *.SCL levels.
  - `Localization.zip` with all translations, custom fonts and transcripts for the game (with the remaster patch only: ticked, or installed before).
  - Audio files for your selected languages.
  - AI upscaled BINK Videos, in 4K or 1080p:
    - 4K / 1080p 60FPS story videos with all language tracks, upscaled with [FlashVSR+](https://github.com/OpenImagingLab/FlashVSR_Plus) and interpolated with [Practical-RIFE](https://github.com/hzwer/practical-rife).
    <p align="center">
      <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/bink_lq.jpg&l_label=Original&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/bink_hq.jpg&r_label=4K Upscaled">
        <img src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/4k_bink.gif?raw=true" width="80%">
      </a>
      <br>
      <b>Story videos comparison (click for slider comparison)</b>
    </p>

    - 4K / 1080p 30FPS training videos with all language tracks and widescreen support.
    - 4K / 1080p 30FPS menu background videos (solo & coop) with widescreen support; also in an updated version, picked with the `New` checkbox on its line (ticked by default, unless the first version is installed).
    <p align="center">
      <img src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/4k_bink_support.gif?raw=true" width="80%">
      <br>
      <b>Menu background videos comparison</b>
    </p>

    - 4K / 1080p 30FPS menu videos (logos, intro, credits) with widescreen support.

### Remastered visuals **(click in table to open slider view)**

<p align="center">
  <img width="600" height="600" src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/comparison.gif?raw=true"/>
  <br>
  <b>Textures comparison</b>
</p>

<p align="center">
  <img width="600" height="600" src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/mesh_compare.gif?raw=true"/>
  <br>
  <b>Static meshes comparison</b>
</p>

<p align="center">
  <img width="600" height="600" src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/vision.gif?raw=true"/>
  <br>
  <b>Vision qualities comparison</b>
</p>

<p align="center">
  <img width="100%" src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/shimmer.gif?raw=true"/>
  <br>
  <b>Bloom shimmering comparison</b>
</p>

<p align="center">
  <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/offplace_bloom.jpg" width="100%">
  <br>
  <b>Bloom placement correction</b>
</p>

<p align="center">
  <img width="100%" src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/physics1.gif?raw=true"/>
  <img width="100%" src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/physics2.gif?raw=true"/>
  <br>
  <b>Physics fix on high FPS</b>
</p>

<p align="center">
  <img width="100%" src="https://github.com/dwojtasik/SliderCompareHtml/blob/main/assets/SCCT-Repack/reticle_settle.gif?raw=true"/>
  <br>
  <b>Reticle settle time comparison</b>
</p>

<p align="center">
  <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_7_b.jpg&l_label=Vanilla&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_7_a.jpg&r_label=4x AI upscale + Remaster EXE">
    <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/shadows.jpg" width="100%">
  </a>
  <br>
  <b>Soft shadows comparison</b>
</p>

<table>
  <tr>
    <td width="50%" align="center">
      <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_1_b.jpg&l_label=Vanilla&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_1_a.jpg&r_label=4x AI upscale">
        <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_1_a.jpg" width="100%">
      </a>
    </td>
    <td width="50%" align="center">
      <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_2_b.jpg&l_label=Vanilla&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_2_a.jpg&r_label=4x AI upscale">
        <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_2_a.jpg" width="100%">
      </a>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_3_b.jpg&l_label=Vanilla&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_3_a.jpg&r_label=4x AI upscale">
        <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_3_a.jpg" width="100%">
      </a>
    </td>
    <td width="50%" align="center">
      <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_4_b.jpg&l_label=Vanilla&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_4_a.jpg&r_label=4x AI upscale">
        <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_4_a.jpg" width="100%">
      </a>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_5_b.jpg&l_label=Vanilla&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_5_a.jpg&r_label=4x AI upscale + Remaster EXE">
        <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_5_a.jpg" width="100%">
      </a>
    </td>
    <td width="50%" align="center">
      <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_6_b.jpg&l_label=Vanilla&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_6_a.jpg&r_label=4x AI upscale + Remaster EXE">
        <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_6_a.jpg" width="100%">
      </a>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_7_b.jpg&l_label=Vanilla&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_7_a.jpg&r_label=4x AI upscale + Remaster EXE">
        <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_7_a.jpg" width="100%">
      </a>
    </td>
    <td width="50%" align="center">
      <a href="https://dwojtasik.github.io/SliderCompareHtml/?l_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_8_b.jpg&l_label=Vanilla&r_img=https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_8_a.jpg&r_label=4x AI upscale + Remaster EXE">
        <img src="https://raw.githubusercontent.com/dwojtasik/SliderCompareHtml/refs/heads/main/assets/SCCT-Repack/scct_8_a.jpg" width="100%">
      </a>
    </td>
  </tr>
</table>

## Unpack

```text
python3 unpack.py <path_to_file.abc> [--output <output_dir>] [-r] [--map <MAPS.SM0|MAPS.LM0>]
```

`output_dir` is optional. By default files go next to the input, into a folder named after the file without the extension:

```text
python3 unpack.py Data\Textures\01_LightHouse_TEX.utx
# -> Data\Textures\01_LightHouse_TEX\
```

`-r` extracts container archives first (UMD / SM0 / LM0 → directories), then unpacks packages and leftover streams inside those directories. Pass a directory with `-r` to walk it the same way.

```text
python3 unpack.py Data\Sounds\Amb_01_Beach.SS0
# -> Data\Sounds\Amb_01_Beach\  (uses MAPS.SM0 in that folder)

python3 unpack.py TEST\Menu.SS0 --map Data\Sounds\MAPS.SM0
# or drop Menu.SS0 on unpack.exe and paste the MAPS.SM0 path when asked

python3 unpack.py extracted\dynamic-pc.umd -r
# extract UMD, then unpack every UTX/USX/UAX/UKX inside
```

Drag-and-drop a `.umd` / `.utx` / `.usx` / `.uax` / `.ukx` / `.sm0` / `.ss0` onto `unpack.exe` (same default output).

Each unpack directory contains `_scct.json` (required to pack again) plus the payloads. Replace `exports/*.png`, `exports/*.obj`, `exports/*.wav`, `exports/*.ogg`, or `exports/*.json` (Sound / MeshAnimation) before packing.

## Pack

```text
python3 pack.py <path_to_dir> [--output <filename>] [-r] [--map <MAPS.SM0|MAPS.LM0>]
                 [--sync-level <level.scl> ...] [--level-out <dir>]
```

Archive kind (UMD / UTX / USX / UAX / UKX / SM0 / SS0 / …) is read from `_scct.json` (`format`, written by unpack). The matching extension is added automatically.

`filename` is optional and should be **without** extension. By default the directory name is used, and the file is written next to that directory:

```text
python3 pack.py Data\Textures\01_LightHouse_TEX
# -> Data\Textures\01_LightHouse_TEX.utx

python3 pack.py extracted\dynamic-pc --output dynamic-pc
# -> extracted\dynamic-pc.umd

python3 pack.py Data\Sounds\Amb_01_Beach
# -> Data\Sounds\Amb_01_Beach.ss0
```

`-r` encodes nested unpack directories into packages first (deepest first), then writes the top-level archive. If the input folder has no `_scct.json` of its own, only the nested packages are written.

```text
python3 pack.py extracted\dynamic-pc -r
# pack every nested UTX/USX/UAX/UKX, then the UMD
```

If `MAPS.SM0` / `MAPS.LM0` is not next to the SS0/LS0 being packed, pack asks for that path (or use `--map`). Pack rebuilds from the unpacked WAV/OGG files; the original SS0/LS0 is optional (used only to copy unchanged encoded bytes). Edited audio is recooked; if a stream’s size changes, pack the SS0 back into the folder that contains the map so offsets are updated. Internal SM0 PCM must keep the same byte size.

Replace files that already exist in the unpack tree (PNG / OBJ / WAV / OGG / Sound JSON / MeshAnimation JSON). New TOC/export entries are **not** invented: only paths listed in `_scct.json` are packed. Extra files in the folder are ignored.

Unmodified UMD files pack back at their original offsets, including unlisted padding the TOC does not name (`_scct_gaps/`). That padding is required for a byte-identical `dynamic-pc.umd` (the stock archive stores extra localization and Magma bytes between files). If any payload size changes, the UMD is rebuilt tightly and that padding is dropped. A tight rebuild past 4 GiB uses **UMD3** (TOC at the start so Magma can still parse it, payloads may sit past 4 GiB).

When packing packages, Texture mip `TLazyArray` skip offsets are rewritten so the engine still seeks to the correct bytes after serial sizes change.

### Levels and rebuilt StaticMeshes (`--sync-level`)

A level (`.scl`) can store a per-vertex colour stream for a placed mesh: the actor's `StaticMeshInstance` holds one colour per vertex of the mesh. When an edited OBJ changes a mesh's vertex count, that stream no longer matches and the level crashes while loading. Moving vertices only (same topology) needs nothing.

Pass every level that places meshes of the package you pack:

```text
python3 pack.py Data\StaticMeshes\07_UNhq_OBJ --sync-level Data\Maps\07_UNhq.scl
# -> Data\StaticMeshes\07_UNhq_OBJ.usx
# -> Data\StaticMeshes\Maps\07_UNhq.scl   (only if an instance had to be changed)
```

Mismatched streams get the new vertex count; all-zero streams (the stock content of nearly all of them) stay all zero. Do not empty such a stream instead: an actor with an empty instance is relit from the level's static lights when the level loads, and coloured lights then show as rainbow gradients on the mesh. The resized instances are placed right after the export data, and the import table, export table and the Havok data behind it follow in their original order, moved back by the inserted size (no other export moves). Keeping the tables in place and moving the import table behind the Havok data crashes the game while loading. Sync from the **stock** level: a stream that was emptied earlier cannot be restored from that level.

A level is written only when something changed, to `--level-out` (default: `Maps` next to the packed file); the source level is never overwritten. Packing a UMD with `-r` syncs against every USX packed into it. Shared packages (`Gameobjects_Obj`, `Ingredients_Obj`, …) are placed by many levels: pass all of them. An instance whose colours are not all zero is not changed; pack then stops with an error naming it (keep that mesh's vertex count).

## StaticMesh OBJ

`unpack` writes StaticMesh exports as OBJ v2 (first lines contain `# scct-obj 2`):

- `v x y z [r g b]` - Unreal Z-up positions as stored; vertex color only for meshes with a color stream
- `vt u v` - engine UVs (signed 16-bit / 2048, so tiling and negative UVs survive), V flipped so textures map like in game
- `vn x y z` - authored vertex normal
- `g section_N` + `usemtl <material>` - one group per render section (material slot). Keep the groups; every section needs at least one triangle
- faces keep the engine winding (clockwise front faces)

Packing an edited OBJ:

- unchanged OBJ -> original bytes
- same vertices / triangles, only positions moved -> positions patched in place, authored tangent frames kept
- anything else (subdivision, new or removed faces, moved vertices) -> rebuilt **append-only**. The original vertex stream and index buffer stay byte-identical at the start of the new streams, because the collision model and the second section table at the end of the serial (its own copy of the index list) reference them. The new render geometry is appended, and the render sections point at it. The largest section goes last (Section.FirstIndex / NumTriangles are u16). The render geometry never shares an original vertex, and a corner where triangles with differently running UVs meet (mirrored / rotated islands) gets one vertex per UV direction, so every vertex has a tangent frame that fits all of its triangles. A new vertex keeps the tangent frame interpolated from the template triangle it lies on (UV-space barycentrics) only where it agrees with the frame computed from the new geometry and UVs (within 8 degrees, `scct.mesh.STOCK_TANGENT_AGREE_DEG`); otherwise the computed frame is used, and every frame is made orthonormal (UV-less triangles get a frame from the normal). Mismatched frames light as bright diagonal "metallic" streaks in game, and faceted stock tangents on a smoothed mesh as flat bands. Vertex colors are interpolated from the template. Bounding box / sphere are recomputed; everything after the sections is kept verbatim. Keep the whole index buffer within 65535 entries to stay clear of other u16 counters

Every cooked StaticMesh holds one absolute file offset (an empty TLazyArray at the end of its kDOP collision data, framed as `01 01000000 <offset> 00 09000000`). When a mesh changes size, every export after it moves, so `pack` rewrites that offset in every StaticMesh (like the texture mip skips). Packages built without this fix crash while loading the level as soon as one mesh grows or shrinks.

Render sections stored as triangle strips (common in shared packages such as `Gameobjects_Obj`: bottles, sprinklers) are exported as plain triangles (odd strip triangles flipped back, stitching triangles dropped); an edited strip mesh is packed with triangle-list sections. Unedited strip meshes still pack byte-identical. Older versions read strips as lists (broken OBJ geometry): re-unpack such packages.

OBJs written by older versions (no `# scct-obj 2` line) still pack, but topology changes are only accepted for single-section meshes; re-unpack with this version to edit them.

## Patch the game EXE

Unpatched `splintercell3.exe` cannot reliably read UMDs larger than **~2 GiB**. `patch_exe` sets Large Address Aware, switches file seeks / size compares from signed to unsigned, and adds Magma 64-bit I/O for **UMD3** archives **past 4 GiB, including files larger than 8 GiB**. Stock and remaster v1/v2 UMDs keep the original Magma path.

```text
python3 patch_exe.py [path\to\splintercell3.exe]
python3 patch_exe.py --restore [path\to\splintercell3.exe]
```

If no path is given, `.\splintercell3.exe` or `.\System\splintercell3.exe` is used. A `.bak` copy of the original EXE is written on the first run (`--restore` copies it back). You can also drag-and-drop the EXE onto `patch_exe.exe`.

This patch is **only** for the PE32 `splintercell3.exe` with `ImageBase 0x10900000`. Other EXEs are rejected.

## Size limits


| Limit      | What hits it                                                                                                                                                                               |
| ---------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| **~2 GiB** | Unpatched PE32: ~2 GiB user virtual address space, and `Seek` sign-extends file offsets. A UMD past 2 GiB will fail to open or look already at EOF.                                        |
| **~4 GiB** | UMD **v1/v2** table of contents uses **uint32** offsets, sizes, and the 16-byte trailer file-size field. After the unsigned-seek half of `patch_exe`, the game can read these up to 4 GiB. |
| **>8 GiB** | **UMD3** (written automatically when a rebuilt UMD would exceed 4 GiB): 32-byte trailer, TOC kept below 4 GiB, payload offsets past 4 GiB stored in the TOC flags slot as `offset >> 32`. Magma 64-bit I/O from `patch_exe` (SC8G) has **no 8 GiB cap** (tested past 8 GiB). Remaining limits: ~4 GiB **per contained file** (uint32 size), TOC itself below 4 GiB, NTFS. |


`unpack.py` reads v1/v2 and UMD3. `pack.py` writes v1/v2 when the archive still fits; it upgrades to UMD3 when it would not, or when the source was already UMD3.

## Build Windows EXEs

```text
setup_venv.bat
build.bat
```

Produces `dist\unpack.exe`, `dist\pack.exe`, `dist\patch_exe.exe`, and `dist\remaster_patch_exe.exe` (PyInstaller onefile, console), plus `dist\remaster_installer.exe` (onefile, windowed). `fix_wine_stdio.py` then patches all five so they start on Wine 9.0 when their output goes to a file (there Python 3.13 would stop at start on a broken output handle); nothing changes on Windows.

`remaster_installer.exe` bundles `7zr.exe`, the standalone 7-Zip `.7z` extractor (LGPL, [7-zip.org](https://www.7-zip.org/)), because Enhanced SCCT releases are `.7z` archives with the BCJ2 filter that no Python library can unpack. `build.bat` downloads it into `vendor\` on the first build. Zips are unpacked by Python, so they must use Store or Deflate compression (not Deflate64; with a full 7-Zip installed on the PC, the installer uses it for those). The installer starts with a built-in list of items and fills in sizes and versions from `files.json` on the download server (`DOWNLOAD_BASE_URL` in `scct/installer/__init__.py`, a Cloudflare Worker serving an R2 bucket), and the EXEs and Enhanced SCCT from the latest GitHub releases. Every file in `files.json` is downloaded from the same server at its `path` (e.g. `Audio/deu.zip`, `4K BINK Videos/StoryVideos_4K60FPS.zip`). After uploading a new file, update its entry in `files.json` (`path`, `size`, `unpacked_size`, `version` = upload date); entries that are not in the built-in list are added to their group. The disk sizes of Enhanced SCCT and the remaster (DLL + INI) are in its `github` section (`"enhanced"` / `"remaster"`: `unpacked_size`); update them with new releases.

Each EXE gets a Windows version resource (`make_version_files.py`) and is built without UPX.

`remaster_patch_exe` is separate from the UMD 4/8 GiB `patch_exe`: it writes `Remaster.dll` as `AVIFIL32.dll` + `Remaster.ini` next to the EXE and does not modify the EXE. EXEs patched by older versions (`.rmst` section with a `Remaster.dll` import) are restored from their `.remaster.bak`.

`Remaster.dll` is prebuilt in `scct\data\` and bundled into `remaster_patch_exe.exe`. To rebuild it from `remaster\` (MinGW-w64 i686 g++ and windres, e.g. MSYS2 `mingw-w64-i686-gcc`):

```text
build_dll.bat
```

## Layout

```text
unpack.py              CLI
pack.py                CLI
patch_exe.py           CLI (UMD LAA / SC8G)
remaster_patch_exe.py  CLI (Remaster.dll as AVIFIL32.dll + Remaster.ini)
remaster_installer.py  GUI installer (downloads Enhanced SCCT + remaster files into the game)
scct/installer/        installer internals (game lookup, GitHub / download hub, unpacking, install record)
scct/                  UMD + Unreal package + DARE audio + EXE patch internals
scct/level.py          level sync for rebuilt StaticMeshes (pack --sync-level)
scct/data/             prebuilt Remaster.dll
remaster/              Remaster.dll C++ source
setup_venv.bat         create .venv and install build deps
build.bat              PyInstaller onefile builds
make_version_files.py  version resources for the PyInstaller EXEs
fix_wine_stdio.py      patches the built EXEs to start on Wine 9.0 (build.bat runs it)
build_dll.bat          Remaster.dll build (MinGW-w64 i686)
```

