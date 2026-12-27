# Gears

See [usage.md](usage.md) for general layout, `yatsu.ini` options,
runtime overrides, and logging.

## Celeste and Everest (`gears/everest/`, `gears/everest-installer/`)

```text
/switch/everest/
├── yatsu+everest.nro            # game launcher NRO
├── yatsu+everest-installer.nro  # on-device installer NRO
├── yatsu.ini                    # optional overrides (everest.ini is embedded)
├── fmod203st.faux.aot           # user-supplied fauxmod guest module
└── game/                        # Celeste + Everest files (Celeste.dll, Content/, Mods/, Saves/)
```

`yatsu+everest.nro` embeds `gears/everest/everest.ini` in `/romfs/yatsu.ini`,
with default `entry = game/Celeste.dll`.
Place a `yatsu.ini` next to the NRO when overriding settings;
for example `[env] FAUXMOD_MODULE = ...` if using a different fauxmod module.

### On-device Everest installer

Place `yatsu+everest-installer.nro` beside `yatsu+everest.nro` and copy a
vanilla PC Celeste directory to `game/`, then launch
`yatsu+everest-installer.nro` to install or update Everest on-device.

The installer embeds its own runtime and Everest payload,
writes logs to `installer-stdout.log` and `installer-stderr.log`.
It waits for a button press on the splash screen when finished.

## Terraria and tModLoader (`gears/T/`, unsupported)

`gears/T/` builds `yatsu+T.nro`. We are still deciding how to approach this,
since MonoMod and tModLoader require build-time patching and no standalone builder exists yet.
Therefore, this is a work in progress and unsupported.

Unlike `yatsu+everest.nro`, `yatsu+T.nro` does not embed a `yatsu.ini`;
copy `gears/T/terraria.ini` or `gears/T/tModLoader.ini` to `/switch/<distro>/yatsu.ini`
and place the PC game files (including `Libraries/` and `Content/`) under
`/switch/<distro>/game/`.
