{
  inputs = {
    nixpkgs.url = "nixpkgs/nixos-unstable";
    sophia-desktop-sdk-c = {
      url = "github:sophia-org/sophia-desktop-sdk-c/eb74b371e0603c188ad29ec7504cab5147739650";
      flake = false;
    };
  };

  outputs = { self, nixpkgs, sophia-desktop-sdk-c }: let
    overlayPkgs = p: p.appendOverlays [ self.overlays.default ];

    forEachSystem = fn:
      nixpkgs.lib.genAttrs
        nixpkgs.lib.platforms.linux
        (system: fn system (overlayPkgs nixpkgs.legacyPackages.${system}));
  in {
    overlays.default = import ./overlay.nix {
      rev = self.rev or self.dirtyRev;
    };

    packages = forEachSystem (system: pkgs: rec {
      quickshell = pkgs.quickshell;
      default = quickshell;

      # Sophia's C SDK, as its own makefile installs it, with the trial of a
      # bar on each output. An SDK without the trial ignores the setting, and
      # Quickshell then builds for one bar, so the header must be there.
      sophia-desktop-sdk = pkgs.stdenv.mkDerivation {
        pname = "sophia-desktop-sdk-c";
        version = sophia-desktop-sdk-c.shortRev;
        src = sophia-desktop-sdk-c;
        makeFlags = [ "PREFIX=${placeholder "out"}" "OUTPUT_BAR=1" ];
        postInstall = "test -s $out/include/sophia-desktop/sophia_shell_output_bar.h";
        enableParallelBuilding = true;
      };

      # Quickshell for a Sophia desktop: no Wayland and no X11.
      sophia = quickshell.override {
        withSophia = true;
        sophiaDesktopSdk = sophia-desktop-sdk;
        withWayland = false;
        withX11 = false;
        withHyprland = false;
        withI3 = false;
      };
    });

    devShells = forEachSystem (system: pkgs: rec {
      default = import ./shell.nix {
        inherit pkgs;
        quickshell = self.packages.${system}.quickshell.override {
          stdenv = pkgs.clangStdenv;
        };
      };
    });
  };
}
