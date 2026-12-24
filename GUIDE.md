# GO Enhance Your Bluetooth!

**GOBTENHANCED 0.1.0-rc8** for PSP Go

The plugin helps your PSP Go pair with Bluetooth headphones and get sound back when a game goes silent. RC8 fixes a freeze when loading a save in Lumines II.

**Upgrading from RC7?** Replace `gobt.prx` wherever you installed it. Keep your `gobt.ini` and plugin entries. If you disabled the GAME entry for Lumines II, turn it back on.

## Hardware coverage

On a PSP Go running 6.60 with ARK-5 5.3.0 and cIPL, Lumines II started, loaded an existing save and connected to earbuds during play. Earlier builds were tested on 6.60 PRO-B10 with Infinity 2. ARK-4 and firmware 6.61 remain untested.

## Bluetooth recovery

**Start with Manual for game launches.** Try Automatic if your Bluetooth headphones often stay connected but go silent when you launch a PSP or PS1 game.

- **Manual (OFF, default)** lets you launch games without waiting for Bluetooth to restart. If your earbuds are connected but silent, hold **L + R + START** for **three seconds** and release.
- **Automatic (ON)** restarts Bluetooth when you launch a game with your earbuds connected. This can make audio more reliable, but it interrupts sound even when everything is working.

**Returning to the XMB** uses automatic recovery in both modes when the same Bluetooth audio connection is still active and safe to restart. Cold boots, fresh connections and the cooldown can prevent a restart.

After either kind of restart, allow around **30 seconds** for your earbuds to reconnect. Some take longer. The shortcut and normal automatic audio start work in both modes.

### Putting your headphones away

On 6.60, if your headphones disconnect shortly after sound returns on the XMB, the PSP can switch to its speakers after a few seconds. This can also happen if you walk out of range. To choose the output yourself, set `speaker_fallback=0`.

## Settings

Edit **`ef0:/seplugins/gobt/gobt.ini`** on internal storage. It applies to the XMB and games on both drives. Restart the PSP to apply all settings.

| Setting | What it does |
| --- | --- |
| `restart_auto_mode=OFF` | Manual on launch (default). Use the shortcut if needed. |
| `restart_auto_mode=ON` | Also restart Bluetooth on eligible game launches. |
| `restart_buttons=L+R+START` | Hold exactly these buttons. Join names with `+`. Examples include `L+R+SELECT` and `L+R+SQUARE`. |
| `restart_hold_ms=3000` | Choose a hold time from 1000 to 10000 milliseconds. |
| `speaker_fallback=1` | Let the speakers take over after headphones disconnect on the XMB. Set to `0` for manual selection. |
| `restart_mute=1` | Require mute before restarting Bluetooth. The plugin restores sound after Bluetooth audio returns and respects an existing mute or a manual unmute. Set to `0` to allow speaker output. |

Use `L`, `R`, `START`, `SELECT`, `UP`, `DOWN`, `LEFT`, `RIGHT`, `TRIANGLE`, `CIRCLE`, `CROSS` (also `X`) or `SQUARE`. Uppercase and lowercase both work. Release all buttons before using the shortcut again.

With default settings, wait at least 20 seconds after Bluetooth turns back on before trying the shortcut again. The time your earbuds spend reconnecting counts toward that wait. Automatic restarts, including XMB returns, share a limit of six attempts in ten minutes. The shortcut has no cumulative limit. Bluetooth must be on. Close Bluetooth Settings and disconnect USB before trying recovery. If your earbuds fail to reconnect, you can unmute the PSP yourself.

## Installation

Back up any existing settings before copying files. Use the instructions for your custom firmware. If you already use **btfree**, disable it because GOBTENHANCED includes the same pairing fix.

### ARK-5

Copy the contents of `INTERNAL` to the root of your Go’s internal storage. In `ef0:/seplugins/PLUGINS.TXT`, add each line once. Keep your other plugins.

```text
vsh, ef0:/seplugins/gobt/gobt.prx, on
game, ef0:/seplugins/gobt/gobt.prx, on
pops, ef0:/seplugins/gobt/gobt.prx, on
```

These entries also cover games on the card. Avoid duplicate entries in other ARK lists. When transfers finish, safely eject the Go, leave USB mode and restart it.

### PRO-B

Copy the contents of `INTERNAL` to the root of internal storage. If you play from a card, copy the contents of `SD` to the card root too. Use a single `gobt.ini` on INTERNAL. Add each line once to the listed files in `seplugins`, preserving other plugins.

| Drive | Files | Entry |
| --- | --- | --- |
| INTERNAL | `vsh.txt`, `GAME.TXT`, `POPS.TXT` | `ef0:/seplugins/gobt/gobt.prx 1` |
| SD | `GAME.TXT`, `POPS.TXT` | `ms0:/seplugins/gobt/gobt.prx 1` |

Leave the SD VSH list free of GOBTENHANCED. When transfers finish, safely eject the Go, leave USB mode and restart it.

### ARK-4 (untested)

ARK-4 uses [PLUGINS.TXT](https://github.com/PSP-Archive/ARK-4/wiki/Plugins). Its loader reads multiple locations on the Go. Register just one copy per context (VSH, GAME and POPS). Avoid duplicating the PRO lists across ARK configuration files or using `always`. Keep the INI on INTERNAL. No CFW change is needed for PRO users.

### Upgrading from GoBt

If you use the default settings, replace the old INI with the one in the ZIP. If you customized it, keep a backup and copy your changes into the new file.

To keep your old file instead, set `restart_diagnostic=0` and `event_log=0` to stop logging. Add `speaker_fallback=1` to enable automatic speaker switching. Files without that setting leave speaker selection manual.

Earlier `restart_auto_mode=transition` settings still enable automatic restarts. Switch to `OFF` for manual recovery on launch. The shared `radio.state` and `mute.state` files carry cooldown and mute ownership across game changes. Leave them in place, including any pending `radio.next` file.

## Troubleshooting

**Bluetooth stays selected after putting earbuds away.** If automatic fallback is unavailable or the earbuds still appear connected, lower the volume first, then hold the **Sound** button (music note) for **more than five seconds**. See the [PSP Go manual, page 43](https://www.manualshelf.com/manual/sony/psp-go-psp-n1001/playstation-portable-go-handheld-video-game-system-instruction-manual/page-43.html).

If the plugin appears inactive, check that INTERNAL contains a readable `gobt.ini`, `enabled=1` and no `DISABLE` file in the same folder. The normal restart and audio logs are `gobt.log` and `gobt-audio.log` in that folder. Only the INTERNAL copy supplies settings, including when a game runs from SD.

If you see `MUTE_UNAVAILABLE`, allow internal storage to settle and release the buttons before retrying. If sound stays muted after a failed reconnection, you can unmute the PSP yourself. A damaged or future-dated timestamp can pause automatic recovery for ten minutes after the plugin rebuilds its history. A missing INI disables the plugin for that launch.

### Optional logs

Leave `restart_diagnostic=0` and `event_log=0` for normal use. To troubleshoot, temporarily set `restart_diagnostic=1` for recovery events in `gobt.log`, or `event_log=2` for failures in `gobt-audio.log`. Use `event_log=1` for all audio events. Level `restart_diagnostic=2` also records game paths. Review logs before sharing them. Turning logging off leaves existing logs untouched.
