# HP OMEN 16-c0xxx RGB keyboard driver

An out-of-tree Linux kernel driver for the four-zone RGB keyboard on the HP
OMEN 16-c0xxx laptop family. It talks to the HP WMI BIOS interface used by the
embedded controller (EC), exposes the zones through the official Linux LED
class ABI, and provides a small `omen-rgb` command-line tool.

The driver is intentionally self-contained. It invokes the HP WMI method
directly with `wmi_evaluate_method()` instead of registering another
`wmi_driver`, so it can coexist with the in-tree `hp_wmi` driver and keep
platform-profile and hotkey support working.

## Status

Experimental, tested on the hardware listed below. The module is unsigned, so
Secure Boot systems must sign it or load it through an appropriate MOK setup.

## Features

- Four independently addressable RGB zones.
- One global keyboard-backlight brightness control (`0-100`).
- Official Linux LED class naming and the multicolor LED ABI.
- Diagnostic platform attributes for raw brightness and BIOS probe information.
- DMI and BIOS probes to avoid loading on unsupported machines.
- Optional `force=1` module parameter for development.
- NixOS module and flake package included.
- DKMS installation scripts for non-NixOS systems.

## Tested hardware

| Field | Value |
|---|---|
| Laptop | HP OMEN 16-c0xxx |
| Motherboard | `8902` |
| BIOS | F.27 |
| CPU | AMD Ryzen 7 5800H |
| dGPU | AMD Radeon RX 6600M |
| Kernel tested | 7.3.5 |

The driver contains DMI matches for board `8902` and generic HP OMEN product
names, but the generic entries are only a starting point. The BIOS probe still
has to report a compatible four-zone keyboard. Other models and BIOS revisions
may work, but they need testing.

## What it does

The HP BIOS exposes the keyboard through the WMI BIOS GUID
`5FB7F034-2C63-45E9-BE91-3D44E2C707E4` and the four-zone command
`0x00020009`.

The driver uses these operations:

| Operation | Purpose |
|---|---|
| `LM01` / `0x01` | Query four-zone keyboard support. |
| `LM02` / `0x02` | Read the four zone colors. |
| `LM03` / `0x03` | Write the four zone colors. |
| `LM04` / `0x04` | Read backlight brightness. |
| `LM05` / `0x05` | Set backlight brightness. |
| `GM2B` / `0x2B` | Secondary keyboard-type probe. |

The four RGB zones occupy the WMI buffer bytes `0x19` through `0x24`
(12 bytes: four zones x three channels). Brightness is stored by the EC as a
value where bit 7 is the backlight-enable flag and the lower seven bits are the
brightness level. The driver presents this as a conventional `0-100` LED
brightness value.

At load time the module:

1. Checks the DMI table unless `force=1` is supplied.
2. Verifies that the HP WMI BIOS GUID is present.
3. Queries `LM01` and `GM2B` to confirm that a four-zone keyboard is present.
4. Registers one aggregate backlight LED and four multicolor zone LEDs.
5. Registers the diagnostic platform attributes described below.

The driver does not implement firmware animation modes such as wave or rainbow.
It controls static per-zone colors and global brightness.

## Where the LEDs are exposed

The driver exposes the keyboard through the standard Linux LED class and uses
the kernel-documented naming scheme for zoned keyboard backlights:

```text
hp::kbd_backlight
hp:rgb:kbd_zoned_backlight-left
hp:rgb:kbd_zoned_backlight-middle-left
hp:rgb:kbd_zoned_backlight-middle-right
hp:rgb:kbd_zoned_backlight-right
```

`hp::kbd_backlight` controls the global hardware backlight brightness. The four
`kbd_zoned_backlight-*` devices are multicolor LEDs with one RGB channel group
per zone. The color is controlled through `multi_intensity`; the per-zone
`brightness` attribute applies software scaling to that color.

### Linux LED class attributes

All LED control is exposed under `/sys/class/leds/`:

| Path | Meaning |
|---|---|
| `/sys/class/leds/hp::kbd_backlight/brightness` | Global backlight brightness, `0-100`. |
| `/sys/class/leds/hp::kbd_backlight/max_brightness` | Maximum global brightness, `100`. |
| `/sys/class/leds/hp:rgb:kbd_zoned_backlight-<zone>/brightness` | Per-zone software brightness, `0-255`. |
| `/sys/class/leds/hp:rgb:kbd_zoned_backlight-<zone>/max_brightness` | Maximum per-zone brightness, `255`. |
| `/sys/class/leds/hp:rgb:kbd_zoned_backlight-<zone>/multi_intensity` | RGB intensity, three space-separated values `R G B`, each `0-255`. |
| `/sys/class/leds/hp:rgb:kbd_zoned_backlight-<zone>/multi_index` | Channel order reported by the kernel, normally `red green blue`. |
| `/sys/class/leds/hp:rgb:kbd_zoned_backlight-<zone>/multi_max_intensity` | Maximum channel values, normally `255 255 255`. |

The available zone names are:

| Zone | LED class device |
|---|---|
| Left | `hp:rgb:kbd_zoned_backlight-left` |
| Middle-left | `hp:rgb:kbd_zoned_backlight-middle-left` |
| Middle-right | `hp:rgb:kbd_zoned_backlight-middle-right` |
| Right | `hp:rgb:kbd_zoned_backlight-right` |

The multicolor LED core applies the per-zone `brightness` value as a software
scalar to the channels supplied through `multi_intensity`. With zone brightness
at `255`, writing `255 0 0` produces full red. Writing `128 0 0` with zone
brightness at `255` produces a half-intensity red channel.

Examples:

```bash
# Set global backlight brightness to 60%
echo 60 | sudo tee /sys/class/leds/hp::kbd_backlight/brightness

# Set the left zone to red
echo "255 0 0" | \
  sudo tee /sys/class/leds/hp:rgb:kbd_zoned_backlight-left/multi_intensity

# Set the right zone to green
echo "0 255 0" | \
  sudo tee /sys/class/leds/hp:rgb:kbd_zoned_backlight-right/multi_intensity
```

The names follow the zoned keyboard convention from
`Documentation/leds/leds-class.rst`:

```text
<devicename>:<color>:kbd_zoned_backlight-<zone_name>
```

The userspace interface follows the official Linux LED class ABI. The kernel
module itself remains out-of-tree until it is accepted upstream.

### Diagnostic platform attributes

The driver also registers a platform device at:

```text
/sys/devices/platform/omen_rgb_kbd/
```

Only diagnostics are exposed there. LED color and brightness control uses the
standard LED class above.

| Attribute | Access | Format | Meaning |
|---|---|---|---|
| `brightness_raw` | read/write | integer or `0xNN` | Raw EC brightness byte for debugging. |
| `kbd_info` | read-only | text | BIOS probe result: `lm01`, `gm2b`, and related bytes. |

Examples:

```bash
cat /sys/devices/platform/omen_rgb_kbd/brightness_raw
cat /sys/devices/platform/omen_rgb_kbd/kbd_info
```

## The `omen-rgb` command

The repository includes `scripts/omen-rgb`, a small Bash frontend for the
official LED class attributes. The NixOS module installs it as `omen-rgb`.

```text
omen-rgb                          Show current brightness and colors
omen-rgb status                   Show current brightness and colors
omen-rgb off                      Turn the backlight off
omen-rgb -b, --brightness N       Set brightness from 0 to 100
omen-rgb RRGGBB                   Set all four zones to one color
omen-rgb Z0 Z1 Z2 Z3              Set the four zones separately
omen-rgb [-b N] [colors...]       Combine brightness and color changes
```

Examples:

```bash
omen-rgb ff0000
omen-rgb 0f84fa
omen-rgb -b 40 ff0000 00ff00 0000ff ffffff
omen-rgb off
```

The script needs write access to
`/sys/class/leds/hp::kbd_backlight/brightness` and to the
`multi_intensity` attributes of the four zoned LEDs. Run it as root or grant
write access to a suitable group with a udev rule.

## Installation

### NixOS flake

Add the repository as a flake input:

```nix
{
  inputs.omen-rgb-kbd.url = "github:Alvaromarr/hp-omen-rgb-keyboard";

  outputs = { self, nixpkgs, omen-rgb-kbd, ... }: {
    nixosConfigurations.my-laptop = nixpkgs.lib.nixosSystem {
      system = "x86_64-linux";
      modules = [
        ./configuration.nix
        omen-rgb-kbd.nixosModules.default
        {
          hardware.hp-omen.rgbKeyboard.enable = true;
        }
      ];
    };
  };
}
```

The module installs the kernel module, loads `omen_rgb_kbd`, adds the
`omen-rgb` command, and configures udev permissions. By default, the `wheel`
group can write the RGB attributes. Change this with:

```nix
hardware.hp-omen.rgbKeyboard.group = "users";
```

For hardware whose DMI or BIOS probe does not match, but whose WMI interface
has been verified, enable the development override:

```nix
hardware.hp-omen.rgbKeyboard.force = true;
```

There is also a standalone package output:

```bash
nix build .#omen-rgb-kbd
nix build .#omen-rgb
```

### DKMS

Requirements:

- `dkms`
- kernel headers for the running kernel
- `make`
- a C compiler

Examples for common distributions:

```bash
# Debian / Ubuntu
sudo apt install dkms build-essential "linux-headers-$(uname -r)"

# Fedora
sudo dnf install dkms kernel-devel gcc make
```

Clone the repository and run the installer:

```bash
git clone https://github.com/Alvaromarr/hp-omen-rgb-keyboard.git
cd hp-omen-rgb-keyboard
sudo ./scripts/install-dkms.sh
```

Uninstall with:

```bash
sudo ./scripts/uninstall-dkms.sh
```

### Permissions outside NixOS

The sysfs attributes are root-owned by default. On a non-NixOS system, create
an equivalent udev rule if a regular user should control the keyboard. For
example, save this as `/etc/udev/rules.d/99-hp-omen-rgb.rules` and replace
`wheel` with the desired group:

```udev
ACTION=="add", SUBSYSTEM=="leds", KERNEL=="hp::kbd_backlight", \
  RUN+="/bin/sh -c 'chgrp wheel /sys/class/leds/hp::kbd_backlight/brightness /sys/devices/platform/omen_rgb_kbd/brightness_raw 2>/dev/null || true; chmod 0664 /sys/class/leds/hp::kbd_backlight/brightness /sys/devices/platform/omen_rgb_kbd/brightness_raw 2>/dev/null || true'"

ACTION=="add", SUBSYSTEM=="leds", KERNEL=="hp:rgb:kbd_zoned_backlight-*", \
  RUN+="/bin/sh -c 'chgrp wheel %S%p/brightness %S%p/multi_intensity 2>/dev/null || true; chmod 0664 %S%p/brightness %S%p/multi_intensity 2>/dev/null || true'"
```

Reload the rules with:

```bash
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=leds
```

### Manual build

```bash
make
sudo make install
sudo depmod -a
sudo modprobe omen_rgb_kbd
```

Unload and remove the module:

```bash
sudo modprobe -r omen_rgb_kbd
sudo make uninstall
```

## Verification

```bash
lsmod | grep omen_rgb_kbd
dmesg | grep -i omen_rgb_kbd
ls /sys/class/leds | grep -E 'kbd_backlight|kbd_zoned_backlight'
cat /sys/devices/platform/omen_rgb_kbd/kbd_info
omen-rgb status
```

A successful probe reports information similar to:

```text
lm01=07 2f 00 00 gm2b=0x02
```

The exact bytes are firmware-dependent; the important part is that the module
loads and that `hp::kbd_backlight` plus the four
`hp:rgb:kbd_zoned_backlight-*` devices appear.

## Troubleshooting

### The module does not load

Check the kernel log:

```bash
dmesg | grep -i -E 'omen_rgb_kbd|hp_wmi'
```

Common causes:

- The DMI table does not match. Try `force=1` only if the BIOS interface has
  been verified on the machine. For a one-off test:

  ```bash
  sudo modprobe omen_rgb_kbd force=1
  ```
- The HP WMI BIOS GUID is absent.
- `LM01`/`GM2B` reports that no four-zone keyboard is present.
- The kernel headers used by DKMS do not match the running kernel.

### The LEDs exist but writes fail with permission denied

Run the command as root to confirm that the driver works. For regular users,
install the NixOS module or add an equivalent udev rule for your distribution.

### The colors change but brightness does not

The aggregate brightness is a separate LED device:

```bash
cat /sys/class/leds/hp::kbd_backlight/brightness
echo 100 | sudo tee /sys/class/leds/hp::kbd_backlight/brightness
```

The raw EC value can be inspected with:

```bash
cat /sys/devices/platform/omen_rgb_kbd/brightness_raw
```

## Limitations

- Only static per-zone colors and global brightness are supported.
- Firmware animation modes are not exposed.
- The generic DMI entries still require the BIOS keyboard probe to succeed.
- The module is unsigned.
- The interface has been tested on the model above; use it at your own risk on
  other hardware.

## License

This project is distributed under **GPL-2.0-only**. See [`LICENSE`](LICENSE).
