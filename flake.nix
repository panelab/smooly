{
  description = "smooly: smooth scrolling, button remapping and gestures for any mouse";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in
    {
      packages = forAll (pkgs: rec {
        smooly = pkgs.callPackage ./packaging/nix/package.nix { src = self; };
        default = smooly;
      });

      overlays.default = final: _prev: {
        smooly = final.callPackage ./packaging/nix/package.nix { src = self; };
      };

      # NixOS: `programs.smooly.enable = true;` (see packaging/nix/module.nix)
      nixosModules.default = import ./packaging/nix/module.nix self;
      nixosModules.smooly = self.nixosModules.default;
    };
}
