# Muninn on the knob

The knob shows [Muninn](https://muninn.ianquimby.com)'s globe; your phone keeps the words and the
controls. The server side lives in the Muninn repo (`src/lib/device.ts`, `public/beta/knob.js`,
README section "The knob").

## Using it

1. **Once, in Supabase:** run the `device_tokens` block at the end of Muninn's `db/schema.sql`.
2. Open Muninn on the knob. It shows a six-letter code.
3. On the phone: Muninn → Taste → **Knob**, type the code, then tap Pair. The knob buzzes and
   draws your globe.
4. With Muninn open on the phone, a **Globe on knob** chip appears. While it is on, the phone
   stops drawing the globe and gives the screen to search, results and your places.

| On the knob | What happens |
|---|---|
| Turn | Zoom (0.35 of a zoom level per click) |
| Drag | Move the globe |
| Tap a coin | Zoom into that cluster |
| Tap a single pin | Shows its name and opens the place on the phone |
| Hold | Back to the launcher |

| On the phone | What the knob does |
|---|---|
| Search a town | Flies there |
| Open a place | Flies to its pin and rings it |
| Save or remove a place | Redraws its pins |

The phone's searches run around the knob's centre (the sight), the same way they do around the
centre of the phone's own globe.

To unpair, use **unlink** under Taste → Knob. The knob goes back to showing a code.

## How it is built

| File | What |
|---|---|
| `app_muninn.c` | The app: pairing screen, NVS token (`muninn`/`token`), render, network and sender tasks |
| `globe.c`, `globe.h` | The globe renderer, plain C (orthographic, RGB565, 360x360). No LVGL in it, so it also builds on a desktop |
| `world_data.c` | Generated: Natural Earth land and lakes at 1:110m and 1:50m, plus the city lights |
| `tools/bake_world.py` | Regenerates `world_data.c` |
| `tools/preview.c` | Renders sample views to images on a desktop |
| `Kconfig` | `MUNINN_URL`, the server (default `https://muninn.ianquimby.com`) |

- **The globe follows the phone's map code layer by layer** (Muninn `public/beta/beta.js`), with its
  colours and opacities: the phone's engraved ring (`drawRim`) fixed on the screen's edge, its two
  scales turning with the zoom; the engraved sea; country tints from Muninn's own `world.geo.json`
  with coast ink and borders; relief from the same Terrarium elevation tiles; the day's clouds,
  loaded once at boot and stippled like the phone's (`GL_DRAW`/`GL_SHADOW`); the graticule with
  named lines; fifteen night bands and city lamps (once SNTP has set the clock); the limb tone,
  paper grain, and coins like the app's. Past zoom 6.5 the tints fade and Natural Earth 1:50m land
  carries on. The zoom numbers are MapLibre's, so the knob and the phone agree. While moving,
  frames skip relief, grain and the clouds' shadow.
- **Tuned for a 360 px screen, not copied pixel for pixel.** The phone draws at three device
  pixels to the CSS pixel; the knob has one. So coast and border ink joins edges shorter than
  1.8 px and leaves islands under 3 px uninked (edge by edge, the joints double-blend into a
  dark cord), each shared border is inked once (`dup` bits from the bake), the borders' sketched
  twin only shows from zoom 3.5 as a faint hairline, the grain is lighter, the cloud dots sit on
  staggered rows at a 3.2 px pitch, and the clouds' shadow is thrown half as far.
- **Not on the knob yet:** the lettering on the named lines, streets.
- **Past about zoom 9 the knob has only coastlines and pins.** Streets would need vector tiles;
  that's a later step.
- **Pins are Muninn's open-data display points** (`place_display`), never Google coordinates,
  and they are kept in RAM only, never in flash.
- **Live link:** a server-sent-events stream from `/api/link/stream`, read one byte at a time
  (`esp_http_client_read` waits to fill its buffer). A 40 s read timeout against a 25 s server
  heartbeat notices a dead link. Every push to Muninn's `main` restarts the server; the knob
  reconnects with backoff.
- **Input:** uses `KNOB_NEEDS_DRAG` (continuous drag instead of swipes).

## Preview on a desktop

```sh
cd components/app_muninn
cc -O2 -I. tools/preview.c globe.c world_data.c font_data.c -lm -o /tmp/globe_preview
mkdir -p /tmp/out && /tmp/globe_preview /tmp/out data/relief.bin    # writes .ppm images of sample views
```

On a desktop a frame takes 0.3 to 2 ms. On the S3 expect something like 30 to 100 times that.
Measure on the device; the planet view (night shading on every pixel) is the slowest.

## Regenerate the baked data

- `world_data.c`: `tools/bake_world.py` (below)
- `font_data.c`: `python3 tools/bake_font.py /usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf > font_data.c`
- `data/relief.bin`: download the 256 zoom-4 Terrarium tiles
  (`https://s3.amazonaws.com/elevation-tiles-prod/terrarium/4/{x}/{y}.png`, saved as `{x}_{y}.png`),
  then `python3 tools/bake_relief.py <dir> data/relief.bin`

### Map data

```sh
mkdir /tmp/ne && cd /tmp/ne
for f in 110m_land 50m_land 110m_lakes 50m_lakes; do
  curl -sSfO https://raw.githubusercontent.com/nvkelso/natural-earth-vector/master/geojson/ne_$f.geojson
done
cd -
python3 tools/bake_world.py /tmp/ne path/to/Muninn/public/beta/cities.json > world_data.c
```

## Check on the real knob

- [ ] The pairing code shows, and pairing from the phone works.
- [ ] Frame time at the planet view and while zooming (log it if it feels slow).
- [ ] Turning clockwise zooms in. If not, flip the sign in `input()`.
- [ ] Dragging moves the globe with the finger.
- [ ] The stream survives a Muninn deploy (the knob reconnects within about a minute).
