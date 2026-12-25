# SPDX-License-Identifier: MIT
{
  pkgs,
  runtimeSrc,
  newlibSrc,
  libnxSrc,
  libounceSrc,
  mesaSrc,
  ouncevkSrc,
}:

let
  devkit = import ./devkit.nix {
    inherit
      pkgs
      newlibSrc
      libnxSrc
      libounceSrc
      ;
  };

  icuNx = import ./icu.nix {
    inherit pkgs devkit;
    variant = "nx";
  };

  icuOunce = import ./icu.nix {
    inherit pkgs devkit;
    variant = "ounce";
  };

  clrRuntimeNx = import ./clr-runtime.nix {
    inherit pkgs devkit runtimeSrc;
    icu = icuNx;
    variant = "nx";
  };

  clrRuntimeOunce = import ./clr-runtime.nix {
    inherit pkgs devkit runtimeSrc;
    icu = icuOunce;
    variant = "ounce";
  };

  mesaNvkNx = import ./mesa-nvk.nix {
    inherit pkgs devkit mesaSrc;
  };

  ouncevk = import ./ouncevk.nix {
    inherit pkgs devkit ouncevkSrc;
  };

  defaultDevShell = pkgs.mkShellNoCC {
    packages = [
      pkgs.cmake
      pkgs.dotnetCorePackages.sdk_10_0-bin
      pkgs.gnumake
      pkgs.jq
      pkgs.ninja
      pkgs.pkg-config
      pkgs.python3
      pkgs.zstd
    ];

    env = {
      DEVKITPRO = "${devkit}/opt/devkitpro";
      YATSU_ICU_NX_DIR = "${icuNx}";
      YATSU_ICU_OUNCE_DIR = "${icuOunce}";
      YATSU_MESA_DIR = "${mesaNvkNx}";
      YATSU_OUNCEVK_DIR = "${ouncevk}";
      YATSU_CLR_NX_ROOT = "${clrRuntimeNx}";
      YATSU_CLR_OUNCE_ROOT = "${clrRuntimeOunce}";
      FETCHCONTENT_SOURCE_DIR_SIMDE = "${pkgs.simde.src}";
    };

    shellHook = ''
      export PATH="$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
    '';
  };
in
{
  inherit
    devkit
    clrRuntimeNx
    clrRuntimeOunce
    icuNx
    icuOunce
    mesaNvkNx
    ouncevk
    defaultDevShell
    ;

  flakeOutputs = {
    packages = {
      default = devkit;
      inherit devkit ouncevk;
      clr-runtime-nx = clrRuntimeNx;
      clr-runtime-ounce = clrRuntimeOunce;
      fetch-clr-runtime-deps = clrRuntimeNx.passthru.fetch-deps;
      icu-nx = icuNx;
      icu-ounce = icuOunce;
      mesa-nvk-nx = mesaNvkNx;
    };

    devShells = {
      default = defaultDevShell;
    };
  };
}
