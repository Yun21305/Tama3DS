# Tama3DS

**English** · [中文](README.zh.md) · [日本語](README.ja.md)

Send downloadable content from a Nintendo 3DS to Tamagotchi P’s, iD and iD L via infrared, or to Tamagotchi 4U and 4U+ via NFC on a New Nintendo 3DS-family system.



![Tama3DS](Tama3DS.gif)

Made by @Yun21305, 2026.




> **Non-commercial**: This project may not be resold or used in any form of commercial activity.




## Installation


**CIA (recommended)**

Download `Tama3DS.cia` from the [Releases](../../releases) page and install it with FBI.

**3DSX (Homebrew Launcher)**

Download `Tama3DS.3dsx` from the [Releases](../../releases) page, put it into `sdmc:/3ds/` and launch it from the Homebrew Launcher.



## SD card setup

Create a folder named `tama` at the root of your SD card (`sdmc:/tama/`) and place your downloaded item files (`.jpg` or `.jpeg`) inside. Use items made for your Tamagotchi model. You can use subfolders to organize your collection.

**Already using Tama3DS?** You can keep your existing layout. If `tama/` contains neither a `Ps/` nor a `4U/` folder, both modes browse the same collection.

To keep infrared and NFC items separate, organize your files like this:

```text
SD card/
└── tama/
    ├── Ps/              ← infrared items
    │   ├── P's/
    │   ├── iD/
    │   └── iD L/
    └── 4U/              ← NFC items for 4U and 4U+
        ├── Toys/
        └── Wallpapers/
```

- Creating **either** `Ps/` or `4U/` enables separate browsing. If you switch to this layout, move your existing infrared items and folders into `Ps/` and your NFC items into `4U/`.
- The two mode folder names are case-insensitive (`Ps`, `PS`, and `ps` all work, as do `4U` and `4u`). The subfolders shown inside them are optional and can have any names you like.
- Each mode remembers where you last browsed.

Keep item JPGs in their original form. Re-saving one in an image editor can remove the item data embedded in the file.

## Usage

Tap the mode switch at the bottom of the 3DS touch screen to choose **P’s** for infrared or **4U** for NFC.

### Infrared — P’s, iD, and iD L

1. On your Tamagotchi, open the download menu and leave it on the waiting screen.
2. Point the infrared windows of the 3DS and the Tamagotchi at each other.
3. In **P’s** mode on the 3DS, select an item and press **A** to send. Keep the infrared windows aligned until the transfer finishes.

### NFC — 4U and 4U+

NFC transfers require a New Nintendo 3DS-family system with built-in NFC.

1. On your Tamagotchi, open the connection menu and highlight **4U App**.
2. In **4U** mode on the 3DS, select an item and press **A** to start.
3. Confirm **4U App (4Uアプリ)** on your Tamagotchi, then hold its back against the center of the 3DS touch screen. Keep it there until the transfer finishes.
4. If Tama3DS displays **Check toy receipt**, check whether the item arrived on your Tamagotchi before retrying.

## Controls

- **Up / Down** — select a file or folder.
- **Left / Right** — move one page.
- **A** — open a folder, view a `.txt` file, or send an item.
- **B** — go back.
- **SELECT** — open About & Settings. You can switch modes, adjust **IR speed** in P’s mode or **NFC header** in 4U mode, and enable debug logging.
- **START** — hold during a transfer to cancel. In the `.3dsx` version, press START in the file browser to return to the Homebrew Launcher.

When debug logging is enabled, the app saves `Ps_irda_debug.txt` and `Ps_irda_dump.txt` for infrared transfers or `4U_debug.log` for NFC transfers. Logs go in the active mode’s folder, or in `sdmc:/tama/` when both modes share a folder.

## Build

Requires devkitPro with `3ds-dev` (libctru, citro2d, citro3d) and
`bannertool` / `makerom` in `PATH`.

    make        # builds .3dsx
    make cia    # builds .cia (requires bannertool + makerom)

Use the bundled `app.rsf` when packaging the CIA. It includes the service permissions for infrared (`ir:u`) and 4U NFC (`i2c::NFC` and `gpio:NFC`).

## Credits

- **PspIrDA** by Mathieu Albinet, IrDA / IrLAP / IrLMP / TinyTP / OBEX stack.
  Based on the IrDA stack by Gerd Rausch, BlauLogic. BSD-style license, see `COPYRIGHT`.
- **stb_image** by Sean Barrett, public domain / MIT (JPEG thumbnail decoding).
- **Doridian/3dsir**, notes on the `ir:u` send behaviour (`WaitSendTransfer` cancels transfers).
- **devkitPro**: libctru, citro3d, citro2d.
- **3dbrew.org**: IR documentation.

## 3DS port notes

### Infrared

- `iruInit` needs a 0x1000-aligned buffer (`memalign`).
- Do not use `iruSendData(..., true)`: it cancels the transfer after ~10 ms.
  Wait for `GetSendFinishedEvent` and poll `GetTransferState` instead.
- The 3DS IR often loses the first byte of a frame, both ways. Tama3DS always
  sends 10 extra BOFs and asks the peer for 48 extra BOFs and a 10 ms turnaround.
- Retries resend only the I-frame (RR + I-frame back to back collided on the
  half-duplex link). Fixed signed/unsigned length checks in the original stack.

### 4U NFC

- The NFC sender uses the built-in controller on New Nintendo 3DS-family systems.
- A 4U download file is a JPEG with appended `TAMAGO` item data. Tama3DS reads that data and sends it as an NDEF message over NFC using LLCP and SNEP.
- The exchange includes a handshake, the item transfer, and a receipt from the Tamagotchi. If the item was sent but the receipt exchange did not finish, the app displays **Check toy receipt**.

## License

The PspIrDA / BlauLogic code keeps its original license (see `COPYRIGHT`).


## Where to find items

- [TamaPlanet Downloads](https://tamaplanet.com/component/content/category/downloads) — Choose your Tamagotchi model to browse downloads for iD, iD L, P’s, or 4U.
- [Fuzzy N Chic — Tamagotchi P’s resources](https://www.fuzzy-n-chic.com/tamaps.html) — For P’s.

  Thank you to the people behind TamaPlanet and Fuzzy N Chic for collecting, organizing, and sharing these resources with the Tamagotchi community!



---



## 3D HOME Menu Banner — Help Wanted

The 3D banner currently rotates continuously on the HOME Menu. If you know how to fix this, a PR is very welcome.

**Findings from development (8+ days of testing):**

**Crashes (`FAR 00000008`, data abort in HOME Menu):**
- An **empty `world` node** (no mesh children) causes an instant crash. The HOME Menu reads the mesh under `world`; if there is none, it dereferences a null pointer.
- A **node that has an animation AND has child nodes** causes a crash. Every animated node must be a leaf (no children). 

**Rotation (using pycgfx):**
- The HOME Menu rotates the entire scene around Y when no `world` node is present.
- Setting `BillboardMode = YAxial (5)` on the root bone does not stop the rotation in practice.

**Attempting NW4C (NintendoWare for CTR):**
- **Models overlapping at center**: All 6 parts stacked on top of each other. Caused by `BillboardMode = YAxial` being applied to intermediate group bones — this overrides their transform and pulls all children back to the origin. Limiting billboard to the root bone only resolves the overlap.
- **Model too small or too large**: Large internal units (Scale × 1500 per bone) combined with the `Magnify = 20` export option required manual calibration of the offset group scale.
- **Still rotating**: Even with correct billboard flags and scale, the HOME Menu continued to rotate the scene in some configurations.
- **No animation playing**: Despite valid skeletal animation data verified by binary inspection, no animation played on hardware. The NW4C animation format differs internally from pycgfx output; the exact reason the HOME Menu ignores it is unknown.

**Reference:**
- Texture alignment and sampler fixes: [Themezer-3DS convert_banner.py](https://github.com/ThemezerNX/Themezer-3DS)
- Mesh–node binding (`mesh_node_name`): [ClouDS Music FA convert_banner_cgfx.py](https://github.com/Epic0522/ClouDS-Music-FA)
