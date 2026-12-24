<p align="center"><img src="assets/gobtenhanced.png" width="800" alt="GO Enhance Your Bluetooth!"></p>

<p align="center"><img src="assets/ai-disclosure.png" width="800" alt="AI Disclosure"></p>

I used Codex, Claude and Mistral to help develop and document this plugin.

<p align="center"><img src="assets/summary.png" width="800" alt="Summary"></p>

GO Enhance Your Bluetooth! helps your PSP Go pair with more Bluetooth headphones and start playing audio automatically.

**Connected but no sound?** Hold **L + R + START** for **3 seconds**, then release. Give your headphones about 30 seconds to reconnect. Some take longer.

<p align="center"><a name="instructions"></a><img src="assets/instructions.png" width="800" alt="Instructions"></p>

**[Download GOBTENHANCED 0.1.0-rc8](https://github.com/Lolight2/GOBTENHANCED/releases/download/v0.1.0-rc8/GOBTENHANCED-0.1.0-rc8.zip)** and unzip it.

**Upgrading from RC7?** Replace just `gobt.prx` wherever you installed it. Keep your settings. If you disabled the GAME entry for Lumines II, turn it back on.

**New installation** — Copy the contents of `INTERNAL` to the root of your Go’s internal storage. Follow the steps for your firmware and keep your existing plugin entries.

**ARK-5** — Add these lines once to `ef0:/seplugins/PLUGINS.TXT`. They also cover games on the card.

```text
vsh, ef0:/seplugins/gobt/gobt.prx, on
game, ef0:/seplugins/gobt/gobt.prx, on
pops, ef0:/seplugins/gobt/gobt.prx, on
```

**PRO-B** — If you play games from a card, also copy the contents of `SD` to the card root. Add each entry once to the listed files in `seplugins`.

| Drive | Files | Entry |
| --- | --- | --- |
| Internal | `vsh.txt`, `GAME.TXT`, `POPS.TXT` | `ef0:/seplugins/gobt/gobt.prx 1` |
| Card | `GAME.TXT`, `POPS.TXT` | `ms0:/seplugins/gobt/gobt.prx 1` |

If you already use **btfree**, disable it because GOBTENHANCED includes the same pairing fix. When transfers finish, safely eject the Go, leave USB mode and restart it. Pair your headphones as usual, then close Bluetooth Settings.

**Do your headphones go silent when a game starts?** If this happens often, set `restart_auto_mode=ON` in `ef0:/seplugins/gobt/gobt.ini` and restart the PSP. This restarts Bluetooth on game launch when headphones are connected.

See the [user guide](GUIDE.md) to change the shortcut, adjust settings or troubleshoot audio.

<p align="center"><img src="assets/compatibility.png" width="800" alt="Compatibility"></p>

- On a **PSP Go running 6.60 with ARK-5 5.3.0 and cIPL**, RC8 loaded an existing Lumines II save and connected to earbuds during play.
- Earlier builds were tested on **6.60 PRO-B10 with Infinity 2**.
- ARK-4 and firmware 6.61 remain untested.

<p align="center"><img src="assets/license.png" width="800" alt="License"></p>

The original plugin code is licensed under [GNU GPLv3](LICENSE) (GPL-3.0-only). Thanks to JJS for [btfree](NOTICE.txt), which informed the pairing fix. See [third-party notices](THIRD_PARTY.txt).

Earlier releases retain the license they shipped with.

Copyright (c) 2026 GOBTENHANCED contributors.

<details>
<summary align="center"><img src="assets/technical-details.png" width="800" alt="Technical Details"></summary>

One plugin handles pairing, audio startup and Bluetooth recovery in the XMB, PSP games and PS1 games. Both drives read the [same settings](gobt.ini) from internal storage.

In PSP games, RC8 waits until the first Bluetooth operation needs a separate thread before allocating its 16 KiB stack. With no headset connected, it checks for a connection less often and briefly pauses idle checks as the save dialog starts. A newly connected headset may take a moment longer to appear.

The tested binary and default INI retain the RC7 label. To identify RC8, compare the SHA-256 of `gobt.prx` with the entry in the ZIP’s `SHA256SUMS.txt`.

Game launches use manual recovery by default. In either mode, the plugin can restart Bluetooth when returning to the XMB if the same audio connection is still active. A cold boot or a fresh connection does not trigger that restart.

The plugin checks the loaded firmware before applying changes. It uses SHA-256 fingerprints and builds without firmware files. See the [build and test instructions](BUILD.md).

</details>

