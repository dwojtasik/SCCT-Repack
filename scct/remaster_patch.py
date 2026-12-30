#!/usr/bin/env python3

"""
remaster_patch
~~~~~~~~~~~~~~
Install Remaster.dll for splintercell3.exe.

The DLL is written next to the EXE as ``AVIFIL32.dll``: the game imports that
Windows DLL, so it loads the remaster, which forwards every AVIFIL32 call to
the real one in the system directory. The EXE itself is not modified, so the
signed Ubisoft Connect EXE keeps working, as does the Steam EXE. Settings are
read from ``Remaster.ini``:

    [Mods]      With Enhanced SCCT installed (detected, fixes it also makes are left to it):
                OverrideBloomAndPyramid (Remaster glow and bloom instead of Enhanced SCCT's),
                VisionNoiseRateScale (vision grain rate, 1 = Enhanced SCCT's 30 per second,
                0 = every frame)
    [Localization] OverrideTextLanguage / OverrideAudioLanguage (empty = Settings.ini)
    [Pyramid]   Size of the coarse glow pyramid (bloom and vision modes), ReduceThermalBlooming
    [Bloom]     glow fixes for every post-process path, modern HDR bloom
    [Effects]   DepthOfFieldStrength, DepthOfFieldFocusTime / FocusStartDepth / FocusEndDepth,
                ApplyDoFToAiming / ApplyDoFToCameras / ApplyDoFToFirstPersonMode,
                FPPDoFStrengthMultiplier (the always-on FPP blur's strength),
                ReflectionQuality (flat reflections on wet ground, puddles, pools: 100 / 75 / 50 / 25 %
                of the screen's resolution, 0 = the game's cubemaps),
                ImprovedOcean (the sea of Lighthouse, Cargo Ship and Battery with real waves)
                Footprints (Sam's and the NPCs' footprints in sand, gravel, mud and snow, seen
                for 10 seconds; 2 = every step also warm in thermal vision)
                (depth of field while aiming, in the camera views and in first person;
                the game's MSAA kept where the driver can resolve its depth, else SMAA)
    [ColorCorrection] Exposure, Gamma, Contrast, Saturation, Temperature (the 3D view, before
                the HUD), for the normal view and NightVision* / ThermalVision* / EMFVision*
    [Camera]    FieldOfView (player's field of view), DisableCargoShipSway / DisableFishEyeVision
    [Weapons]   Pistol/RifleAccuracyBase, Pistol/RifleMoveSpeedPenaltyMult,
                Pistol/RifleReticleSettleMult
    [Fixes]     HighFpsForcedTickrate - hanging-lamp / cable / rope Tick Hz (0 = original),
                FixBathhouseVentEnemySpotted (Bathhouse vent sighting not counted)
                FixParticleSorting (smoke drawn over mirrors, glass and the glow of lights behind it)
                FixMoonInNightVision (Seoul 2's moon shown in night vision)
    [Gameplay]  EnableCustomLoadouts, CustomLoadoutMax*Amount (CUSTOM briefing loadout),
                EnableOpsatStatistics (OPSAT MISSION STATISTICS page),
                EnableOpsatCentering (OPSAT menu centered),
                EnableReactiveShoulderLight, ShoulderLight* (shoulder light colours),
                GogglesLightColor (RRGGBB), BlacklistIndicators (suit lights' colour, Blacklist indicators),
                SkipPressAnyKeyToContinue (no key press after a level has loaded),
                EnableCustomDifficulties (HARDCORE: EXPERT without saving; REALISTIC: + minimal HUD;
                I AM A SPLINTER CELL: + first person),
                MinimalHUD (reticle, interaction box and gadget selection only),
                EnableFirstPersonMode (first person camera, always on),
                EnableScreenshotMode (frozen game, free camera, photo settings, PNG shots),
                ScreenshotModeKey (its key, F2 by default)
    [SplitScreen] Layout (split-screen co-op: vertical / horizontal, needs Enhanced SCCT; also the
                SPLIT SCREEN row of the co-op CREATE GAME page), SharedSounds (sounds both players
                hear: once)
    [UI]        DisplayDialogs overlay, DialogShowVideos Bink transcript, DialogShowBarks P_Barks cues

The remaster's own texts (menu entries, the REMASTERED settings page) are in
``Localization\\Remastered.<lang>`` (UTF-8), installed with the DLL.

4K Bink support is always on (no INI key).

Older versions added a ``Remaster.dll`` import to the EXE (``.rmst`` section,
backup ``.remaster.bak``); such an EXE is restored from its backup first.

:copyright: (c) 2026 by Dominik Wojtasik.
:license: MIT, see LICENSE for more details.
"""

from __future__ import annotations

import re
import shutil
import struct
from pathlib import Path

IMGBASE = 0x10900000
RMST_NAME = b".rmst\x00\x00\x00"  # section added by older versions of this patch
REMASTER_BAK_SUFFIX = ".remaster.bak"

DLL_SOURCE = Path(__file__).resolve().parent / "data" / "Remaster.dll"
TEXTS_SOURCE = Path(__file__).resolve().parent / "data" / "Localization"  # Remastered.<lang>
TEXTS_GLOB = "Remastered.*"
PROXY_NAME = "AVIFIL32.dll"  # name the game loads the remaster under
LEGACY_DLL_NAME = "Remaster.dll"  # name used by older versions
DLL_MARKER = "Remaster_Version"  # export that identifies the remaster DLL
INI_NAME = "Remaster.ini"

PYRAMID_MIN_SIZE = 16  # same range as Remaster.dll accepts
PYRAMID_MAX_SIZE = 8192
DEFAULT_PYRAMID_SIZE = 512

_OVERRIDE_BLOOM_BLOCK = """; 1 = the Remaster glow and bloom (Bloom and Pyramid
;     options) are rendered instead of Enhanced SCCT's (its glow rendering is turned off)
; 0 = Enhanced SCCT renders the glow and bloom
OverrideBloomAndPyramid=1
; How fast the night vision, thermal and EMF grain changes.
; Enhanced SCCT changes it 30 times a second at any frame rate; this multiplies that rate and it
; still does not depend on the frame rate.
; 1 = Enhanced SCCT's rate (30 per second), 2 = twice as fast (60 per second), etc.
; 0 = new grain every frame, as in the original game (faster at a higher frame rate)
VisionNoiseRateScale=3
"""

MODS_BLOCK = """
[Mods]
; Used only with Enhanced SCCT installed (System\\plugins\\EnhancedSCCT.asi, detected
; automatically). Fixes that Enhanced SCCT also makes are then left to it and turned off here:
; HighFpsForcedTickrate (soft bodies), all Bloom and Pyramid options (glow and bloom, only with
; OverrideBloomAndPyramid=0), the 4K Bink video texture and the Direct3D device kept on alt-tab.
; Enhanced SCCT's loading screen videos keep playing while the map loads.
""" + _OVERRIDE_BLOOM_BLOCK

REMASTER_INI = MODS_BLOCK.lstrip("\n") + """

[Localization]
; Language codes: cze, deu, esp, fra, hun, int, ita, pol, prt, rus, svk
; Empty override = use [Localization] Language= from Settings.ini
; Text / HUD / menus: System\\Localization\\*.<lang> when present for that language
; Otherwise Magma reads Data\\System\\Localization\\ from the UMD for that language
; If neither disk nor UMD has the language, text falls back to int (English)
; HUD fonts load from System\\Localization\\Fonts\\<lang>\\ (else UMD Fonts\\<lang>\\)

; Leave empty to follow Settings.ini. Overrides Magma UI / HUD / menu text language.
OverrideTextLanguage=
; Leave empty to follow Settings.ini. Overrides spoken audio + lipsync language.
OverrideAudioLanguage=
; Leave empty to follow OverrideTextLanguage (or Settings.ini). Overrides subtitle / dialog overlay language only.
OverrideDialogsLanguage=

; 1 = show spoken conversation text at the bottom of the screen
; Uses language from System/Settings.ini
; When native languages are enabled still displays set language from Settings.ini
DisplayDialogs=1
; 1 = additionally displays also chat box comms (Lambert, Grim, etc)
DialogShowEchelonComms=0
; 1 = shows interrogation subtitles
DialogShowInterrogations=1
; 1 = shows transcript subtitles on videos
; Requires JSON transcripts in System\\Localization\\Transcripts\\.
DialogShowVideos=1
; 1 = shows NPC bark / callout subtitles from P_Barks.<lang>
; Requires UTF-8 P_Barks.<lang> in System\\Localization\\Barks\\.
DialogShowBarks=1
; 1 = in-game subtitles only for lines spoken in a native language (conversations and NPC
;     barks), with USE NATIVE LANGUAGES on in the game's options. DialogShowEchelonComms,
;     DialogShowInterrogations and DialogShowBarks are then ignored; video subtitles still
;     follow DialogShowVideos.
; 0 = in-game subtitles as set above
DisplayOnlyNativeDialogs=0
; 1 = in-game subtitles also while the minimal HUD is on (MinimalHUD, REALISTIC, I AM A SPLINTER CELL)
; 0 = no in-game subtitles with the minimal HUD (video subtitles are always shown)
AllowInGameSubtitlesOnMinimalHud=0

; Gap from the bottom of the text to the bottom of the current screen resolution
DialogBottomPaddingPercent=5
; Max width of one text line as % of the current screen resolution
DialogMaxWidthSizePercent=50

; Dialog font settings for in-game subtitles
DialogFontSize=38
DialogBold=1
; 0 = invisible, 1-255 = text alpha
DialogAlpha=255
DialogColor=FFFFFF
; Width of outline in pixels, 0 = disable outline
DialogOutlinePixels=1
; Color of outline
DialogOutlineColor=000000
; 0 = invisible, 1-255 = outline alpha
DialogOutlineAlpha=255
; 0 = no backdrop, 1-255 = background alpha
DialogBackgroundAlpha=0
DialogBackgroundColor=000000

; Dialog font settings for video subtitles
DialogVideoFontSize=38
DialogVideoBold=1
; 0 = invisible, 1-255 = text alpha
DialogVideoAlpha=255
DialogVideoColor=FFFFFF
; Width of outline in pixels, 0 = disable outline
DialogVideoOutlinePixels=1
; Color of outline
DialogVideoOutlineColor=000000
; 0 = invisible, 1-255 = outline alpha
DialogVideoOutlineAlpha=255
; 0 = no backdrop, 1-255 = backdrop alpha
DialogVideoBackgroundAlpha=128
DialogVideoBackgroundColor=000000

; 1 = hide the SPEAKER: prefix from the overlay
; Can display speaker name when available
HideSpeakerName=0
; 1 = trims the speaker name from some debug format of NKSold_NAME to simply NAME
DialogSpeakerTrim=1
; 1 = when speaker name is not available use audio cue shortcut
DisplaySpeakerCueGuess=1
; Up to 12 RGB hex colours for speaker names
DialogSpeakerColors=FFFF00,00FFFF,FF7F00,7FFF00,FF77FF,7F7FFF,FF4444,44FFAA,AACCFF,FFAA44,DD88FF,88FF88
; 1 = if enabled then each new speaker in conversation uses new color from DialogSpeakerColors
DialogSpeakerUseDifferentColors=1
; 1 = whole text line has matching color with speaker color
DialogMatchEntireLineColorWithSpeaker=0


[Effects]
; ----------------------------------------------------------------------------------------------------
; Depth of Field
; ----------------------------------------------------------------------------------------------------
; Blur strength: 1 = default, 2 = twice as wide, 0.5 = half
DepthOfFieldStrength=1.0
; Milliseconds for the focus to move to a new distance (0 = instant focus)
DepthOfFieldFocusTime=350
; Focus time follows linearized depth values between <0,1>
; Focus time starts at "StartDepth" with value of 0 ms
; Focus time ends at "EndDepth" with value set in DepthOfFieldFocusTime
; In-between the value goes linearly between 0ms and DepthOfFieldFocusTime
DepthOfFieldFocusStartDepth=0.0
DepthOfFieldFocusEndDepth=0.25
; 1 = applies DoF to aiming
; 0 = off
ApplyDoFToAiming=1
; 1 = applies DoF to camera views: EEV, sticky cameras and the optic cable
; 0 = off
ApplyDoFToCameras=1
; 1 = applies DoF to FPP mode (always ON)
; 0 = off
ApplyDoFToFirstPersonMode=1
; Strength of the always-on FPP depth of field: DepthOfFieldStrength x this
; (aiming in FPP keeps the full DepthOfFieldStrength)
FPPDoFStrengthMultiplier=0.5
; ----------------------------------------------------------------------------------------------------
; Reflections
; ----------------------------------------------------------------------------------------------------
; Wet ground, puddles, pools and polished floors (the surfaces the game gives a cubemap reflection,
; facing up) reflect the scene around them: the reflection's resolution in % of the screen's,
; 100, 75, 50 or 25 (also on the REMASTERED settings tab)
; 0 = off (the game's cubemaps)
ReflectionQuality=50
; ----------------------------------------------------------------------------------------------------
; Ocean
; ----------------------------------------------------------------------------------------------------
; The sea of Lighthouse, Cargo Ship and Battery drawn with real waves (moving swells, foam,
; reflections of the sky, the moon's or the sun's glitter, animated caustics) (also on the
; REMASTERED settings tab)
; 1 = on
; 0 = off (the game's flat sea)
ImprovedOcean=1
; ----------------------------------------------------------------------------------------------------
; Footprints
; ----------------------------------------------------------------------------------------------------
; Sam and the NPCs leave footprints in sand, gravel, mud, snow and grass, seen for 12 seconds (also
; on the REMASTERED settings tab)
; 2 = on, and every step (on any ground) warm in thermal vision, cooling away over 8 seconds
; 1 = on (not in thermal vision)
; 0 = off
Footprints=2
; ----------------------------------------------------------------------------------------------------


[ColorCorrection]
; Colour correction of the 3D view (not the HUD, menus or subtitles), for each view on its own:
; the normal view (the keys below), night vision (NightVision*), thermal vision (ThermalVision*)
; and EMF vision (EMFVision*); also on the REMASTERED settings tab (COLOR CORRECTION: the view
; picked with the arrows under its picture). A view with every value neutral is not corrected.
; Brightness in EV: -2.0 (darker) - 2.0 (brighter), 0 = unchanged
Exposure=0.0
; Mid-tones: -1.0 (darker) - 1.0 (brighter), 0 = unchanged
Gamma=0.0
; Percent: 50 - 150, 100 = unchanged
Contrast=100
; Percent: 0 (black and white) - 200, 100 = unchanged
Saturation=100
; White balance: -100 (cold, blue) - 100 (warm, orange), 0 = unchanged
Temperature=0
; Night vision (the same values)
NightVisionExposure=0.0
NightVisionGamma=0.0
NightVisionContrast=100
NightVisionSaturation=100
NightVisionTemperature=0
; Thermal vision
ThermalVisionExposure=0.0
ThermalVisionGamma=0.0
ThermalVisionContrast=100
ThermalVisionSaturation=100
ThermalVisionTemperature=0
; EMF vision
EMFVisionExposure=0.0
EMFVisionGamma=0.0
EMFVisionContrast=100
EMFVisionSaturation=100
EMFVisionTemperature=0


[Camera]
; Horizontal field of view in degrees on a 16:9 screen (Enhanced SCCT keeps the same vertical
; view on other screens). 70 - 120; the game's own is 91 (75 on a 4:3 screen)
FieldOfView=91
; 0 = keep cargo-ship camera rocking (original)
; 1 = disable it (clears bCameraRocking on 02_CargoShip)
DisableCargoShipSway=0
; 0 = keep fish-eye warp on goggles (original)
; 1 = disable barrel warp; night / thermal / optic / cam colour stays
DisableFishEyeVision=0


[Weapons]
; Focused reticle spread floor (the game multiplies it by 0.6 while crouched)
; Lower = tighter when fully focused and more accurate.
; Game defaults: pistol 0.8, rifle 0.5
PistolAccuracyBase=0.4
RifleAccuracyBase=0.35
; Reticle spread multiplier while moving
; 0 = no movement penalty, 0.5 = half, 1 = original, 2 = double
PistolMoveSpeedPenaltyMult=0.75
RifleMoveSpeedPenaltyMult=0.75
; Settle-time multiplier for the aiming reticle
; 0 = always focused (ready to shoot, no settle wait)
; 0.5 = half of original settle time, 0.75 = 75%, etc.
; 1 = original settle time
PistolReticleSettleMult=0.75
RifleReticleSettleMult=0.75


[Fixes]
; EXPERIMENTAL OPTION !
; Tick frequency for hanging lamps and swaying cables (ESoftBody / ESBRope / ERope); while Sam
; is on a rope, ropes tick every frame so he stays in step with them. Default is ~35 Hz
; 0 = original high-FPS tick behaviour.
HighFpsForcedTickrate=35
; 1 = Bathhouse: the night vision guard below the vent room seeing Sam in the vent does
;     not count as TIMES IDENTIFIED AS INTRUDER (the guard still reacts)
; 0 = original
FixBathhouseVentEnemySpotted=1
; 1 = smoke and other particles in front of mirrors and glass always cover them (the game
;     could draw a mirror over the smoke in front of it, depending on the angle), and smoke dims
;     the glow of lights behind it
; 0 = original
FixParticleSorting=1
; 1 = Seoul 2's moon also shows in night vision (it was drawn into the glow only, and night
;     vision has no glow)
; 0 = original
FixMoonInNightVision=1


[Gameplay]
; 1 = add CUSTOM to the mission briefing loadouts (Redding's recommendation, Stealth,
;     Assault). With CUSTOM picked, the equipped-gear list edits the kit in two
;     tabs, WEAPONS and GADGETS (the last row switches tabs): left click an item
;     = one more, right click = one less; the rifle row above the list changes
;     SC-20K ammo (keys: PgUp / PgDn = pick item, Left / Right = change amount).
;     Ammo is the total carried, by full magazines. CUSTOM always starts as a
;     copy of the mission's Stealth loadout and changes are not saved.
; 0 = original loadouts only
EnableCustomLoadouts=1
; Highest custom amounts. Ammo is in rounds
; (per clip: SC-20K 30, pistol 20, shotgun 7, sniper 6).
; Attachments are ON / OFF; the rifle carries two. Switching on a third switches
; off the foregrip first, then sniper / shotgun; the launcher only goes by hand.
; Without the launcher its rounds (sticky camera / shocker, airfoil, gas) are OFF.
CustomLoadoutMaxRifleAmmoAmount=300
CustomLoadoutMaxPistolAmmoAmount=100
CustomLoadoutMaxShotgunAmmoAmount=35
CustomLoadoutMaxSniperAmmoAmount=30
CustomLoadoutMaxGadgetAmount=10
CustomLoadoutMaxGrenadeAmount=5
CustomLoadoutMaxMineAmount=5
; 1 = add MISSION STATISTICS to the OPSAT menu: the end-of-mission statistics page
;     (time, alarms, knockouts...) with the counters of the mission being played.
;     OPSAT / EXIT buttons as on the other OPSAT pages (Esc = back to the OPSAT);
;     the mission time keeps running while it is open.
; 0 = original OPSAT menu
EnableOpsatStatistics=1
; 1 = center the OPSAT main menu in its panel (with or without MISSION STATISTICS)
; 0 = original position (a bit low)
EnableOpsatCentering=1
; 1 = reactive shoulder light (as in Double Agent v1): Sam's radio light on the shoulder
;     keeps its colour while he is hidden, turns orange while he is visible (lit enough
;     for the guards to see him) and red once he has been identified as an intruder, an
;     alarm has been raised or a body has been found; red stays until the end of the level. Only the shoulder light changes: the goggle
;     lights keep their colour.
; 0 = original light
EnableReactiveShoulderLight=1
; How lit Sam must be for orange (the game's visibility levels):
; 1 = barely visible, 2 = partially, 3 = mostly, 4 = fully visible
ShoulderLightVisibleLevel=1
; Colours as Unreal hue 0-255 (0 = red, 20 = orange, 40 = yellow, 85 = green, 170 = blue)
ShoulderLightVisibleHue=30
ShoulderLightIdentifiedHue=0
; 0 = full colour ... 255 = white
ShoulderLightSaturation=0
; Colour of Sam's goggle and suit lights as RRGGBB (as in the Widescreen Fix; also on the REMASTERED
; settings tab, GAMEPLAY), the shoulder light too while the reactive shoulder light is not orange or
; red. E.g. FFD437 topaz, FF3737 Voron red, 3766FF navy, FF3795 pink, B137FF violet, FFFFFF white,
; F3FF37 gold, FF9937 amber, 37E0FF ghost blue.
; Default = their own colour (green)
GogglesLightColor=Default
; Suit lights as in Splinter Cell: Blacklist, by how visible Sam is (the stealth meter):
; 1 = bright in the shadows, the weaker the more visible he is; 2 = the other way round
; 0 = original (not used on I AM A SPLINTER CELL)
BlacklistIndicators=0
; 1 = skip PRESS ANY KEY TO CONTINUE once a level has loaded (the level starts at once)
; 0 = original
SkipPressAnyKeyToContinue=0
; 1 = add three new game difficulties after EXPERT:
;     HARDCORE: EXPERT with saving turned off (no quick save, quick load, saves or
;     checkpoints; a failed mission restarts the level). Loading a save from the LOAD GAME
;     menu and restarting the level still work. The CUSTOM briefing loadout becomes
;     NO ITEMS: no ammo and no gadgets, not editable (the mission's own loadouts can still
;     be picked).
;     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1), 40% of the EXPERT time for
;     the hacking minigame, 10 OCP shots per mission, and every body found, alarm raised,
;     camera that sees Sam or guard who starts a fight with him counted as TIMES IDENTIFIED
;     AS INTRUDER.
;     I AM A SPLINTER CELL: REALISTIC in first person (as EnableFirstPersonMode=1), 25% of
;     the EXPERT time for the hacking minigame and 5 OCP shots per mission.
; 0 = original difficulties
EnableCustomDifficulties=1
; 1 = minimal HUD: only the reticle, the interaction box (top right), mission countdowns and
;     the gadget selection while Ctrl is held are shown; health, weapon / ammo, light and noise
;     meters, messages, objective / note popups and the other HUD parts are hidden
; 0 = full HUD
MinimalHUD=0
; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and
;     follows his animations (doors, locks, ledges, ladders...); he looks up / down as fast
;     as left / right. SplinterCell3Settings.ini is changed in memory only (the file is not
;     modified). I AM A SPLINTER CELL (EnableCustomDifficulties) is always first person.
;     Never in co-op (both games run both players alike there): the original camera.
; 0 = original camera
EnableFirstPersonMode=0
; 1 = screenshot mode on its key (ScreenshotModeKey; in a level, outside the menus): the game
;     freezes, the HUD and the subtitles are hidden and a free camera comes up with a settings
;     panel: focal length (field of view), digital zoom, roll, vision mode, vision grain, ISO,
;     depth of field (aperture, focus point) and colour correction (filter, exposure, contrast,
;     saturation, temperature, tint, vignette). The game's vision keys switch the vision mode too.
;     Right mouse + mouse: look, WASD: move, Q / E: down / up, Shift / Ctrl: faster / slower,
;     H: hide the panel, Enter: take a screenshot (PNG in System\\Screenshots), Esc / its key:
;     back to the game.
; 0 = off
EnableScreenshotMode=1
; The screenshot mode's key (also on the REMASTER tab: SCREENSHOT MODE KEY, click it and press the
;     key): F1 ... F12, a letter or digit (not W A S D Q E H), NumPad0 ... NumPad9, Insert, Delete,
;     Home, End, PageUp, PageDown, Pause, ScrollLock.
; The key no longer does what the game has on it (F2: ShowDebug).
ScreenshotModeKey=F2


[SplitScreen]
; Split-screen co-op (needs Enhanced SCCT; also the SPLIT SCREEN row of the co-op CREATE GAME page):
; 1 = vertical (side by side), 2 = horizontal (one above the other), 0 = off.
; Creating a co-op game with it on puts this game (player 1: keyboard and mouse) in its half of
; the monitor and starts a second game for player 2 (controller only) in the other half. That one
; joins at once as the profile "Player 2" (made when missing, in its own save folder; its log
; Remaster_P2.log). Backing out of the co-op session or
; closing player 2's game ends the split screen and puts this game's window back.
Layout=0
; Sounds both players hear: 1 = a spoken line plays once, in the game of the player nearer to it
;     (radio and other lines without a position: player 1's game); every other sound both games
;     play (the same sound at the same place: rain, a shot...) too; 0 = each game plays all it
;     hears. Music plays in player 1's game only.
SharedSounds=1


[Pyramid]
; Size of the glow pyramid used by bloom and vision modes
; Original game value: 256
; Qualities: [256, 512, 1024, 2048, 4096] or values in-between
Size={size}
; 1 = thermal vision: the heat glow around hot objects follows Size like the rest of the glow
;     (less blooming above 256)
; 0 = original wide heat glow
ReduceThermalBlooming=1

[Bloom]
; 0 = original glow, 1 = remastered glow
Enabled=1
; Anti-aliased scene downsample before the glow is built (no flicker)
FixDownsample=1
; Smooth upsampling of the glow levels (no blocky glow)
SmoothUpsample=1

; Modern bloom for HDR rendering (only used with HDR on)
ModernHDRBloom=1
; Overall strength of the modern HDR bloom
Intensity=0.9
; Weights of the four glow levels
Weight256=1.4
Weight128=1.3
Weight64=1.2
Weight32=1.6
; Weight of the two finer glow levels (0 = off)
FineWeight=0.15
; Upsample radius in texels (0.5 - 1.5)
UpsampleRadius=0.75
; Anti-flicker average on the first downsample
KarisAverage=1
; Bloom resolution: 2 = half screen, 4 = quarter screen
OutputDivisor=2
; Feed eye adaptation from the filtered bloom (no exposure pumping)
FixLuminanceSource=1
; 1 = RGBA16F render targets, 0 = RGBA8
UseFP16=1
"""

EFFECTS_BLOCK = """
[Effects]
; ----------------------------------------------------------------------------------------------------
; Depth of Field
; ----------------------------------------------------------------------------------------------------
; Blur strength: 1 = default, 2 = twice as wide, 0.5 = half
DepthOfFieldStrength=1.0
; Milliseconds for the focus to move to a new distance (0 = instant focus)
DepthOfFieldFocusTime=350
; Focus time follows linearized depth values between <0,1>
; Focus time starts at "StartDepth" with value of 0 ms
; Focus time ends at "EndDepth" with value set in DepthOfFieldFocusTime
; In-between the value goes linearly between 0ms and DepthOfFieldFocusTime
DepthOfFieldFocusStartDepth=0.0
DepthOfFieldFocusEndDepth=0.25
; 1 = applies DoF to aiming
; 0 = off
ApplyDoFToAiming=1
; 1 = applies DoF to camera views: EEV, sticky cameras and the optic cable
; 0 = off
ApplyDoFToCameras=1
; 1 = applies DoF to FPP mode (always ON)
; 0 = off
ApplyDoFToFirstPersonMode=1
; Strength of the always-on FPP depth of field: DepthOfFieldStrength x this
; (aiming in FPP keeps the full DepthOfFieldStrength)
FPPDoFStrengthMultiplier=0.5
; ----------------------------------------------------------------------------------------------------
; Reflections
; ----------------------------------------------------------------------------------------------------
; Wet ground, puddles, pools and polished floors (the surfaces the game gives a cubemap reflection,
; facing up) reflect the scene around them: the reflection's resolution in % of the screen's,
; 100, 75, 50 or 25 (also on the REMASTERED settings tab)
; 0 = off (the game's cubemaps)
ReflectionQuality=50
; ----------------------------------------------------------------------------------------------------
; Ocean
; ----------------------------------------------------------------------------------------------------
; The sea of Lighthouse, Cargo Ship and Battery drawn with real waves (moving swells, foam,
; reflections of the sky, the moon's or the sun's glitter, animated caustics) (also on the
; REMASTERED settings tab)
; 1 = on
; 0 = off (the game's flat sea)
ImprovedOcean=1
; ----------------------------------------------------------------------------------------------------
; Footprints
; ----------------------------------------------------------------------------------------------------
; Sam and the NPCs leave footprints in sand, gravel, mud, snow and grass, seen for 12 seconds (also
; on the REMASTERED settings tab)
; 2 = on, and every step (on any ground) warm in thermal vision, cooling away over 8 seconds
; 1 = on (not in thermal vision)
; 0 = off
Footprints=2
; ----------------------------------------------------------------------------------------------------
"""

COLOR_CORRECTION_BLOCK = """
[ColorCorrection]
; Colour correction of the 3D view (not the HUD, menus or subtitles), for each view on its own:
; the normal view (the keys below), night vision (NightVision*), thermal vision (ThermalVision*)
; and EMF vision (EMFVision*); also on the REMASTERED settings tab (COLOR CORRECTION: the view
; picked with the arrows under its picture). A view with every value neutral is not corrected.
; Brightness in EV: -2.0 (darker) - 2.0 (brighter), 0 = unchanged
Exposure=0.0
; Mid-tones: -1.0 (darker) - 1.0 (brighter), 0 = unchanged
Gamma=0.0
; Percent: 50 - 150, 100 = unchanged
Contrast=100
; Percent: 0 (black and white) - 200, 100 = unchanged
Saturation=100
; White balance: -100 (cold, blue) - 100 (warm, orange), 0 = unchanged
Temperature=0
; Night vision (the same values)
NightVisionExposure=0.0
NightVisionGamma=0.0
NightVisionContrast=100
NightVisionSaturation=100
NightVisionTemperature=0
; Thermal vision
ThermalVisionExposure=0.0
ThermalVisionGamma=0.0
ThermalVisionContrast=100
ThermalVisionSaturation=100
ThermalVisionTemperature=0
; EMF vision
EMFVisionExposure=0.0
EMFVisionGamma=0.0
EMFVisionContrast=100
EMFVisionSaturation=100
EMFVisionTemperature=0
"""

CAMERA_PHYSICS_BLOCK = """
[Camera]
; Horizontal field of view in degrees on a 16:9 screen (Enhanced SCCT keeps the same vertical
; view on other screens). 70 - 120; the game's own is 91 (75 on a 4:3 screen)
FieldOfView=91
; 0 = keep cargo-ship camera rocking (original)
; 1 = disable it (clears bCameraRocking on 02_CargoShip)
DisableCargoShipSway=0
; 0 = keep fish-eye warp on goggles (original)
; 1 = disable barrel warp; night / thermal / optic / cam colour stays
DisableFishEyeVision=0

[Weapons]
; Focused reticle spread floor (the game multiplies it by 0.6 while crouched)
; Lower = tighter when fully focused and more accurate.
; Game defaults: pistol 0.8, rifle 0.5
PistolAccuracyBase=0.4
RifleAccuracyBase=0.35
; Reticle spread multiplier while moving
; 0 = no movement penalty, 0.5 = half, 1 = original, 2 = double
PistolMoveSpeedPenaltyMult=0.75
RifleMoveSpeedPenaltyMult=0.75
; Settle-time multiplier for the aiming reticle
; 0 = always focused (ready to shoot, no settle wait)
; 0.5 = half of original settle time, 0.75 = 75%, etc.
; 1 = original settle time
PistolReticleSettleMult=0.75
RifleReticleSettleMult=0.75

[Fixes]
; EXPERIMENTAL OPTION !
; Tick frequency for hanging lamps and swaying cables (ESoftBody / ESBRope / ERope); while Sam
; is on a rope, ropes tick every frame so he stays in step with them. Default is ~35 Hz
; 0 = original high-FPS tick behaviour.
HighFpsForcedTickrate=35
; 1 = Bathhouse: the night vision guard below the vent room seeing Sam in the vent does
;     not count as TIMES IDENTIFIED AS INTRUDER (the guard still reacts)
; 0 = original
FixBathhouseVentEnemySpotted=1
; 1 = smoke and other particles in front of mirrors and glass always cover them (the game
;     could draw a mirror over the smoke in front of it, depending on the angle), and smoke dims
;     the glow of lights behind it
; 0 = original
FixParticleSorting=1
; 1 = Seoul 2's moon also shows in night vision (it was drawn into the glow only, and night
;     vision has no glow)
; 0 = original
FixMoonInNightVision=1

[Gameplay]
; 1 = add CUSTOM to the mission briefing loadouts (Redding's recommendation, Stealth,
;     Assault). With CUSTOM picked, the equipped-gear list edits the kit in two
;     tabs, WEAPONS and GADGETS (the last row switches tabs): left click an item
;     = one more, right click = one less; the rifle row above the list changes
;     SC-20K ammo (keys: PgUp / PgDn = pick item, Left / Right = change amount).
;     Ammo is the total carried, by full magazines. CUSTOM always starts as a
;     copy of the mission's Stealth loadout and changes are not saved.
; 0 = original loadouts only
EnableCustomLoadouts=1
; Highest custom amounts. Ammo is in rounds
; (per clip: SC-20K 30, pistol 20, shotgun 7, sniper 6).
; Attachments are ON / OFF; the rifle carries two. Switching on a third switches
; off the foregrip first, then sniper / shotgun; the launcher only goes by hand.
; Without the launcher its rounds (sticky camera / shocker, airfoil, gas) are OFF.
CustomLoadoutMaxRifleAmmoAmount=300
CustomLoadoutMaxPistolAmmoAmount=100
CustomLoadoutMaxShotgunAmmoAmount=35
CustomLoadoutMaxSniperAmmoAmount=30
CustomLoadoutMaxGadgetAmount=10
CustomLoadoutMaxGrenadeAmount=5
CustomLoadoutMaxMineAmount=5
; 1 = add MISSION STATISTICS to the OPSAT menu: the end-of-mission statistics page
;     (time, alarms, knockouts...) with the counters of the mission being played.
;     OPSAT / EXIT buttons as on the other OPSAT pages (Esc = back to the OPSAT);
;     the mission time keeps running while it is open.
; 0 = original OPSAT menu
EnableOpsatStatistics=1
; 1 = center the OPSAT main menu in its panel (with or without MISSION STATISTICS)
; 0 = original position (a bit low)
EnableOpsatCentering=1
; 1 = reactive shoulder light (as in Double Agent v1): Sam's radio light on the shoulder
;     keeps its colour while he is hidden, turns orange while he is visible (lit enough
;     for the guards to see him) and red once he has been identified as an intruder, an
;     alarm has been raised or a body has been found; red stays until the end of the level. Only the shoulder light changes: the goggle
;     lights keep their colour.
; 0 = original light
EnableReactiveShoulderLight=1
; How lit Sam must be for orange (the game's visibility levels):
; 1 = barely visible, 2 = partially, 3 = mostly, 4 = fully visible
ShoulderLightVisibleLevel=1
; Colours as Unreal hue 0-255 (0 = red, 20 = orange, 40 = yellow, 85 = green, 170 = blue)
ShoulderLightVisibleHue=30
ShoulderLightIdentifiedHue=0
; 0 = full colour ... 255 = white
ShoulderLightSaturation=0
; Colour of Sam's goggle and suit lights as RRGGBB (as in the Widescreen Fix; also on the REMASTERED
; settings tab, GAMEPLAY), the shoulder light too while the reactive shoulder light is not orange or
; red. E.g. FFD437 topaz, FF3737 Voron red, 3766FF navy, FF3795 pink, B137FF violet, FFFFFF white,
; F3FF37 gold, FF9937 amber, 37E0FF ghost blue.
; Default = their own colour (green)
GogglesLightColor=Default
; Suit lights as in Splinter Cell: Blacklist, by how visible Sam is (the stealth meter):
; 1 = bright in the shadows, the weaker the more visible he is; 2 = the other way round
; 0 = original (not used on I AM A SPLINTER CELL)
BlacklistIndicators=0
; 1 = skip PRESS ANY KEY TO CONTINUE once a level has loaded (the level starts at once)
; 0 = original
SkipPressAnyKeyToContinue=0
; 1 = add three new game difficulties after EXPERT:
;     HARDCORE: EXPERT with saving turned off (no quick save, quick load, saves or
;     checkpoints; a failed mission restarts the level). Loading a save from the LOAD GAME
;     menu and restarting the level still work. The CUSTOM briefing loadout becomes
;     NO ITEMS: no ammo and no gadgets, not editable (the mission's own loadouts can still
;     be picked).
;     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1), 40% of the EXPERT time for
;     the hacking minigame, 10 OCP shots per mission, and every body found, alarm raised,
;     camera that sees Sam or guard who starts a fight with him counted as TIMES IDENTIFIED
;     AS INTRUDER.
;     I AM A SPLINTER CELL: REALISTIC in first person (as EnableFirstPersonMode=1), 25% of
;     the EXPERT time for the hacking minigame and 5 OCP shots per mission.
; 0 = original difficulties
EnableCustomDifficulties=1
; 1 = minimal HUD: only the reticle, the interaction box (top right), mission countdowns and
;     the gadget selection while Ctrl is held are shown; health, weapon / ammo, light and noise
;     meters, messages, objective / note popups and the other HUD parts are hidden
; 0 = full HUD
MinimalHUD=0
; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and
;     follows his animations (doors, locks, ledges, ladders...); he looks up / down as fast
;     as left / right. SplinterCell3Settings.ini is changed in memory only (the file is not
;     modified). I AM A SPLINTER CELL (EnableCustomDifficulties) is always first person.
;     Never in co-op (both games run both players alike there): the original camera.
; 0 = original camera
EnableFirstPersonMode=0
; 1 = screenshot mode on its key (ScreenshotModeKey; in a level, outside the menus): the game
;     freezes, the HUD and the subtitles are hidden and a free camera comes up with a settings
;     panel: focal length (field of view), digital zoom, roll, vision mode, vision grain, ISO,
;     depth of field (aperture, focus point) and colour correction (filter, exposure, contrast,
;     saturation, temperature, tint, vignette). The game's vision keys switch the vision mode too.
;     Right mouse + mouse: look, WASD: move, Q / E: down / up, Shift / Ctrl: faster / slower,
;     H: hide the panel, Enter: take a screenshot (PNG in System\\Screenshots), Esc / its key:
;     back to the game.
; 0 = off
EnableScreenshotMode=1
; The screenshot mode's key (also on the REMASTER tab: SCREENSHOT MODE KEY, click it and press the
;     key): F1 ... F12, a letter or digit (not W A S D Q E H), NumPad0 ... NumPad9, Insert, Delete,
;     Home, End, PageUp, PageDown, Pause, ScrollLock.
; The key no longer does what the game has on it (F2: ShowDebug).
ScreenshotModeKey=F2
"""

LOCALIZATION_BLOCK = """
[Localization]
; Language codes: cze, deu, esp, fra, hun, int, ita, pol, prt, rus, svk
; Empty override = use [Localization] Language= from Settings.ini
; Text / HUD / menus: System\\Localization\\*.<lang> when present for that language
; Otherwise Magma reads Data\\System\\Localization\\ from the UMD for that language
; If neither disk nor UMD has the language, text falls back to int (English)
; HUD fonts load from System\\Localization\\Fonts\\<lang>\\ (else UMD Fonts\\<lang>\\)

; Leave empty to follow Settings.ini. Overrides Magma UI / HUD / menu text language.
OverrideTextLanguage=
; Leave empty to follow Settings.ini. Overrides spoken audio + lipsync language.
OverrideAudioLanguage=
"""

SPLIT_SCREEN_BLOCK = """
[SplitScreen]
; Split-screen co-op (needs Enhanced SCCT; also the SPLIT SCREEN row of the co-op CREATE GAME page):
; 1 = vertical (side by side), 2 = horizontal (one above the other), 0 = off.
; Creating a co-op game with it on puts this game (player 1: keyboard and mouse) in its half of
; the monitor and starts a second game for player 2 (controller only) in the other half. That one
; joins at once as the profile "Player 2" (made when missing, in its own save folder; its log
; Remaster_P2.log). Backing out of the co-op session or
; closing player 2's game ends the split screen and puts this game's window back.
Layout=0
; Sounds both players hear: 1 = a spoken line plays once, in the game of the player nearer to it
;     (radio and other lines without a position: player 1's game); every other sound both games
;     play (the same sound at the same place: rain, a shot...) too; 0 = each game plays all it
;     hears. Music plays in player 1's game only.
SharedSounds=1
"""

UI_BLOCK = """
[UI]
; 1 = show spoken conversation text at the bottom of the screen
; Uses language from System/Settings.ini
; When native languages are enabled still displays set language from Settings.ini
DisplayDialogs=1
; Leave empty to follow OverrideTextLanguage (or Settings.ini). Overrides subtitle / dialog overlay language only.
OverrideDialogsLanguage=
; 1 = additionally displays also chat box comms (Lambert, Grim, etc)
DialogShowEchelonComms=0
; 1 = shows interrogation subtitles
DialogShowInterrogations=1
; 1 = shows transcript subtitles on videos
; Requires JSON transcripts in System\\Localization\\Transcripts\\.
DialogShowVideos=1
; 1 = shows NPC bark / callout subtitles from P_Barks.<lang>
; Requires UTF-8 P_Barks.<lang> in System\\Localization\\Barks\\.
DialogShowBarks=1
; 1 = in-game subtitles only for lines spoken in a native language (conversations and NPC
;     barks), with USE NATIVE LANGUAGES on in the game's options. DialogShowEchelonComms,
;     DialogShowInterrogations and DialogShowBarks are then ignored; video subtitles still
;     follow DialogShowVideos.
; 0 = in-game subtitles as set above
DisplayOnlyNativeDialogs=0
; 1 = in-game subtitles also while the minimal HUD is on (MinimalHUD, REALISTIC, I AM A SPLINTER CELL)
; 0 = no in-game subtitles with the minimal HUD (video subtitles are always shown)
AllowInGameSubtitlesOnMinimalHud=0

; Gap from the bottom of the text to the bottom of the current screen resolution
DialogBottomPaddingPercent=5
; Max width of one text line as % of the current screen resolution
DialogMaxWidthSizePercent=50

DialogFontSize=38
DialogBold=1
; 0 = invisible, 1-255 = text alpha
DialogAlpha=255
DialogColor=FFFFFF
; Width of outline in pixels, 0 = disable outline
DialogOutlinePixels=1
; Color of outline
DialogOutlineColor=000000
; 0 = invisible, 1-255 = outline alpha
DialogOutlineAlpha=255
; 0 = no backdrop, 1-255 = backdrop alpha
DialogBackgroundAlpha=0
DialogBackgroundColor=000000

; 1 = hide the SPEAKER: prefix from the overlay
HideSpeakerName=0
; 1 = trims the speaker name from some debug format of NKSold_NAME to simply NAME
DialogSpeakerTrim=1
; 1 = when speaker name is not available use audio cue shortcut
DisplaySpeakerCueGuess=1
; Up to 12 RGB hex colours for speaker names
DialogSpeakerColors=FFFF00,00FFFF,FF7F00,7FFF00,FF77FF,7F7FFF,FF4444,44FFAA,AACCFF,FFAA44,DD88FF,88FF88
; 1 = if enabled then each new speaker in conversation uses new color from DialogSpeakerColors
DialogSpeakerUseDifferentColors=1
; 1 = whole text line has matching color with speaker color
DialogMatchEntireLineColorWithSpeaker=0
"""


def _pe_fields(data: bytes) -> dict:
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    opt = e_lfanew + 24
    size_opt = struct.unpack_from("<H", data, e_lfanew + 20)[0]
    return {
        "magic": struct.unpack_from("<H", data, opt)[0],
        "imgbase": struct.unpack_from("<I", data, opt + 28)[0],
        "export_dir_off": opt + 96,
        "nsec": struct.unpack_from("<H", data, e_lfanew + 6)[0],
        "sec0": opt + size_opt,
    }


def _sections(data: bytes, pe: dict) -> list[dict]:
    out = []
    for i in range(pe["nsec"]):
        off = pe["sec0"] + i * 40
        vsize, va, rsize, raw = struct.unpack_from("<IIII", data, off + 8)
        out.append({"name": bytes(data[off : off + 8]), "vsize": vsize, "va": va, "rsize": rsize, "raw": raw})
    return out


def _rva_to_off(sections: list[dict], rva: int) -> int:
    for s in sections:
        if s["va"] <= rva < s["va"] + max(s["vsize"], s["rsize"]):
            return rva - s["va"] + s["raw"]
    raise RuntimeError(f"RVA {rva:#x} is outside every section")


def _check_pe(data: bytes, path: Path) -> dict:
    pe = _pe_fields(data)
    if pe["magic"] != 0x10B:
        raise RuntimeError(f"{path}: not PE32")
    if pe["imgbase"] != IMGBASE:
        raise RuntimeError(
            f"{path}: ImageBase {pe['imgbase']:#x} (expected {IMGBASE:#x}). "
            "This remaster patch is only for splintercell3.exe ImageBase 0x10900000."
        )
    return pe


def _has_rmst(data: bytes, pe: dict) -> bool:
    return any(s["name"] == RMST_NAME for s in _sections(data, pe))


def _export_names(data: bytes) -> list[str]:
    """Return the exported names of a PE32 DLL (empty if it has none or is not PE32)."""
    try:
        pe = _pe_fields(data)
        if pe["magic"] != 0x10B:
            return []
        rva = struct.unpack_from("<I", data, pe["export_dir_off"])[0]
        if not rva:
            return []
        sections = _sections(data, pe)
        off = _rva_to_off(sections, rva)
        count, names_rva = struct.unpack_from("<I", data, off + 24)[0], struct.unpack_from("<I", data, off + 32)[0]
        names_off = _rva_to_off(sections, names_rva)
        out = []
        for i in range(count):
            name_off = _rva_to_off(sections, struct.unpack_from("<I", data, names_off + 4 * i)[0])
            out.append(data[name_off : data.index(b"\x00", name_off)].decode("latin-1"))
        return out
    except (struct.error, ValueError, RuntimeError):
        return []


def is_remaster_dll(path: Path) -> bool:
    """True if ``path`` is a Remaster.dll build (any name, any version)."""
    return path.is_file() and DLL_MARKER in _export_names(path.read_bytes())


def remaster_bak_path(exe: Path) -> Path:
    return Path(str(exe) + REMASTER_BAK_SUFFIX)


def _restore_legacy_exe(path: Path, log: list[str]) -> None:
    """Undo the EXE patch of older versions (``.rmst`` section) from ``.remaster.bak``."""
    data = path.read_bytes()
    if not _has_rmst(data, _check_pe(data, path)):
        return
    bak = remaster_bak_path(path)
    if not bak.is_file():
        raise RuntimeError(
            f"{path}: was patched by an older remaster version and {bak.name} is missing. "
            "Restore a clean splintercell3.exe first."
        )
    if _has_rmst(bak.read_bytes(), _check_pe(bak.read_bytes(), bak)):
        raise RuntimeError(f"{bak}: backup is already patched. Restore a clean splintercell3.exe first.")
    shutil.copy2(bak, path)
    bak.unlink()
    log.append(f"restored {path.name} from {bak.name} (the EXE is no longer modified)")


def _relocate_section_to_top(text: str, name: str) -> str:
    """Move an existing [section] to the start of the INI. No-op if missing or already first."""
    lower = text.lower()
    tag = f"[{name.lower()}]"
    start = lower.find(tag)
    if start < 0:
        return text
    if not text[:start].strip():
        return text
    nxt = lower.find("\n[", start + 1)
    if nxt < 0:
        block = text[start:].strip("\n")
        rest = text[:start].strip("\n")
    else:
        block = text[start:nxt].strip("\n")
        rest = (text[:start].rstrip() + "\n\n" + text[nxt + 1 :].lstrip()).strip("\n")
    if not rest:
        return block + "\n"
    return block + "\n\n" + rest + "\n"


_CUSTOM_DIFFICULTIES_COMMENT = """; 1 = add three new game difficulties after EXPERT:
;     HARDCORE: EXPERT with saving turned off (no quick save, quick load, saves or
;     checkpoints; a failed mission restarts the level). Loading a save from the LOAD GAME
;     menu and restarting the level still work. The CUSTOM briefing loadout becomes
;     NO ITEMS: no ammo and no gadgets, not editable (the mission's own loadouts can still
;     be picked).
;     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1), 40% of the EXPERT time for
;     the hacking minigame, 10 OCP shots per mission, and every body found, alarm raised,
;     camera that sees Sam or guard who starts a fight with him counted as TIMES IDENTIFIED
;     AS INTRUDER.
;     I AM A SPLINTER CELL: REALISTIC in first person (as EnableFirstPersonMode=1), 25% of
;     the EXPERT time for the hacking minigame and 5 OCP shots per mission.
; 0 = original difficulties
"""


def _migrate_ini_keys(text: str) -> str:
    if "ShowAllDialogs=" in text:
        text = text.replace("ShowAllDialogs=", "DisplayDialogs=")
    if "DialogShowVideos=" not in text:
        needle = "DialogShowInterrogations="
        i = text.find(needle)
        insert = (
            "; 1 = shows transcript subtitles on videos\n"
            "; Requires JSON transcripts in System\\Localization\\Transcripts\\.\n"
            "DialogShowVideos=1\n"
        )
        if i >= 0:
            nl = text.find("\n", i)
            if nl < 0:
                text = text + "\n" + insert
            else:
                text = text[: nl + 1] + insert + text[nl + 1 :]
        elif "[UI]" in text or "[ui]" in text:
            text = text.rstrip() + "\n" + insert
    if "DialogShowBarks=" not in text:
        needle = "DialogShowVideos="
        i = text.find(needle)
        insert = (
            "; 1 = shows NPC bark / callout subtitles from P_Barks.<lang>\n"
            "; Requires UTF-8 P_Barks.<lang> in System\\Localization\\Barks\\.\n"
            "DialogShowBarks=1\n"
        )
        if i >= 0:
            nl = text.find("\n", i)
            if nl < 0:
                text = text + "\n" + insert
            else:
                text = text[: nl + 1] + insert + text[nl + 1 :]
        elif "[Localization]" in text or "[localization]" in text or "[UI]" in text or "[ui]" in text:
            text = text.rstrip() + "\n" + insert
    if "DialogMaxWidthSizePercent=" not in text:
        insert = (
            "; Max width of one text line as % of the current screen resolution\n"
            "DialogMaxWidthSizePercent=50\n"
        )
        needle = "DialogBottomPaddingPercent="
        i = text.find(needle)
        if i >= 0:
            nl = text.find("\n", i)
            if nl < 0:
                text = text + "\n" + insert
            else:
                text = text[: nl + 1] + insert + text[nl + 1 :]
        elif "[UI]" in text or "[ui]" in text:
            text = text.rstrip() + "\n" + insert
    if "AllowInGameSubtitlesOnMinimalHud=" not in text:
        insert = (
            "; 1 = in-game subtitles also while the minimal HUD is on (MinimalHUD, REALISTIC, I AM A SPLINTER CELL)\n"
            "; 0 = no in-game subtitles with the minimal HUD (video subtitles are always shown)\n"
            "AllowInGameSubtitlesOnMinimalHud=0\n"
        )
        i = text.find("DialogShowBarks=")
        if i >= 0:
            nl = text.find("\n", i)
            text = text + "\n" + insert if nl < 0 else text[: nl + 1] + insert + text[nl + 1 :]
        elif "[UI]" in text or "[ui]" in text:
            text = text.rstrip() + "\n" + insert
    if "DisplayOnlyNativeDialogs=" not in text:
        insert = (
            "; 1 = in-game subtitles only for lines spoken in a native language (conversations and NPC\n"
            ";     barks), with USE NATIVE LANGUAGES on in the game's options. DialogShowEchelonComms,\n"
            ";     DialogShowInterrogations and DialogShowBarks are then ignored; video subtitles still\n"
            ";     follow DialogShowVideos.\n"
            "; 0 = in-game subtitles as set above\n"
            "DisplayOnlyNativeDialogs=0\n"
        )
        i = text.find("DialogShowBarks=")
        if i >= 0:
            nl = text.find("\n", i)
            text = text + "\n" + insert if nl < 0 else text[: nl + 1] + insert + text[nl + 1 :]
        elif "[Localization]" in text or "[localization]" in text or "[UI]" in text or "[ui]" in text:
            text = text.rstrip() + "\n" + insert
    if "OverrideTextLanguage=" not in text:
        block = LOCALIZATION_BLOCK.strip("\n")
        text = block + "\n\n" + text.lstrip()
        if not text.endswith("\n"):
            text += "\n"
    text = _relocate_section_to_top(text, "Localization")
    if "OverrideDialogsLanguage=" not in text:
        needle = "DisplayDialogs="
        i = text.find(needle)
        if i >= 0:
            nl = text.find("\n", i)
            if nl >= 0:
                text = text[: nl + 1] + (
                    "; Leave empty value to synchronize language with [Localization] OverrideTextLanguage settings from Remaster.ini\n"
                    "; Can override language of dialogs with value of: cze, deu, esp, fra, hun, int, ita, pol, prt, rus, svk\n"
                    "; If given text translation does not exist then int (english) will be used.\n"
                    "OverrideDialogsLanguage=\n"
                ) + text[nl + 1 :]
    if "DialogAlpha=" not in text:
        needle = "DialogColor="
        i = text.find(needle)
        if i >= 0:
            text = text[:i] + (
                "; 0 = invisible, 1-255 = text alpha\n"
                "DialogAlpha=255\n"
            ) + text[i:]
    if "DialogMatchEntireLineColorWithSpeaker=" not in text:
        needle = "DialogSpeakerUseDifferentColors="
        i = text.find(needle)
        if i >= 0:
            nl = text.find("\n", i)
            if nl < 0:
                text = text + (
                    "\n; 1 = whole text line has matching color with speaker color\n"
                    "DialogMatchEntireLineColorWithSpeaker=0\n"
                )
            else:
                text = text[: nl + 1] + (
                    "; 1 = whole text line has matching color with speaker color\n"
                    "DialogMatchEntireLineColorWithSpeaker=0\n"
                ) + text[nl + 1 :]
    if "DisplaySpeakerQueGuess=" in text:
        text = text.replace("DisplaySpeakerQueGuess=", "DisplaySpeakerCueGuess=")
        text = text.replace("audio que shortcut", "audio cue shortcut")
    if "DisplaySpeakerCueGuess=" not in text:
        needle = "DialogSpeakerTrim="
        i = text.find(needle)
        if i >= 0:
            nl = text.find("\n", i)
            insert = (
                "; 1 = when speaker name is not available use audio cue shortcut\n"
                "DisplaySpeakerCueGuess=1\n"
            )
            if nl < 0:
                text = text + "\n" + insert
            else:
                text = text[: nl + 1] + insert + text[nl + 1 :]
    if "FPPDoFStrengthMultiplier=" not in text:
        m = re.search(r"(?m)^ApplyDoFToFirstPersonMode=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; Strength of the always-on FPP depth of field: DepthOfFieldStrength x this
; (aiming in FPP keeps the full DepthOfFieldStrength)
FPPDoFStrengthMultiplier=0.5
""" + text[m.end():]
    if "ReflectionQuality=" not in text:
        m = re.search(r"(?m)^FPPDoFStrengthMultiplier=.*\n", text) or re.search(r"(?im)^\[Effects\][ \t]*\n", text)
        if m is not None:
            text = text[: m.end()] + """; ----------------------------------------------------------------------------------------------------
; Reflections
; ----------------------------------------------------------------------------------------------------
; Wet ground, puddles, pools and polished floors (the surfaces the game gives a cubemap reflection,
; facing up) reflect the scene around them: the reflection's resolution in % of the screen's,
; 100, 75, 50 or 25 (also on the REMASTERED settings tab)
; 0 = off (the game's cubemaps)
ReflectionQuality=50
""" + text[m.end():]
    if "ImprovedOcean=" not in text:
        m = re.search(r"(?m)^ReflectionQuality=.*\n", text) or re.search(r"(?im)^\[Effects\][ \t]*\n", text)
        if m is not None:
            text = text[: m.end()] + """; ----------------------------------------------------------------------------------------------------
; Ocean
; ----------------------------------------------------------------------------------------------------
; The sea of Lighthouse, Cargo Ship and Battery drawn with real waves (moving swells, foam,
; reflections of the sky, the moon's or the sun's glitter, animated caustics) (also on the
; REMASTERED settings tab)
; 1 = on
; 0 = off (the game's flat sea)
ImprovedOcean=1
""" + text[m.end():]
    if "Footprints=" not in text:
        m = re.search(r"(?m)^ImprovedOcean=.*\n", text) or re.search(r"(?im)^\[Effects\][ \t]*\n", text)
        if m is not None:
            text = text[: m.end()] + """; ----------------------------------------------------------------------------------------------------
; Footprints
; ----------------------------------------------------------------------------------------------------
; Sam and the NPCs leave footprints in sand, gravel, mud, snow and grass, seen for 12 seconds (also
; on the REMASTERED settings tab)
; 2 = on, and every step (on any ground) warm in thermal vision, cooling away over 8 seconds
; 1 = on (not in thermal vision)
; 0 = off
Footprints=2
""" + text[m.end():]
    if "FieldOfView=" not in text:
        m = re.search(r"(?im)^\[Camera\][ \t]*\n", text)
        if m is not None:
            text = text[: m.end()] + """; Horizontal field of view in degrees on a 16:9 screen (Enhanced SCCT keeps the same vertical
; view on other screens). 70 - 120; the game's own is 91 (75 on a 4:3 screen)
FieldOfView=91
""" + text[m.end():]
    if "DisableFishEyeVision=" not in text:
        needle = "DisableCargoShipSway="
        i = text.find(needle)
        if i >= 0:
            nl = text.find("\n", i)
            insert = (
                "; 0 = keep fish-eye warp on goggles (original)\n"
                "; 1 = disable barrel warp; night / thermal / optic / cam colour stays\n"
                "DisableFishEyeVision=0\n"
            )
            if nl < 0:
                text = text + "\n" + insert
            else:
                text = text[: nl + 1] + insert + text[nl + 1 :]
    if "PistolReticleSettleMult=" not in text:
        insert = (
            "\n[Weapons]\n"
            "; Focused reticle spread floor (the game multiplies it by 0.6 while crouched)\n"
            "; Lower = tighter when fully focused and more accurate.\n"
            "; Game defaults: pistol 0.8, rifle 0.5\n"
            "PistolAccuracyBase=0.4\n"
            "RifleAccuracyBase=0.35\n"
            "; Reticle spread multiplier while moving\n"
            "; 0 = no movement penalty, 0.5 = half, 1 = original, 2 = double\n"
            "PistolMoveSpeedPenaltyMult=0.75\n"
            "RifleMoveSpeedPenaltyMult=0.75\n"
            "; Settle-time multiplier for the aiming reticle\n"
            "; 0 = always focused (ready to shoot, no settle wait)\n"
            "; 0.5 = half of original settle time, 0.75 = 75%, etc.\n"
            "; 1 = original settle time\n"
            "PistolReticleSettleMult=0.75\n"
            "RifleReticleSettleMult=0.75\n"
        )
        needle = "DisableFishEyeVision="
        i = text.find(needle)
        if i >= 0:
            nl = text.find("\n", i)
            if nl < 0:
                text = text + insert
            else:
                text = text[: nl + 1] + insert + text[nl + 1 :]
        else:
            text = text + insert
    # Weapons keys added by later versions go above the existing ones (INI order:
    # AccuracyBase, MoveSpeedPenaltyMult, ReticleSettleMult).
    def _insert_before(text: str, block: str, anchors) -> str:
        for a in anchors:
            i = text.find(a)
            if i >= 0:
                ls = text.rfind("\n", 0, i) + 1
                return text[:ls] + block + text[ls:]
        # default: first entry of the [Weapons] section
        i = text.find("[Weapons]")
        if i >= 0:
            nl = text.find("\n", i)
            if nl >= 0:
                return text[: nl + 1] + block + text[nl + 1 :]
        return text
    if "PistolMoveSpeedPenaltyMult=" not in text:
        text = _insert_before(text, (
            "; Reticle spread multiplier while moving\n"
            "; 0 = no movement penalty, 0.5 = half, 1 = original, 2 = double\n"
            "PistolMoveSpeedPenaltyMult=0.75\n"
            "RifleMoveSpeedPenaltyMult=0.75\n"
        ), ("; Settle-time multiplier for the aiming reticle", "PistolReticleSettleMult="))
    if "PistolAccuracyBase=" not in text:
        text = _insert_before(text, (
            "; Focused reticle spread floor (the game multiplies it by 0.6 while crouched)\n"
            "; Lower = tighter when fully focused and more accurate.\n"
            "; Game defaults: pistol 0.8, rifle 0.5\n"
            "PistolAccuracyBase=0.4\n"
            "RifleAccuracyBase=0.35\n"
        ), ())
    if "EnableCustomLoadouts=" not in text:
        block = (
            "[Gameplay]\n"
            "; 1 = add CUSTOM to the mission briefing loadouts (Redding's recommendation, Stealth,\n"
            ";     Assault). With CUSTOM picked, the equipped-gear list edits the kit in two\n"
            ";     tabs, WEAPONS and GADGETS (the last row switches tabs): left click an item\n"
            ";     = one more, right click = one less; the rifle row above the list changes\n"
            ";     SC-20K ammo (keys: PgUp / PgDn = pick item, Left / Right = change amount).\n"
            ";     Ammo is the total carried, by full magazines. CUSTOM always starts as a\n"
            ";     copy of the mission's Stealth loadout and changes are not saved.\n"
            "; 0 = original loadouts only\n"
            "EnableCustomLoadouts=1\n"
            "; Highest custom amounts. Ammo is in rounds\n"
            "; (per clip: SC-20K 30, pistol 20, shotgun 7, sniper 6).\n"
            "; Attachments are ON / OFF; the rifle carries two. Switching on a third switches\n"
            "; off the foregrip first, then sniper / shotgun; the launcher only goes by hand.\n"
            "; Without the launcher its rounds (sticky camera / shocker, airfoil, gas) are OFF.\n"
            "CustomLoadoutMaxRifleAmmoAmount=300\n"
            "CustomLoadoutMaxPistolAmmoAmount=100\n"
            "CustomLoadoutMaxShotgunAmmoAmount=35\n"
            "CustomLoadoutMaxSniperAmmoAmount=30\n"
            "CustomLoadoutMaxGadgetAmount=10\n"
            "CustomLoadoutMaxGrenadeAmount=5\n"
            "CustomLoadoutMaxMineAmount=5\n"
        )
        i = text.find("[Physics]")
        if i >= 0:
            text = text[:i] + block + "\n\n" + text[i:]
        else:
            text = text.rstrip("\n") + "\n\n" + block
    if "EnableCustomLoadouts=" in text and "CustomLoadoutMaxRifleAmmoAmount=" not in text:
        i = text.find("[Gameplay]")
        if i >= 0:
            j = text.find("\n[", i + 1)
            j = len(text) if j < 0 else j + 1
            body = text[i:j]
            enabled = "1"
            for line in body.splitlines():
                if line.strip().startswith("EnableCustomLoadouts="):
                    enabled = line.split("=", 1)[1].strip() or "1"
            block = (
            "[Gameplay]\n"
            "; 1 = add CUSTOM to the mission briefing loadouts (Redding's recommendation, Stealth,\n"
            ";     Assault). With CUSTOM picked, the equipped-gear list edits the kit in two\n"
            ";     tabs, WEAPONS and GADGETS (the last row switches tabs): left click an item\n"
            ";     = one more, right click = one less; the rifle row above the list changes\n"
            ";     SC-20K ammo (keys: PgUp / PgDn = pick item, Left / Right = change amount).\n"
            ";     Ammo is the total carried, by full magazines. CUSTOM always starts as a\n"
            ";     copy of the mission's Stealth loadout and changes are not saved.\n"
            "; 0 = original loadouts only\n"
                f"EnableCustomLoadouts={enabled}\n"
            "; Highest custom amounts. Ammo is in rounds\n"
            "; (per clip: SC-20K 30, pistol 20, shotgun 7, sniper 6).\n"
            "; Attachments are ON / OFF; the rifle carries two. Switching on a third switches\n"
            "; off the foregrip first, then sniper / shotgun; the launcher only goes by hand.\n"
            "; Without the launcher its rounds (sticky camera / shocker, airfoil, gas) are OFF.\n"
            "CustomLoadoutMaxRifleAmmoAmount=300\n"
            "CustomLoadoutMaxPistolAmmoAmount=100\n"
            "CustomLoadoutMaxShotgunAmmoAmount=35\n"
            "CustomLoadoutMaxSniperAmmoAmount=30\n"
            "CustomLoadoutMaxGadgetAmount=10\n"
            "CustomLoadoutMaxGrenadeAmount=5\n"
            "CustomLoadoutMaxMineAmount=5\n"
            )
            text = text[:i] + block + "\n\n" + text[j:].lstrip("\n")
    # Earlier CUSTOM help text, and saved custom amounts (no longer stored)
    help_text = (
        "; 1 = add CUSTOM to the mission briefing loadouts (Redding's recommendation, Stealth,\n"
        ";     Assault). With CUSTOM picked, the equipped-gear list edits the kit in two\n"
        ";     tabs, WEAPONS and GADGETS (the last row switches tabs): left click an item\n"
        ";     = one more, right click = one less; the rifle row above the list changes\n"
        ";     SC-20K ammo (keys: PgUp / PgDn = pick item, Left / Right = change amount).\n"
        ";     Ammo is the total carried, by full magazines. CUSTOM always starts as a\n"
        ";     copy of the mission's Stealth loadout and changes are not saved.\n"
    )
    text = re.sub(
        r"(?m)^; 1 = add CUSTOM to the mission briefing loadouts.*\n(?:;     .*\n)*",
        lambda _m: help_text,
        text,
        count=1,
    )
    while m := re.search(r"(?im)^\[CustomLoadout\][ \t]*(?:\n|$)", text):
        nxt = re.search(r"(?m)^\[", text[m.end():])
        end = m.end() + nxt.start() if nxt else len(text)
        text = text[: m.start()] + text[end:]
        text = text.rstrip("\n") + "\n"
    if "EnableOpsatStatistics=" not in text:
        stats_block = (
            "; 1 = add MISSION STATISTICS to the OPSAT menu: the end-of-mission statistics page\n"
            ";     (time, alarms, knockouts...) with the counters of the mission being played.\n"
            ";     OPSAT / EXIT buttons as on the other OPSAT pages (Esc = back to the OPSAT);\n"
            ";     the mission time keeps running while it is open.\n"
            "; 0 = original OPSAT menu\n"
            "EnableOpsatStatistics=1\n"
        )
        m = re.search(r"(?m)^CustomLoadoutMaxMineAmount=.*\n", text)
        if m is None:
            m = re.search(r"(?m)^EnableCustomLoadouts=.*\n", text)
        if m is not None:
            text = text[: m.end()] + stats_block + text[m.end():]
    if "EnableOpsatCentering=" not in text:
        m = re.search(r"(?m)^EnableOpsatStatistics=.*\n", text)
        if m is not None:
            text = (text[: m.end()]
                    + "; 1 = center the OPSAT main menu in its panel (with or without MISSION STATISTICS)\n"
                    + "; 0 = original position (a bit low)\n"
                    + "EnableOpsatCentering=1\n"
                    + text[m.end():])
    if "FixBathhouseVentEnemySpotted=" not in text:
        m = re.search(r"(?m)^EnableOpsatCentering=.*\n", text)
        if m is not None:
            text = (text[: m.end()]
                    + "; 1 = Bathhouse: the night vision guard below the vent room seeing Sam in the vent does\n"
                    + ";     not count as TIMES IDENTIFIED AS INTRUDER (the guard still reacts)\n"
                    + "; 0 = original\n"
                    + "FixBathhouseVentEnemySpotted=1\n"
                    + text[m.end():])
    if "EnableReactiveShoulderLight=" not in text:
        m = re.search(r"(?m)^FixBathhouseVentEnemySpotted=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; 1 = reactive shoulder light (as in Double Agent v1): Sam's radio light on the shoulder
;     keeps its colour while he is hidden, turns orange while he is visible (lit enough
;     for the guards to see him) and red once he has been identified as an intruder, an
;     alarm has been raised or a body has been found; red stays until the end of the level. Only the shoulder light changes: the goggle
;     lights keep their colour.
; 0 = original light
EnableReactiveShoulderLight=1
; How lit Sam must be for orange (the game's visibility levels):
; 1 = barely visible, 2 = partially, 3 = mostly, 4 = fully visible
ShoulderLightVisibleLevel=1
; Colours as Unreal hue 0-255 (0 = red, 20 = orange, 40 = yellow, 85 = green, 170 = blue)
ShoulderLightVisibleHue=30
ShoulderLightIdentifiedHue=0
; 0 = full colour ... 255 = white
ShoulderLightSaturation=0
; Colour of Sam's goggle and suit lights as RRGGBB (as in the Widescreen Fix; also on the REMASTERED
; settings tab, GAMEPLAY), the shoulder light too while the reactive shoulder light is not orange or
; red. E.g. FFD437 topaz, FF3737 Voron red, 3766FF navy, FF3795 pink, B137FF violet, FFFFFF white,
; F3FF37 gold, FF9937 amber, 37E0FF ghost blue.
; Default = their own colour (green)
GogglesLightColor=Default
; Suit lights as in Splinter Cell: Blacklist, by how visible Sam is (the stealth meter):
; 1 = bright in the shadows, the weaker the more visible he is; 2 = the other way round
; 0 = original (not used on I AM A SPLINTER CELL)
BlacklistIndicators=0
; 1 = skip PRESS ANY KEY TO CONTINUE once a level has loaded (the level starts at once)
; 0 = original
SkipPressAnyKeyToContinue=0
; 1 = add three new game difficulties after EXPERT:
;     HARDCORE: EXPERT with saving turned off (no quick save, quick load, saves or
;     checkpoints; a failed mission restarts the level). Loading a save from the LOAD GAME
;     menu and restarting the level still work. The CUSTOM briefing loadout becomes
;     NO ITEMS: no ammo and no gadgets, not editable (the mission's own loadouts can still
;     be picked).
;     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1), 40% of the EXPERT time for
;     the hacking minigame, 10 OCP shots per mission, and every body found, alarm raised,
;     camera that sees Sam or guard who starts a fight with him counted as TIMES IDENTIFIED
;     AS INTRUDER.
;     I AM A SPLINTER CELL: REALISTIC in first person (as EnableFirstPersonMode=1), 25% of
;     the EXPERT time for the hacking minigame and 5 OCP shots per mission.
; 0 = original difficulties
EnableCustomDifficulties=1
; 1 = minimal HUD: only the reticle, the interaction box (top right), mission countdowns and
;     the gadget selection while Ctrl is held are shown; health, weapon / ammo, light and noise
;     meters, messages, objective / note popups and the other HUD parts are hidden
; 0 = full HUD
MinimalHUD=0
""" + text[m.end():]
    if "[localizationkeys]" in text.lower() and "Hardcore.int=" not in text:
        m = re.search(r"(?m)^CustomLoadoutHint\.svk=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; HARDCORE new game difficulty
Hardcore.cze=HARDCORE
Hardcore.deu=HARDCORE
Hardcore.esp=EXTREMO
Hardcore.fra=HARDCORE
Hardcore.hun=HARDCORE
Hardcore.int=HARDCORE
Hardcore.ita=ESTREMO
Hardcore.pol=HARDCORE
Hardcore.prt=EXTREMO
Hardcore.rus=ХАРДКОР
Hardcore.svk=HARDCORE
; REALISTIC new game difficulty (HARDCORE + minimal HUD)
Realistic.cze=REALISTICKÁ
Realistic.deu=REALISTISCH
Realistic.esp=REALISTA
Realistic.fra=RÉALISTE
Realistic.hun=VALÓSÁGHŰ
Realistic.int=REALISTIC
Realistic.ita=REALISTICO
Realistic.pol=REALISTYCZNY
Realistic.prt=REALISTA
Realistic.rus=РЕАЛИСТИЧНЫЙ
Realistic.svk=REALISTICKÁ
; I AM A SPLINTER CELL new game difficulty (REALISTIC in first person; SPLINTER CELL stays
; untranslated)
IAmASplinterCell.cze=JSEM SPLINTER CELL
IAmASplinterCell.deu=ICH BIN EIN SPLINTER CELL
IAmASplinterCell.esp=SOY UN SPLINTER CELL
IAmASplinterCell.fra=JE SUIS UN SPLINTER CELL
IAmASplinterCell.hun=SPLINTER CELL VAGYOK
IAmASplinterCell.int=I AM A SPLINTER CELL
IAmASplinterCell.ita=SONO UNO SPLINTER CELL
IAmASplinterCell.pol=JESTEM SPLINTER CELL
IAmASplinterCell.prt=SOU UM SPLINTER CELL
IAmASplinterCell.rus=Я - SPLINTER CELL
IAmASplinterCell.svk=SOM SPLINTER CELL
; CUSTOM briefing loadout while playing HARDCORE (no ammo, no gadgets)
NoItemsLoadout.cze=BEZ VYBAVENÍ
NoItemsLoadout.deu=KEINE AUSRÜSTUNG
NoItemsLoadout.esp=SIN EQUIPO
NoItemsLoadout.fra=AUCUN ÉQUIPEMENT
NoItemsLoadout.hun=NINCS FELSZERELÉS
NoItemsLoadout.int=NO ITEMS
NoItemsLoadout.ita=NESSUN OGGETTO
NoItemsLoadout.pol=BEZ WYPOSAŻENIA
NoItemsLoadout.prt=SEM EQUIPAMENTO
NoItemsLoadout.rus=БЕЗ СНАРЯЖЕНИЯ
NoItemsLoadout.svk=BEZ VÝBAVY
; STATISTICS entry of the OPSAT menu (EnableOpsatStatistics)
Statistics.cze=STATISTIKY
Statistics.deu=STATISTIKEN
Statistics.esp=ESTADÍSTICAS
Statistics.fra=STATISTIQUES
Statistics.hun=STATISZTIKA
Statistics.int=STATISTICS
Statistics.ita=STATISTICHE
Statistics.pol=STATYSTYKI
Statistics.prt=ESTATÍSTICAS
Statistics.rus=СТАТИСТИКА
Statistics.svk=ŠTATISTIKY
""" + text[m.end():]
    if "[localizationkeys]" in text.lower() and "NoItemsLoadout.int=" not in text:
        m = re.search(r"(?m)^Hardcore\.svk=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; CUSTOM briefing loadout while playing HARDCORE (no ammo, no gadgets)
NoItemsLoadout.cze=BEZ VYBAVENÍ
NoItemsLoadout.deu=KEINE AUSRÜSTUNG
NoItemsLoadout.esp=SIN EQUIPO
NoItemsLoadout.fra=AUCUN ÉQUIPEMENT
NoItemsLoadout.hun=NINCS FELSZERELÉS
NoItemsLoadout.int=NO ITEMS
NoItemsLoadout.ita=NESSUN OGGETTO
NoItemsLoadout.pol=BEZ WYPOSAŻENIA
NoItemsLoadout.prt=SEM EQUIPAMENTO
NoItemsLoadout.rus=БЕЗ СНАРЯЖЕНИЯ
NoItemsLoadout.svk=BEZ VÝBAVY
; STATISTICS entry of the OPSAT menu (EnableOpsatStatistics)
Statistics.cze=STATISTIKY
Statistics.deu=STATISTIKEN
Statistics.esp=ESTADÍSTICAS
Statistics.fra=STATISTIQUES
Statistics.hun=STATISZTIKA
Statistics.int=STATISTICS
Statistics.ita=STATISTICHE
Statistics.pol=STATYSTYKI
Statistics.prt=ESTATÍSTICAS
Statistics.rus=СТАТИСТИКА
Statistics.svk=ŠTATISTIKY
""" + text[m.end():]
    if "[localizationkeys]" in text.lower() and "Statistics.int=" not in text:
        m = re.search(r"(?m)^NoItemsLoadout\.svk=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; STATISTICS entry of the OPSAT menu (EnableOpsatStatistics)
Statistics.cze=STATISTIKY
Statistics.deu=STATISTIKEN
Statistics.esp=ESTADÍSTICAS
Statistics.fra=STATISTIQUES
Statistics.hun=STATISZTIKA
Statistics.int=STATISTICS
Statistics.ita=STATISTICHE
Statistics.pol=STATYSTYKI
Statistics.prt=ESTATÍSTICAS
Statistics.rus=СТАТИСТИКА
Statistics.svk=ŠTATISTIKY
""" + text[m.end():]
    if "EnableReactiveShoulderLight=" in text and "ShoulderLightVisibleLevel=" not in text:
        m = re.search(r"(?m)^EnableReactiveShoulderLight=.*\n", text)
        if m is not None:
            text = (text[: m.end()]
                    + "; How lit Sam must be for orange (the game's visibility levels):\n"
                    + "; 1 = barely visible, 2 = partially, 3 = mostly, 4 = fully visible\n"
                    + "ShoulderLightVisibleLevel=1\n"
                    + text[m.end():])
    if "EnableReactiveShoulderLight=" in text and "GogglesLightColor=" not in text:
        m = re.search(r"(?m)^ShoulderLightSaturation=.*(?:\n|$)", text) or re.search(
            r"(?m)^EnableReactiveShoulderLight=.*(?:\n|$)", text)
        if m is not None:
            end = m.end()
            text = text[:end] + ("" if text[:end].endswith("\n") else "\n") + """; Colour of Sam's goggle and suit lights as RRGGBB (as in the Widescreen Fix; also on the REMASTERED
; settings tab, GAMEPLAY), the shoulder light too while the reactive shoulder light is not orange or
; red. E.g. FFD437 topaz, FF3737 Voron red, 3766FF navy, FF3795 pink, B137FF violet, FFFFFF white,
; F3FF37 gold, FF9937 amber, 37E0FF ghost blue.
; Default = their own colour (green)
GogglesLightColor=Default
; Suit lights as in Splinter Cell: Blacklist, by how visible Sam is (the stealth meter):
; 1 = bright in the shadows, the weaker the more visible he is; 2 = the other way round
; 0 = original (not used on I AM A SPLINTER CELL)
BlacklistIndicators=0
; 1 = skip PRESS ANY KEY TO CONTINUE once a level has loaded (the level starts at once)
; 0 = original
SkipPressAnyKeyToContinue=0
""" + text[end:]
    text = re.sub(r"(?m)^ShoulderLightVisibleHue=(?:40|20)[ \t]*$", "ShoulderLightVisibleHue=30", text)   # old defaults
    text = text.replace("(0 = red, 40 = yellow, 85 = green", "(0 = red, 20 = orange, 40 = yellow, 85 = green")
    text = text.replace("turns yellow while he is visible", "turns orange while he is visible")
    text = text.replace("How lit Sam must be for yellow", "How lit Sam must be for orange")
    text = text.replace(
        ";     red stays until the end of the level. Suits whose shoulder light shares its glow with\n"
        ";     the goggle lights (SamC) keep the original light.\n",
        ";     red stays until the end of the level. Only the shoulder light changes: the goggle\n"
        ";     lights keep their colour.\n")
    text = text.replace(
        ";     for the guards to see him) and red once he has been identified as an intruder;\n"
        ";     red stays until the end of the level.",
        ";     for the guards to see him) and red once he has been identified as an intruder or an\n"
        ";     alarm has been raised; red stays until the end of the level.")
    text = text.replace(
        ";     for the guards to see him) and red once he has been identified as an intruder or an\n"
        ";     alarm has been raised; red stays until the end of the level.",
        ";     for the guards to see him) and red once he has been identified as an intruder, an\n"
        ";     alarm has been raised or a body has been found; red stays until the end of the level.")
    if "MinimalHUD=" not in text:
        m = re.search(r"(?m)^Enable(?:CustomDifficulties|HardcoreDifficulty)=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; 1 = minimal HUD: only the reticle, the interaction box (top right), mission countdowns and
;     the gadget selection while Ctrl is held are shown; health, weapon / ammo, light and noise
;     meters, messages, objective / note popups and the other HUD parts are hidden
; 0 = full HUD
MinimalHUD=0
""" + text[m.end():]
    text = text.replace('; 1 = minimal HUD: only the interaction box (top right), mission countdowns and the gadget\n;     selection while Ctrl is held are shown; health, weapon / ammo, light and noise meters,\n;     messages and the other HUD parts are hidden\n', '; 1 = minimal HUD: only the reticle, the interaction box (top right), mission countdowns and\n;     the gadget selection while Ctrl is held are shown; health, weapon / ammo, light and noise\n;     meters, messages and the other HUD parts are hidden\n')
    text = text.replace(";     The CUSTOM briefing loadout becomes NO ITEMS: no ammo and no gadgets, not editable\n;     (the mission's own loadouts can still be picked).\n; 0 = original difficulties\n", ";     The CUSTOM briefing loadout becomes NO ITEMS: no ammo and no gadgets, not editable\n;     (the mission's own loadouts can still be picked).\n;     Also adds REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1).\n; 0 = original difficulties\n")
    text = text.replace("MinimalHUD=1\n", "MinimalHUD=0\n")   # dev default
    text = text.replace("""; 1 = first person camera: aiming a weapon and aiming a throw (also crouched) use a camera
;     inside Sam's head, Sam walks faster while aiming and looks up / down as fast as left /
;     right. SplinterCell3Settings.ini is changed in memory only (the file is not modified).
""", """; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and
;     follows his animations (doors, locks, ledges, ladders...); he looks up / down as fast
;     as left / right. SplinterCell3Settings.ini is changed in memory only (the file is not
;     modified). I AM A SPLINTER CELL (EnableCustomDifficulties) is always first person.
""")
    text = text.replace("""; 1 = first person camera, always on: walking, running, crouching, aiming and throwing use a
;     camera at Sam's eyes; Sam walks faster while aiming and looks up / down as fast as left /
;     right. Carrying, grabbing, back to the wall, ladders, pipes, ropes and vents keep their
;     cameras. SplinterCell3Settings.ini is changed in memory only (the file is not modified).
""", """; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and
;     follows his animations (doors, locks, ledges, ladders...); he looks up / down as fast
;     as left / right. SplinterCell3Settings.ini is changed in memory only (the file is not
;     modified). I AM A SPLINTER CELL (EnableCustomDifficulties) is always first person.
""")
    text = text.replace("""; 1 = first person camera: walking, running, crouching, jumping, aiming and throwing use a
;     camera at Sam's head; Sam walks faster while aiming and looks up / down as fast as left /
;     right. Doors, locks, ledges, ladders, pipes, carrying and the other actions keep their
;     third person cameras. SplinterCell3Settings.ini is changed in memory only (the file is
;     not modified).
""", """; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and
;     follows his animations (doors, locks, ledges, ladders...); he looks up / down as fast
;     as left / right. SplinterCell3Settings.ini is changed in memory only (the file is not
;     modified). I AM A SPLINTER CELL (EnableCustomDifficulties) is always first person.
""")
    text = text.replace("""; 1 = first person camera, in every action: the view is at Sam's head and follows his
;     animations (doors, locks, ledges, ladders...); Sam walks faster while aiming and looks
;     up / down as fast as left / right. SplinterCell3Settings.ini is changed in memory only
;     (the file is not modified).
""", """; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and
;     follows his animations (doors, locks, ledges, ladders...); he looks up / down as fast
;     as left / right. SplinterCell3Settings.ini is changed in memory only (the file is not
;     modified). I AM A SPLINTER CELL (EnableCustomDifficulties) is always first person.
""")
    text = text.replace("""; 1 = first person camera, always on: the view is at Sam's head in every action and follows
;     his animations (doors, locks, ledges, ladders...); while he moves freely he turns with
;     the view; he walks faster while aiming and looks up / down as fast as left / right.
;     SplinterCell3Settings.ini is changed in memory only (the file is not modified).
""", """; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and
;     follows his animations (doors, locks, ledges, ladders...); he looks up / down as fast
;     as left / right. SplinterCell3Settings.ini is changed in memory only (the file is not
;     modified). I AM A SPLINTER CELL (EnableCustomDifficulties) is always first person.
""")
    if "EnableFirstPersonMode=" not in text:
        m = re.search(r"(?m)^MinimalHUD=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and
;     follows his animations (doors, locks, ledges, ladders...); he looks up / down as fast
;     as left / right. SplinterCell3Settings.ini is changed in memory only (the file is not
;     modified). I AM A SPLINTER CELL (EnableCustomDifficulties) is always first person.
;     Never in co-op (both games run both players alike there): the original camera.
; 0 = original camera
EnableFirstPersonMode=0
""" + text[m.end():]
    if "EnableScreenshotMode=" not in text:
        m = re.search(r"(?m)^EnableFirstPersonMode=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; 1 = screenshot mode on its key (ScreenshotModeKey; in a level, outside the menus): the game
;     freezes, the HUD and the subtitles are hidden and a free camera comes up with a settings
;     panel: focal length (field of view), digital zoom, roll, vision mode, vision grain, ISO,
;     depth of field (aperture, focus point) and colour correction (filter, exposure, contrast,
;     saturation, temperature, tint, vignette). The game's vision keys switch the vision mode too.
;     Right mouse + mouse: look, WASD: move, Q / E: down / up, Shift / Ctrl: faster / slower,
;     H: hide the panel, Enter: take a screenshot (PNG in System\\Screenshots), Esc / its key:
;     back to the game.
; 0 = off
EnableScreenshotMode=1
; The screenshot mode's key (also on the REMASTER tab: SCREENSHOT MODE KEY, click it and press the
;     key): F1 ... F12, a letter or digit (not W A S D Q E H), NumPad0 ... NumPad9, Insert, Delete,
;     Home, End, PageUp, PageDown, Pause, ScrollLock.
; The key no longer does what the game has on it (F2: ShowDebug).
ScreenshotModeKey=F2
""" + text[m.end():]
    if "ScreenshotModeKey=" not in text:
        m = re.search(r"(?m)^EnableScreenshotMode=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; The screenshot mode's key (also on the REMASTER tab: SCREENSHOT MODE KEY, click it and press the
;     key): F1 ... F12, a letter or digit (not W A S D Q E H), NumPad0 ... NumPad9, Insert, Delete,
;     Home, End, PageUp, PageDown, Pause, ScrollLock.
; The key no longer does what the game has on it (F2: ShowDebug).
ScreenshotModeKey=F2
""" + text[m.end():]
    # EnableHardcoreDifficulty -> EnableCustomDifficulties (HARDCORE and REALISTIC), value kept
    text = re.sub(
        r"; 1 = add HARDCORE to the new game difficulties:.*?\nEnableHardcoreDifficulty=([^\n]*)\n",
        lambda m: _CUSTOM_DIFFICULTIES_COMMENT + "EnableCustomDifficulties=" + m.group(1) + "\n",
        text, flags=re.S)
    text = re.sub(r"(?m)^Enable(?:Hardcore|dCustom)Difficult(?:y|ies)=", "EnableCustomDifficulties=", text)
    for _old in ('; EXPERIMENTAL OPTION !\n; Tick frequency for hanging lamps and swaying cables (ESoftBody / ESBRope / ERope)\n; Default is ~35 Hz\n; 0 = original high-FPS tick behaviour.\n',
                 "; EXPERIMENTAL OPTION !\n; High-FPS physics fix. Soft bodies (cloth, cables, climbable ropes) step with the real frame\n; time instead of the game's 15 ms minimum, so they move at the right speed at any FPS; hanging\n; lamps and wind tick at this frequency (Hz). Default is ~35 Hz\n; 0 = original high-FPS tick behaviour.\n",
                 "; EXPERIMENTAL OPTION !\n; High-FPS physics fix: soft bodies (cloth, cables, hanging lamps, climbable ropes) step with\n; the real frame time instead of the game's 15 ms minimum, so they move at the right speed at\n; any FPS. Any value above 0 turns it on.\n; 0 = original high-FPS behaviour.\n",
                 '; EXPERIMENTAL OPTION !\n; Tick frequency for hanging lamps and swaying cables (ESoftBody / ESBRope / ERope); while Sam\n; is on a rope he ticks at this frequency too, in step with it. Default is ~35 Hz\n; 0 = original high-FPS tick behaviour.\n'):
        text = text.replace(_old, '; EXPERIMENTAL OPTION !\n; Tick frequency for hanging lamps and swaying cables (ESoftBody / ESBRope / ERope); while Sam\n; is on a rope, ropes tick every frame so he stays in step with them. Default is ~35 Hz\n; 0 = original high-FPS tick behaviour.\n')
    for _old in (';     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1) and half the time for the\n;     hacking minigame.\n',
                 ';     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1) and a tenth of the EXPERT\n;     time for the hacking minigame.\n',
                 ';     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1) and half the EXPERT time\n;     for the hacking minigame.\n',
                 ';     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1) and 40% of the EXPERT time\n;     for the hacking minigame.\n',
                 ';     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1), 40% of the EXPERT time for\n;     the hacking minigame, 10 OCP shots per mission, and every body found or guard who starts\n;     a fight with Sam counted as TIMES IDENTIFIED AS INTRUDER.\n',
                 ';     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1), 40% of the EXPERT time for\n;     the hacking minigame, 10 OCP shots per mission, and every body found, alarm raised or\n;     guard who starts a fight with Sam counted as TIMES IDENTIFIED AS INTRUDER.\n'):
        text = text.replace(_old, ';     REALISTIC: HARDCORE with the minimal HUD (as MinimalHUD=1), 40% of the EXPERT time for\n;     the hacking minigame, 10 OCP shots per mission, and every body found, alarm raised,\n;     camera that sees Sam or guard who starts a fight with him counted as TIMES IDENTIFIED\n;     AS INTRUDER.\n')
    if "[localizationkeys]" in text.lower() and "Realistic.int=" not in text:
        m = re.search(r"(?m)^Hardcore\.svk=.*\n", text)
        if m is not None:
            text = text[: m.end()] + """; REALISTIC new game difficulty (HARDCORE + minimal HUD)
Realistic.cze=REALISTICKÁ
Realistic.deu=REALISTISCH
Realistic.esp=REALISTA
Realistic.fra=RÉALISTE
Realistic.hun=VALÓSÁGHŰ
Realistic.int=REALISTIC
Realistic.ita=REALISTICO
Realistic.pol=REALISTYCZNY
Realistic.prt=REALISTA
Realistic.rus=РЕАЛИСТИЧНЫЙ
Realistic.svk=REALISTICKÁ
; I AM A SPLINTER CELL new game difficulty (REALISTIC in first person; SPLINTER CELL stays
; untranslated)
IAmASplinterCell.cze=JSEM SPLINTER CELL
IAmASplinterCell.deu=ICH BIN EIN SPLINTER CELL
IAmASplinterCell.esp=SOY UN SPLINTER CELL
IAmASplinterCell.fra=JE SUIS UN SPLINTER CELL
IAmASplinterCell.hun=SPLINTER CELL VAGYOK
IAmASplinterCell.int=I AM A SPLINTER CELL
IAmASplinterCell.ita=SONO UNO SPLINTER CELL
IAmASplinterCell.pol=JESTEM SPLINTER CELL
IAmASplinterCell.prt=SOU UM SPLINTER CELL
IAmASplinterCell.rus=Я - SPLINTER CELL
IAmASplinterCell.svk=SOM SPLINTER CELL
""" + text[m.end():]
    text = text.replace(';     the gadget selection while Ctrl is held are shown; health, weapon / ammo, light and noise\n;     meters, messages and the other HUD parts are hidden\n', ';     the gadget selection while Ctrl is held are shown; health, weapon / ammo, light and noise\n;     meters, messages, objective / note popups and the other HUD parts are hidden\n')
    if "DialogVideoFontSize=" not in text:
        insert = (
            "\n; Dialog font settings for video subtitles\n"
            "DialogVideoFontSize=38\n"
            "DialogVideoBold=1\n"
            "; 0 = invisible, 1-255 = text alpha\n"
            "DialogVideoAlpha=255\n"
            "DialogVideoColor=FFFFFF\n"
            "; Width of outline in pixels, 0 = disable outline\n"
            "DialogVideoOutlinePixels=1\n"
            "; Color of outline\n"
            "DialogVideoOutlineColor=000000\n"
            "; 0 = invisible, 1-255 = outline alpha\n"
            "DialogVideoOutlineAlpha=255\n"
            "; 0 = no backdrop, 1-255 = backdrop alpha\n"
            "DialogVideoBackgroundAlpha=128\n"
            "DialogVideoBackgroundColor=000000\n"
        )
        needle = "DialogBackgroundColor="
        i = text.find(needle)
        if i >= 0:
            nl = text.find("\n", i)
            if nl < 0:
                text = text + insert
            else:
                text = text[: nl + 1] + insert + text[nl + 1 :]
    if "DialogOutlinePixels=" not in text:
        insert = (
            "; Width of outline in pixels, 0 = disable outline\n"
            "DialogOutlinePixels=1\n"
            "; Color of outline\n"
            "DialogOutlineColor=000000\n"
        )
        needle = "DialogColor="
        i = text.find(needle)
        if i >= 0:
            nl = text.find("\n", i)
            if nl < 0:
                text = text + "\n" + insert
            else:
                text = text[: nl + 1] + insert + text[nl + 1 :]
    if "DialogVideoOutlinePixels=" not in text and "DialogVideoColor=" in text:
        insert = (
            "; Width of outline in pixels, 0 = disable outline\n"
            "DialogVideoOutlinePixels=1\n"
            "; Color of outline\n"
            "DialogVideoOutlineColor=000000\n"
        )
        needle = "DialogVideoColor="
        i = text.find(needle)
        if i >= 0:
            nl = text.find("\n", i)
            if nl < 0:
                text = text + "\n" + insert
            else:
                text = text[: nl + 1] + insert + text[nl + 1 :]
    for key, after in (("DialogOutlineAlpha", "DialogOutlineColor="), ("DialogVideoOutlineAlpha", "DialogVideoOutlineColor=")):
        if key + "=" not in text:                           # the outline's alpha (settings page)
            i = text.find("\n" + after)
            if i >= 0:
                nl = text.find("\n", i + 1)
                insert = "; 0 = invisible, 1-255 = outline alpha\n" + key + "=255\n"
                text = text + "\n" + insert if nl < 0 else text[: nl + 1] + insert + text[nl + 1 :]
    if "HighFpsForcedTickrate=" not in text:
        if "FixHighFPSForcedTickrate=" in text:
            text = text.replace("FixHighFPSForcedTickrate=", "HighFpsForcedTickrate=")
        else:
            hz = "0" if "\nFixHighFPS=0" in text or text.startswith("FixHighFPS=0") else "35"
            new_phys = (
                "[Physics]\n"
                "; EXPERIMENTAL OPTION !\n"
                "; Tick frequency for hanging lamps and swaying cables (ESoftBody / ESBRope / ERope)\n"
                "; Default is ~35 Hz\n"
                "; 0 = original high-FPS tick behaviour.\n"
                f"HighFpsForcedTickrate={hz}\n"
            )
            old_phys_on = (
                "[Physics]\n"
                "; EXPERIMENTAL FLAG !\n"
                "; 1 = tick hanging lamps and swaying cables (ESoftBody / ESBRope / ERope)\n"
                "; at ~35 Hz with elapsed dt. NPCs, camera and player animation always use\n"
                "; the real frame delta.\n"
                "; 0 = original high-FPS behaviour.\n"
                "FixHighFPS=1\n"
            )
            old_phys_off = old_phys_on.replace("FixHighFPS=1", "FixHighFPS=0")
            if old_phys_on in text:
                text = text.replace(old_phys_on, new_phys, 1)
            elif old_phys_off in text:
                text = text.replace(old_phys_off, new_phys, 1)
            elif "FixHighFPS=" in text:
                text = text.replace("FixHighFPS=0", "HighFpsForcedTickrate=0").replace(
                    "FixHighFPS=1", "HighFpsForcedTickrate=35"
                )
    # I AM A SPLINTER CELL (third custom difficulty)
    if "I AM A SPLINTER CELL:" not in text:
        text = text.replace("; 1 = add two new game difficulties after EXPERT:",
                            "; 1 = add three new game difficulties after EXPERT:")
        text = text.replace(";     AS INTRUDER.\n; 0 = original difficulties\n",
                            ";     AS INTRUDER.\n" + ';     I AM A SPLINTER CELL: REALISTIC in first person (as EnableFirstPersonMode=1), 25% of\n;     the EXPERT time for the hacking minigame and 5 OCP shots per mission.\n' + "; 0 = original difficulties\n")
    if "[localizationkeys]" in text.lower() and "IAmASplinterCell.int=" not in text:
        m = re.search(r"(?m)^Realistic\.svk=.*\n", text)
        if m is not None:
            text = text[: m.end()] + '; I AM A SPLINTER CELL new game difficulty (REALISTIC in first person; SPLINTER CELL stays\n; untranslated)\nIAmASplinterCell.cze=JSEM SPLINTER CELL\nIAmASplinterCell.deu=ICH BIN EIN SPLINTER CELL\nIAmASplinterCell.esp=SOY UN SPLINTER CELL\nIAmASplinterCell.fra=JE SUIS UN SPLINTER CELL\nIAmASplinterCell.hun=SPLINTER CELL VAGYOK\nIAmASplinterCell.int=I AM A SPLINTER CELL\nIAmASplinterCell.ita=SONO UNO SPLINTER CELL\nIAmASplinterCell.pol=JESTEM SPLINTER CELL\nIAmASplinterCell.prt=SOU UM SPLINTER CELL\nIAmASplinterCell.rus=Я - SPLINTER CELL\nIAmASplinterCell.svk=SOM SPLINTER CELL\n' + text[m.end():]
    text = text.replace("; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and\n;     follows his animations (doors, locks, ledges, ladders...); he walks faster while aiming\n;     and looks up / down as fast as left / right. SplinterCell3Settings.ini is changed in\n;     memory only (the file is not modified).\n", "; 1 = first person camera, always on: the view is pinned to Sam's eyes in every action and\n;     follows his animations (doors, locks, ledges, ladders...); he looks up / down as fast\n;     as left / right. SplinterCell3Settings.ini is changed in memory only (the file is not\n;     modified). I AM A SPLINTER CELL (EnableCustomDifficulties) is always first person.\n")
    if "ReduceThermalBlooming=" not in text:
        m = re.search(r"(?im)^\[Pyramid\][ \t]*\n(?:(?!\[).*\n)*?Size=.*(?:\n|$)", text)
        if m is not None:
            insert = (
                "; 1 = thermal vision: the heat glow around hot objects follows Size like the rest of the glow\n"
                ";     (less blooming above 256)\n"
                "; 0 = original wide heat glow\n"
                "ReduceThermalBlooming=1\n"
            )
            end = m.end()
            text = text[:end] + ("" if text[:end].endswith("\n") else "\n") + insert + text[end:]
    text = _move_to_fixes_section(text)
    if "FixParticleSorting=" not in text:
        m = re.search(r"(?m)^FixBathhouseVentEnemySpotted=.*(?:\n|$)", text)
        if m is not None:
            end = m.end()
            text = text[:end] + ("" if text[:end].endswith("\n") else "\n") + """; 1 = smoke and other particles in front of mirrors and glass always cover them (the game
;     could draw a mirror over the smoke in front of it, depending on the angle), and smoke dims
;     the glow of lights behind it
; 0 = original
FixParticleSorting=1
""" + text[end:]
    text = text.replace(
        ";     could draw a mirror over the smoke in front of it, depending on the angle)\n; 0 = original\nFixParticleSorting=",
        ";     could draw a mirror over the smoke in front of it, depending on the angle), and smoke dims\n"
        ";     the glow of lights behind it\n; 0 = original\nFixParticleSorting=",
    )
    if "FixMoonInNightVision=" not in text:
        m = re.search(r"(?m)^FixParticleSorting=.*(?:\n|$)", text)
        if m is not None:
            end = m.end()
            text = text[:end] + ("" if text[:end].endswith("\n") else "\n") + """; 1 = Seoul 2's moon also shows in night vision (it was drawn into the glow only, and night
;     vision has no glow)
; 0 = original
FixMoonInNightVision=1
""" + text[end:]
    if "NightVisionExposure=" not in text:
        text = _cc_vision_views(text)
    # [LocalizationKeys] is gone: the remaster's texts are in Localization\Remastered.<lang>
    while m := re.search(r"(?im)^\[LocalizationKeys\][ \t]*(?:\n|$)", text):
        nxt = re.search(r"(?m)^\[", text[m.end():])
        end = m.end() + nxt.start() if nxt else len(text)
        text = text[: m.start()] + text[end:]
        text = text.rstrip("\n") + "\n"
    # [Debug] (EnableLog, FirstPersonAnimLook) is gone: the log is always written
    while m := re.search(r"(?im)^\[Debug\][ \t]*(?:\n|$)", text):
        nxt = re.search(r"(?m)^\[", text[m.end():])
        end = m.end() + nxt.start() if nxt else len(text)
        text = text[: m.start()] + text[end:]
        text = text.rstrip("\n") + "\n"
    return _mods_section_first(text)


_CC_KEYS = ("Exposure", "Gamma", "Contrast", "Saturation", "Temperature")
_CC_VIEWS = (("NightVision", "Night vision (the same values)"), ("ThermalVision", "Thermal vision"),
             ("EMFVision", "EMF vision"))


def _cc_vision_views(text: str) -> str:
    """[ColorCorrection] per view: ApplyToVisionModes (with its comment) replaced by the vision modes'
    own keys, after Temperature. With ApplyToVisionModes=1 they take the normal view's values."""
    sec = re.search(r"(?im)^\[ColorCorrection\][ \t]*\n", text)
    if sec is None:
        return text
    nxt = re.search(r"(?m)^\[", text[sec.end():])
    end = sec.end() + nxt.start() if nxt else len(text)
    body = text[sec.end():end]
    apply_all = re.search(r"(?m)^ApplyToVisionModes[ \t]*=[ \t]*1\b", body) is not None
    values = {}
    for key, default in zip(_CC_KEYS, ("0.0", "0.0", "100", "100", "0")):
        m = re.search(rf"(?m)^{key}[ \t]*=[ \t]*(.*?)[ \t]*$", body)
        values[key] = m.group(1) if apply_all and m and m.group(1) else default
    body = body.replace(
        "; Colour correction of the 3D view (not the HUD, menus or subtitles); also on the REMASTERED\n"
        "; settings tab (COLOR CORRECTION). Every value neutral = no correction drawn.\n",
        "; Colour correction of the 3D view (not the HUD, menus or subtitles), for each view on its own:\n"
        "; the normal view (the keys below), night vision (NightVision*), thermal vision (ThermalVision*)\n"
        "; and EMF vision (EMFVision*); also on the REMASTERED settings tab (COLOR CORRECTION: the view\n"
        "; picked with the arrows under its picture). A view with every value neutral is not corrected.\n")
    body = re.sub(r"(?m)^; 1 = also in the vision modes \(night vision, thermal, EMF\).*\n", "", body)
    body = re.sub(r"(?m)^; 0 = the normal view only[ \t]*\n", "", body)
    body = re.sub(r"(?m)^ApplyToVisionModes[ \t]*=.*(?:\n|$)", "", body)
    block = "".join(f"; {label}\n" + "".join(f"{prefix}{key}={values[key]}\n" for key in _CC_KEYS)
                    for prefix, label in _CC_VIEWS)
    m = re.search(r"(?m)^Temperature[ \t]*=.*(?:\n|$)", body)
    if m is not None:
        at = m.end()
        body = body[:at] + ("" if body[:at].endswith("\n") else "\n") + block + body[at:]
    else:
        body = body.rstrip("\n") + "\n" + block + "\n"
    return text[: sec.end()] + body + text[end:]


def _mods_section_first(text: str) -> str:
    """[Mods] (Enhanced SCCT options) at the very top of the INI: added when missing, moved there
    when it is elsewhere."""
    m = re.search(r"(?im)^\[Mods\][ \t]*(?:\n|$)", text)
    if m is None:
        return MODS_BLOCK.strip("\n") + "\n\n\n" + text.lstrip()
    if not text[: m.start()].strip():
        return text
    nxt = re.search(r"(?m)^\[", text[m.end():])
    end = m.end() + nxt.start() if nxt else len(text)
    block = text[m.start() : end].strip("\n")
    rest = (text[: m.start()].rstrip("\n") + "\n\n\n" + text[end:].lstrip("\n")).strip("\n")
    return block + "\n\n\n" + rest + "\n"


_FIXES_DEFAULTS = {
    "HighFpsForcedTickrate": (
        "; EXPERIMENTAL OPTION !\n"
        "; Tick frequency for hanging lamps and swaying cables (ESoftBody / ESBRope / ERope); while Sam\n"
        "; is on a rope, ropes tick every frame so he stays in step with them. Default is ~35 Hz\n"
        "; 0 = original high-FPS tick behaviour.\n"
        "HighFpsForcedTickrate=35\n"
    ),
    "FixBathhouseVentEnemySpotted": (
        "; 1 = Bathhouse: the night vision guard below the vent room seeing Sam in the vent does\n"
        ";     not count as TIMES IDENTIFIED AS INTRUDER (the guard still reacts)\n"
        "; 0 = original\n"
        "FixBathhouseVentEnemySpotted=1\n"
    ),
    "FixParticleSorting": (
        "; 1 = smoke and other particles in front of mirrors and glass always cover them (the game\n"
        ";     could draw a mirror over the smoke in front of it, depending on the angle), and smoke dims\n"
        ";     the glow of lights behind it\n"
        "; 0 = original\n"
        "FixParticleSorting=1\n"
    ),
    "FixMoonInNightVision": (
        "; 1 = Seoul 2's moon also shows in night vision (it was drawn into the glow only, and night\n"
        ";     vision has no glow)\n"
        "; 0 = original\n"
        "FixMoonInNightVision=1\n"
    ),
}


def _move_to_fixes_section(text: str) -> str:
    """Move HighFpsForcedTickrate ([Physics]) and FixBathhouseVentEnemySpotted ([Gameplay]),
    each with its comment lines and value, into a [Fixes] section above [Gameplay]; [Physics]
    is removed."""
    if re.search(r"(?im)^\[Fixes\][ \t]*$", text) or "[gameplay]" not in text.lower():
        return text
    parts = []
    for key, default in _FIXES_DEFAULTS.items():
        m = re.search(rf"(?m)(?:^;.*\n)*^{key}=.*(?:\n|$)", text)
        if m is None:
            parts.append(default)
            continue
        piece = m.group(0)
        parts.append(piece if piece.endswith("\n") else piece + "\n")
        text = text[: m.start()] + text[m.end():]
    m = re.search(r"(?im)^\[Physics\][ \t]*(?:\n|$)", text)
    if m is not None:
        nxt = re.search(r"(?m)^\[", text[m.end():])
        end = m.end() + nxt.start() if nxt else len(text)
        text = text[: m.start()] + text[end:]
        text = text.rstrip("\n") + "\n"
    block = "[Fixes]\n" + "".join(parts)
    m = re.search(r"(?im)^\[Gameplay\]", text)
    return text[: m.start()] + block + "\n\n" + text[m.start():]


def _append_missing_ini_sections(text: str) -> str | None:
    """Add missing [Localization] (top, below [Mods]) / [Effects] / [ColorCorrection] (above [Camera]) /
    [Camera] / [Fixes] / [UI] / [SplitScreen] (above [Pyramid]).
    None if present."""
    lower = text.lower()
    extra = ""
    if "[camera]" not in lower or "[fixes]" not in lower:
        extra += CAMERA_PHYSICS_BLOCK
    if "[ui]" not in lower and "displaydialogs=" not in lower:
        extra += UI_BLOCK
    out = text
    changed = False
    if "[localization]" not in lower:
        block = LOCALIZATION_BLOCK.strip("\n")
        m = re.search(r"(?im)^\[Mods\][ \t]*(?:\n|$)", out)
        nxt = re.search(r"(?m)^\[", out[m.end():]) if m else None
        if m and nxt:   # below [Mods], which stays at the very top
            i = m.end() + nxt.start()
            out = out[:i] + block + "\n\n\n" + out[i:]
        elif m:
            out = out.rstrip() + "\n\n\n" + block + "\n"
        else:
            out = block + "\n\n" + out.lstrip()
        changed = True
    if extra:
        out = out.rstrip() + "\n" + extra
        changed = True
    if "[effects]" not in lower:   # above [Camera]
        block = EFFECTS_BLOCK.strip("\n")
        m = re.search(r"(?im)^\[Camera\]", out)
        if m:
            out = out[: m.start()] + block + "\n\n\n" + out[m.start():]
        else:
            out = out.rstrip() + "\n\n\n" + block + "\n"
        changed = True
    if "[splitscreen]" not in lower:   # above [Pyramid]
        block = SPLIT_SCREEN_BLOCK.strip("\n")
        m = re.search(r"(?im)^\[Pyramid\]", out)
        if m:
            out = out[: m.start()] + block + "\n\n\n" + out[m.start():]
        else:
            out = out.rstrip() + "\n\n\n" + block + "\n"
        changed = True
    if "[colorcorrection]" not in lower:   # below [Effects], above [Camera]
        block = COLOR_CORRECTION_BLOCK.strip("\n")
        m = re.search(r"(?im)^\[Camera\]", out)
        if m:
            out = out[: m.start()] + block + "\n\n\n" + out[m.start():]
        else:
            out = out.rstrip() + "\n\n\n" + block + "\n"
        changed = True
    if not changed:
        return None
    if not out.endswith("\n"):
        out += "\n"
    return out


def write_remaster_ini(ini_path: Path, size: int = DEFAULT_PYRAMID_SIZE) -> bool:
    """Write Remaster.ini unless a current one (with ``[Pyramid]``) already exists.

    An existing INI that predates [Camera] / [Fixes] / [UI] gets those sections appended.

    Args:
        ini_path (Path): Path to Remaster.ini.
        size (int): ``[Pyramid] Size`` written to a new INI.

    Returns:
        bool: True if the INI was written or updated, False if the existing one was kept.
    """
    if ini_path.is_file() and "[pyramid]" in ini_path.read_text(encoding="utf-8", errors="replace").lower():
        text = ini_path.read_text(encoding="utf-8", errors="replace")
        orig = text
        text = _migrate_ini_keys(text)
        updated = _append_missing_ini_sections(text)
        if updated is not None:
            text = updated
        if text == orig:
            return False
        ini_path.write_text(text, encoding="utf-8")
        return True
    ini_path.write_text(REMASTER_INI.format(size=size), encoding="utf-8")
    return True


def patch_remaster_exe(path: Path, pyramid_size: int = DEFAULT_PYRAMID_SIZE) -> list[str]:
    """Write the remaster (AVIFIL32.dll), Remaster.ini and its texts (Localization\\Remastered.<lang>)
    next to splintercell3.exe.

    Args:
        path (Path): Path to splintercell3.exe.
        pyramid_size (int): ``[Pyramid] Size`` written to a new Remaster.ini.

    Returns:
        list[str]: Human-readable log lines.

    Raises:
        RuntimeError: If the EXE is not the supported build, the DLL is missing, or a
            foreign AVIFIL32.dll is already next to the EXE.
    """
    if not PYRAMID_MIN_SIZE <= pyramid_size <= PYRAMID_MAX_SIZE:
        raise RuntimeError(f"Pyramid Size {pyramid_size} invalid (use {PYRAMID_MIN_SIZE}..{PYRAMID_MAX_SIZE})")
    if not DLL_SOURCE.is_file():
        raise RuntimeError(f"bundled {DLL_SOURCE.name} not found: {DLL_SOURCE}")

    path = path.resolve()
    log: list[str] = []
    _check_pe(path.read_bytes(), path)
    proxy = path.parent / PROXY_NAME
    if proxy.is_file() and not is_remaster_dll(proxy):
        raise RuntimeError(f"{proxy} exists and is not the remaster DLL; move it away first")

    _restore_legacy_exe(path, log)
    legacy = path.parent / LEGACY_DLL_NAME
    if is_remaster_dll(legacy):
        legacy.unlink()
        log.append(f"removed {legacy} (older version)")

    shutil.copyfile(DLL_SOURCE, proxy)
    log.append(f"wrote {proxy}")
    texts = sorted(TEXTS_SOURCE.glob(TEXTS_GLOB)) if TEXTS_SOURCE.is_dir() else []
    if texts:
        loc = path.parent / "Localization"
        loc.mkdir(exist_ok=True)
        for src in texts:
            shutil.copyfile(src, loc / src.name)
        log.append(f"wrote {len(texts)} remaster text files to {loc}")
    ini = path.parent / INI_NAME
    if write_remaster_ini(ini, pyramid_size):
        log.append(f"wrote {ini}")
    else:
        log.append(f"kept {ini}")
    return log


def restore_remaster_exe(path: Path) -> list[str]:
    """Remove the remaster (AVIFIL32.dll, Remaster.ini, Localization\\Remastered.<lang>) and undo EXE
    patches of older versions.

    Args:
        path (Path): Path to splintercell3.exe.

    Returns:
        list[str]: Human-readable log lines.

    Raises:
        RuntimeError: If an EXE patched by an older version has no backup.
    """
    path = path.resolve()
    log: list[str] = []
    _restore_legacy_exe(path, log)
    for name in (PROXY_NAME, LEGACY_DLL_NAME):
        f = path.parent / name
        if is_remaster_dll(f):
            f.unlink()
            log.append(f"removed {f}")
    loc = path.parent / "Localization"
    if loc.is_dir():
        texts = sorted(loc.glob(TEXTS_GLOB))
        for f in texts:
            f.unlink()
        if texts:
            log.append(f"removed {len(texts)} remaster text files from {loc}")
    ini = path.parent / INI_NAME
    if ini.is_file():
        ini.unlink()
        log.append(f"removed {ini}")
    if not log:
        log.append(f"remaster is not installed next to {path}")
    return log
