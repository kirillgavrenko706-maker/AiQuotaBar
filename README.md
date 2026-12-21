# AiQuotaBar

**Ultra-lightweight native Windows 11 taskbar widget that monitors live 5-hour & weekly AI coding quotas for OpenAI Codex, Claude Code, and Google Antigravity — even when all apps are completely closed.**

Built in pure **C++20 + Win32 + Direct2D + DirectWrite + WinHTTP** — zero Electron, zero .NET, zero WebView2. ~1.3 MB standalone binary, ~0.5–1 MB active working set RAM at idle.

<p align="center">
  <img src="assets/showcase.png" alt="AiQuotaBar flyout, settings window, and reset toast preview" width="760">
</p>

---

## Features

* **Single compact taskbar icon** — docks cleanly next to the Windows 11 system tray, supports taskbar auto-hide, and can be dragged left/right anywhere along the taskbar.
* **Works with all apps closed** — reads local OAuth credentials/CLI directly in the background; Codex, Claude Desktop, and Antigravity do **not** need to be running.
* **Live 5-hour & Weekly bars + reset countdowns** — side-by-side layout with exact local reset times & dates, plus automatic `Limit` status pills.
* **Smooth 60 FPS animations** — choose between **Slide**, **Spring**, **Fade**, or **Off** in visual settings.
* **Quota reset alerts** — sleek dark notification toast + gentle emerald icon pulse when an exhausted limit refreshes.
* **Customizable visual settings** (Right-click icon → *Settings…*):
  * Choose from built-in icons (**Gauge**, **Spark**, **Bars**) or upload **any custom `.png` / `.ico` / `.jpg`**.
  * 7 accent colors including **4-color Google gradient**.
  * Toggle **Remaining %** vs **Used %**, **EN / RU** interface (auto-detected from Windows), and **Start with Windows**.
* **Crisp typography & authentic icons** — DirectWrite rendering with bundled `Inter` variable TTF font and high-DPI WIC-scaled brand icons.

---

## Supported Providers

| Provider | What's Tracked | How It Reads Quotas |
| :--- | :--- | :--- |
| **OpenAI Codex** | 5-hour & Weekly limits + reset times | Reads `~/.codex/auth.json` → live `wham/usage` API (with `~/.codex/sessions/*.jsonl` offline fallback) |
| **Claude Code** | 5-hour & Weekly limits + reset times | Reads official Anthropic OAuth from `~/.claude/.credentials.json` → `api.anthropic.com/api/oauth/usage` |
| **Google Antigravity** | 5-hour & Weekly model group quotas + reset times | Runs official headless `agy usage --json` in the background |

> **First-time setup note:** If you haven't signed into `claude` CLI or installed `agy` CLI yet, AiQuotaBar shows a clean one-click **Sign in** / **Install** button directly inside the popup.

---

## Quick Start (Prebuilt Binary)

1. Download **`AiQuotaBar-v1.0.0-win64.zip`** from the [Releases](../../releases/latest) page.
2. Extract the archive anywhere (keep `AiQuotaBar.exe`, `fonts/`, and `icons/` in the same folder).
3. Run **`AiQuotaBar.exe`**.
4. Hover the icon on your Windows taskbar to inspect limits, **Left-drag** it horizontally to reposition, or **Right-click → Settings…** to customize icon, color, animation, and autostart.

---

## Privacy & Security

* **100% local & direct:** AiQuotaBar never sends tokens, credentials, or usage data to any third-party server.
* Network calls go **exclusively** to the official provider endpoints (`chatgpt.com`, `api.anthropic.com`) or your locally installed `agy` CLI.
* Settings are stored locally in `%LOCALAPPDATA%\AiQuotaBar\config.ini`.

---

## Build from Source

Requires **MinGW-w64 (`g++` with C++20 support)** on Windows (e.g., [WinLibs](https://winlibs.com/) or MSYS2 UCRT64):

```bat
build.bat
```

Or compile manually:

```bash
g++ -std=c++20 -O2 -s -mwindows -municode -static-libgcc -static-libstdc++ src/main.cpp -o AiQuotaBar.exe \
  -ld2d1 -ldwrite -lwindowscodecs -lole32 -lcomdlg32 -lwinmm -lwinhttp -lpsapi -lshell32 -ladvapi32 -lgdi32 -luser32
```

---

## Credits & License

* Licensed under the [MIT License](LICENSE).
* Bundled font: **Inter** by Rasmus Andersson (SIL Open Font License 1.1).
* Brand icons courtesy of [@lobehub/icons](https://github.com/lobehub/lobe-icons) and Google Antigravity. OpenAI, Claude, and Google Antigravity logos are trademarks of their respective owners.
