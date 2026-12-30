# yatsu 八

![yatsu+everest running on Nintendo Switch 2](assets/yatsu+everest_on_switch2.jpg)

yatsu is a modular .NET CoreCLR host with a build-time plugin system for running
desktop .NET games as homebrew on Nintendo Switch 1/2.

yatsu is still early in its development.
Code and Toolchain is rough, and may recieve major overhaul.

## Documentation

- [Building](docs/building.md): Nix flake, manual CMake builds, and options
- [Usage](docs/usage.md): `/switch/<app>/` layout, `yatsu.ini`, runtime overrides, and logging
- [Gears](docs/gears.md): Celeste / Everest, on-device installer, and Terraria / tModLoader setups
- [Architecture](docs/architecture.md): host runtime, symbol tables, plugins, gears, and Linux mirror

## Acknowledgement

- devkitPro, `libnx`, `libounce`, and kaiHEN for Nintendo Switch toolchain and platform support.
- [exelix11/mono-nx](https://github.com/exelix11/mono-nx), which inspired this project and enabled my early prototypes. Please check their incredible writeup!
- [pixelomer/Celeste-Switch](https://github.com/pixelomer/Celeste-Switch), a prior work, for stress testing and reference.
- [.NET Runtime](https://github.com/dotnet/runtime) for runtime.
- LLMs were used to assist development of yatsu.

<details> <summary>Plugins</summary>

- [Webleste](https://github.com/MercuryWorkshop/celeste-wasm) for the startup splash screen design and assets.
- [MonoMod](https://github.com/MonoMod/MonoMod), [Everest](https://everestapi.github.io/), and [tModLoader](https://www.tmodloader.net/) for amazing modding API.
- [mesa-switch](https://github.com/danfromtico/mesa-switch), [OunceVK](https://github.com/ouncebrew/ouncevk), and [devkitPro SDL](https://github.com/devkitPro/SDL) for graphics, audio, and input on Switch.
- [FNA](https://fna-xna.github.io/), [FNA3D](https://github.com/FNA-XNA/FNA3D), and [FAudio](https://github.com/FNA-XNA/FAudio).
- [fauxmod](https://github.com/unkgns/fauxmod) wrapping FMOD using [WAMR](https://github.com/wasm-micro-runtime/wasm-micro-runtime), and [FMOD_SDL](https://github.com/flibitijibibo/FMOD_SDL).
</details>

## License

- Launcher, plugins, gears, build system, and tools: MIT.
- Third-party components retain their own licenses.
