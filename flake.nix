{
  description = "Yatsu Horizon OS toolchain, CoreCLR runtime, and portlibs";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/5845f98838c97f955775009bea141c8e442b692c";

    runtime-src = {
      url = "github:unkgns/runtime/gns/release/10.0-horiz";
      flake = false;
    };
    newlib-src = {
      url = "github:unkgns/newlib/gns/horiz";
      flake = false;
    };
    libnx-src = {
      url = "github:unkgns/libnx/gns/horiz";
      flake = false;
    };
    libounce-src = {
      url = "github:unkgns/libounce/gns/horiz";
      flake = false;
    };
    mesa-src = {
      url = "github:unkgns/mesa/gns/mesa-switch";
      flake = false;
    };
    ouncevk-src = {
      url = "github:ouncebrew/ouncevk/main";
      flake = false;
    };
  };

  outputs =
    {
      nixpkgs,
      runtime-src,
      newlib-src,
      libnx-src,
      libounce-src,
      mesa-src,
      ouncevk-src,
      ...
    }:
    let
      systems = [
        "aarch64-linux"
        "x86_64-linux"
      ];

      mkScope =
        pkgs:
        import ./nix {
          inherit pkgs;
          runtimeSrc = runtime-src;
          newlibSrc = newlib-src;
          libnxSrc = libnx-src;
          libounceSrc = libounce-src;
          mesaSrc = mesa-src;
          ouncevkSrc = ouncevk-src;
        };

      forEachSystem =
        f:
        nixpkgs.lib.genAttrs systems (
          system:
          f {
            inherit system;
            pkgs = import nixpkgs { inherit system; };
          }
        );
    in
    {
      packages = forEachSystem ({ pkgs, ... }: (mkScope pkgs).flakeOutputs.packages);
      devShells = forEachSystem ({ pkgs, ... }: (mkScope pkgs).flakeOutputs.devShells);

      overlays.default =
        final: _prev:
        let
          y = mkScope final;
        in
        {
          yatsu-devkit = y.devkit;
          yatsu-clr-runtime-nx = y.clrRuntimeNx;
          yatsu-clr-runtime-ounce = y.clrRuntimeOunce;
          yatsu-icu-nx = y.icuNx;
          yatsu-icu-ounce = y.icuOunce;
          yatsu-mesa-nvk-nx = y.mesaNvkNx;
          yatsu-ouncevk = y.ouncevk;
        };
    };
}
