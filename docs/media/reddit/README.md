# Reddit / social images

Generated from real device screenshots in `docs/media/apps/`. Regenerate with
`tools/` — see the recipe below.

| File | Size | Use |
|---|---|---|
| `01_hero_row.png` | 1418×552 | Post image (landscape, shows in feed without cropping). Home, Control Center, Now Playing, Vinyl |
| `02_spotlight_2x2.png` | 1374×2014 | High-res 2×2 for the post body, old Reddit or a comment. Home, Control Center, Widgets, Now Playing |
| `03_gallery_six.png` | 1076×1054 | Six-up for a comment: Library, keyboard, gestures, Files, Books, Sound |

Other assets that work well on Reddit:

- `docs/media/byos_intro.gif` (1.5 MB) — the boot animation, for a comment.
- `docs/media/byos_bootanimation.mp4` — as a Reddit video post.

Layout: 36 px padding, 22 px gaps, `#0D0D11` background, 16 px rounded corners,
tiles at native 320×480 (hero/gallery) or 2× (spotlight).

## Recipe

```python
# tiles: 320×480 PNGs from docs/media/apps/**
# grid: 4 across × 1 (hero), 2 across × 2 at 2× (spotlight), 3 across × 2 (gallery)
# scale with LANCZOS, round the corners with a mask, paste on #0D0D11
```
