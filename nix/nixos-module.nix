{ config, lib, pkgs, ... }:

let
  cfg = config.hardware.hp-omen.rgbKeyboard;
  kernelModule = config.boot.kernelPackages.callPackage ./package.nix { };
  omenRgbCli = pkgs.callPackage ./cli.nix { };
in
{
  options.hardware.hp-omen.rgbKeyboard = {
    enable = lib.mkEnableOption "the HP OMEN 4-zone RGB keyboard driver";

    group = lib.mkOption {
      type = lib.types.str;
      default = "wheel";
      description = ''
        Group allowed to write the keyboard backlight and zoned LED class attributes.
      '';
    };

    force = lib.mkOption {
      type = lib.types.bool;
      default = false;
      description = ''
        Load the driver even when the DMI or BIOS keyboard probe does not match.
        Only use this on hardware whose ACPI/WMI interface has been verified.
      '';
    };
  };

  config = lib.mkIf cfg.enable {
    boot.extraModulePackages = [ kernelModule ];
    boot.kernelModules = [ "omen_rgb_kbd" ];
    boot.extraModprobeConfig =
      lib.optionalString cfg.force "options omen_rgb_kbd force=1\n";

    environment.systemPackages = [ omenRgbCli ];

    services.udev.extraRules = ''
      # Allow the configured group to control the aggregate keyboard backlight
      # and the platform diagnostic attributes.
      ACTION=="add", SUBSYSTEM=="leds", KERNEL=="hp::kbd_backlight", \
        RUN+="${pkgs.bash}/bin/sh -c '${pkgs.coreutils}/bin/chgrp ${cfg.group} /sys/class/leds/hp::kbd_backlight/brightness /sys/devices/platform/omen_rgb_kbd/brightness_raw 2>/dev/null || true; ${pkgs.coreutils}/bin/chmod 0664 /sys/class/leds/hp::kbd_backlight/brightness /sys/devices/platform/omen_rgb_kbd/brightness_raw 2>/dev/null || true'"

      # Allow the configured group to control each multicolor LED zone.
      ACTION=="add", SUBSYSTEM=="leds", KERNEL=="hp:rgb:kbd_zoned_backlight-*", \
        RUN+="${pkgs.bash}/bin/sh -c '${pkgs.coreutils}/bin/chgrp ${cfg.group} %S%p/brightness %S%p/multi_intensity 2>/dev/null || true; ${pkgs.coreutils}/bin/chmod 0664 %S%p/brightness %S%p/multi_intensity 2>/dev/null || true'"
    '';
  };
}
