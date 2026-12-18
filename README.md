### DOOM Setup (Optional)

To experiment with DOOM compatibility, create a `game/doom/` directory in the project root and place your legally obtained DOOM IWAD file (`DOOM.WAD`) and Chocolate Doom installation there. Keep these files local and **do not commit or redistribute them** with this repository.

```text
root/
└── game/
    └── doom/
        ├── DOOM.WAD
        ├── DOOM.EXE
        └── chocolate-doom files
```

**Credits and Licensing**

- **DOOM** — Created by id Software. DOOM game data and related assets remain subject to their respective copyrights and licenses.
- **Chocolate Doom** — An open-source DOOM source port by Simon Howard and contributors, licensed under the GNU GPL-2.0. [Official repository](https://github.com/chocolate-doom/chocolate-doom).
- **doomgeneric** — A portable Chocolate Doom derivative by Ozkl, licensed under the GNU GPL-2.0 (`third_party/doomgeneric/`, see `third_party/doomgeneric/LICENSE`). Used for DOOM's game logic and WAD runtime; its 3D view renderer (`R_RenderPlayerView`) is redirected to `SoftwareGPU`'s CPU triangle rasterizer. [Official repository](https://github.com/ozkl/doomgeneric).
- **SDL2** — Simple DirectMedia Layer, used for multimedia support where applicable. [Official website and license](https://www.libsdl.org/license.php).

Chocolate Doom and the DOOM game data are separate from this project and are not included or redistributed. This project is an independent software-rendering experiment and is not affiliated with or endorsed by id Software.
