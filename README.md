<p align="center"><img src="assets/gobtenhanced.png" width="800" alt="GO Enhance Your Bluetooth!"></p>

<p align="center"><img src="assets/ai-disclosure.png" width="800" alt="AI Disclosure"></p>

I used Codex, Claude and Mistral to help develop and document this plugin.

<p align="center"><img src="assets/summary.png" width="800" alt="Summary"></p>

GO Enhance Your Bluetooth! helps your PSP Go pair with more Bluetooth headphones and start playing audio automatically.

**Connected but no sound?** Hold **L + R + START** for **3 seconds**, then release. Give your headphones about 30 seconds to reconnect. Some take longer.

<p align="center"><a name="instructions"></a><img src="assets/instructions.png" width="800" alt="Instructions"></p>

**Installation on PRO-B**

1. [Download GOBTENHANCED 0.1.0-rc7](https://github.com/Lolight2/GOBTENHANCED/releases/download/v0.1.0-rc7/GOBTENHANCED-0.1.0-rc7.zip) and unzip it.
2. If you customized `gobt.ini`, back it up before upgrading. Copy the contents of `INTERNAL` to the root of your PSP Go’s internal storage. If you play games from a memory card, also copy the contents of `SD` to the root of the card. Reapply any custom settings to the new `gobt.ini`.
3. In each drive’s `seplugins` folder, add the following line once to each file listed below. Create missing files and keep your other plugin entries.

   **Internal storage** (`vsh.txt`, `GAME.TXT` and `POPS.TXT`)<br>
   `ef0:/seplugins/gobt/gobt.prx 1`

   **Memory card** (`GAME.TXT` and `POPS.TXT` only)<br>
   `ms0:/seplugins/gobt/gobt.prx 1`

4. GOBTENHANCED already includes the same pairing fix as **btfree**, so we recommend disabling btfree if you have it installed. Disconnect USB and restart your PSP Go.

Pair your headphones as usual, then close Bluetooth Settings.

**Do your headphones go silent when a game starts?** If this happens often, set `restart_auto_mode=ON` in `ef0:/seplugins/gobt/gobt.ini` and restart the PSP. This restarts Bluetooth on game launch when headphones are connected.

See the [user guide](GUIDE.md) to change the shortcut, adjust settings or troubleshoot audio.

<p align="center"><img src="assets/compatibility.png" width="800" alt="Compatibility"></p>

- Earlier builds were tested on a **PSP Go running 6.60 PRO-B10 with Infinity 2**.
- RC7 has passed emulator tests and still needs verification on a PSP Go.
- ARK-4, firmware 6.61 and other custom firmware remain untested.

<p align="center"><img src="assets/license.png" width="800" alt="License"></p>

The original plugin code is licensed under [GNU GPLv3](LICENSE) (GPL-3.0-only). Thanks to JJS for [btfree](NOTICE.txt), which informed the pairing fix. See [third-party notices](THIRD_PARTY.txt).

Earlier releases retain the license they shipped with.

Copyright (c) 2026 GOBTENHANCED contributors.

<details>
<summary align="center"><img src="assets/technical-details.png" width="800" alt="Technical Details"></summary>

One plugin handles pairing, audio startup and Bluetooth recovery in the XMB, PSP games and PS1 games. Both drives read the [same settings](gobt.ini) from internal storage.

Game launches use manual recovery by default. In either mode, the plugin can restart Bluetooth when returning to the XMB if the same audio connection is still active. A cold boot or a fresh connection does not trigger that restart.

The plugin checks the loaded firmware before applying changes. It uses SHA-256 fingerprints and builds without firmware files. See the [build and test instructions](BUILD.md).

</details>

