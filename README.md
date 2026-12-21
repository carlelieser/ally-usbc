# ally-usbc

Fixes USB-C dock charging on the ROG Ally.

A kernel module for the 2023 model (RC71L) running Bazzite. It solves two problems:

- **The dock charges the Ally, but Bazzite says it's on battery.** This also limits your performance settings.
- **After you replug the dock, it doesn't charge** until you reset the dock's power.

## Install

```
curl -fsSL https://raw.githubusercontent.com/carlelieser/ally-usbc/main/install.sh | sudo bash
```

Or clone the repository:

```
git clone https://github.com/carlelieser/ally-usbc
cd ally-usbc
sudo ./install.sh
```

If your dock is plugged in, the installer registers it automatically. To register another dock, plug it in and run `sudo ally-usbc register-dock`.

After a replug, charging should start immediately. If it doesn't, allow about 20 seconds.

## Commands

| Command | What it does |
|---|---|
| `ally-usbc status` | Shows device, dock and power status |
| `sudo ally-usbc register-dock` | Registers the connected dock |
| `sudo ally-usbc uninstall` | Removes ally-usbc |
| `ally-usbc help` | Lists the commands |

## Uninstall

```
sudo ally-usbc uninstall
```

Then reboot for changes to take effect.

## How it works

| Problem | Cause | Fix |
|---|---|---|
| Bazzite's USB-C driver won't start | The BIOS leaves the USB-C controller's version number (UCSI) blank, so `ucsi_acpi` quits | Fill in the version at boot, so the driver starts |
| Bazzite says "on battery" | The firmware leaves its AC flag off with some docks | Report AC as connected when the Ally detects USB-C power and the battery isn't draining |
| No charging after a replug | The Ally sometimes ends up supplying power to the dock | Send a USB-C power role swap, so the Ally draws power instead |

The module is rebuilt automatically after a kernel update.

## Reporting a problem

[Open an issue](https://github.com/carlelieser/ally-usbc/issues) with your dock's model and the output of `ally-usbc status`.

## License

GPL-2.0
