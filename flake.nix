{
  description = "HP OMEN 16-c0xxx 4-zone RGB keyboard backlight driver";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" ];
      forAllSystems = nixpkgs.lib.genAttrs systems;
    in {
      packages = forAllSystems (system:
        let
          pkgs = import nixpkgs { inherit system; };
        in {
          default = pkgs.linuxPackages_latest.callPackage ./nix/package.nix { };
          omen-rgb-kbd = pkgs.linuxPackages_latest.callPackage ./nix/package.nix { };
          omen-rgb = pkgs.callPackage ./nix/cli.nix { };
        });

      checks = forAllSystems (system: {
        default = self.packages.${system}.default;
      });

      nixosModules.default = import ./nix/nixos-module.nix;
    };
}
