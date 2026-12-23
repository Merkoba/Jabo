{
  description = "Jabo - a screenshot tool for river and the glue desktop";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];

      forEachSystem = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in
    {
      packages = forEachSystem (pkgs: rec {
        jabo = pkgs.callPackage ./nix/package.nix { };
        default = jabo;
      });

      overlays.default = final: _prev: {
        jabo = final.callPackage ./nix/package.nix { };
      };

      apps = forEachSystem (pkgs: rec {
        jabo = {
          type = "app";
          program = "${self.packages.${pkgs.stdenv.hostPlatform.system}.jabo}/bin/jabo";
        };

        default = jabo;
      });

      devShells = forEachSystem (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.jabo ];
        };
      });
    };
}
