{ lib, self }:
rec {
  mkSettings =
    attrs:
    lib.mapAttrs' (
      k: v:
      lib.nameValuePair "CURSIX_${k}" (if builtins.isBool v then (if v then "1" else "0") else toString v)
    ) attrs;

  wrapWithCursix =
    {
      pkgs,
      package,
      cursix ? self.packages.${pkgs.stdenv.hostPlatform.system}.default,
      bin ? lib.getName package,
      settings ? { },
      name ? "${lib.getName package}-cursix",
    }:
    let
      env = mkSettings settings;
      args = lib.concatStringsSep " " (
        [ "--prefix LD_PRELOAD : ${cursix}/lib/libcursix.so" ]
        ++ lib.mapAttrsToList (k: v: "--set ${k} ${lib.escapeShellArg v}") env
      );

      wrapped = pkgs.symlinkJoin {
        inherit name;
        paths = [ package ];
        nativeBuildInputs = [ pkgs.makeWrapper ];
        postBuild = ''
          wrapProgram "$out/bin/${bin}" ${args}
        '';
      };

      rewrap =
        p:
        wrapWithCursix {
          inherit
            pkgs
            settings
            cursix
            bin
            name
            ;
          package = p;
        };
    in
    wrapped
    # Forward the .override so that it passes through to the right package properly
    // lib.optionalAttrs (package ? override) {
      override = overrideArgs: rewrap (package.override overrideArgs);
    }
    # Same for .overrideAttrs
    // lib.optionalAttrs (package ? overrideAttrs) {
      overrideAttrs = f: rewrap (package.overrideAttrs f);
    };
}
