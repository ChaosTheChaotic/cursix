{
  description = "evdev adaptation layer for apps that read input directly (SDL/Qt/Chromium on KMS)";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = nixpkgs.lib.genAttrs systems;
      pkgsFor = system: nixpkgs.legacyPackages.${system};
    in
    {
      packages = forAllSystems (system: rec {
        cursix = (pkgsFor system).callPackage ./package.nix { };
        default = cursix;
      });

      lib = import ./nix/lib.nix {
        inherit (nixpkgs) lib;
        inherit self;
      };

      nixosModules = {
        cursix = import ./nix/module.nix self;
        default = self.nixosModules.cursix;
      };

      checks = forAllSystems (
        system:
        let
          pkgs = pkgsFor system;
          cursix = self.packages.${system}.default;
        in
        {
          inherit cursix;
          # Proves the preload path is harmless for a program with no evdev
          preload-smoke = pkgs.runCommand "cursix-preload-smoke" { } ''
            export LD_PRELOAD=${cursix}/lib/libcursix.so
            export CURSIX_DEBUG=1
            ${pkgs.hello}/bin/hello > hello.txt
            grep -q "Hello, world" hello.txt
            ${cursix}/bin/cursix-run --print -- ${pkgs.coreutils}/bin/true > plan.txt
            grep -q libcursix.so plan.txt
            ${cursix}/bin/cursix-run -- ${pkgs.coreutils}/bin/true
            touch $out
          '';
        }
      );

      devShells = forAllSystems (
        system:
        let
          pkgs = pkgsFor system;
        in
        {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.default ];
            packages = with pkgs; [
              gdb
              clang-tools
              valgrind
              cmocka
              pkg-config
              evtest
              libinput
              python3Packages.evdev
              nixfmt-rfc-style
            ];
          };
        }
      );

      formatter = forAllSystems (system: (pkgsFor system).nixfmt-rfc-style);
    };
}
