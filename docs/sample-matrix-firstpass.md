# Sample matrix — first pass (anonymous, read-only)

Read-only survey of 21 anonymous samples, 2027-01-02. Rows are the 21 data
lines of `/tmp/art-samples.tsv`, called **MATRIX-01..MATRIX-21** in file order.
The TSV's own row IDs are not used in this report; only byte sizes are carried
over. No source, git, X55, commercial game file, or persistent save was
modified; every run used a fresh save directory under
`/tmp/art-survey/MATRIX-xx/…`. No commercial names, directories, script text or
dialogue text are recorded here. No adult content was inspected; no visual or
manual verification was attempted. Raw capture logs were used only long enough
to extract the technical fields below and were then deleted.

Build: `/home/2003singer/artemis-portable-build/artc` (WSL x86-64, headless
host, no GL). Worktree: `_wt-artemis-portable`.

## Method and definitions

- **Pack resolution.** The TSV target was used when it was a PF2/PF6/PF8 pack.
  MATRIX-12's target is a non-PF `EVB` file sharing a directory with a PF8
  pack; that sibling PF8 pack was used for its boot test. MATRIX-13's directory
  contains only the `EVB` file, so nothing was bootable.
- **Inventory.** `artc list` was run on the base pack **and on every sibling
  patch volume** (auto key for PF8; PF6 is clear-text), and normalized names
  were unioned. Base-only listing under-reports boot scripts: e.g.
  `system/first.iet` can live only in a volume. `Entries` below is
  base-pack entries / unique normalized union entries.
- **Boot passes.** Each sample got an unpaced run and a paced run:
  `ARTC_RESOURCE_TRACE=1 artc drive <pack> --os windows --frames 1200
  --journey title --save-dir /tmp/art-survey/MATRIX-xx/save…`. The paced run
  adds `ARTC_FRAME_SLEEP_MS=16` (~19–24 s per sample; MATRIX-18 took ~71 s) so
  the engine's wall-clock timers advance like a real host. The tables below
  use the **paced** run unless stated otherwise; the unpaced pass takes
  0.2–0.7 s and differs only in non-fatal video retry counts.
- **`cw`** = `drive: click-wait engaged` count from the paced run. **`title
  assets`** = distinct resource names containing `title` loaded in the paced
  run, excluding `.lua` (MATRIX-18's count is inflated by its `title.iet`
  loop). **Non-font prints** = `print: layer=<id>` lines whose id is not
  `basefont.*`; these are text-layer writes, not proof of story progression.
  **`lyevent`** = first-occurrence `tag[trace]: lyevent …` entries. **`emote`**
  = `emote: create <id>` lines. **`main`** = `asb: load system/script.asb
  label=main` observed.
- **Formats.** First three bytes: `pf8`, `pf6`, `pf2` (only PF8/PF6 occur), or
  `EVB` (`45 56 42`, non-PF). Volume bytes are the sum of sibling `.NNN`
  files. The engine's patch-volume scan is `.000`–`.063`; volumes above that
  are inventoried here but are not auto-loaded.
- **Error shorthand.** `video` = non-fatal video container open/decode error;
  `UNIMPL` = WARN `UNIMPLEMENTED: e.restoreFontCache`; `include` = WARN
  include-not-found; `headless capture` = WARN `savess`/`takess` (no GL
  snapshot); `boot-limit` = `engine: boot step limit reached`; `Lua event` =
  Lua nil-global error in an event handler. `E`/`W` are paced-run ERROR/WARN
  counts. All runs except MATRIX-13 returned rc 0.
- **Supplemental targeted runs** (separate from the uniform 1200-frame pass):
  MATRIX-05 with center plus `805,328` taps; MATRIX-03 with a 3000-frame
  attempt at its title button. Details are under "Reference crosswalk".

## Master matrix

| ID | Size (B) | PFS gen | Volumes: count (indices; bytes) | Stage | system/first.iet | Boot / title / story markers | Errors | Feature guess (technical artifacts only) |
|---|---:|---|---|---|---|---|---|---|
| MATRIX-01 | 1,551,386,534 | PF8 | 2 (.000–.001; 0.55 GB) | 1280×720 | yes — vol.000 boot anchor | boot; main n/a; title 32 assets; cw 6; story 0 | 1E video/0W | legacy IET+ASB macro; boots from .000; 32-layer UI |
| MATRIX-02 | 945,991,916 | PF8 (+PF6 vol) | 3 (.000, .040 PF6, .041; 1.25 GB) | 1280×720 | yes — base (jump label game_start) | boot; exit tag; title 0 assets; cw 0; main ✗; story 0 | 0E/0W | mixed PF8/PF6 chain; 13 pack fonts; exit tag during boot |
| MATRIX-03 | 1,896,424,690 | PF8 | 3 (.000–.002; 4.73 GB) | 1920×1080 | yes — base, label title | boot; main ✓; title 19 assets; cw 15; story 0 | 0E/1W UNIMPL | high-res 1080p; largest pack; main; story-capable (prior) |
| MATRIX-04 | 1,409,676,961 | PF8 (+PF6 vol) | 6 (.000–.003, .500, .721 PF6; 7.00 GB) | 1920×1080 | yes — base, label title | boot; main ✓; title 27 assets; cw 15; nonfont prints 15; story 0 | 0E/0W | 1080p; 6 vols incl .500/.721 (> .063); 15 print layers |
| MATRIX-05 | 44,845,515 | PF8 | 2 (.000–.001; 0.76 GB) | 1024×768 | yes — base, label title | boot; main ✓; title 9 assets; cw 19; story 0 (supp 10) | 0E/0W | compact 4:3 baseline; story reached with targeted tap (supp) |
| MATRIX-06 | 674,312,716 | PF8 | 0 | 1024×768 | yes — base, label title | boot; main ✓; title 8 assets; cw 9; story 0 | 2E video/0W | single volume; title UI; non-fatal video errors |
| MATRIX-07 | 1,664,851,019 | PF8 | 3 (.000–.002; 2.98 GB) | 1280×720 | yes — base, label title | boot; main ✓; title 8 assets; cw 23; emote ✓; nonfont prints 9; story 0 | 4E video/2W include+UNIMPL | E-mote PSB×60 + create; message-layer init; video/include errors |
| MATRIX-08 | 979,852,180 | PF8 | 4 (.000–.001, .050–.051; 5.82 GB) | 1280×720 | yes — base, label title | boot; main ✓; title 8 assets; cw 21; emote ✓; story 0 | 2E video/1W UNIMPL | E-mote PSB×78 + create; system.ini overridden from vol.050 |
| MATRIX-09 | 618,193,525 | PF8 | 7 (.000–.002, .011–.012, .098–.099; 2.27 GB) | 1024×768 | yes — vol.012 boot anchor | boot; main n/a; title 36 assets; cw 7; story 0 | 0E/3W headless capture | legacy IET; 7 vols incl .098/.099; first.iet from vol.012 |
| MATRIX-10 | 103,958,555 | PF8 | 4 (.000–.003; 1.74 GB) | 1280×720 | yes — base, label title | boot; main ✓; title 10 assets; cw 20; story 0 | 0E/0W | 4 vols; main; title UI; single loaded font |
| MATRIX-11 | 597,610,124 | PF8 | 1 (.000; 0.94 GB) | 1280×720 | yes — base, label title | boot; main ✓; title 14 assets; cw 18; story 0 | 0E/0W | 1 vol; main; title UI |
| MATRIX-12 | 17,632,952 | EVB target; sibling PF8 | 1 (.000; 0.94 GB) on sibling | 1280×720 | yes — base, label title | boot; main ✓; title 14 assets; cw 18; story 0 | 0E/0W | EVB target rejected; sibling pack = MATRIX-11 family |
| MATRIX-13 | 17,667,134 | EVB only | 0 | n/a | n/a (EVB) | n/a — artc list rc 1; drive rc 1 | pack reject (rc 1) | EVB `.pfs` only; artc rejects (no PF pack) |
| MATRIX-14 | 1,725,210,303 | PF8 | 0 | 1280×720 | yes — base, label title | boot; main ✓; title 14 assets; cw 13; story 0 | 0E/0W | single volume; main; title UI; 7,074 entries |
| MATRIX-15 | 750,512,325 | PF8 | 2 (.000, .040; 1.48 GB) | 1920×1080 | yes — base (jump label game_start) | boot; exit tag; title 0 assets; cw 0; main ✗; emote ✓; nonfont prints 4; story 0 | 0E/1W UNIMPL | 1080p; PSB×16 + create; exit tag before title; UNIMPL |
| MATRIX-16 | 1,664,851,019 | PF8 | 3 (.000–.002; 2.98 GB) | 1280×720 | yes — base, label title | boot; main ✓; title 8 assets; cw 23; emote ✓; nonfont prints 9; story 0 | 2E video/2W include+UNIMPL | duplicate pack of MATRIX-07; E-mote; video errors |
| MATRIX-17 | 979,852,180 | PF8 | 4 (.000–.001, .050–.051; 5.82 GB) | 1280×720 | yes — base, label title | boot; main ✓; title 8 assets; cw 21; emote ✓; story 0 | 1E video/1W UNIMPL | duplicate pack of MATRIX-08; E-mote; vol.050 ini |
| MATRIX-18 | 957,543,837 | PF6 | 0 | 1024×768 | yes — base, label skip (33,492×) | boot; title.iet loop; title 33,492 loads; cw 0; main n/a; no story | 2E (Lua event + boot-limit)/0W | PF6 legacy IET; title.iet loop; boot-step limit; Lua nil |
| MATRIX-19 | 42,239,662 | PF8 | 2 (.000–.001; 0.66 GB) | 1280×720 | yes — base (jump label game_start) | boot; main ✗; title 10 assets; cw 10; story 0 | 0E/0W | title/UI built before main; main not reached |
| MATRIX-20 | 40,505,702 | PF8 | 2 (.000–.001; 0.73 GB) | 1280×720 | yes — base (jump label game_start) | boot; main ✗; title 10 assets; cw 10; story 0 | 0E/0W | title/UI built before main; twin of MATRIX-19 |
| MATRIX-21 | 233,184,642 | PF8 | 1 (.000; 0.30 GB) | 1280×720 | yes — base, label title | boot; main ✓; title 9 assets; cw 19; story 0 | 0E/1W UNIMPL | 1 vol; main; title UI; UNIMPL restoreFontCache |

Notes on the master table:

- `story 0` means no non-`basefont` message body print was observed in the
  1200-frame uniform pass. `nonfont prints N` are title/UI/language-init text
  layers (listed below), not story progression. The only story progression
  observed in this survey is the supplemental MATRIX-05 run (`supp 10`).
- `title 0 assets` for MATRIX-02/15 means only `system/ui/title.lua` was
  loaded before the game's own `exit` tag; no title image/UI assets loaded.
- MATRIX-12's size is the EVB target; the booted sibling PF8 pack is
  597,610,124 B (same pack content as MATRIX-11's family).
- Volume indices above `.063` (MATRIX-04 `.500`/`.721`, MATRIX-09
  `.098`/`.099`) are present on disk but outside the engine's current scan
  range. MATRIX-04's `.721` and MATRIX-02's `.040` are PF6; all other volumes
  are PF8.
- MATRIX-08's `system.ini` resolves from `vol.050` (within scan), so it is a
  real patch-volume override, not the base copy.

## Inventory, script-like counts, fonts, startup sources

`Lua/IET/ASB` are union counts. `Fonts` = distinct `.ttf`/`.otf` pack entries
/ font basenames loaded (from `font loaded:` or `font (host, no raster):`).
`pfs:base`/`pfs:vol.NNN` are resource-origin markers from the paced run.

| ID | Entries (base / union) | Lua/IET/ASB | PSB | Fonts (pack / loaded) | Loaded font basenames | Startup sources (first.iet / system.ini / script.asb) |
|---|---|---:|---:|---:|---|---|
| MATRIX-01 | 12,299 / 12,300 | 25/7/1 | 0 | 4 / 1 | yyx.ttf | vol.000 / base / n/a |
| MATRIX-02 | 7,236 / 16,586 | 64/3/3 | 0 | 13 / 4 | notoserifsc-semibold.otf; sourcehanserif-bold.otf; sourcehanserif-light.otf; sourceserifpro-lightitalic.ttf | base / base / base |
| MATRIX-03 | 29,092 / 32,389 | 55/8/3 | 0 | 4 / 3 | genjyuugothic-monospace-bold.ttf; sourcehansans-medium.otf; sourcehanserif-medium.otf | base / base / base |
| MATRIX-04 | 1,823 / 41,572 | 57/8/4 | 0 | 3 / 3 | genjyuugothic-monospace-bold.ttf; sourcehansans-medium.otf; sourcehanserif-medium.otf | base / base / base |
| MATRIX-05 | 267 / 4,147 | 53/8/3 | 0 | 3 / 3 | FOT-KurokaneStd-EB.otf; GenJyuuGothic-Monospace-Bold.ttf; SourceHanSans-Bold.otf | base / base / base |
| MATRIX-06 | 3,020 / 3,020 | 55/2/3 | 0 | 1 / 2 | satsukigendaimincho-m.ttf; sourcehansans-medium.otf | base / base / base |
| MATRIX-07 | 28,413 / 29,139 | 56/2/3 | 60 | 3 / 1 | yyx.ttf | base / base / base |
| MATRIX-08 | 34,758 / 35,917 | 56/2/3 | 78 | 2 / 2 | sourcehansans-bold.otf; sourcehansans-medium.otf | base / **vol.050** / base |
| MATRIX-09 | 1,187 / 9,566 | 25/7/0 | 0 | 2 / 1 | FOT-AnticCezannePro-DB | vol.012 / base / n/a |
| MATRIX-10 | 713 / 11,229 | 53/1/3 | 0 | 1 / 1 | SourceHanSans-Regular.otf | base / base / base |
| MATRIX-11 | 6,084 / 7,071 | 54/2/3 | 0 | 2 / 1 | sourcehansans-medium.otf | base / base / base |
| MATRIX-12 | 6,084 / 7,071 | 54/2/3 | 0 | 2 / 1 | sourcehansans-medium.otf | base / base / base — sibling pack |
| MATRIX-13 | n/a | n/a | n/a | n/a | n/a | — |
| MATRIX-14 | 7,074 / 7,074 | 55/2/3 | 0 | 2 / 1 | sourcehansans-medium.otf | base / base / base |
| MATRIX-15 | 3,123 / 5,241 | 56/7/3 | 16 | 3 / 3 | notosansjp-medium.ttf; notosanssc-medium.ttf; notosanstc-medium.ttf | base / base / base |
| MATRIX-16 | 28,413 / 29,139 | 56/2/3 | 60 | 3 / 1 | yyx.ttf | base / base / base |
| MATRIX-17 | 34,758 / 35,917 | 56/2/3 | 78 | 2 / 2 | sourcehansans-bold.otf; sourcehansans-medium.otf | base / **vol.050** / base |
| MATRIX-18 | 2,936 / 2,879 | 7/24/0 | 0 | 1 / 0 | — | base / base / n/a |
| MATRIX-19 | 240 / 3,134 | 39/1/3 | 0 | 2 / 1 | SourceHanSerif-Bold.otf | base / base / base |
| MATRIX-20 | 219 / 4,232 | 39/1/3 | 0 | 2 / 1 | SourceHanSerif-Bold.otf | base / base / base |
| MATRIX-21 | 2,894 / 3,253 | 55/2/3 | 0 | 2 / 1 | sourcehanserif-bold.otf | base / base / base |

Notes:

- MATRIX-18's base header reports 2,936 entries but the normalized union is
  2,879, i.e. duplicate/case-variant names exist in the PF6 table.
- MATRIX-06 loads `satsukigendaimincho-m.ttf` (fallback name, not present as a
  `.ttf`/`.otf` pack entry) in addition to its one pack font
  `sourcehansans-medium.otf`.
- MATRIX-01/09 have no `script.asb`; their boot scripts are IET (`first.iet`,
  `system/*.iet`, `scenario/macro.*`). MATRIX-18 has 24 `.iet` files and no
  `.asb`. These are the legacy/IET-style group.
- MATRIX-02 has 9 basefont prints (font warm-up for 9 fonts); MATRIX-03 has
  4; MATRIX-05/06/08/17/21 have 1–3; MATRIX-01/09/18/19/20 have none.
- PSB totals in the union: MATRIX-07 60, MATRIX-08 78, MATRIX-15 16; all
  others 0. `emote: create` occurred only in MATRIX-07/08/15/16/17 (id
  `999.1`).

## Boot telemetry (paced 1200-frame run)

| ID | rc | script.asb main | cw | Title assets | Non-font prints | lyevent | emote create | Errors / WARN |
|---|---|---:|---:|---:|---:|---:|---|---|
| MATRIX-01 | 0 | n/a | 6 | 32 | 0 | 69 | — | 1E video / 0W |
| MATRIX-02 | 0 | ✗ | 0 | 0 | 0 | 9 | — | 0E / 0W |
| MATRIX-03 | 0 | ✓ | 15 | 19 | 0 | 139 | — | 0E / 1W UNIMPL |
| MATRIX-04 | 0 | ✓ | 15 | 27 | 15 | 154 | — | 0E / 0W |
| MATRIX-05 | 0 | ✓ | 19 | 9 | 0 | 53 | — | 0E / 0W |
| MATRIX-06 | 0 | ✓ | 9 | 8 | 0 | 59 | — | 2E video / 0W |
| MATRIX-07 | 0 | ✓ | 23 | 8 | 9 | 115 | 999.1 | 4E video / 2W include+UNIMPL |
| MATRIX-08 | 0 | ✓ | 21 | 8 | 0 | 115 | 999.1 | 2E video / 1W UNIMPL |
| MATRIX-09 | 0 | n/a | 7 | 36 | 0 | 81 | — | 0E / 3W headless capture |
| MATRIX-10 | 0 | ✓ | 20 | 10 | 0 | 42 | — | 0E / 0W |
| MATRIX-11 | 0 | ✓ | 18 | 14 | 0 | 122 | — | 0E / 0W |
| MATRIX-12 | 0 | ✓ | 18 | 14 | 0 | 122 | — | 0E / 0W |
| MATRIX-13 | 1 | n/a | n/a | n/a | n/a | n/a | — | pack reject |
| MATRIX-14 | 0 | ✓ | 13 | 14 | 0 | 122 | — | 0E / 0W |
| MATRIX-15 | 0 | ✗ | 0 | 0 | 4 | 9 | 999.1 | 0E / 1W UNIMPL |
| MATRIX-16 | 0 | ✓ | 23 | 8 | 9 | 115 | 999.1 | 2E video / 2W include+UNIMPL |
| MATRIX-17 | 0 | ✓ | 21 | 8 | 0 | 115 | 999.1 | 1E video / 1W UNIMPL |
| MATRIX-18 | 0 | n/a | 0 | 33,492 | 0 | 0 | — | 2E (Lua event + boot-limit) / 0W |
| MATRIX-19 | 0 | ✗ | 10 | 10 | 0 | 15 | — | 0E / 0W |
| MATRIX-20 | 0 | ✗ | 10 | 10 | 0 | 15 | — | 0E / 0W |
| MATRIX-21 | 0 | ✓ | 19 | 9 | 0 | 112 | — | 0E / 1W UNIMPL |

Supplementary error detail (all from paced runs; no raw messages copied):

- **video** (non-fatal; rc stayed 0): MATRIX-01 ×1, 06 ×2, 07 ×4, 08 ×2,
  16 ×2, 17 ×1. Earlier unpaced runs produced 0 for MATRIX-01, 2 for 06,
  2 for 07/08, 1 for 16/17. The attempts are run-dependent; none blocked
  title/UI reach.
- **UNIMPLEMENTED: e.restoreFontCache** (WARN): MATRIX-03, 07, 08, 15, 16,
  17, 21.
- **include not found** (WARN): MATRIX-07, 16.
- **headless capture** (WARN): MATRIX-09 `savess` ×2, `takess` ×1; all are
  expected consequences of a headless host without a GL snapshot.
- **MATRIX-18**: Lua event-handler nil-global error (event
  `initVarScenarioEveryBoot`) plus `engine: boot step limit reached; pausing
  boot`; `system/title.iet` and `system/first.iet` each loaded 33,492 times
  (label `skip`), no layers, no click-wait, rc 0, ~70.8 s.
- **MATRIX-02/15**: no ERROR. Both emit `tag[trace]: exit` during boot and
  `drive: exit requested; stopping` with 0 click-waits. MATRIX-15 additionally
  prints 4 non-font layers (`adv01`, `500.z.bt.tx.1.1/.2.1/.3.1`) and creates
  emote `999.1` before exiting.

## Non-font print layers observed (paced 1200-frame run)

| ID | `print: layer=` names (count >1 shown as ×n) |
|---|---|
| MATRIX-04 | `config02`, `config01`, `adv91`, `adv02`, `adv03`, `sm01`, `float`, `adv01`, `adv92`, `config03`, `adv93`, `500.z.bt.tx.1.1`, `500.z.bt.tx.2.1`, `500.z.bt.tx.3.1`, `1.80.mw.adv_adv` |
| MATRIX-07 | `config01`, `adv91`, `sm01`, `float`, `adv01`, `500.z.bt.tx.1.1`, `500.z.bt.tx.2.1`, `500.z.bt.tx.3.1`, `1.80.mw.adv_adv` |
| MATRIX-15 | `adv01`, `500.z.bt.tx.1.1`, `500.z.bt.tx.2.1`, `500.z.bt.tx.3.1` |
| MATRIX-16 | `config01`, `adv91`, `sm01`, `float`, `adv01`, `500.z.bt.tx.1.1`, `500.z.bt.tx.2.1`, `500.z.bt.tx.3.1`, `1.80.mw.adv_adv` |
| MATRIX-05 (supplemental, not baseline) | `1.80.mw.adv`×6, `1.80.120.1.0.0.2`, `1.80.120.1.0.0.3`, `1.80.120.2.0.0.2`, `1.80.120.2.0.0.3` |

MATRIX-04/07/16/15's non-font prints are title/language/UI initialisation
(boot-time text sets, including a message-layer initial value
`1.80.mw.adv_adv`); no click-driven story advance was observed in the uniform
pass. Only the supplemental MATRIX-05 run produced the repeatedly re-printed
message body `1.80.mw.adv` and choice layers after a registered title click.

## What the logs show

1. **Formats and volumes.** 19 of 21 TSV targets are PF packs: 18 PF8 bases and
   one PF6 base (MATRIX-18). MATRIX-12/13 targets are `EVB`-magic files named
   `.pfs`; artc rejects them (`not a parseable pf8 pack`; drive `cannot open
   pack chain`, rc 1). Sibling patch volumes range from 0 to 7. Sparse indices
   occur (MATRIX-02 `.000/.040/.041`, MATRIX-08 `.000/.001/.050/.051`,
   MATRIX-04 `.000–.003/.500/.721`, MATRIX-09
   `.000–.002/.011–.012/.098–.099`, MATRIX-15 `.000/.040`). PF6 volumes occur
   inside MATRIX-02 (`.040`) and MATRIX-04 (`.721`), so mixed-generation
   chains are real, not hypothetical. MATRIX-04/09 contain indices above the
   engine's `.000`–`.063` scan; MATRIX-08's `.050` is within scan and its
   `system.ini` is served from there.
2. **Boot sources.** `system/first.iet` exists in all 19 PFS-backed samples
   (base or a volume). It is loaded from a volume in MATRIX-01 (`.000`) and
   MATRIX-09 (`.012`, also present in `.002`/`.011`/`.099`); the rest load the
   base copy as boot anchor or via `label title`/`skip`. `system/script.asb`
   exists in 17 PFS-backed samples (all except MATRIX-01/09/18); `label=main`
   is reached in 13 of them. MATRIX-02/15 load only `script.asb@last/estag03`
   and exit; MATRIX-19/20 load only `script.asb@last` and never reach `main`.
3. **Boot outcomes.** 18 of the 20 runnable samples reach title/UI assets.
   MATRIX-02 and MATRIX-15 emit the game's own `exit` tag during boot before
   any title asset or click-wait (rc 0, no ERROR). MATRIX-19/20 build title/UI
   assets (`500.bt.*`) and click-wait but `script.asb main` is not reached.
   MATRIX-18 loops on `title.iet`/`first.iet` until the boot-step limit with a
   Lua nil-global error; no layers or click-wait. MATRIX-13 cannot be opened.
   No runnable sample stopped with a nonzero exit.
4. **E-mote.** PSB inventories and `emote: create 999.1` line up: MATRIX-07
   (PSB 60), 08 (78), 15 (16), 16 (60), 17 (78). MATRIX-15 creates the layer
   before the boot exit. No other sample emits `emote: create`.
5. **Error profile.** 13 samples have 0 ERROR in the paced run. Video errors
   are non-fatal and retry-dependent; `UNIMPLEMENTED: e.restoreFontCache` is a
   warning only. MATRIX-18 is the only bootable sample with blocking-looking
   errors (boot-step limit + Lua nil global) and the only one that renders no
   layers. MATRIX-13 is the only pack-rejection failure.
6. **Duplicates/twins.** MATRIX-07 and MATRIX-16 have the same main-pack size,
   header prefix, file count and volume layout; MATRIX-08 and MATRIX-17
   likewise. Their paced logs match on layers/prints/emote/lyevent; only the
   non-fatal video retry counts differ slightly (07:4 vs 16:2; 08:2 vs 17:1),
   as expected from timing. MATRIX-11 and MATRIX-12 share a directory; 12's
   EVB target is rejected while its sibling PF8 pack boots identically to 11.
   MATRIX-19/20 are not byte-identical but behave identically.

## Reference crosswalk (by size only) and prior evidence

| Task reference | Size (B) | MATRIX row | Observed in this pass |
|---|---:|---|---|
| task ART-01 | 750,512,325 | MATRIX-15 | PF8, 2 vols, 1920×1080; `exit` tag during boot, 0 cw, 4 non-font prints, emote create, 0E/1W; matches prior "blocked by game's own Windows authentication" observation and extends it with pre-exit emote/print markers. |
| task ART-02 | 1,896,424,690 | MATRIX-03 | PF8, 3 vols, 1920×1080, largest pack; main loaded, 19 title assets, 15 cw, 0E/1W. Prior 42,000-frame paced run reached story; this 1200-frame pass and a 3000-frame targeted attempt stop at title. |
| task ART-05 | 44,845,515 | MATRIX-05 | PF8, 2 vols, 1024×768; main loaded, 9 title assets, 19 cw; supplemental 805,328 tap run reaches registered `500.d.2.0` → `title_click` and story prints (below). |

**MATRIX-05 supplemental run** (paced 16 ms, 1200 frames, center taps at
`640,400` every 60 frames plus `805,328` every 80 frames, fresh save dir):
`click: hit='500.d.2.0' registered=yes` ×3, `click: button id='500.d.2.0'
exec='title_click'`, then `1.80.mw.adv`×6 and choice layers
`1.80.120.1.0.0.2/.3`, `1.80.120.2.0.0.2/.3`, 31 click-waits, 0 ERROR,
0 WARN. This matches the prior X55 title→start→story evidence for ART-05.

**MATRIX-03 longer attempt** (paced 16 ms, 3000 frames, center taps every 100
frames plus `1140,917` at frames 900/1700/2500; fresh save dir): 16 cw,
`500.d.2.0 registered=yes` ×2, 0 non-font prints, 0E/1W. The title button is
reached and recognised, but story automation needs a longer/scheduled pass
(the prior report used 42,000 frames with 1 ms pacing). No story claim is made
for ART-02 from this first pass.

## Shortlist for deeper regression (12 candidates)

| # | Candidate | Why include (this pass) | Suggested focus |
|---:|---|---|---|
| 1 | MATRIX-15 (task ART-01) | 1080p, 2 vols, PSB 16 + `emote: create`, boot `exit` tag, 0 cw, 4 non-font prints, UNIMPL warning | Auth/exit gate, pre-exit emote/language init, WSL-vs-X55 render gap (prior X55 report noted HLSL layer-shader failures on GLES; not observable headless) |
| 2 | MATRIX-03 (task ART-02) | 1080p, 1.90 GB, 29,092 base / 32,389 union, main, title 19 assets, cw 15, 0E/1W; prior story evidence | Reproduce title→story with longer paced schedule; compare 1200/3000/42,000-frame behaviour |
| 3 | MATRIX-05 (task ART-05) | 44.8 MB compact 4:3; main; targeted run reaches `title_click` and 10 story/choice prints, 0E/0W | End-to-end compact baseline (title→story→choice); keep as smoke test |
| 4 | MATRIX-01 | 1.55 GB, 2 vols; `first.iet` from `.000`; no `script.asb`; 32 title/UI layers; 69 lyevent; 1 non-fatal video error | Legacy IET+ASB-macro boot, volume-sourced boot anchor, no-main framework |
| 5 | MATRIX-02 | mixed PF8 base + PF6 `.040` + PF8 `.041`, 13 pack fonts; exits via `exit` tag before title, 0E/0W | Mixed-generation chain and early exit path; compare with ART-01 gate |
| 6 | MATRIX-04 | 1080p; 6 vols incl `.500`/`.721` (> .063); 41,572 union entries; 15 non-font prints; 154 lyevent; 0E/0W | Sparse high-index volumes and title/UI init text; volume scan boundary |
| 7 | MATRIX-06 | single volume; title 8 assets; cw 9; 2 video errors; 0 PSB | Title UI + non-fatal video error handling; no-volume baseline |
| 8 | MATRIX-07 | PSB 60 + `emote: create`; 9 non-font prints; 4 video errors; include WARN + UNIMPL | Dynamic E-mote, message-layer init, missing include handling |
| 9 | MATRIX-08 | PSB 78 + `emote: create`; `system.ini` from `vol.050`; 2 video errors; UNIMPL | Patch-volume override of config + E-mote; largest PSB inventory |
| 10 | MATRIX-09 | legacy IET (0 ASB); 7 vols incl `.098`/`.099`; `first.iet` from `.012`; 36 title assets; headless-capture warnings only | Multi-volume legacy boot, > .063 volumes, headless-only save/capture warnings |
| 11 | MATRIX-18 | PF6; 24 IET/7 Lua; `title.iet`/`first.iet` loop 33,492 each; boot-step limit + Lua nil event; 70.8 s | PF6 legacy path, loop guard/boot-step limit, Lua event error handling |
| 12 | MATRIX-19 | title/UI (10 assets) built before `script.asb main`; main never reached; cw 10; 0E/0W | Main-load gating / title build order; compare MATRIX-20 twin |

Not shortlisted: MATRIX-10/11/14/21 are healthy current-framework variants
already represented by 03/05/06/07/08; MATRIX-16/17 duplicate 07/08 packs;
MATRIX-20 twins 19; MATRIX-12 is covered by 11 plus the EVB follow-up.

**Format follow-up (not a boot regression):** MATRIX-12 and MATRIX-13 targets
are EVB-magic (`45 56 42`) files named `.pfs`; artc `list` returns rc 1 with
`not a parseable pf8 pack` and `drive` rc 1 with `cannot open pack chain`.
MATRIX-12 still boots via its sibling PF8; MATRIX-13 has no PF pack. These
warrant a separate container-format investigation rather than regression.

## Limitations

- Log-derived only: no screenshots, no GL rendering, no visual/manual
  inspection, no adult content inspected. "Title assets", "title/UI layers"
  and "story prints" are lexical/log markers, not visual confirmation; no
  playability claim is made beyond observed markers.
- Uniform pass is 1200 frames with `--journey title` center taps and 16 ms
  pacing. Many samples build title/UI but the center taps do not hit a
  registered title button; deeper driving (like the MATRIX-05 targeted run)
  may reveal more story states. Only MATRIX-05 reached story prints.
- The headless host has no GL text raster (`font (host, no raster)`), no
  snapshot for `savess`/`takess`, and cannot observe the HLSL-on-GLES shader
  gap reported earlier on X55. Those are outside this pass.
- Non-fatal video error retry counts vary with pacing/timing; counts in the
  tables are from the paced run. Unpaced runs were also collected and did not
  change any title/boot/main conclusion.
- `artc list` on the base pack alone under-reports `first.iet`/script files;
  the union includes every sibling volume, including indices above `.063`
  that the engine will not auto-scan.
- Raw logs (which necessarily contained paths/text) were kept only under
  `/tmp` for extraction and were deleted after this report; this file contains
  only technical identifiers, counts and asset/layer/font names.
