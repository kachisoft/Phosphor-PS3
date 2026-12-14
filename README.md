# Phosphor PS3

![Phosphor PS3 application icon](assets/ICON0.PNG)

**A KachiSoft utility for switching the PlayStation 3’s stored analog SD television standard between NTSC and PAL.**

> [!WARNING]
> # **USE AT YOUR OWN RISK!**
>
> Phosphor PS3 directly modifies the PlayStation 3 system registry (`/dev_flash2/etc/xRegistry.sys`), specifically the `/setting/display/tvSystem` entry.
>
> Modifying system files carries inherent risks. Incorrect or interrupted modifications may cause system configuration issues.
>
> Always back up your original xRegistry.sys before using this application.
>
> This software is provided as-is, without warranty. The developer is not responsible for any damage, data loss or system malfunction resulting from its use.

**[Download the latest Phosphor PS3 release](https://github.com/kachisoft/Phosphor-PS3/releases/latest)**

## Application UI preview

![Application UI preview](docs/images/phosphor-preview.png)

*1920 × 1080 render of the application interface.*

## Features

- Select NTSC or PAL and see the standard currently stored in the system registry.
- Use the same single-screen interface on widescreen displays and 4:3 CRTs.
- Save and verify the selected standard. Selecting the stored standard skips the write.

## Installation and controls

1. Back up `/dev_flash2/etc/xRegistry.sys` and keep the copy private.
2. Enable HEN, install the release PKG through **Package Manager**, and launch **Phosphor PS3** from the XMB.
3. Use the **D-pad** to select a standard and press **Cross** to save. Press **Circle** to return to the XMB.
4. Choose **Users → Turn Off System** in the XMB. Once the PS3 turns off, turn it back on to apply the change. Phosphor leaves the restart to you.

**PS3HEN** was confirmed on physical hardware. **CFW** is untested.

## Supported standards

| Registry value | Television standard | Analog SD mode |
| --- | --- | --- |
| `0` | NTSC | 480i at 59.94 Hz |
| `1` | PAL | 576i at 50 Hz |

Phosphor locates `/setting/display/tvSystem` in `/dev_flash2/etc/xRegistry.sys`, writes the single byte that differs between the two supported values, syncs the file and reads it back to verify the save. The setting controls the stored analog SD standard. The PS3 continues to manage HDMI output resolution.

## Build from source

Use a PS3 PowerPC cross-toolchain with PSL1GHT. On NixOS, `nix-shell` supplies the host build tools and libraries. Point `PS3DEV` at your installed toolchain and `PSL1GHT` at the SDK prefix.

```sh
nix-shell
export PS3DEV=/path/to/ps3dev
export PSL1GHT="$PS3DEV"
make test
make
make validate
```

The build produces `Phosphor-PS3-v1.0.0.pkg`. The host tests exercise the registry parser and verify that a save changes only the intended byte. `make validate` checks the executable startup order and package contents.

## License

KachiSoft’s original code and artwork are released under the [MIT License](LICENSE). The [third-party notices](licenses/) cover the [PSL1GHT blitting example](https://github.com/ps3dev/PSL1GHT/tree/master/samples/graphics/blitting), the [Liberation Sans](https://github.com/liberationfonts/liberation-fonts) glyphs, and the Newlib runtime.
