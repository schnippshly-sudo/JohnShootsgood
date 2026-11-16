# JohnShootsgood

JohnShootsgood is the maintained project extending the KisakCOD engine source.
Its authoritative source tree is `C:\CODmashup\Sources\JohnShootsgood`.
The original engine target names remain unchanged, including
`KisakCOD-Unified.exe`, `KisakCOD-SpRuntime.dll`, and
`KisakCOD-MpRuntime.dll`.

Configure generated files outside this repository. The standard output root is
`C:\CODmashup\Build\JohnShootsgood`; unified and legacy build files use separate
subdirectories there. The unified build requires OpenAssetTools and the DirectX
SDK. Set `OPENASSETTOOLS_ROOT` and `DXSDK_DIR` explicitly when configuring if
they are not at the documented reference paths.

The maintained runtime uses the CoD4 installation at
`D:\SteamLibrary\steamapps\common\Call of Duty 4` and the retail WaW runtime
assets at `D:\SteamLibrary\steamapps\common\Call of Duty World at War`.
The WaW Mod Tools installation is a reference only. Do not publish proprietary
game data, extracted assets, local dependencies with unreviewed licenses, or
source affected by the original KisakCOD DMCA dispute without legal review.

## About the project
The original engine base is an open source, buildable reimplementation of Call
of Duty 4. JohnShootsgood extends that engine for the project-specific unified
SP/MP runtime and World at War integration described in this repository.

Aimed towards mod developers and COD4 enthusiasts.

![licimg](./GPLv3_Logo.png)

### Development Blog
Learn about the Development of KisakCOD here: [https://lwss.github.io/Duty-Of-Kisak/](https://lwss.github.io/Duty-Of-Kisak/)

## Current Requirements
- Windows OS
- Visual Studio 2022
- CMake >= 3.16
- [DirectX SDK 2010](https://www.microsoft.com/en-us/download/details.aspx?id=6812)
- Steam with a copy of [Call of Duty 4](https://store.steampowered.com/app/7940/Call_of_Duty_4_Modern_Warfare_2007/)


## How to build

Read [`BUILDING.md`](BUILDING.md) for the maintained unified build command,
external dependency paths and legacy build wrapper. Generated files go under
`C:\CODmashup\Build\JohnShootsgood`, outside this repository. Keep game files
in the original retail installations; do not copy them into the source tree.


```
Keep in Mind: This is a ~20 year old game with some known exploits. We will try to fix these as we become aware of them.
However, there is a non-zero chance of some type of binary exploitation when playing online. Use a sandbox (Sandboxie?) for peace of mind. 
```

## Known Issues
(Use the **[issues](https://github.com/SwagSoftware/KisakCOD/issues)** section)

## Troubleshooting
- ***Can't Connect to Dedicated Server*** :
  -  Check `net_ip` and `net_port`, the server will increment the port if the preferred one isn't available but the client won't sweep upwards.
 - ***DLL Error upon launch*** :
   - You didn't copy over the necessary runtime DLL's

## FAQ
- Can we use AI in this project?
  - Yes you can, but you're still responsible for whatever you commit. In general, you should have the AI be assisting you, and not carrying you. We have started using AI to help de-bug, and it's been extremely helpful.

## Credits and Special Thanks
- ***All Original COD4 Developers (for creating one of the best games of all time)***
- https://github.com/PJayB/jk3src (Jedi Academy fork with .sln)
- https://github.com/voron00/CoD2rev_Server - Useful yacc code for the gsc scripting here
- https://github.com/shiversoftdev/BO3Enhanced - Viewed as reference code for some of the Steam API Auth
- [RAD Game Tools](https://www.radgametools.com/) for their Bink and Miles Sound System libraries.
- [ODE Physics](https://www.ode.org/) COD4 uses a modified version of this physics engine.


## Discord
[Join the KisakCOD Discord](https://discord.gg/9uqntRWMA3)
