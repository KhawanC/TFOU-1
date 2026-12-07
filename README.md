# The Fix Of Us Part I

A one-click stutter and performance fix for **The Last of Us Part I** on PC (Steam).

![The Fix Of Us window](docs/gui.png)

Open `TheFixOfUs.exe`, click **Inject**, and play. To undo everything, click **Remove**.

## What it fixes

On mid-range PCs the game stutters badly and runs at low frame rates. In practice it usually runs out of video memory and spills into system RAM. The fix combines three parts:

1. **Smarter video memory use**: a small `d3d12.dll` written for this project sits between the game and DirectX 12. When VRAM runs out, it makes Windows move textures out of VRAM first, and keep the buffers the game reads and writes every frame.
2. **Shaders compiled during loading screens**: [Shadcomp](https://github.com/ShyVortex/tlou-reduce-shadcomp/releases) No more wait 10 hours on the menu screen to wait shaders load
3. **A newer upscaler for your GPU**, through [OptiScaler](https://github.com/optiscaler/OptiScaler): To run a better version of FSR 4 or DLSS.

| Your GPU | Upscaler you get |
|---|---|
| AMD Radeon RX 7000 / RX 6000, and Radeon 600M–800M integrated graphics | **FSR 4.1.2** ([cyboman build](https://github.com/zgauthier2000/fsr4-shader-performance-overrides), made for these cards) |
| AMD Radeon RX 9000 | **FSR 4** (AMD's official version) |
| NVIDIA GeForce RTX | **DLSS 4**: the newest DLSS from NVIDIA, with the transformer model |
| Other GPUs (older AMD, GTX, Intel) | The game's own upscaler; the other two parts still apply |

The window detects your GPU and picks the right option.

## Results

Same spot in the game, 1920×1080, High preset, upscaler set to AMD FSR (Quality) in the game menu. Measured with [CapFrameX](https://www.capframex.com/). Only gameplay counts: the first 40 seconds of each capture (menu and loading) are left out.

![FPS during gameplay](docs/fps.svg)

![Frame time during gameplay](docs/frametime.svg)

| | Without the fix | With the fix |
|---|---|---|
| Average FPS | 33.2 | **59.7** (at the 60 FPS cap) |
| 1% low | 8.1 | **32.3** |
| 0.1% low | 5.7 | **19.1** |
| Frames slower than 33 ms | 377 | **11** |
| Frames slower than 50 ms | 75 | **2** |
| Worst frame | 198 ms | **83 ms** |
| GPU busy time per frame (median) | ~27 ms | **~13.5 ms** |
| Game's VRAM (dedicated) | 4.7 GB | 5.7 GB |
| CPU usage (median) | 56% | 84% |

How to read this:
- **The "with the fix" run hit the game's 60 FPS cap**, so the real average is somewhat higher than 59.7.
- **It is all three parts together.** Each part was not measured on its own, so this does not show how much of the gain comes from each one.
- **These are single runs captured by hand**, not a controlled benchmark.
- **CPU usage goes up**: shaders are compiled per act and DirectStorage streams more data. On a weaker CPU, the CPU may become the limit.

### Test system

| | |
|---|---|
| CPU | AMD Ryzen 5 5600X (6 cores / 12 threads) |
| GPU | AMD Radeon RX 7600 8 GB, PCIe 3.0 x8 (B450 board), Resizable BAR off |
| Driver | AMD Software: Adrenalin 26.11.2 |
| RAM | 16 GB DDR4-3600 |
| Storage | NVMe SSD (Kingston NV2) |
| OS | Windows 11 Pro, Hardware-accelerated GPU scheduling on, Game Mode on |

## How to install

### Requirements

- **The Last of Us Part I from Steam, current update** (Steam build `18995818`). The window shows your build and refuses to install on any other version, because the shader patch only works on this exact version of the game.
- Windows 10 or 11, 64-bit.
- An internet connection the first time you click **Inject** (about 200 MB of downloads).

### Steps

1. Download `TheFixOfUs.exe` from this repository's [releases](../../releases).
2. Close the game and open `TheFixOfUs.exe`.
   - Windows may show a SmartScreen warning because the program is not code-signed. Click **More info → Run anyway**.
3. The window finds the game through Steam. If it doesn't, click **Browse...** and pick the game folder (the one with `tlou-i.exe`).
4. Check that it says **Steam build 18995818 (supported)** and shows your GPU.
5. Click **Inject** and wait for the "Done!" message.
6. Start the game from Steam. In the game's display settings:
   - **AMD**: set the upscaler to **AMD FSR**. It now runs FSR 4.
   - **NVIDIA RTX**: set the upscaler to **NVIDIA DLSS**. It now runs DLSS 4.
   - Use your monitor's native resolution. On AMD, also turn **Radeon Super Resolution off** in AMD Software.
   - Press **Insert** in game to open the OptiScaler menu and see which upscaler is active.

### Uninstall

Close the game, open `TheFixOfUs.exe` and click **Remove**. Every file the fix replaced is put back from its backup, and each backup is checked against its saved hash first.

### What Inject does

- Downloads the parts below from their official sources, checks each file's SHA-256, and keeps them in `%LOCALAPPDATA%\TheFixOfUs`. Nothing is downloaded again on later installs.
- Backs up every game file it replaces into the `tlou-fix` folder inside the game folder.
- Moves the game's shader cache (`psolibs`) into that backup, so shaders are rebuilt per act.
- Refuses to overwrite a `d3d12.dll` or `version.dll` that belongs to another mod.

| Part | Source |
|---|---|
| Shader patch | [tlou-reduce-shadcomp 1.9.2](https://github.com/ShyVortex/tlou-reduce-shadcomp/releases) |
| OptiScaler 0.9.5 | [optiscaler/OptiScaler](https://github.com/optiscaler/OptiScaler/releases) |
| FSR 4.1.2 cyboman (AMD RX 6000/7000 and integrated) | [zgauthier2000/fsr4-shader-performance-overrides](https://github.com/zgauthier2000/fsr4-shader-performance-overrides/releases) |
| DLSS 310.9.16 (NVIDIA RTX) | [NVIDIA/DLSS](https://github.com/NVIDIA/DLSS) |

These parts are not included in this repository; each one has its own license.

## Good to know

- **The first load of each act is slow** (several minutes the first time) while its shaders are compiled. Later loads are fast.
- After a crash or forced close, the game asks *"Run in safe mode?"*. Answer **No**.
- **Steam's "Verify integrity of game files" or a game update undoes part of the fix.** Open `TheFixOfUs.exe`, click **Remove**, then **Inject** again.
- **On 8 GB cards, texture quality still matters.** The fix makes running out of VRAM hurt less, but lowering textures a step still helps.
- **CapFrameX:** set its *Overlay renderer* to **Off**. Its in-game overlay crashes the game when OptiScaler is installed. Capturing with the hotkey works normally.

### Settings and logs (optional)

`tlou-fix.ini` in the game folder can be edited with Notepad:

| Key | Default | Meaning |
|---|---|---|
| `[residencia] PrioridadeAltaRenderTargets` | `1` | Keep render targets, depth buffers and UAVs in VRAM first. `0` = the game's original behavior |
| `[pso] MedirPso` | `1` | Log shader (PSO) creation times |
| `[pso] LogPsoAcimaMs` | `4` | Log each shader that takes longer than this (ms) |
| `[geral] IntervaloLogMs` | `1000` | How often to log VRAM use (ms) |
| `[geral] LogAlocacaoAcimaMB` | `64` | Log each memory allocation larger than this (MB) |

The fix writes `tlou-fix.log` in the game folder each time the game starts. OptiScaler writes `OptiScaler.log`.

## Repository layout

| Path | Contents |
|---|---|
| `src/` | The `d3d12.dll` proxy (C) |
| `gui/` | The Inject / Remove window (C#) |
| `instalar.ps1` | Install / remove logic used by the window |
| `tlou-fix.ini` | Default settings |
| `build.ps1` | Builds `bin/d3d12.dll` (Zig) and `bin/TheFixOfUs.exe` (.NET Framework compiler) |
| `test/` | Self-test of the proxy outside the game |
| `docs/` | README images and the script that draws the charts |

Code comments and log messages are in Portuguese.

## Changelog

- **0.3.0**: `TheFixOfUs.exe` with one-click Inject / Remove. The upscaler is picked by GPU (FSR 4.1.2 cyboman, official FSR 4, or DLSS 4). DX12 only.
- **0.2.x**: Experimental Vulkan backend, dropped.
- **0.1.0**: Residency priority for render targets; VRAM, shader and allocation logging.

## Credits

- [ShyVortex/tlou-reduce-shadcomp](https://github.com/ShyVortex/tlou-reduce-shadcomp)
- [OptiScaler](https://github.com/optiscaler/OptiScaler)
- [zgauthier2000/fsr4-shader-performance-overrides](https://github.com/zgauthier2000/fsr4-shader-performance-overrides) (FSR 4.1.2 cyboman)
- [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS)
- [easonzhangbin/tlou1-uma-vram-fix](https://github.com/easonzhangbin/tlou1-uma-vram-fix), for its notes on the game's executable
- [CapFrameX](https://www.capframex.com/), for the measurements

Not affiliated with Naughty Dog, Sony Interactive Entertainment, AMD or NVIDIA.
