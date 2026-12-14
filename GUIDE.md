# GO Enhance Your Bluetooth!

**GOBTENHANCED 0.1.0-rc6** for PSP Go

RC6 adds automatic speaker fallback after returning to the XMB on firmware 6.60. **Audio can play aloud if the earbuds lose their connection.** Keep the volume low until you know how your earbuds behave.

## Hardware coverage

On a PSP Go running 6.60 PRO-B10 with Infinity 2, RC5 recovered Bluetooth audio in PSP and PS1 games and on return to the XMB. An earlier test build also switched to the speaker after the earbuds went into their case. Repeated switching has passed emulator checks. RC6 itself, new pairing with this build, ARK-4, other custom firmware and 6.61 still need hardware verification.

## Bluetooth recovery

**Start with Manual for game launches.** Try Automatic if your Bluetooth headphones often stay connected but go silent when you launch a PSP or PS1 game.

- **Manual (OFF, default)** lets you launch games without waiting for Bluetooth to restart. If your earbuds are connected but silent, hold **L + R + START** for **three seconds** and release.
- **Automatic (ON)** restarts Bluetooth when you launch a game with your earbuds connected. This can make audio more reliable, but it interrupts sound even when everything is working.

**Returning to the XMB** uses automatic recovery in both modes when the same Bluetooth audio connection is still active and safe to restart. Cold boots, fresh connections and the cooldown can prevent a restart.

After either kind of restart, allow around **30 seconds** for your earbuds to reconnect. Some take longer. The shortcut and normal automatic audio start work in both modes.

### Putting earbuds away

For three minutes after a successful automatic XMB recovery on 6.60, the plugin watches for the earbuds to disconnect. If Bluetooth audio stays selected and the connection has been fully closed for at least five seconds, the plugin asks the PSP to switch back to its speakers. It leaves the radio on.

If you take the earbuds out again, wait until you hear Bluetooth audio. A new stream must stay ready for at least two seconds before the next disconnect can trigger another switch. The three-minute window stays fixed. Muting the PSP, opening Bluetooth Settings, connecting USB or a reconnect during the wait can cancel the fallback.

To keep output selection manual, set `restart_diagnostic=0`. This also reduces logging. The fallback stays off during games and on cold boot.

## Settings

Edit **`ef0:/seplugins/gobt/gobt.ini`** on internal storage. It applies to the XMB and games on both drives. Restart the PSP to apply all settings.

| Setting | What it does |
| --- | --- |
| `restart_auto_mode=OFF` | Manual on launch (default). Use the shortcut if needed. |
| `restart_auto_mode=ON` | Also restart Bluetooth on eligible game launches. |
| `restart_buttons=L+R+START` | Hold exactly these buttons. Join names with `+`. Examples include `L+R+SELECT` and `L+R+SQUARE`. |
| `restart_hold_ms=3000` | Choose a hold time from 1000 to 10000 milliseconds. |
| `restart_diagnostic=1` | Enables the XMB speaker fallback and startup logs. Use `0` for manual speaker selection and restart logs only. Use `2` for extra samples and game paths. |
| `restart_mute=1` | Require mute before restarting Bluetooth. The plugin restores sound after Bluetooth audio returns and respects an existing mute or a manual unmute. Set to `0` to allow speaker output. |

Use `L`, `R`, `START`, `SELECT`, `UP`, `DOWN`, `LEFT`, `RIGHT`, `TRIANGLE`, `CIRCLE`, `CROSS` (also `X`) or `SQUARE`. Uppercase and lowercase both work. Release all buttons before using the shortcut again.

With default settings, wait at least 20 seconds after Bluetooth turns back on before trying the shortcut again. The time your earbuds spend reconnecting counts toward that wait. Automatic restarts, including XMB returns, share a limit of six attempts in ten minutes. The shortcut has no cumulative limit. Bluetooth must be on. Close Bluetooth Settings and disconnect USB before trying recovery. If your earbuds fail to reconnect, you can unmute the PSP yourself.

## Installation

### PRO-B

The plugin keeps the original `gobt` folder and filenames so existing installations can upgrade in place. Use the same `gobt.prx` on both drives and a single `gobt.ini` on INTERNAL. Add each line once to the listed files in `seplugins`, preserving other plugins.

| Drive | Files | Entry |
| --- | --- | --- |
| INTERNAL | `vsh.txt`, `GAME.TXT`, `POPS.TXT` | `ef0:/seplugins/gobt/gobt.prx 1` |
| SD | `GAME.TXT`, `POPS.TXT` | `ms0:/seplugins/gobt/gobt.prx 1` |

Leave the SD VSH list free of GOBTENHANCED. GOBTENHANCED already includes the same pairing fix as **btfree**, so we recommend disabling btfree if you have it installed.

### ARK-4 (untested)

ARK-4 uses [PLUGINS.TXT](https://github.com/PSP-Archive/ARK-4/wiki/Plugins). Its loader reads multiple locations on the Go. Register just one copy per context (VSH, GAME and POPS). Avoid duplicating the PRO lists across ARK configuration files or using `always`. Keep the INI on INTERNAL. No CFW change is needed for PRO users.

### Upgrading from GoBt

Keep your existing INI to preserve custom settings. Earlier `restart_auto_mode=transition` settings still enable automatic restarts. Switch to `OFF` for manual recovery on launch. The shared `radio.state` and `mute.state` files carry cooldown and mute ownership across game changes. Leave them in place, including any pending `radio.next` file.

## Troubleshooting

**Bluetooth stays selected after putting earbuds away.** If automatic fallback is unavailable or the earbuds still appear connected, lower the volume first, then hold the **Sound** button (music note) for **more than five seconds**. See the [PSP Go manual, page 43](https://www.manualshelf.com/manual/sony/psp-go-psp-n1001/playstation-portable-go-handheld-video-game-system-instruction-manual/page-43.html).

If the plugin appears inactive, check that INTERNAL contains a readable `gobt.ini`, `enabled=1` and no `DISABLE` file in the same folder. The normal restart and audio logs are `gobt.log` and `gobt-audio.log` in that folder. Only the INTERNAL copy supplies settings, including when a game runs from SD.

If you see `MUTE_UNAVAILABLE`, allow internal storage to settle and release the buttons before retrying. If sound stays muted after a failed reconnection, you can unmute the PSP yourself. A damaged or future-dated timestamp can pause automatic recovery for ten minutes after the plugin rebuilds its history. A missing INI disables the plugin for that launch.

Only `restart_diagnostic=2` includes game paths in new log entries. Review older logs before sharing them.
