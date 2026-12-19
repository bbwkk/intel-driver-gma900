# bbwk branding assets

The logo (`bbwk-logo-dark.svg`) and its light-theme variant
(`bbwk-logo-light.svg`, text recoloured to `#0F172A`) are the source of
truth.  All raster and Windows assets are generated from the dark SVG:

| file | purpose |
|---|---|
| `bbwk.ico` | 16/24/32/48/256 px RGBA icon: logo on a dark rounded plaque `#0B1020` — used by `gma900-diag.exe`, the NSIS installer and the uninstaller icon |
| `social-preview.png` | 1280×640 GitHub Social Preview card |
| `installer-sidebar.bmp` | 164×314 24-bit NSIS welcome/finish bitmap |
| `installer-header.bmp` | 150×57 24-bit NSIS header bitmap |
| `aero-v020.png` | live screenshot of the Windows 7 Aero desktop driven by this driver (v0.2.0) |

Regenerate the raster assets (pure Python + Pillow, no external SVG
renderer — the logo paths are flattened and scanline-filled by the script):

```sh
python3 scripts/gen_assets.py
```

`bbwk-logo-dark.svg` / `bbwk-logo-light.svg` are copied verbatim from the
original brand SVG (only the light variant recolours `#FFFFFF` → `#0F172A`).
