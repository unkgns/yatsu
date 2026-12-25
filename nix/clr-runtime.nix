# SPDX-License-Identifier: MIT
{
  pkgs,
  devkit,
  icu,
  runtimeSrc,
  variant ? "nx",
  config ? "Release",
  tfm ? "net10.0",
  depsFile ? ./runtime-deps.json,
}:

let
  inherit (pkgs) lib;
  dotnetSdk = pkgs.dotnetCorePackages.sdk_10_0-bin;
  dotnetRuntime = pkgs.dotnetCorePackages.runtime_10_0-bin;
  netCoreSdkRoot = "${dotnetSdk.unwrapped}/share/dotnet/sdk/${dotnetSdk.version}";

  # Tools.proj restores cross-platform optimization/packaging NuGets regardless
  # of host arch; keep the full lockfile so offline restore never misses any.
  fetchNupkg = pkgs.dotnetCorePackages.fetchNupkg.override {
    allowSdkPackages = true;
  };
  nugetDrvs = map fetchNupkg (lib.importJSON depsFile);

  sdkPackagesPaths = map toString dotnetSdk.packages;

  commonBuildArgsBase = [
    "-os"
    "horiz"
    "-arch"
    "arm64"
    "-c"
    config
    "-cross"
    "--ninja"
    "--cmakeargs"
    "-DCMAKE_ICU_DIR=${icu} -DCLR_HORIZ_VARIANT=${variant}"
    "/p:ContinuousIntegrationBuild=true"
    "/p:NuGetAudit=false"
    "/p:TreatWarningsAsErrors=false"
    "/p:EnableSourceLink=false"
    "/p:EnableSourceControlManagerQueries=false"
    "/p:DeterministicSourcePaths=false"
    "/p:NetCoreSdkRoot=${netCoreSdkRoot}"
  ];

  setupRuntimeEnv = ''
    export HOME="$out/.work/home"
    mkdir -p "$HOME"

    # Point DOTNET_INSTALL_DIR/DOTNET_HOST_PATH/NetCoreSdkRoot at
    # dotnetSdk.unwrapped's real (non-symlink) share/dotnet directory so
    # MSBuild 18.4's TaskHostFactory resolves sdk/10.0.xxx directly instead of
    # falling back to dotnet/runtime's overridden RuntimeIdentifierGraphPath.
    export DOTNET_INSTALL_DIR="${dotnetSdk.unwrapped}/share/dotnet"
    export DOTNET_ROOT="${dotnetSdk.unwrapped}/share/dotnet"
    export DOTNET_HOST_PATH="${dotnetSdk.unwrapped}/share/dotnet/dotnet"
    export NetCoreSdkRoot="${netCoreSdkRoot}"

    export DEVKITPRO="${devkit}/opt/devkitpro"
    export ROOTFS_DIR="$DEVKITPRO"
    export PATH="$DOTNET_INSTALL_DIR:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"

    export DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1
    export DOTNET_CLI_TELEMETRY_OPTOUT=1
    export DOTNET_NOLOGO=1
    export DisableNativeToolsetInstalls=1
    export TreatWarningsAsErrors=false
  '';

  fetchClrRuntimeDeps = pkgs.writeShellApplication {
    name = "fetch-clr-runtime-deps";
    runtimeInputs = [
      pkgs.bash
      pkgs.coreutils
      pkgs.curl
      pkgs.findutils
      pkgs.jq
      pkgs.python3
      dotnetSdk
    ];
    text = ''
      set -euo pipefail

      OUT_FILE="''${1:-./nix/runtime-deps.json}"
      OUT_FILE="$(realpath -m "$OUT_FILE")"

      WORK="$(mktemp -d -p "''${TMPDIR:-/var/tmp}" -t yatsu-clr-fetch-deps.XXXXXX)"
      trap 'chmod -R u+w "$WORK" 2>/dev/null || true; rm -rf "$WORK"' EXIT

      export SSL_CERT_FILE="${pkgs.cacert}/etc/ssl/certs/ca-bundle.crt"
      export HOME="$WORK/home"
      mkdir -p "$HOME" "$WORK/packages" "$WORK/fallback"

      echo "== Staging runtime source in $WORK/src" >&2
      cp -r "${runtimeSrc}" "$WORK/src"
      chmod -R u+w "$WORK/src"
      cd "$WORK/src"

      sdk_ver="$(${dotnetSdk}/bin/dotnet --version)"
      mv global.json global.json.orig
      jq --arg v "$sdk_ver" '.sdk.version = $v | .tools.dotnet = $v' global.json.orig > global.json
      rm global.json.orig

      python3 - "${pkgs.bash}/bin/bash" <<'PY'
import os, sys

bash_path = sys.argv[1]
for dirpath, _, filenames in os.walk("."):
    for fn in filenames:
        if not fn.endswith(".sh"):
            continue
        p = os.path.join(dirpath, fn)
        if os.path.islink(p):
            continue
        try:
            with open(p, "rb") as f:
                data = f.read()
        except OSError:
            continue
        if data.startswith(b"#!/usr/bin/env bash"):
            data = (f"#!{bash_path}").encode() + data[len(b"#!/usr/bin/env bash"):]
        elif data.startswith(b"#!/bin/bash"):
            data = (f"#!{bash_path}").encode() + data[len(b"#!/bin/bash"):]
        else:
            continue
        with open(p, "wb") as f:
            f.write(data)
PY

      # Link SDK-bundled packages into fallback so restore omits them from runtime-deps.json.
      for pkg_root in ${lib.escapeShellArgs sdkPackagesPaths}; do
        if [ -d "$pkg_root/share/nuget/packages" ]; then
          for ver_dir in "$pkg_root"/share/nuget/packages/*/*; do
            [ -d "$ver_dir" ] || continue
            id_dir="$(basename "$(dirname "$ver_dir")")"
            mkdir -p "$WORK/fallback/$id_dir"
            ln -sfn "$ver_dir" "$WORK/fallback/$id_dir/$(basename "$ver_dir")"
          done
        fi
      done

      export DOTNET_INSTALL_DIR="${dotnetSdk.unwrapped}/share/dotnet"
      export DOTNET_ROOT="${dotnetSdk.unwrapped}/share/dotnet"
      export DOTNET_HOST_PATH="${dotnetSdk.unwrapped}/share/dotnet/dotnet"
      export NetCoreSdkRoot="${dotnetSdk.unwrapped}/share/dotnet/sdk/$sdk_ver"
      export NUGET_PACKAGES="$WORK/packages/"
      export NUGET_FALLBACK_PACKAGES="$WORK/fallback/"
      export DEVKITPRO="${devkit}/opt/devkitpro"
      export ROOTFS_DIR="$DEVKITPRO"
      export PATH="$DOTNET_INSTALL_DIR:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
      export DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1
      export DOTNET_CLI_TELEMETRY_OPTOUT=1
      export DOTNET_NOLOGO=1
      export DisableNativeToolsetInstalls=1
      export TreatWarningsAsErrors=false

      echo "== Running ./build.sh --restore for clr+libs (horiz arm64)" >&2
      ./build.sh \
        -s clr+libs \
        -os horiz \
        -arch arm64 \
        -c "${config}" \
        -cross \
        --restore \
        /p:ContinuousIntegrationBuild=true \
        /p:NuGetAudit=false \
        /p:TreatWarningsAsErrors=false \
        /p:EnableSourceLink=false \
        /p:EnableSourceControlManagerQueries=false \
        /p:DeterministicSourcePaths=false

      echo "== Resolving feed base URLs and hashing restored .nupkg files" >&2
      python3 - "$WORK/src/NuGet.config" "$WORK/packages" "$OUT_FILE" <<'PY'
import base64
import hashlib
import json
import os
import sys
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET

nuget_cfg, pkgs_dir, out_file = sys.argv[1:4]

# 1. Read enabled packageSources from NuGet.config and fetch PackageBaseAddress/3.0.0 once per feed.
tree = ET.parse(nuget_cfg)
root = tree.getroot()
feed_urls = []
for add in root.findall("./packageSources/add"):
    val = add.attrib.get("value", "").strip()
    if val.startswith("http://") or val.startswith("https://"):
        feed_urls.append(val)
if "https://api.nuget.org/v3/index.json" not in feed_urls:
    feed_urls.append("https://api.nuget.org/v3/index.json")

base_addresses = {}
for idx_url in feed_urls:
    req = urllib.request.Request(idx_url, headers={"Accept": "application/json", "User-Agent": "yatsu-fetch-deps/1.0"})
    with urllib.request.urlopen(req, timeout=30) as resp:
        idx = json.loads(resp.read().decode("utf-8"))
    for res in idx.get("resources", []):
        if res.get("@type") == "PackageBaseAddress/3.0.0":
            base = res["@id"]
            if not base.endswith("/"):
                base += "/"
            base_addresses[idx_url] = base
            break

def sha256_sri_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return "sha256-" + base64.b64encode(h.digest()).decode("ascii")

def read_nuspec_id_version(ver_dir: str):
    nuspecs = [fn for fn in os.listdir(ver_dir) if fn.endswith(".nuspec")]
    if not nuspecs:
        return None, None
    ns_tree = ET.parse(os.path.join(ver_dir, nuspecs[0]))
    ns_root = ns_tree.getroot()
    meta = None
    for child in ns_root:
        if child.tag.endswith("metadata"):
            meta = child
            break
    if meta is None:
        return None, None
    pid = ver = None
    for el in meta:
        if el.tag.endswith("id") and el.text:
            pid = el.text.strip()
        elif el.tag.endswith("version") and el.text:
            ver = el.text.strip()
    return pid, ver

entries = {}

for lower_id in sorted(os.listdir(pkgs_dir)):
    id_dir = os.path.join(pkgs_dir, lower_id)
    if not os.path.isdir(id_dir):
        continue
    for lower_ver in sorted(os.listdir(id_dir)):
        ver_dir = os.path.join(id_dir, lower_ver)
        if not os.path.isdir(ver_dir):
            continue
        meta_path = os.path.join(ver_dir, ".nupkg.metadata")
        nupkg_path = os.path.join(ver_dir, f"{lower_id}.{lower_ver}.nupkg")
        if not os.path.isfile(meta_path) or not os.path.isfile(nupkg_path):
            continue
        with open(meta_path, "r", encoding="utf-8") as f:
            meta = json.load(f)
        used_source = meta.get("source", "")
        if not used_source or os.path.isdir(used_source):
            continue
        pid, _ = read_nuspec_id_version(ver_dir)
        if not pid:
            pid = lower_id

        base = base_addresses.get(used_source)
        if not base:
            req = urllib.request.Request(used_source, headers={"Accept": "application/json"})
            with urllib.request.urlopen(req, timeout=30) as resp:
                idx = json.loads(resp.read().decode("utf-8"))
            for res in idx.get("resources", []):
                if res.get("@type") == "PackageBaseAddress/3.0.0":
                    base = res["@id"]
                    if not base.endswith("/"):
                        base += "/"
                    base_addresses[used_source] = base
                    break
        assert base, f"Could not find PackageBaseAddress/3.0.0 for {used_source}"

        url = f"{base}{lower_id}/{lower_ver}/{lower_id}.{lower_ver}.nupkg"
        entry = {
            "pname": pid,
            "version": lower_ver,
            "hash": sha256_sri_file(nupkg_path),
        }
        if used_source != "https://api.nuget.org/v3/index.json":
            entry["url"] = url
        entries[(lower_id, lower_ver)] = (entry, base, used_source)

# Also fetch matching sibling Linux host RID packages (linux-arm64 <-> linux-x64)
# so runtime-deps.json works on both aarch64-linux and x86_64-linux hosts.
import subprocess
sibling_additions = {}
for (lower_id, lower_ver), (entry, base, used_source) in list(entries.items()):
    if "linux-arm64" in lower_id:
        other_lower = lower_id.replace("linux-arm64", "linux-x64")
        other_pname = entry["pname"].replace("linux-arm64", "linux-x64").replace("Linux-arm64", "Linux-x64")
    elif "linux-x64" in lower_id:
        other_lower = lower_id.replace("linux-x64", "linux-arm64")
        other_pname = entry["pname"].replace("linux-x64", "linux-arm64").replace("Linux-x64", "Linux-arm64")
    else:
        continue
    if (other_lower, lower_ver) in entries or (other_lower, lower_ver) in sibling_additions:
        continue
    other_url = f"{base}{other_lower}/{lower_ver}/{other_lower}.{lower_ver}.nupkg"
    tmp_pkg = os.path.join(os.path.dirname(pkgs_dir), f"sib-{other_lower}-{lower_ver}.nupkg")
    proc = subprocess.run(
        [
            "curl", "-sSL", "--retry", "5", "--retry-delay", "2",
            "--speed-limit", "10240", "--speed-time", "30",
            "-w", "%{http_code}", "-o", tmp_pkg, other_url,
        ],
        capture_output=True,
        text=True,
    )
    code = proc.stdout.strip()
    if proc.returncode == 0 and code == "200" and os.path.isfile(tmp_pkg):
        sib = {
            "pname": other_pname,
            "version": lower_ver,
            "hash": sha256_sri_file(tmp_pkg),
        }
        os.unlink(tmp_pkg)
        if used_source != "https://api.nuget.org/v3/index.json":
            sib["url"] = other_url
        sibling_additions[(other_lower, lower_ver)] = sib
        print(f"  + added sibling host RID package {other_pname} {lower_ver}", file=sys.stderr)
    else:
        if os.path.exists(tmp_pkg):
            os.unlink(tmp_pkg)
        if code != "404":
            raise RuntimeError(f"Failed to fetch sibling {other_url} (rc={proc.returncode}, http={code}): {proc.stderr}")

final_list = [v[0] for v in entries.values()] + list(sibling_additions.values())
final_list.sort(key=lambda e: (e["pname"].lower(), e["version"].lower()))

os.makedirs(os.path.dirname(out_file), exist_ok=True)
with open(out_file, "w", encoding="utf-8") as f:
    json.dump(final_list, f, indent=2)
    f.write("\n")

print(f"Wrote {len(final_list)} packages to {out_file}", file=sys.stderr)
PY
    '';
  };

  clrRuntimeDrv = pkgs.buildDotnetModule {
    pname = "yatsu-clr-runtime-${variant}";
    version = "10.0-horiz";

    src = runtimeSrc;

    dotnet-sdk = dotnetSdk;
    dotnet-runtime = dotnetRuntime;
    nugetDeps = nugetDrvs;
    linkNugetPackages = true;

    dontDotnetFixup = true;
    dontStrip = true;
    dontFixup = true;
    doCheck = false;

    nativeBuildInputs = [
      pkgs.cmake
      pkgs.file
      pkgs.glibc.bin
      pkgs.gnumake
      pkgs.jq
      pkgs.ninja
      pkgs.pkg-config
      pkgs.python3
      pkgs.which
    ];

    postPatch = ''
      # Drop 475 MiB of unused test sources to keep build tmpfs footprint low.
      rm -rf src/tests

      sdk_ver="$(${dotnetSdk}/bin/dotnet --version)"
      mv global.json global.json.orig
      jq --arg v "$sdk_ver" '.sdk.version = $v | .tools.dotnet = $v' global.json.orig > global.json
      rm global.json.orig

      patchShebangs $(find . -name '*.sh' -type f)
    '';

    configurePhase = ''
      runHook preConfigure

      mkdir -p "$out/.work/src"
      cp -a . "$out/.work/src/"
      find . -mindepth 1 -maxdepth 1 -exec rm -rf {} +
      cd "$out/.work/src"

      ${setupRuntimeEnv}
      ./build.sh -s clr+libs ${lib.escapeShellArgs commonBuildArgsBase} --restore

      runHook postConfigure
    '';

    buildPhase = ''
      runHook preBuild

      cd "$out/.work/src"
      ${setupRuntimeEnv}
      ./build.sh -s clr+libs ${lib.escapeShellArgs commonBuildArgsBase} --build

      runHook postBuild
    '';

    installPhase = ''
      runHook preInstall

      cd "$out/.work/src"

      CORE_OUT="$out/artifacts/bin/coreclr/horiz-${variant}.arm64.${config}"
      NAT_OUT="$out/artifacts/bin/native/${tfm}-horiz-${variant}-${config}-arm64"
      FW_OUT="$out/framework"

      mkdir -p \
        "$out/src/coreclr/pal" \
        "$out/src/coreclr/hosts" \
        "$out/src/libraries" \
        "$CORE_OUT/IL" \
        "$NAT_OUT" \
        "$FW_OUT"

      cp -a src/coreclr/pal/inc "$out/src/coreclr/pal/"
      cp -a src/coreclr/hosts/inc "$out/src/coreclr/hosts/"
      cp src/libraries/NetCoreAppLibrary.props "$out/src/libraries/"

      cp "artifacts/bin/coreclr/horiz.arm64.${config}/libcoreclr_static.a" "$CORE_OUT/"
      cp "artifacts/bin/coreclr/horiz.arm64.${config}/IL/System.Private.CoreLib.dll" "$CORE_OUT/IL/"

      cp "artifacts/bin/native/${tfm}-horiz-${config}-arm64"/*.a "$NAT_OUT/"
      if [ ! -f "$NAT_OUT/libminipal.a" ]; then
        MINIPAL="$(find artifacts -name libminipal.a -print -quit)"
        test -n "$MINIPAL"
        cp "$MINIPAL" "$NAT_OUT/libminipal.a"
      fi

      python3 - "src/libraries/NetCoreAppLibrary.props" "artifacts/bin/runtime/${tfm}-horiz-${config}-arm64" "$FW_OUT" <<'PY'
import shutil, sys, xml.etree.ElementTree as ET
from pathlib import Path

props_path, src_dir, dst_dir = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
root = ET.parse(props_path).getroot()
props = {}
for pg in root.findall("PropertyGroup"):
    for el in pg:
        raw = el.text or ""
        for k, v in props.items():
            raw = raw.replace(f"$({k})", ";".join(v))
        props[el.tag] = [x.strip() for x in raw.replace("\n", ";").split(";") if x.strip()]

for name in props["NetCoreAppLibrary"]:
    if name == "System.Private.CoreLib":
        continue
    shutil.copy2(src_dir / f"{name}.dll", dst_dir / f"{name}.dll")
PY
      # Always pair Release CoreCLR with horiz.arm64.Release/IL/System.Private.CoreLib.dll.
      cp -f "$CORE_OUT/IL/System.Private.CoreLib.dll" "$FW_OUT/System.Private.CoreLib.dll"

      cd "$NIX_BUILD_TOP"
      rm -rf "$out/.work"

      runHook postInstall
    '';

    passthru = {
      fetch-deps = fetchClrRuntimeDeps;
    };

    meta = {
      description = ".NET 10 CoreCLR + BCL runtime for Horizon OS (${variant})";
      platforms = [
        "aarch64-linux"
        "x86_64-linux"
      ];
    };
  };
in
clrRuntimeDrv
