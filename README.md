# SwitchAI

Buy me a coffee, and support my next project, Thanks

https://ko-fi.com/ipungsx https://saweria.co/ipungsx

**SwitchAI** is a native AI Agent homebrew application (`.nro`) for Nintendo Switch, designed with a modern **Espresso & Alabaster** brown-and-cream interface.

It supports bring-your-own API keys across multiple providers, autonomous local SD card & hardware tool calling, Vision image uploads directly from the Nintendo Switch Album, in-app self-updates via GitHub Releases, and full touchscreen + Joy-Con / Pro Controller navigation.

---

## Preview

<p align="center">
  <img src="assets/screenshots/preview-home.jpg" alt="SwitchAI Home Workspace" width="420" />
  <img src="assets/screenshots/preview-chat.jpg" alt="SwitchAI Agent Chat" width="420" />
</p>

---

## Features

- **Modern Espresso & Alabaster Interface**:
  - Deep roasted espresso sidebar paired with a warm alabaster/cream workspace, burnished gold accents, and smooth 60 FPS native SDL2 rendering.
  - Full touchscreen (tap & vertical drag-scroll) and controller support, plus native Nintendo Switch Software Keyboard (`swkbd`) integration.
- **Multi-Provider API Support (BYOK)**:
  - **OpenAI** (`gpt-4o`, `gpt-4o-mini`, `gpt-4.1`, `o3-mini`)
  - **Anthropic Claude** (`claude-sonnet-4-20250514`, `claude-3-5-sonnet-latest`, `claude-3-5-haiku-latest`)
  - **Google Gemini** (`gemini-3.5-flash-lite`, `gemini-3.8-flash`, `gemini-2.5-flash-lite`, `gemini-3.6-flash`)
  - **Custom / OpenRouter / Local Ollama** (any OpenAI-compatible endpoint)
- **Native Switch Agent Tools**:
  - `list_directory` — Browse directories on `sdmc:/`
  - `read_file` — Read text, config, and log files from the SD card
  - `write_file` — Create or update files on the SD card (can be toggled to read-only in Settings)
  - `delete_file` — Remove files on the SD card
  - `search_files` — Recursively search files by name
  - `list_screenshots` — Scan recent screenshots in `sdmc:/Nintendo/Album`
  - `get_system_info` — Inspect Horizon OS version, battery percentage, charger state, Wi-Fi status, and SD card storage
- **Vision Image Upload & Local File Browser**:
  - Built-in **Local Files & Album Browser** with quick tabs (`SD Root`, `Switch Album`, `/switch`, `/config`) and live image previews.
  - Attach images (`.jpg`, `.png`, `.webp`, `.bmp`) for Vision models or attach text/config files as prompt context.
- **In-App GitHub Releases Updater & About Modal**:
  - Check for new releases directly from GitHub (`ipungsx/SwitchAI`) and download/install `SwitchAI.nro` with NRO header verification right inside the app.
  - Dedicated **About** modal with credits, open-source acknowledgments, license, and privacy details.
- **Persistent Local Storage**:
  - Configuration: `sdmc:/switch/SwitchAI/config.json`
  - Saved sessions: `sdmc:/switch/SwitchAI/sessions/`

---

## Installation

1. Download the latest `SwitchAI.nro` from [GitHub Releases](https://github.com/ipungsx/SwitchAI/releases/latest).
2. Copy `SwitchAI.nro` to your Nintendo Switch SD card:
   ```text
   sdmc:/switch/SwitchAI/SwitchAI.nro
   ```
3. Launch **SwitchAI** from the Homebrew Menu (Title Override / Full RAM mode is recommended by holding `R` while launching a title).
4. Press **`+`** or tap **Settings** to select your provider and enter your API key.

> **Tip**: For long API keys, you can also edit `sdmc:/switch/SwitchAI/config.json` via PC/FTP and paste your key directly.

---

## Controls

| Input | Action |
| :--- | :--- |
| **Touchscreen** | Tap buttons, cards, or files; drag vertically to scroll chat |
| **Left Analog Stick** | Move on-screen virtual cursor/pointer |
| **D-Pad** | Move focus between interactive UI elements |
| **`A`** | Click under cursor / Activate focused element / Send |
| **`B`** | Back / Close modal |
| **`X`** | Open Switch Software Keyboard to type a prompt / Refresh updates |
| **`Y`** | Open Local Files & Switch Album Browser |
| **`+` (Plus)** | Open Settings (Providers, API Keys, Models, Agent Tools) |
| **`-` (Minus)** | Start a new conversation |
| **`L` / `R`** | Switch conversations / Switch modal tabs / Switch providers |
| **`ZL`** | Delete active conversation (or tap `Delete` / `x` on any session) |
| **`Right Analog Stick`** | Scroll chat history or file browser list |

---

## Building from Source

Requires **devkitPro (devkitA64)** or **Docker**:

```bash
docker run --rm -v "$PWD:/work" -w /work devkitpro/devkita64:latest make -j$(nproc)
```

This outputs `SwitchAI.nro` in the repository root.

---

## License & Author

Created by **Ipungsx**. Released under the [MIT License](LICENSE).

*Disclaimer: SwitchAI is independent homebrew software and is not affiliated with or endorsed by Nintendo Co., Ltd.*
