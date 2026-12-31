self:
{
  config,
  lib,
  pkgs,
  ...
}:
let
  cfg = config.programs.cursix;
  cursixLib = import ./lib.nix { inherit lib; };
in
{
  options.programs.cursix = {
    enable = lib.mkEnableOption "cursix evdev adaptation layer";

    package = lib.mkOption {
      type = lib.types.package;
      default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
      description = "The cursix package providing libcursix.so and cursix-run.";
    };

    settings = lib.mkOption {
      type = lib.types.attrsOf (
        lib.types.oneOf [
          lib.types.str
          lib.types.int
          lib.types.float
          lib.types.bool
        ]
      );
      default = { };
      example = lib.literalExpression ''
        { MOUSE_SPEED = "0"; TOUCHPAD_SPEED = "-0.6"; CLICK_DEADZONE_MM = "2.0"; VT = true; }
      '';
      description = "CURSIX_* settings applied to every wrapped package (suffix -> value).";
    };

    wrap = lib.mkOption {
      type = lib.types.listOf lib.types.package;
      default = [ ];
      example = lib.literalExpression "[ pkgs.hello ]";
      description = "Packages to wrap with the shim. Avoid preloading it session-wide.";
    };
  };

  config = lib.mkIf cfg.enable {
    environment.systemPackages = [
      cfg.package
    ]
    ++ map (
      p:
      cursixLib.wrapWithCursix {
        inherit pkgs;
        package = p;
        cursix = cfg.package;
        settings = cfg.settings;
      }
    ) cfg.wrap;
  };
}
