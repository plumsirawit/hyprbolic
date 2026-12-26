# hyprbolic

`hyprbolic` is a workspace overview plugin for [Hyprland](https://hyprland.org). It's based on `hyprexpo`, but instead of a flat grid, the workspaces are tiles in the hyperbolic plane, shown in the Poincaré disk.

![Zooming out of a workspace, dragging the plane around and going to other workspaces](assets/demo.webp)

- Zooms seamlessly out of the current workspace, and into the selected one
- Infinitely many tiles: every tile of the plane is a place for a workspace, and it's created when you go there
- Drag the plane around to look at the other workspaces
- Works with the mouse, keyboard, touch and trackpad gestures

Requires Hyprland 0.57 with a Lua config (developed for 0.57.2).

## Installing

### With hyprpm

This is the recommended way. `hyprpm` builds the plugin for the Hyprland version you are running. Some distributions, e.g. Arch, have it in a separate package.

```sh
hyprpm update
hyprpm add https://github.com/plumsirawit/hyprbolic
hyprpm enable hyprbolic
hyprpm reload
```

To load it whenever Hyprland starts, add this to `~/.config/hypr/hyprland.lua`:

```lua
hl.on("hyprland.start", function()
    hl.exec_cmd("hyprpm reload")
end)
```

After updating Hyprland, run `hyprpm update` to rebuild it.

### Manually

You need a C++23 compiler, `make`, `pkg-config` and the headers of Hyprland and its dependencies, including Lua.

```sh
git clone https://github.com/plumsirawit/hyprbolic
cd hyprbolic
make
```

Then load it in `~/.config/hypr/hyprland.lua`. The path has to be absolute.

```lua
hl.plugin.load("/path/to/hyprbolic/hyprbolic.so")
```

Plugins have to be built for the exact Hyprland version you are running, so run `make clean && make` after every update.

### Setting it up

Either way, add this to `~/.config/hypr/hyprland.lua` (after `hl.plugin.load`, if you use that):

```lua
if hl.plugin.hyprbolic then
    hl.config({
        plugin = {
            hyprbolic = {
                columns = 3,
                gap_size = 5,
            },
        },
    })

    hl.bind("SUPER + G", function() hl.plugin.hyprbolic.bolic("toggle") end)
    hl.plugin.hyprbolic.gesture({ fingers = 4, direction = "up" })
end
```

The `if` is needed because the config is read once before the plugin is there. It's read again after the plugin was loaded.

## Controls

| input | action |
| --- | --- |
| click, tap | go to the workspace |
| drag | move the plane |
| arrow keys | move to the next tile |
| Enter | go to the selected workspace |
| Escape | close the overview |

## Where workspaces are

The overview opens around the current workspace. The workspaces 1 to 9 start in a 3x3 grid (see `columns`), with 5 at the center of the plane. All others get the free tile that's the closest to it.

Tiles without a workspace show an empty desktop. Looking at them doesn't create anything, only going there does: on a tile of the grid that's its workspace, everywhere else it's the first free number after the grid. As usual in Hyprland, a workspace without windows disappears when you leave it.

Workspaces stay on their tile until the plugin is unloaded. Every monitor has its own plane.

## Config

All of these are in `plugin.hyprbolic`.

| property | type | description | default |
| --- | --- | --- | --- |
| `columns` | number | size of the grid that the first workspaces start in: with `3`, that's 1 to 9 (1 - 9) | `3` |
| `gap_size` | number | gap between the workspaces | `5` |
| `border_size` | number | border of the active and hovered workspace | `3` |
| `rounding` | number | corner rounding of the workspaces | `8` |
| `disk_size` | float | diameter of the disk, relative to the shorter side of the monitor. Can be larger than 1 | `0.96` |
| `bg_col` | color | background and gaps | `0xFF111111` |
| `empty_opacity` | float | opacity of the tiles without a workspace | `0.5` |
| `empty_col` | color | their outline | `0x667F8FA6` |
| `active_col` | color | border of the active workspace | `0xFF7F8FA6` |
| `hover_col` | color | border of the hovered or selected workspace | `0xFF33CCFF` |
| `gesture_distance` | number | how far to swipe to open it completely | `200` |

The animation is the one of `windowsMove`.

## Functions

`hl.plugin.hyprbolic.bolic(action)`

| action | description |
| --- | --- |
| `toggle` | opens or closes the overview (default) |
| `select` | goes to the selected or hovered workspace |
| `on`, `open`, `enable` | opens the overview |
| `off`, `close`, `disable` | closes the overview |

`hl.plugin.hyprbolic.gesture({ fingers, direction, mods, scale })`

Opens and closes the overview with a trackpad gesture. `mods` and `scale` are optional.

## How it works

A square grid with four tiles per corner doesn't fit in the hyperbolic plane, there is too much space. Here, six tiles meet at every corner. That's why the rows of the grid drift apart, with more tiles in between, and why the plane turns when you drag it in a circle.

Layers on the overlay level (e.g. programs that draw their own cursor) aren't a part of a workspace, they stay on top of the overview.

- `Hyperbolic.hpp`: the math. Points are on the hyperboloid, so that moving around is multiplying with a 3x3 matrix.
- `Layout.hpp`: remembers which tile belongs to which workspace.
- `Shaders.hpp`: for every pixel, finds the point in the plane it shows, and where that is on the tile. The empty tiles are a single draw call, no matter how many there are.
- `DiskRenderer.cpp`: runs the shaders.
- `overview.cpp`: workspaces, input and animations.

`make test` tests the math.

## Credits

- [hyprexpo](https://github.com/hyprwm/hyprland-plugins), which this plugin was forked from.
- I proposed this idea, where some of my friends supported to turn it into a real plugin.
- [Icy](https://github.com/MasterIceZ) helped me by creating the [poincare-disk](https://github.com/MasterIceZ/poincare-disk) shader demo that this started with, used with permission. Thanks to Icy!
- [Claude Code (Opus 5.6)](https://github.com/claude) did the main implementation starting from our small demo. Thanks to Claude!

## License

BSD 3-Clause, see [LICENSE](LICENSE).
