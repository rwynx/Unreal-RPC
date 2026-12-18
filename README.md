<p align="center">
  <img src="Resources/Icon512.png" alt="Unreal-RPC Icon" width="112" />
</p>

<h1 align="center">Unreal RPC</h1>

<p align="center">
  <a href="https://www.unrealengine.com/"><img src="https://img.shields.io/badge/Unreal%20Engine-5.9%2B-D0FF00?style=for-the-badge&logo=unrealengine&logoColor=white" alt="Unreal Engine 5.9+" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-D0FF00.svg?style=for-the-badge" alt="License: MIT" /></a>
  <a href="#architecture"><img src="https://img.shields.io/badge/Dependencies-Zero%20SDK%20%2F%20DLL-D0FF00?style=for-the-badge" alt="Zero Dependencies" /></a>
</p>

<p align="center">
  Native <strong>Discord Rich Presence</strong> plugin for <strong>Unreal Engine 5.9+</strong> (Editor-only),<br>with <strong>zero external SDK or DLL dependencies</strong>.<br />
</p>

---

## Features
- **Zero third-party need:** Talks directly to Discord's local IPC pipe (`\\.\pipe\discord-ipc-*` on Windows, Unix domain sockets on macOS/Linux), easy to rebuild for future UE versions.
- **Non-blocking & auto-reconnecting:** Runs on a lightweight background `FRunnable` thread; never stalls Unreal Editor and automatically reconnects if Discord starts or restarts later.
- **Live Editor Awareness:**
  - **Project Name** (with optional NDA / custom name override)
  <p align="left">
  <img src="Resources/plugin-settings.png" alt="Unreal-RPC Icon" width="250" />
  </p>

  - **Active Level / Map**
    <p align="left">
  <img src="Resources/project-level.png" alt="Unreal-RPC Icon" width="250" />
  </p>

  - **Focused Asset Editor** (`Blueprint`, `Widget Blueprint`, `Material`, `Material Instance`, `Niagara System`, `Static Mesh`, `Skeletal Mesh`, `Level Sequence`, `Data Table`, `MetaSound`, and more)

  <p align="left">
  <img src="Resources/blueprint.png" alt="Unreal-RPC Icon" width="250" />
  </p>

  - **Play In Editor (PIE) & Simulate** detection
  <p align="left">
  <img src="Resources/playtesting.png" alt="Unreal-RPC Icon" width="250" />
  </p>

  - **Optional Engine Version** (`UE 5.9`) toggle
  <p align="left">
  <img src="Resources/version.png" alt="Unreal-RPC Icon" width="250" />
  </p>
- **Status Bar Quick Switch:** Native Unreal Editor status bar indicator
  <p align="left">
  <img src="Resources/inEditorSwitch.png" alt="Unreal-RPC Icon" width="250" />
  </p>
- **Global Editor Preferences:** Stored in `EditorSettings` so your settings apply across **all** your Unreal projects automatically. **Diagnostic Console Commands:** `UnrealEditorRPC.Status` and `UnrealEditorRPC.Reconnect`.

---

## Installation

### Option 1 - Pre-built Release (Quick install)
1. Download `Unreal-RPC-v1.0.0-UE5.9-Win64.zip` from **[GitHub Releases](https://github.com/rwynx/Unreal-RPC/releases)**.
2. Extract the `UnrealEditorRPC` folder into either:
   - **All projects (I recommend):** `<UE_5.9>\Engine\Plugins\Marketplace\UnrealEditorRPC`
   - **Single project only:** `<YourProject>\Plugins\UnrealEditorRPC`
3. Launch Unreal Editor, plugin is enabled by default.

### Option 2 - Build it (UE 5.9+)
Requires Visual Studio Build Tools (C++ workload) and `.NET Framework 4.8 SDK`.
```powershell
git clone https://github.com/rwynx/Unreal-RPC.git UnrealEditorRPC

& "<UE_5.9>\Engine\Build\BatchFiles\RunUAT.bat" BuildPlugin `
  -Plugin="<Path>\UnrealEditorRPC\UnrealEditorRPC.uplugin" `
  -Package="<OutputPath>\UnrealEditorRPC" `
  -TargetPlatforms=Win64 -Rocket
```
> **Note:** `RunUAT BuildPlugin` removes `"EnabledByDefault": true` when packaging for Marketplace format. Either enable **Discord - Unreal RPC** in **Edit > Plugins** once, or re-add `"EnabledByDefault": true` to the packaged `.uplugin`

---

## Configuration
Open **Edit > Editor Preferences > Plugins > Discord - Unreal RPC**:

| Setting | Default | Description |
| --- | --- | --- |
| **Enable Rich Presence** | `On` | Master switch (synced with Status Bar quick toggle). |
| **Discord Application ID** | Built-in | Uses the default *Unreal Engine* app; replace with your own ID if you want. |
| **Poll Interval (Seconds)** | `2.0` | How often active Asset Editor focus changes are checked. |
| **Show Project Name** | `On` | Displays current project name (supports **Custom Project Name Override** for NDA projects). |
| **Show Level Name** | `On` | Displays the currently open map/level. |
| **Show Active Asset** | `On` | Displays the focused Blueprint, Material, Mesh, Niagara, etc. |
| **Show PIE Status** | `On` | Shows `Playtesting` / `Simulating` while running PIE. |
| **Show Engine Version** | `Off` | Appends `(UE 5.9)` inline when enabled. |
| **Large / Small Image Key or URL** | *(empty)* | Optional Discord Rich Presence Art Asset key or direct HTTPS URL. |

---

## Architecture
- `FDiscordIPCClient` - Native Discord IPC v1 framing (8-byte little-endian header + UTF-8 JSON) over Win32 Named Pipes / POSIX Unix domain sockets on a background `FRunnable` thread.
- `UDiscordRPCEditorSubsystem` - `UEditorSubsystem` binding to PIE, map, asset editor, and `UToolMenus` (`LevelEditor.StatusBar.ToolBar`) extension points.
- `UDiscordRPCSettings` - `UDeveloperSettings` backed by `EditorSettings`.

---

## Troubleshooting
- **Nothing appears on Discord:** Check if your Activity Privacy is public.<br>```Settings > Activity Privacy > Share your detected activities with others``` is enabled.
- **Check live plugin state:** Open **Window > Output Log** in Unreal Editor and run `UnrealEditorRPC.Status`

---

## License
MIT License - Copyright (c) 2026 [Rwyn (rwyn.app)](https://rwyn.app). See [LICENSE](LICENSE).
