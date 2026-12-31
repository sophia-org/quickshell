{
  inputs = {
    nixpkgs.url = "nixpkgs/nixos-unstable";
    sophia-desktop-sdk-c = {
      url = "github:sophia-org/sophia-desktop-sdk-c/fe34192a5e93256d514d8807893a66d93dc0cd10";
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

      # Sophia's C SDK, as its own makefile installs it.
      sophia-desktop-sdk = pkgs.stdenv.mkDerivation {
        pname = "sophia-desktop-sdk-c";
        version = sophia-desktop-sdk-c.shortRev;
        src = sophia-desktop-sdk-c;
        makeFlags = [ "PREFIX=${placeholder "out"}" ];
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

      # The same with Sophia's application launcher. It needs a private profile
      # of the SDK, which is linked in and never installed.
      sophia-launcher = sophia.override {
        sophiaDesktopSdk = null;
        sophiaLauncherSdk = sophia-desktop-sdk-c;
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
