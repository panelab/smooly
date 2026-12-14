# NixOS module. In your flake:
#
#   inputs.smooly.url = "github:panelab/smooly";
#   ...
#   modules = [ smooly.nixosModules.default {
#     programs.smooly.enable = true;
#     users.users.<you>.extraGroups = [ "input" ];   # optional: keyboard combinations (the package's udev rule already lets you read the mice)
#   } ];
self:
{ config, lib, pkgs, ... }:

let
  cfg = config.programs.smooly;
in
{
  options.programs.smooly = {
    enable = lib.mkEnableOption "smooly, smooth scrolling and mouse buttons";
    package = lib.mkOption {
      type = lib.types.package;
      default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
      defaultText = lib.literalExpression "smooly.packages.\${system}.default";
      description = "The smooly package to use.";
    };
    autostart = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = "Start smooly with every graphical session (systemd user service).";
    };
  };

  config = lib.mkIf cfg.enable {
    environment.systemPackages = [ cfg.package ];
    # The package's udev rules: mice and /dev/uinput for the person at the computer
    # (70-smooly-mice.rules), /dev/uinput for the `input` group; uinput loaded at boot.
    boot.kernelModules = [ "uinput" ];
    services.udev.packages = [ cfg.package ];
    # The package's user unit (lib/systemd/user/smooly.service).
    systemd.packages = [ cfg.package ];
    systemd.user.services.smooly.wantedBy = lib.mkIf cfg.autostart [ "graphical-session.target" ];
  };
}
