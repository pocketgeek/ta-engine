# Retail GUI / menu screen system (TotalA.exe v3.1c)

What this covers: how retail Total Annihilation loads and draws its `.GUI` gadget files, the
front-end screen graph, the in-game interface layout, and where the fonts, palettes and cursors
come from. It is a behaviour description for a clean-room reimplementation. No code or data
from the binary goes into the engine.

Sources. Addresses are VAs in `ta_install/TotalA.exe` (base 0x400000). Data paths are under
`assets/tadata/`. The tools are `tools/re/gui_*.py`:

- `gui_survey.py`: key and value census across all .GUI files.
- `gui_list.py`: one-line dump of each gadget.
- `gui_gaf.py`: GAF sequence and frame lister.
- `gui_dump.py`: linear disassembly.
- `gui_calls.py` and `gui_handlers.py`: map GUI-open calls to their handlers and strings.

Confidence tags:
- **[C]** confirmed from code.
- **[D]** confirmed from data.
- **[I]** inferred from usage or naming.
- **[U]** unconfirmed or guessed.

## 1. GUI file format

### 1.1 Loader

- **File location [C].** `0x4aa8f0 OpenGui(ctx, name, flags)` builds the path as `<guidir>\<name>`
  with the extension forced to `GUI`. The GUI directory is `guis`, set at init `0x4914c3` through
  `0x49fba0`. The anims directory is `anims` (`0x4914d9` → `0x49fbf0`) and the fonts directory
  is `fonts` (`0x4914ef`).
- **Parser [C].** The parser is `0x4aeac0`. The file is TDF syntax with sections `[GADGET0]` …
  `[GADGETn]`, iterated in order until one is missing (`GADGET%d` at `0x4ae6db`). Each gadget
  record is 0x15b bytes, and `totalgadgets` is informational. After loading, the name of
  GADGET0 is **overwritten with the GUI filename** (`0x4aac98`, 16 chars). This matters for art
  lookup (§1.4).
- **`[COMMON]` keys [C]** (`0x4ad350`). Field offsets inside the record are in brackets:

| key | stored as |
|---|---|
| `id` | byte [+0], the gadget type |
| `assoc` | byte [+1], the group id (radio groups, etc.) |
| `name` | 16 chars [+2] |
| `xpos`, `ypos`, `width`, `height` | s16 [+0x13, +0x15, +0x17, +0x19] |
| `attribs` | u32 [+0x1b] |
| `colorf`, `colorb` | u32 [+0x1f, +0x23], palette indices |
| `texturenumber` | byte [+0x27] |
| `fontnumber` | byte [+0x28] |
| `active` | byte [+0x29] |
| `commonattribs` | byte [+0x2a] |
| `help` | 128 chars [+0x33], status-line help text, run through the translation lookup `0x4c5740` |
| `gaffile` | bit 0 of [+0xb4]. No retail file uses it. |

- **Type ids and their per-type keys [C].** Type dispatch is at `0x4aeb5f`, jump table
  `0x4aed70`. The census counts come from `gui_survey.py`.

| id | type | per-type keys (read by) |
|---|---|---|
| 0 | container (screen header) | `totalgadgets`, `[VERSION]{major,minor,revision}`, `panel`, `crdefault`, `escdefault`, `defaultfocus` (`0x4ad890`). One file also has `crtdefault`, which is a typo the game never reads. |
| 1 | button | `status` [+0x138], `text` (128) [+0xb6], `quickkey`, `grayedout` (bit 0 of [+0x13c]), `stages` [+0x136] (`0x4adc70`). For `quickkey`, a single alphabetic char is used as-is (IsCharAlphaA); anything else is atoi'd (13 = Enter, 27 = Esc). |
| 2 | listbox | `itemheight` |
| 3 | textfield | `maxchars` (clamped to 128), `text` |
| 4 | scrollbar/slider | `range`, `thick`, `knobpos`, `knobsize` |
| 5 | label | `text` (128), `link` (16 chars: the name of a gadget the label belongs to, e.g. `link=LineOfSight`) |
| 6 | surface / hot area | `hotornot` (bit). Draw area used by code: map pictures, logos, radar, `HOTR` unit picture. |
| 7 | font | `filename` (32). At init it loads `fonts\<filename>.FNT` (`0x4a8f5f`). |
| 8 | picture | `filename` (32). Not present in retail files. |
| 9 | (none) | no keys |
| 10 | "nuttin" | `nuttin` int. Not present in retail files. |
| 12 | background-picture gadget | no extra keys. Draws the GAF sequence named after the gadget from the screen GAF or commongui (for example `IGOPT`, `MUSICRT`, `OPTBG`, `CONSOLE`). [C] init at `0x4a8aca`; [I] for the purpose. |

- **Values the parser ignores [D].** `0x4ae460..0x4aea8c` is a GUI writer (the editor saves
  `.GUI` files), so it has no runtime role. Values `-51` / `52685` (0xCDCD) are
  uninitialised-memory filler written by that editor. Ignore them.

### 1.2 Placement [C] (`0x4a81e0`, GUI init)

- **Centring.**
  - Open-flag 0x100: the container is centred on screen (`xpos=ypos=-1`).
  - Open-flag 0x1000: the container is centred in the area right of the 128-px sidebar
    (`x = (W-128-w)/2 + 128`).
  - A container that does not fit on screen is re-centred.
  - A container larger than the screen makes the open fail.
- **Container `ypos < 0`.** The container is placed at `ypos + screenH`, so it is anchored to
  the bottom edge (`0x4a84f2`). Examples:
  - TABMENU: `130,-33`
  - TALK2: `128,-164`
  - SHARE: `324,-429`
  - CONTROL: `437,-402`
- **Child gadget coordinates** are relative to the container. The init code adds the container
  x/y (`0x4aaba9`).
- **Open-flag 0x200: embed in a parent [C]** (`0x4aaa2f`). The GUI is merged into an
  already-open parent GUI and centred on the parent's gadget named `PANEL`. This is how the
  in-game `*RT.GUI` option pages appear inside `PREFS.GUI`.
- **Default buttons.** If `crdefault` is empty, the first button whose name starts with `OK`
  or `NEXT` becomes the Enter default (`0x4aacd2`).

### 1.3 Attribute meanings

- Button `attribs`, from code:
  - 0x80: checkbox art [C]
  - 0x100: use the last frame when grayed [C]
  - 0x1800: no pressed-frame offset [C]
- Button `attribs`, from usage [I]:

| value | meaning | where it is used |
|---|---|---|
| 2 | plain push button | |
| 1 | multi-stage cycling button | `stages`>0 |
| 0x12 (18) | radio button within its `assoc` group | e.g. Arm/Core, option tabs |
| 0x10 | tab toggle | sidebar ORDERS/BUILD |
| 0x40 | latched order button | stays down while that command mode is active: MOVE/ATTACK/PATROL… |
| 0x20 | build-picture button | 64×64 unit pics |
| 0x100 | multi-stage order button with a disabled frame | FIREORD/ONOFF/CLOAK |
| 0x402 (1026) | custom-art button with its own GAF sequence and no text | `Credits`, `AnyMsn`, `Side0/1` |

- Label `attribs` [C] (label draw `0x4a56b0`): 4 right-aligns, 2 centres, 8 adds a shadow (only
  when the GUI has a FONT gadget); 0x10 is set by init when the label has no `link`. 0x1 and
  0x400 have no draw effect found [U]. Other values seen in files: 0x11, 0x21, 0x2.

### 1.4 How art is found [C]

**Screen GAF.**
- For every GUI, the container loads `anims\<GUI file basename>.GAF` if it exists
  (`0x4a8537..0x4a85c3`). Examples: `MAINMENU.GAF`, `SKIRMISH.GAF`, `ARMCOM1.GAF`.
- `anims\commongui.gaf` is loaded once at init (`0x491543`). Localised copies exist:
  `commongui_french`, `commongui_german`.

**Container background** (`0x4a85c9..0x4a8658`). The `panel=` value names a GAF sequence. The
game looks it up:
1. in the screen GAF;
2. then in commongui (e.g. `ARMPAN`, `ARMPAN2`, `CORPAN`, `CORPAN2`, all 128×352);
3. otherwise it uses commongui `BackTile`, tiled with its frame offsets zeroed.

When the screen also has a full-screen bitmap loaded by `0x4288d0`, that bitmap is drawn
instead of the panel (`0x4a90f4..0x4a912c`). This applies to every front-end page.

**Per-gadget override** (`0x4a842e..0x4a84d8`). If `anims\<gadgetname>_gadget.GAF` exists, the
gadget uses that GAF and its sequence `<gadgetname>`. This is how the add-on units listed in
`download\*.tdf` get build pictures; there are 60+ files like `armaas_gadget.gaf`.

**Button art** (`0x4a8b4b..0x4a8df8`), in order:
1. Sequence `<gadget name>` in the screen GAF, then in commongui. For example, `ARMATTACK` comes
   from commongui and `ARMSOLAR` from `ARMCOM1.GAF`.
2. Otherwise:
   - `attribs & 0x80`: commongui `CHECKBOX`.
   - Else if `stages > 0`: commongui `stagebuttn<min(stages,4)>`. `stages==1` or `text=="Off|On"`
     uses `stagebuttn1` with `stages` forced to 2.
   - Else commongui `BUTTONS0`.
3. With `BUTTONS0`, the game picks the 4-frame group whose size best matches the gadget
   (minimum |dw|+|dh|), and **the gadget is resized to the frame size**. Groups by base frame:

   | base frame | size |
   |---|---|
   | 0 | 16×16 |
   | 4 | 321×20 |
   | 8 | 120×20 |
   | 12 | 96×20 |
   | 16 | 112×20 |
   | 20 | 80×20 |
   | 24 | 96×31 |

4. Multi-stage `text` is split on `|` into one label per stage (`0x4a8e07`).

**Button frame selection** (draw, `0x4a6062..0x4a616c`):

| state | non-stage button | stage button (`stages`=s, sequence frame count n) |
|---|---|---|
| normal | base+0 | frame = current stage (0..s-1) |
| pressed (`status`≠0) | base+status (base+1) | frame n-2 |
| grayed (`grayedout`) | base+min(status+2, n-1), i.e. base+2 (and +3 when grayed and pressed) | the stage frame, or frame n-1 if `attribs & 0x100` |

**Frame counts [D].**
- `BUTTONS0` / `CHECKBOX` groups have 4 frames: up, down, disabled, disabled-down.
- Unit build pics (`<GUI>.GAF` seq `<UNIT>`) and order buttons (`ARMMOVE`…) have 3 frames: up,
  down, disabled.
- `ARMFIREORD` / `ARMMOVEORD` have 6 frames (3 stages); `ARMONOFF` / `ARMCLOAK` have 5
  (2 stages); `ARMACTIVATE` has 4.

**Other commongui sequences [D].**
- `SLIDERS` (20 frames): scrollbar parts. Init is `0x4a8663`.
- `LISTBOX` (9).
- `TEXTINPUT` (3 frames: left, inner, right; 16×32).
- `LIGHTBAR`.
- `FRONTPAN`.
- `IGOPT`, `MUSICRT`, `SOUNDSRT`, `SPEEDSRT`, `VISUALSRT`: in-game option backgrounds.
- `igpatch`: the empty build-slot filler, `IGPATCH` buttons, grayed.

`anims\frontend.gaf` has another 9-slice set (`Back*`, `dia*`, `Button*x*`, `text16*`,
`slider*`), and nothing in the exe references it by name. It is likely editor-only [U].

### 1.5 Fonts and text

**`.FNT` format [D]:**
- `u16 height`, then `u16 unknown` (1 or 2), then `u16 offset[255]` for chars 1..255
  (0 means no glyph).
- A glyph is `u8 width` followed by `height×width` bits, packed MSB-first and continuous
  (`ceil(h*w/8)` bytes). Checked: hatt12 'A' w=13 h=14 takes 23 bytes.
- Fonts are 1-bpp and drawn in a palette colour.

**Front-end fonts.** These are GAF fonts `anims\hattfont12.gaf` and `hattfont11.gaf`: sequence
"Haettenschweiler", 256 frames, one per character. They are loaded at `0x49155e` / `0x491571`.
`fontnumber` 0 most likely selects hattfont12 and 1 hattfont11 [I]. The GAF glyphs carry their
own colours. For 1-bpp text, `colorf` / `colorb` are the foreground / background palette
indices (15 = white text on most pages; 0 on skirmish and sidebar pages) [I].

**GUI text colour and default face [C].** The GUI manager's context is game `+0x519`
(global `0x51fba4`, set at `0x4aa858`). Its GAF-font slots hold hattfont12 (slot 0, `+0x8`) and
hattfont11 (slot 1, `+0xc`); game init makes slot 0 the current face (`+0x14`, `0x491592`), so
in-game GUI text with no FONT gadget is hattfont12 too. A label draws in colour `[+0x1f]`
(`0x4a59ed`): with a GAF face, colour 0 blits the glyphs as drawn (`0x4b7f90`), any other colour
remaps them through row `colour` of a 256-byte table (`0x4b8310`, `[+0xc8] + colour*256`; which
table that is was not read [U]). Init sets `[+0x1f] = 0` for every label read from a file
(`0x4a903d`), so file labels show the font's own colours whatever their `colorf`.

**In-game fonts.** A type-7 FONT gadget (`filename=armbutt` / `corbutt`) loads
`fonts\<name>.FNT` for that GUI's button text. `gamedata\sidedata.tdf` `fontgui=armbutt|corbutt`
and `font=console` set the console / info font [D].

**Other `.FNT` files [D]:**
- `guis\roman10.fnt`, `guis\roman12.fnt`
- `fonts\smlfont.fnt` (loaded at `0x42a367`)
- `fonts\console.fnt`, `hatt12.fnt`, `hatt14.fnt`, `comix.fnt`, `courier.fnt`, `mscript.fnt`

### 1.6 Palette, cursor and sounds

- **Palette [C].** Front-end screens use `palettes\guipal.pal` (`0x4264cf`). In-game screens use
  the game palette `palettes\palette.pal`.
- **Cursors [C].** Cursors come from `anims\cursors.gaf` (`0x429c90`). The sequences are:
  - `cursornormal`
  - `cursorselect`
  - `cursormove` (8 frames, animated)
  - `cursorattack`
  - `cursorpatrol`
  - `cursordefend`
  - `cursorrepair`
  - `cursorreclamate`
  - `cursorcapture`
  - `cursorload`
  - `cursorunload`
  - `cursorpickup`
  - `cursorteleport`
  - `cursorairstrike`
  - `cursorrevive`
  - `cursorfindsite`
  - `cursortoofar`
  - `cursorred`
  - `cursorgrn`
  - `cursorhourglass`
  - `cursorprotect`, `pathicon` (data only)

  `0x491c80(i)` sets cursor index i. 0x14 is the hourglass, set before every screen change.
- **GUI sounds [C/D].** Handlers call `0x47f1a0(name)`, and the name is resolved through
  `gamedata\allsound.tdf`:

  | allsound entry | sound |
  |---|---|
  | BIGBUTTON | butmain1 |
  | SMLBUTTON | butmain4 |
  | SMALLBUTTON / SLIDER | butscro2 |
  | PREVIOUS | button1 |
  | OPTIONS | butoptn |
  | SKIRMISH | butnskir |
  | MULTI | butnagr1 |
  | EXIT | button2 |
  | SIDESELECT / SIDESELECT2 | butnsid1 / butnsid3 |
  | ORDERSBUTTON / BUILDBUTTON | butnmbl1 |
  | NEXTBUILDMENU | butscro1 |
  | SETFIREORDERS | butnagr2 |
  | SETMOVEORDERS | butnmbl2 |
  | SPECIALORDERS / IMMEDIATEORDERS | button5 |
  | ADDBUILD / SUBBUILD | button9 / button7 |
  | OKTOBUILD / NOTOKTOBUILD | button10 / button13 |
  | MORE | button12 |
  | ALLY | butscro1 |
  | PANEL | servsml6 |

  **How a press picks its sound [C].** No gadget field and no per-type default decide it.
  Each screen handler tests the press with `0x49fd60(screen, "GADGET")` and then calls
  `0x47f1a0(entry, 0)` with an entry name that is hard-coded in that branch. Case varies
  (`smlButton`, `SMLBUTTON`, `Smlbutton`) and does not matter: `0x47f1a0` walks the table
  loaded from allsound.tdf (`game+0x33e13`, 0x20-byte names, count at `game+0x33a0f`). It
  compares with the case-insensitive `0x4f8a70`, and the first match wins. An unknown name
  gives index 0xffff, which plays nothing. `0x47f0c0` plays the sound through the sound
  object at `game+0x10` (`0x4cf570`). The play is gated by the Options sound mode
  (`game+0x37f19 & 7`). The engine table is `client/guisound.h`; every press also logs under
  `TA_GUISOUNDLOG=1`.

  | Screen (handler) | Gadget → entry |
  |---|---|
  | MAINMENU (`0x425d80`) | SINGLE, MULTI → BigButton (`0x425dbd`, `0x425dfa`); INTRO, Credits → smlButton (`0x425ee4`, `0x4260b2`); EXIT → exit (`0x426076`) |
  | SINGLE (`0x4775a0`) | NewCamp, LoadGame, AnyMsn → BigButton; Skirmish → skirmish (`0x477622`); Options → options (`0x4776c1`); PrevMenu → Previous (`0x4776f2`) |
  | NEWGAME (`0x477ab0`) | Start → bigButton (`0x477b6e`); PrevMenu → Previous; Difficulty → SmlButton (`0x477d0b`); Side0/Arm → SideSelect (`0x47802a`); Side1/Core → SideSelect2 (`0x477def`). Rebuilding the campaign list (`0x477940`, also on open and on a side change) plays smlbutton |
  | MSNBRIEF (`0x478cb0`) | Start → BigButton; SHUTUP → Options (`0x478d8e`), then SmallButton after the redraw (`0x478de2`); PrevMenu → Previous; MOREBAR → More (`0x478e5f`) |
  | SKIRMISH (`0x47ae60`) | Start → BigButton (`0x47aee1`); PrevMenu → Previous (`0x47b10b`); every player-row cell (`0x47b16d`..`0x47b5bd`), CommanderDeath, StartLocation, Mapping, LineOfSight, SelectMap and Difficulty → Skirmish. SkirmishCheat (`0x47bb7e`) plays on a branch keyed by values 9 / 0xA, which looks like a cheat [U] |
  | SELMAP (`0x47a988`) | PREVMENU → Previous (`0x47a9b7`); LOAD → SmallButton (`0x47a9f0`); MAPNAMES none |
  | ENDMSN (`0x41ed80`) | LoadGame, SaveGame, MainMenu, Start → BigButton; Difficulty → SKirmish (`0x41ee8b`) |
  | SELPROV / TCP (`0x444634` / `0x442204`) | SELECT/DPLAY → BigButton (`0x4444a4`); SETTINGS → Options; PREVMENU / PREV → Previous; TCP OK → Smlbutton (`0x442106`) |
  | SELGAME / battle room (`0x443xxx` / `0x447xxx`..`0x448xxx`) | JOINGAME/STARTNEW, START → BigButton (`0x4439dc`, `0x448732`); PREVMENU → Previous; WATCH and every room setting → Multi (`0x443bfa`, `0x4484f1`..`0x4486de`); ally → Ally (`0x448081`); RESTRICTIONS → Options |
  | Options pages (`0x45d2f7`..`0x45ffe5`) | every toggle, slider button, page radio and OK → Options; CANCEL → Previous (`0x45fd8c`) |
  | Sidebar orders (`0x419be0`) | MOVE, ATTACK, BLAST, DEFEND, PATROL, LOAD, STOP → immediateorders (both arming and disarming; STOP `0x419cf2` → `0x41a0ea`); REPAIR, RECLAIM, CAPTURE, UNLOAD, CLOAK, ONOFF → specialorders; MOVEORD → setmoveorders (`0x41a5ac`); FIREORD → setfireorders (`0x41a6af`) |
  | Sidebar pages (`0x41aa60`) | ORDERS → ordersbutton (`0x41aaf8`); BUILD → buildbutton (`0x41ab39`); a mobile builder's build picture → addbuild (`0x41ab97`); PREV / NEXT set a flag (`0x41aa8d` / `0x41aac2`), and the page flip plays nextbuildmenu (`0x41befc`) |
  | Factory queue / stockpile (`0x419b00`) | add → addbuild, remove → subbuild (own units only) |
  | Build placement (`0x527eb0`) | placed → oktobuild (`0x498fa0`), refused → notoktobuild (`0x499019`) |

  **Engine [I].** TA's front end (`tafrontend.cpp`) plays the table for each press. The
  title screen's added CAMPAIGN plays BigButton (as NewCamp), and the added OPTIONS plays
  Options (as SINGLE's Options). The campaign picker plays the NEWGAME table. Its press plays
  SideSelect only: the extra smlbutton from the campaign-list rebuild is not played. SHUTUP
  plays only Options. The sidebar plays the sidebar table, and PREV/NEXT play on the press.
  The engine's own menus have no .GUI: their Kingdoms click names (`ok.wav`, `cancel.wav`,
  `menubutton.wav`, `toggle.wav`) are not shipped with TA. They play BigButton, Previous,
  Options and Options. The lobby buttons play their retail counterparts (START/CREATE →
  BigButton, BACK/CANCEL → Previous, settings → Multi). All of these go through the
  MASTER / SOUND EFFECTS levels. A click that leaves the front end gets at most about 300 ms
  to sound before its device closes.

- **Menu music.** See `docs/retail-music.md`. The front end plays the `BGM` sound
  (`allsound [BGM] sound=drone2`) through `0x47f210` at `0x426453`. There is no CD music in
  menus.

## 2. Front-end screen graph

**Screen API [C].** Each screen object holds a handler at `[obj+8]` and a per-frame callback
at `[obj+0x1c]`.
- `0x4ab060` opens a GUI as a modal popup.
- `0x4288d0(name,…)` loads a full-screen backdrop, `bitmaps\<name>.pcx`.
- `0x49fd60(obj,"NAME")` checks whether the named gadget was activated.

**Navigation [C].** Navigation sets the state byte `[ctx+0x2bc0]`. Known values: 2 = start
game, 3 = previous menu, 5 = single, 6 = multi, 8 = exit, 9 = credits, 0xA = new campaign,
0xB = skirmish, 0xE = "any mission", 0xF / 0x10 = campaign → briefing. The state machine
itself (`0x426e80`, jump table `0x42859c`) is only partly decoded [U].

All front-end GUIs are 640×480 (container 0,0,640,480) unless noted. The backdrop column is
`bitmaps\*.pcx`.

| Screen | GUI | backdrop | handler / evidence | Controls → effect |
|---|---|---|---|---|
| Main menu | MAINMENU.GUI | `frontendx` | `0x42641c`, hdlr `0x425d80` | SINGLE→state 5 (single menu); MULTI→Multiplayer CD check (`multiplay\maps`)→state 6; INTRO→intro movie (needs full screen); EXIT→state 8 (quit); `Credits` (anim button, `mainmenu.gaf` seq `Credits` 5 frames)→state 9; `DebugString` label shows the version "v3.1" (`0x426551`). defaultfocus=SINGLE |
| Single player | SINGLE.GUI | `singlebg` | `0x4777ae`, hdlr `0x4775a0` | NewCamp→state 0xA (Campaign CD check); Skirmish→0xB; LoadGame→LOADGAME.GUI; Options→options (§2.1); PrevMenu→state 3; AnyMsn (hidden, active=0; `single.gaf` `AnyMsn`)→0xE |
| New campaign | NEWGAME.GUI | `newcampaign4x` / `newcampaign4`; `playanygame4` in any-mission mode | `0x478266`, hdlr `0x477ab0` | Side0/Side1 (`frontend.gaf` `Side0/1` 160×160) and Arm/Core radio (assoc 35) pick the side; Campaign list + CampaignKnob (`camps\*.tdf`); Missions list (any-mission only); Difficulty `Easy|Medium|Hard`; Start→state 0x10/0xF (briefing); PrevMenu→3 |
| Mission briefing | MSNBRIEF.GUI | `mbrief%s` → `mbriefarm` / `mbriefcor` | `0x478ef1`, hdlr `0x478cb0` | Start→state 2 (launch); PrevMenu→3; SHUTUP `No Narration|Narration`; TextRegion/MOREBAR scrolling text; PLANET/PANORAMA/SOLARSYSTEM surfaces animate `anims\<world>brief.gaf` (`GreenPan`, `GreenRotate`, … per planet) |
| Skirmish setup | SKIRMISH.GUI | `Skirmsetup4x` | `0x47bbc3`, hdlr `0x47ae60` | Start→validation (terrain exists, player count ≤ map, not everyone in one ally group, ≥1 Player + ≥1 Computer)→state 2; PrevMenu→3; SelectMap→SELMAP.GUI; CommanderDeath `Game ends|Continues`; StartLocation `Fixed|Random`; Mapping `Unmapped|Mapped`; LineOfSight `Permanent|True|Circular`; Difficulty `Easy|Medium|Hard`; HELPTEXT shows the descriptive string for the hovered option. The player rows are drawn by code with `skirmish.gaf` (`skirmname` 112×20, `SIDEx` 44×20, `TEAMICONSx` / `ally icons` 38×20, `skirmmet` 46×20): name cycles Open / Player / Computer, plus Side, Color, Allies, Metal, Energy |
| Select map | SELMAP.GUI (494×420, centred over the parent) | `DSELECTMAP2` | `0x47ab3d` / `0x444f8d` | MAPNAMES list, SLIDER, MAPPIC preview, DESCRIPTION, SIZE; LOAD "Select Map"; PREVMENU Cancel |
| Load / Save game | LOADGAME.GUI (used for **both**) | `DLOADGAME2` (load), `DSAVEGAME2` (save) | `0x49307f`, `0x4931e2` | GAMES list, SLIDER, GAMENAME text, RADAR preview, GAMETYPE / SIDE / MISSION / DIFF / TIME labels, LOAD (OK), CANCEL, DELETE. SAVEGAME.GUI exists but nothing opens it [U] |
| Options (front end) | STARTOPT.GUI | `options4x` | `0x45cfc0` picks STARTOPT when not in game | SOUND / MUSIC / SPEEDS("INTERFACE") / VISUALS radio (assoc 30) open sub-pages; PREV=OK; CANCEL; RESTORE; UNDO |
| — Music | MUSIC.GUI | `optmusic4x` | `0x45d815` | NOTRAK `Off|On` (CD music), MUSICVOL slider, TRACKMODE `Play All|Random|Repeat|Custom`, CDPREV / CDSTOP / CDPLAY / CDNEXT (16×16 → BUTTONS0 16×16 group), TRACKNUM, TRACKTYPE `Building|Battle|Victory|Defeat|Unused` |
| — Sound | SOUNDS.GUI | `optsound4x` | `0x45de82` | FXVOL, SPEECH `Off|Medium|Full`, MODE `Off|Mono|3D`, TEST |
| — Visuals | VISUALS.GUI | `optvisual4x` | `0x45e667` | SHADING, ANTI, BSHADOWS `Off|On`; GAMMA; VIDSLDR + VIDVAL (screen size); SELVMODE.GUI popup |
| — Interface | SPEEDS.GUI | `optinterface4x` | `0x45eda4` | GAME speed, SCREEN scroll, TXTSCROL, MAXLINES sliders; LEFTCLICK `Left Click|Right Click`; UNITCHAT `Off|Medium|Full` |
| Multiplayer: provider | SELPROV.GUI | `selconnect2` | `0x444634` | DPLAY list of connection types, SELECT, SETTINGS, PREVMENU; SERVICEX |
| — TCP / Serial / Modem | TCP.GUI / SERIAL.GUI / MODEM.GUI | ? | `0x442204` / `0x442574` / `0x443139` | ADDRESS (TCP), OK, PREV |
| — Game list | SELGAME.GUI | `selectgame2x` | `0x443ccb` | GAMENAME / PLAYERS / MAPNAME / STATUS… lists, JOINGAME, STARTNEW, WATCH, UPDATE, NICKNAME, PASSWORD, PREVMENU |
| — New game | NEWMULTI.GUI | `createnew` | `0x441093` | GAMENAME / NICKNAME / PASSWORD; OK "Next"; CANCEL |
| — Battle room | LOUNGE2.GUI | `battleroom` | `0x449c91` | per-player rows (PLAYERx / SIDEx / ALLYx / READYx / RESx / LOGOx / PINGx / MEMx), MESSAGE + OUTPUT chat, MAP→VIEWMAP / SELMAP, COMMANDER `Continues|Game ends|Deathmatch`, MAPPING, LOSTYPE `True|Circular|Permanent`, CHEATING, FIXEDLOC `Random|Fixed`, WATCHING, GAMEOPEN, METAL / ENERGY / MAXUNITS sliders, RESTRICTIONS→RESTRICT2.GUI (`UnitRestrict5x`; save and load lists use SAVELIST / LOADLIST with `DSaveList` / `DLoadList`), START, PREVMENU; LOGOSEL.GUI picks a team logo (`logos.gaf`) |
| Game end (all modes) | ENDMSN.GUI | `outcome1` (a campaign that can go on) / `outcome0` (anything else: skirmish, multiplayer, the campaign's last win) | `0x41f0d4` | Start (next mission), LoadGame, SaveGame, MainMenu, Missions list, Difficulty; on `outcome0` only MainMenu shows (`0x41f400`, retail-campaign.md 4.3) |
| Multiplayer end | ENDMULTI.GUI | ? | `0x44b089` | OK, RESULT ("Victory" / "Failure", `0x44b0ab`) |
| Game loading | none (code-drawn) | `bitmaps/loadgame2bg.pcx` | `0x497f40` | see "Loading screen" below |
| Score reporting | REPORT.GUI | `scorebg` | `0x4435b5` | CHK0..15 checkboxes, OK |
| Popups | YESORNO, MSGBOX, CDCHECK, CONFIRM*, CHOICE3*, INPUT*, NOTEXIST*, FILEREQ* (*not shipped) | — | `0x4abb27`… | CHOICE1 / CHOICE2 / TITLE; OK |
| Credits | CREDITS.GUI (state 9) | ? | [U] | OK |

### Loading screen [C]

`0x497f40` (statically read, not run). Retail switches to 640x480 for the load
(`0x49802b`), loads `bitmaps\loadgame2bg.pcx` (`0x498170`; the art carries "LOADING..."
and six label plates) and builds the guipal colour map (game +0xdcb, `0x4ac7d0`). The
loading runs on its own thread (`0x497c70`); the foreground redraws:

- **Six parts**, each a 0..100 byte at game +0x38d6f..+0x38d74: Textures (y 135), Terrain
  (177), Units (218), Animation (262), 3D Data (304), Explosions (347). Label at (90, y);
  bar from (205, y), 20 px high, `pct * 7 / 2` wide (`0x4bf6f0`) in colour map entry 12
  (red) below 100, 10 (green) at 100; `LIGHTBAR` frame 0 of `anims\commongui.gaf`
  (351x21) blitted over it at (205, y), anchor zeroed (`0x49874f`).
- **Text** (`0x4a50e0`): drawn in the current GAF font, `anims\hattfont12.gaf` (made
  current at startup, `0x491558..0x491592`), in its own colours: the colour set before
  it applies only to the `.FNT` fallback (`0x4c14f0`, `fonts\smlfont.fnt`), taken when
  there is no GAF font. y is the line's top (the loader shifts each glyph's yoff by
  'I''s height, `0x4aee56`); the `-1` argument is "no width clip".
- **Label flash**: when a part reaches 100 its counter (`0x51e6c8 + i`) is set to 30
  (`0x498796`), and each draw pass with a new 30 Hz tick (`0x4b6340`, rate set at
  `0x49e98f`) takes 2 off every non-zero counter (`0x4985cc..0x4985fb`, one step a
  pass): ~0.5 s. The counter is the label's light row: each opaque glyph pixel is
  drawn as `PALETTE.LHT[row * 256 + pixel]` (`0x4b8310` -> `0x4cc3d0`), the 32 x 256
  light table from `palettes\palette.lht` (`0x42e260`; built at `0x4babd0` scaling by
  1 + row/30 if missing). hattfont12's face (index 66) goes white for rows 30..20 and
  fades back through cream.
- **Map line** (`0x498647`), unless the game is a campaign: `"Map: <name>"` centred,
  y = screen height - 1.5 x the `.FNT` font's height (`0x4c1450`).
- **Network game** (`0x497ce0`, from `0x498c99`): over 620 px from x 11, one cell per
  player (620 / N wide, drawn 2 px narrower), y 420..435, colour map 4 with the player's
  progress (+0x20; the local one is the mean of the six parts, `0x456de0`, sent to peers
  as packet 0x2a) in colour map 10 and the name at (x, 420). At (10, 400):
  `"Waiting for other players.  N player(s) ready"` (ready = progress 100), or
  `"Synchronization complete"` once sync flag bit 3 is set.

### Skirmish defaults [C]

Settings are read from the registry under "Total Annihilation" (`0x430780..0x430e00`,
reader `0x4b69d0`); the exact hive root is [U]. The values below apply when no key exists.

| key | default |
|---|---|
| `SkirmishCommanderDeath` | 1 → stage 0 "Game ends" |
| `SkirmishMapping` | 1 → "Unmapped" (terrain blacked out until explored) |
| `SkirmishLineOfSight` | 1 |
| `SkirmishLOSType` | 1 → "True" (LineOfSight=0 means Permanent; LOSType=1 means True; otherwise Circular; `0x47a656`) |
| `SkirmishLocation` | 1 → "Fixed" |
| `SkirmishDifficulty` | 1 → Medium [I] |
| `SkirmishMap` | the first map in the skirmish map list (`0x430b8b`) |
| `NumSkirmishPlayers` | 4 |

Per player `n`, under "Total Annihilation\Skirmish":

| key | default |
|---|---|
| `Player<n>Controller` | 0 (0 = Open, 1 = Player, 2 = Computer; `0x479855`) |
| `Player<n>Side` | n&1, so sides alternate Arm/Core |
| `Player<n>Color` | n |
| `Player<n>AllyGroup` | 5 (none) |
| `Player<n>Metal` | 1000 |
| `Player<n>Energy` | 1000 |

On first run, slot 0 is presumably forced to Player; this is [U]. Multiplayer equivalents:
`MultiCommanderDeath`, `MultiMapping`, `MultiLineOfSight`, `MultiLOSType`, all defaulting to 1.

## 3. In-game interface

**Screen layout [C].** TotalA.exe lays the in-game screen out the same way at every
resolution: a fixed-size frame, and the game view takes whatever is left.
- Game view: (128, 32)-(W-1, H-33), so the view is (W-128)×(H-64) (`0x4981c9..0x498237`:
  left 0x80, top 0x20, right W-1, bottom H-0x21). The view grows with the window.
- Side panel: the left 128 columns, full height.
- Top bar: rows 0..31 right of the side panel.
- Bottom bar: rows H-32..H-1 right of the side panel.

**Frame art [C]** (`0x429f61`, `0x467d70`). `gamedata\sidedata.tdf` `intgaf=ARMINT|CORINT`
selects `anims\<intgaf>.gaf`. The loader (`0x429f8b..0x429fd9`) keeps three sequences per side:
`PANELTOP` at game `+0x1481f`, `PANELBOT` at `+0x14833` and `PANELSIDE` at `+0x14847`.
- `PANELSIDE` (129×480) is drawn at (0,0) into the screen-sized OFFSCREEN surface after the
  surface is cleared to colour 0 (`0x467d7f..0x467ddf`). Nothing is drawn under it, so below
  row 480 the side panel is black.
- The top bar is `PANELTOP` (513×32) at (129,0). After it come copies of `PANELBOT` at
  x = 642, 1155, … until x ≥ W (`0x469050..0x46909d`; the table index is side + 5·(x > 129)).
- The bottom bar is copies of `PANELBOT` (513×33) at y = H-32 for x = 129, 642, … until
  x ≥ W. This loop is in both bottom-bar redraws (`0x46a8b5..0x46a929` and
  `0x46ad69..0x46adc9`).
- Frame offsets cancel: the blit draws at (x - xoff, y - yoff) (`0x4b804a..0x4b805a`), and
  callers add the offsets first.
- The `bitmaps\armgui*tile.pcx` files are not used [U].

**Top bar readouts [C]** (`0x4690ab..0x46960b`). `sidedata.tdf` gives the rectangles in
640×480 space as x1/y1/x2/y2 (parsed at `0x431c44..0x432307`). They do not move with W.

| region | drawn | address |
|---|---|---|
| LOGO (132,5)-(152,25) | the player's colour emblem: `textures\logos.gaf` frame = colour (game `+0x148db`), stretched to the rectangle | `0x4690ab` → `0x467c00` |
| ENERGYBAR (471,12)-(598,14), METALBAR (218,12)-(345,14) | filled x1 .. x1 + (x2-x1)·stored/storage over y1..y2, in `energycolor=208` / `metalcolor=224` (palette.pal) | `0x4690f3..0x46912e`, `0x469391..` |
| (bar) | the share level as a 2-pixel marker at x1 + (x2-x1)·share/storage, when share > 0 and < stored | `0x469133..0x4691b2` |
| ENERGYNUM (529,18), METALNUM (278,18) | stored, `"%d"`, left at (x1,y1) | `0x4691bd..0x4691f3` |
| ENERGY0 (468,1), METAL0 (215,1) | `"0"` | `0x4691f8..0x469212` |
| ENERGYMAX (595,1), METALMAX (341,1) | storage, `"%d"`, right-aligned to x1 | `0x469217..0x46926b` |
| ENERGYPRODUCED (609,5) / CONSUMED (609,17) | `"%d"`, or `"%dK"` (in thousands) when the value is past ±99999 | `0x469270..0x46938c` |
| METALPRODUCED (358,5) / CONSUMED (358,17) | `"%.1f"` | `0x469578..0x46960b` |

- The text uses the side's `font=console` FNT (side record `+0x22e`).
- Produced and consumed take entries `+0xa` and `+0xc` of the interface colour table at game
  `+0xdcb`. Which palette slots those are has not been traced [U]; the engine draws green and
  red.
- TOTALUNITS and TOTALTIME are parsed but this routine does not draw them.

**Bottom bar readouts [C]** (`0x46a860..0x46b789`). Every footer rectangle moves down by
H - `baseheight` (`0x46a86f..0x46a87e`). `baseheight` is a `sidedata.tdf` key, default 480
(`0x429efc`).
- Selected unit, own or allied:
  - LOGO2 (132,455)-(152,475): the owner's emblem (`0x46b105`).
  - UNITNAME (245,452): the unit's name, centred on x1, in palette colour 0x53
    (`0x46afcf..0x46b00e`).
  - DAMAGEBAR (200,463)-(290,465): health, x1 .. x1 + (x2-x1)·hp/maxdamage in colour-table
    `+0xa`; the rest of the bar in `+0x4` (`0x46b04c..0x46b0f0`).
  - Under the bar at y2 + 2: `"%d kill(s)"`, with `" - Veteran"` past 4 kills
    (`0x46b2b8..0x46b3ae`).
- Shown player's units only, the make and use figures (`0x46b12e..0x46b2b3`):
  - UNITMETALMAKE (350,458): `"+%.1f"`.
  - UNITENERGYMAKE (400,458): `"+%.0f"`.
  - UNITMETALUSE (350,468): `"-%.1f"`.
  - UNITENERGYUSE (400,468): `"-%.0f"`.
- The unit under the pointer: UNITNAME2 (555,452) and DAMAGEBAR2 (510,463)-(600,465)
  (`0x46b492..0x46b55f`).
- With no unit under the pointer (`0x46aee0`), the feature under it (`0x46b78c..0x46b8e5`
  [S]): the feature type of the cell the pointer's ground point falls in (`0x498f49` ->
  `0x421e60`, a footprint cell resolved to its anchor; game state +0x2cbc, 0xffff none)
  prints at the element at +0x1d2 / +0x1d6 in colour 0x53, as `"%s %s%s"`: its
  `description` (type +0x80, read at most 19 characters, `0x42258c`), `" M:%d"` when its
  `metal` (+0xf0) is not 0 and `" E:%d"` when its `energy` (+0xec) is not 0 (each `_ftol`).
  An `indestructible` feature (flags +0xfe bit 9) prints its description alone (`0x46b855`);
  a `nodisplayinfo` one (bit 10) prints nothing (`0x46b7ae`). A developer switch (game state
  +0x3923b bit 1) shows the name instead and lifts nodisplayinfo. There is no fog test: the
  plane holds only the map's features. Wrecks are features: every corpse file says
  `description=Wreckage`, so the dead unit is never named. The type flag word +0xfe
  (`0x422a9c..0x422c31`): bit 1 animating, 2 animtrans, 3 shadtrans, 4 flamable, 5
  geothermal, 6 blocking, 7 reclaimable, 8 autoreclaimable, 9 indestructible, 10
  nodisplayinfo, 11 nodrawundergray.
- A unit under the pointer the player does not see: `"R: "` / `"S: "` (radar / sonar, unit
  +0x110 bit 9) and "Unidentified object" (`0x46b6f3..0x46b77a`).
- The unit under the pointer (game state +0x2cba) is 0x48cd80's pick (stored at `0x491d23`,
  `0x499283`) [S]. In the main view it tests only the units of the list `0x48bae0` builds
  (+0x1435f, count +0x14367), which takes another player's unit only when `0x465ac0` sees
  it (`0x48bc56`): a radar or sonar contact out of sight is never under the pointer there,
  so the feature under it is read. On the minimap the pick is the nearest dot within 2 px
  (`0x48cec7..`, d² <= 4) over the minimap's list (+0x14363), radar contacts included: the
  only way to the "Unidentified object" line.
- NAME, DESCRIPTION, MISSIONTEXT and RELOAD1-3 are parsed. Their draw path (`0x46b5cf..`)
  is not mapped yet [U].

**Minimap [C]** (`0x466780`). The map is fitted into a 126×126 box at the screen's top-left
corner:
- The longer side is 126 pixels, the other is 126 × its share of the longer one, and the
  short axis is centred (`0x46679f..0x4667fa`).
- A click maps (mouse - rect origin) × map size / rect size (`0x498d00`).
- The sidebar GUIs all sit at (0,128), sized 128×352.

**Engine layout.** `gameview_tahud.cpp` follows the rules above.
- `viewX0()` / `viewY0()` = (128, 32) × UI SCALE. The world is drawn through an SDL viewport
  there. `mouseX_` / `mouseY_` are view coordinates and `screenMouseX_` / `screenMouseY_` are
  window coordinates.
- UI SCALE (default 1.0) multiplies the frame. At 1.0 the side panel is 128 pixels wide at any
  resolution, as in retail.
- Engine extras sit inside the view: the stats column (top right), IDLE BUILDERS, the clock
  and scoreboard column (top left), chat and the replay bar.
- HOVER CARD (ours; `client/hovercard.h`): the unit under the pointer (view or minimap)
  gets the single-selection card beside it after 0.3 s, with what the footer rules above
  allow: own units in full, an ally's without make / use, an enemy in sight only its name,
  emblem, portrait and health (retail's UNITNAME2 / DAMAGEBAR2), a radar-only blip nothing.
  With no unit under the pointer in the main view, the feature or wreck the reclaim cursor's
  pick finds there gets a card of its own (`client/featurecard.h`): its picture, retail's
  description, metal and energy (none for an indestructible one), then Metal deposit (an
  ore patch's per-cell metal), Geothermal vent, Reclaimable or not, Blocks movement, Hit
  points (what is left of `damage` after the weapon damage taken, "left / most"),
  Flammable, then Indestructible for a TDF `indestructible` one (bit 9) or "Weapons can't
  destroy it" for another that has no `damage` and is not flamable (a burnt tree's stages).
  A radar or sonar contact standing on a feature does not hide its card, as the footer's
  pick does not find one in the main view (above). Only a feature the view draws: never
  one on unexplored ground; one under grey, drawn from memory, keeps its card. Deviations:
  the full description, and nodisplayinfo features (vents, spires, coral, rails) get a card.

**Sidebar GUIs [C/D]** (`0x41aa00..0x41b9c0`). Side prefix = sidedata `nameprefix`
(ARM / COR).

| situation | GUI file |
|---|---|
| nothing selected | `<SIDE>MAIN2.GUI` (`0x497ba5`): KILLS, LOSSES, TOTALUNITS labels, panel `ARMPAN2`. `ARMMAIN.GUI` (with OPTIONS / SHARE / ALLIES) exists but nothing references it [U] |
| unit with a build list | `guis\<UNIT><page>.GUI`, pages 1..N (`%s%d.GUI` at `0x41b287`) |
| orders page | `<SIDE>GEN.GUI` (`0x41b13c`) |
| other | `<SIDE>DL.GUI` (orders only; `%sDL`, `0x41ad8f`) [I]; `BUILDER.GUI` is a fallback (not shipped) |

**Build page layout [D]:**
- ARMORDERS at (3,4) 59×19 and ARMBUILD at (65,4) 59×19 are tab toggles (attr 0x10, keys o / b).
- Six 64×64 build slots, numbered 0..5: (0,27) (64,27) (0,91) (64,91) (0,155) (64,155).
- ARMPREV (8,222) and ARMNEXT (72,222), both 44×16 (`%sPREV` / `%sNEXT`, sound NEXTBUILDMENU).
- Movement orders along the bottom.

**Build buttons [D].** Each build button is named after the unit; the name is the unit to
build.

**Build button clicks [C]** (handler `0x41aa00`). The gadget's name gives the unit type
(`0x41aa39` → `0x488b10`).
- If the type's `bmcode` byte (`+0x22f`, stored at `0x42c422`, default 0) is 0, the click
  arms the placement: state 0xE with the type at `+0x2cc4`, sound `addbuild`
  (`0x41ab7f..0x41ab9c`). Either button does this.
- Anything else is queued in the unit whose menu is shown, through `0x419b00`
  (`0x41abd9..0x41ac3c`). That covers a mobile unit on a factory's page and the stockpile
  button MAKENUKE / MAKEANTI, which names no unit.
  - Left click: +1. Right click: -1. Shift: ±5.
  - `0x419b00` sends `MOBILEBUILD` or `BUILDINGBUILD` (or `BUILDWEAPON` for the stockpile)
    and plays `addbuild` / `subbuild`. Its art is seq `<UNIT>` in `anims\<UNIT><page>.gaf`, 3 frames. `IGPATCH` (grayed) fills
empty slots.

**Add-on units [C/D].** Each `download\*.tdf` holds `[MENUENTRYn]{UNITMENU=builder;
MENU=page(1-based); BUTTON=slot 0..5; UNITNAME=unit}` (parsed at `0x42dd6f`). A unit listed
there goes into that page and slot. Pages beyond the shipped `.GUI` files are synthesised.
The art is `anims\<UNIT>_gadget.gaf`. The game warns "Somebody forgot to set downloadable=1"
when that flag is missing.

**Order buttons** (`ARMGEN.GUI` positions, `commongui.gaf` art, quickkey in brackets):

| button | position | key | notes |
|---|---|---|---|
| ARMFIREORD | (6,35) 113×20 | f | 3 stages |
| ARMMOVEORD | (6,59) | v | 3 stages |
| ARMONOFF | (6,92) | x | |
| ARMCLOAK | (6,116) | k | |
| ARMRECLAIM | (5,172) | e | |
| ARMUNLOAD | (64,172) | u | |
| ARMREPAIR | (5,207) | r | |
| ARMCAPTURE | (64,207) | c | |
| ARMMOVE | (5,247) | m | |
| ARMSTOP | (64,247) | s | |
| ARMDEFEND (guard) | (5,282) | g | |
| ARMPATROL | (64,282) | p | |
| ARMATTACK | (5,317) | a | |
| ARMBLAST (D-gun) | (64,317) | d | shares this slot with ARMLOAD (l) |

- Small order buttons are 55×31 with 54×30 art, latched (attr 0x40).
- Other commongui sequences: ARMACTIVATE, ARMSPECIAL. The CORE versions are named `COR*`.

**Which page [C]** (`0x41b2e0`). The routine counts the local player's selected units. It
walks that player's unit array (player record `+0x1b63 + 0x14a·player`, units
`[+0x67, +0x6b]`, stride 0x118) and counts the live ones (`+0xa6`) that are selected
(`+0x110 & 0x10`) (`0x41b3a6..0x41b3de`).
- No unit: `<SIDE>MAIN2` (`0x41b74d` → `0x491d70`).
- Exactly one unit whose type has build pages (type `+0x22e`, the number of
  `guis\<UNIT>N.GUI` found, `0x42d8ad`): its build page, when the unit's own tab bit
  (`+0x110` bit 22) is set (`0x41b758..0x41b83a`).
- Anything else: `0x41b0f0` loads `<SIDE>GEN.GUI` again, so every gadget starts shown and
  enabled as the file has it. It then calls `0x41a120` with the unit, or with 0 when
  more than one is selected (`0x41b86b..0x41b883`).

**Order word [C].** Each type has an order word at UnitType `+0x245`. The FBI parser
writes it with every key `atol & 1`, absent = 0 (`0x42c8ae..0x42cac4`). The engine keeps
it as `UnitType::orderFlags`.

| bit | FBI key | button |
|---|---|---|
| 0 | `mobilestandorders` | MOVEORD |
| 1 | `firestandorders` | FIREORD |
| 2 | `onoffable` | ONOFF |
| 3 | `canstop` | STOP |
| 4 | `canattack` | ATTACK |
| 5 | `canguard` | DEFEND |
| 6 | `canpatrol` | PATROL |
| 7 | `canmove` (the raw key; a factory has it) | MOVE |
| 8 | `canload` | LOAD / UNLOAD |
| 9 | a copy of bit 10 (`0x42ca3b..0x42ca4f`) | REPAIR |
| 10 | `canreclamate` | RECLAIM |
| 11 | `canresurrect` | none |
| 12 | `cancapture` | CAPTURE |
| 13 | `cloakcost` > 0 (`0x42ca5a..0x42ca99`) | CLOAK |
| 14 | `candgun` | BLAST |

REPAIR follows `canreclamate`, not `builder`. Every construction unit (armcv, armck,
armca, the Commander) has REPAIR; a Peewee does not.

**Selection summary [C]** (`0x41b3c4..0x41b73c`, stored at game `+0x37ebe..+0x37ec2`):
- An order button's bit is the OR over the selected units. One unit that has the order
  enables the button for the whole selection.
- FIREORD / MOVEORD hold the fire / move state (unit `+0x110` bits 20-21 / 18-19) of the
  units that have the bit. The value is 3 when those units differ and 4 when no unit has
  the bit (`0x41b3fc..0x41b449`).
- ONOFF holds the activated bit (unit `+0x10e` bit 0) of the onoffable units. The value is
  2 when they differ and 3 when there are none (`0x41b44e..0x41b472`,
  `0x41b893..0x41b8b5`).
- CLOAK holds the first cloaker's cloak order (unit `+0x110` bit 11). A second cloaker
  makes the value 2 even when both agree (`0x41b485..0x41b497`). The value is 3 when
  there are no cloakers.

**Page setup [C]** (`0x41a120`). The routine greys buttons with `0x4a1200` (gadget
`+0x13c` bit 0). It hides only with `0x4a03f0` (`active`, `+0x29` = 0). It writes a state
with `0x4a11c0` (status `+0x138`).
- BUILD and ORDERS: with one unit whose type has build pages, their status is the unit's
  tab bit. Otherwise both are greyed (`0x41a134..0x41a1be`).
- CLOAK, ONOFF, MOVEORD, FIREORD: greyed when no selected unit has the order. Otherwise
  the status is the summary value, which is also the art frame (`0x41a1c3..0x41a2c1`).
- MOVE, STOP, ATTACK, DEFEND, PATROL, RECLAIM, REPAIR, CAPTURE: greyed unless the
  summary has the bit (`0x41a2c6..0x41a403`). They are never hidden.
- LOAD and BLAST share a slot.
  - If a selected unit has `canload`: LOAD and UNLOAD stay as loaded and BLAST is hidden
    (`0x41a471..0x41a485`).
  - Otherwise LOAD is hidden, UNLOAD is greyed (`0x41a412..0x41a43f`), and BLAST is
    greyed unless a selected unit has `candgun` (`0x41a444..0x41a466`).

**State buttons [C].** The state buttons are FIREORD, MOVEORD, ONOFF and CLOAK. The
.GUI gives them no `stages` and attribs 0x100. The button draw (`0x4a6071..0x4a616c`)
picks the frame as follows:
- Greyed: the last frame.
- Not greyed, status ≠ 0: frame base + status.
- Not greyed, status 0: the base frame.

The commongui art therefore has these frames:
- FIREORD and MOVEORD (6 frames): the three states, mixed, then the pressed and greyed
  frames.
- ONOFF and CLOAK (5 frames): off, on, mixed, then the pressed and greyed frames.

A press (handler `0x41a490`) sends the next state to the selection through `0x48cf30`,
then sets the page up again:
- MOVEORD / FIREORD: 0 → 1 → 2 → 0, and mixed → 0 (jump tables `0x41a900` / `0x41a910`).
  They send `STANDING_MOVEORDER` / `STANDING_FIREORDER`.
  - `0x48cf30` gives these orders only to types with bit 0 / bit 1 (`0x48d104` /
    `0x48d0d7`).
  - The missions set unit `+0x110` bits 18-19 (`Standing_MoveOrder` `0x4030d0`) or bits
    20-21 (`Standing_FireOrder` `0x403100`).
  - Hold fire and return fire also drop the weapons' own targets (`0x40312c..0x403150`).
- ONOFF: off → `ACTIVATE`, on → `DEACTIVATE`, mixed → `ACTIVATE` (`0x41a7db..0x41a88f`).
- CLOAK: on or mixed → `CLOAK_OFF`, off → `CLOAK_ON` (`0x41a743..0x41a7a5`).

A factory passes its move and fire states to each unit it finishes
(`0x402e82..0x402ec2` copies the builder's `+0x110` bits 18-21). The copy depends on a
builder flag, `+0x110` bit 28, whose meaning is not traced [U].

**Engine.**
- `client/orderpage.h` implements the summary, the page setup and the presses.
  `GameView::applyTaOrderPage` applies them to `<SIDE>GEN` every frame, and
  `taSidebarPage` chooses the page by the count of the shown player's own selected units.
- FIREORD / MOVEORD send `Cmd::StandingOrder` (protocol 342), which runs
  `World::setStandingOrder`. A factory, or a builder on an infinite queue, passes the new
  state on to its output (`Unit::outputMoveState` / `outputFireState`).
- Tests: `order_page` / `order_page_data` (`tools/order_page_test.cpp`) and
  `order_page_ui` (the real page through `taHudEvent`).
- CAPTURE arms armed mode 13 (`0x419ffb`, client mode `'k'`): the resolver's action 13
  (`0x43f6d1`) gives a `cancapture` unit CAPTURE on a unit of any other player, allied
  too (Cmd::Capture; the Capture mission `0x404270`, `sim/retailcapture.h`).

**Bottom-anchored popups:**

| GUI | geometry | contents / opened from |
|---|---|---|
| TABMENU.GUI | 510×33 at (130, H-33) | OPTIONS "Options Menu", SHARE, ALLIES, CONTROL, CANCEL; handler `0x494740` |
| TALK2.GUI | (128, H-164) | chat: TALK text, SENDTYPE `All|Allies|Enemies|Custom`, PLAYERx toggles |
| SHARE.GUI | (324, H-429) | METAL / ENERGY sliders, PLYRLIST, SHARUNIT, OK / CANCEL |
| CONTROL.GUI | (437, H-402) | PLAYERx reject toggles, WATCHING |
| ALLIES.GUI | (240,108) | ALLYx, TEAMICONSx (`allies.gaf`), LOGOx, VICTORY "Allied Victory" |
| SCORE.GUI | 511×133 at (129,347) | |
| UNITINFOx.GUI | 325×190, open-flag 0x1000 (the file's (203,105) is not used) | F1 (`0x4942e0`): HOTR = `unitpics\<UNIT>.pcx`, NAME, cost / statistics labels, DONE "OK"; §3.2 |

**In-game menu [C]:**
- `ARMOPT.GUI` sits at (0,128), 128×352, background `armopt.gaf` `OPTBG` (`0x460cd1`). Buttons:
  LOADGAME, SAVEGAME, PREFS "Options", MISSION "Briefing", HELP, EXIT, OK "Resume".
- PREFS opens `PREFS.GUI` (0,126), background seq `IGOPT`, with tabs SOUND / MUSIC / SPEEDS /
  VISUALS plus PREV (OK) and CANCEL. It embeds `SOUNDSRT` / `MUSICRT` / `SPEEDSRT` /
  `VISUALRT.GUI` at (128,128), 150×352, background seqs `*RT` from commongui. Each of these
  pages also has RESTORE and UNDO.
- EXIT opens `EXITMENU.GUI` (279,117): MAINMENU, EXITGAME, RESTART→`RESTART.GUI`
  (`drestart`; Difficulty), CANCEL.
- Briefing opens `BRIEFING.GUI` (`igmbrief`); HELP opens `HELP.GUI` (`dhelp`, Page 1-3);
  `GAMEOPTIONS.GUI` uses `GameSettings`.
- Load and save open LOADGAME.GUI as in §2.
- Opening the menu pauses the CD (see retail-music.md).

### 3.2 Unit information dialog (F1) [C]

Static reading of TotalA.exe plus unicorn emulation of `0x489280` on type records the retail
parser `0x42bf40` built. The engine is `client/unitinfo.h` and `client/gameview_unitinfo.cpp`.

**Key.** There is no keys.tdf in 3.1c: the WM_KEYDOWN translator `0x4c1d50` makes VK_F1 key
0xe2 (`0x4c1fca`); Ctrl+F1 becomes 0xce, which nothing binds. The in-game key handler
`0x495e90` (only while game `+0x37ebe` bit 0, the in-game menu, is clear, `0x496969`)
dispatches 0xe2 (byte table `0x496694`, jump table `0x4965f4`, case `0x4960ea`):
- plain F1 (Alt is not tested) calls `0x4942e0` (`0x496129`, its only caller);
- Shift+F1 sets game `+0x391b3`/`+0x391b7` (the unit under the pointer) for a "Unit State
  Probe" overlay (`0x467e50`) that nothing calls: it shows nothing.
The GUI manager update (`0x4a9fd0`, `0x4aa019..0x4aa032`) leaves keys 0xe2..0xeb (F1..F10) in
the queue for the game, so F1 works with the dialog up.

**Which unit (`0x4942e0`).** The guard on game `+0x37ebe` bit 11 is dead: only game init
(`0x491854`) and the close handler clear it, nothing sets it, so a second F1 stacks a second
dialog [S]. Then:
1. A gadget under the pointer in the top GUI (`ctx+0x68`, recomputed each frame at
   `0x4aa146` / `0x4aa216`): its 16-character name goes to `0x488b10` (case-insensitive search
   of the unitname table). A build picture is named after its unit, so F1 over it shows that
   type. Any other gadget (an order button, the dialog's own DONE / HOTR) gives type 0, and
   nothing opens: there is no fall-back to the world.
2. Otherwise the unit under the pointer, game `+0x2cba` (`0x48cd80`: the unit the cursor hits
   in the view, or a minimap dot within 2 px). It must pass `0x465ac0` for the viewed player
   (`0x494396`; retail-fog.md §3.2): own, or seen, not cloaked, not under the sea unless a
   sonar contact. Then the type is word unit `+0xa6`. Own, allied and enemy units all work; a
   radar-only contact, a cloaked enemy or no unit opens nothing.

**Opening.** `0x4aa8f0(ctx, "UNITINFOx.GUI", 0x1000)` (`0x4943c8`; string `0x509480`). The
handler `[gui+8]` is `0x494220`. UNITINFO.GUI (340×150) is never opened (the `UNITINFO` strings
are the FBI section name) and MOREINFO.GUI has no string at all: there is no More Info page.
First init (flags|1, `0x4aacc4`) sets the container to -2,-2 (`0x4a8221`), which places it at
x = (W-128-325)/2 + 128, y = (H-190)/2 in integer halves (`0x4a826c..0x4a829c`), held on
screen: (221,145) at 640×480, (301,205) at 800×600, (413,289) at 1024×768. First init also
drains the key queue (`0x4a82ff`). `panel=NULL` and there is no `anims\UNITINFOx.GAF`, so the
background is commongui BackTile, tiled (§1.4) [D/I]. Opening plays no sound and pauses
nothing.

**Gadgets.** From the file: HEADER 325×190 (crdefault, escdefault and defaultfocus DONE); DONE,
a button at (20,145) 96×20 "OK" attribs 2 (BUTTONS0 group 12); HOTR, a type-6 surface at
(20,32) 96×96; NAME, a label at (20,14) 257×12. Then:
- HOTR: `[+0xba]` = `0x4caf30("unitpics\<unitname>.PCX", 0)` (`0x4290f0`), `[+0xb6]` = draw
  `0x494290`, which blits it 1:1 at the gadget's top-left (`0x4a1630`, `0x4c6b70`), or nothing
  when the load failed. Retail unitpics are 96×96.
- NAME = the type's `name` (type `+0x00`, char[32]) via `0x4a0bf0(ctx, "NAME", type, 0x80)`
  (`0x494717`). The description (`+0x40`) is not shown.
- Eight row labels (`0x494444..0x494669`), each `0x4ab1b0(topGui, "TEXT",
  0x4c5740(str), x, y, -1, 2)` (a type-5 label: width -1 = container width - x - 5, height
  15, colour 15) with attribs then set to 0x411 (left-aligned, §1.3): "Cost" (130,32),
  "Energy" (140,47), "Metal" (140,62), "Build Time" (140,77), "Statistics" (130,92),
  "Max Velocity" (140,107), "Acceleration" (140,122), "Turn Rate" (140,137). No colons.
- Eight values (`0x49468b..0x4946f2`), the strings of `0x489280(type)` (a 0xc0-byte list of
  NUL-terminated strings), each a "TEXT" label at (240, 32 + 15i), attribs 0x411:

  | row | value |
  |---|---|
  | Cost, Statistics | `wsprintf("\n")`: blank |
  | Energy, Metal | `"%d"` of `_ftol` of the float `buildcostenergy` `+0x186` / `buildcostmetal` `+0x18a` |
  | Build Time | `"%d"` of the int `buildtime` `+0x1ea` (work units, not seconds) |
  | Max Velocity | `"%.1f %s "` (a trailing space) of (30 × (float)(maxvelocity 16.16 `+0x192` × 2^-16)) × 0.4, "m/s" |
  | Acceleration | `"%.2f %s"` of (30 × (float)(acceleration `+0x19e` × 2^-16)) × 0.4, "m/s/s" |
  | Turn Rate | `"%.0f %s"` of 30 × (u16 turnrate `+0x1ba`) × 360/65536, "deg/s" |

  The last three only when the bmcode byte `+0x22f` ≠ 0; a building gets "N/A" for each
  (`0x489475`). 30 is `0x4b6330()`, `[[0x51fbd0]+0xe8]`, set once at `0x49e98f`: the game speed
  does not change it. Constants: 2^-16 `0x4fd730`, 0.4 `0x4fd738`, 360/65536 `0x4fd740`; the
  printf is the MSVC CRT `0x4e42b0`. Nothing else is shown (no hit points, weapons, sight,
  energy make/use).
- `0x49fa90` then sets `ctx+0xcca`; the next update re-inits with flags|0x40 (`0x4aa0af`),
  which skips the per-gadget init (bit 1 only, `0x4a82f7`), so the added labels keep colour
  15 and attribs 0x411. NAME, read from the file, had its colour set to 0 by that init.

Emulated values (parser + `0x489280`):

| unit | energy | metal | build time | max velocity | acceleration | turn rate |
|---|---|---|---|---|---|---|
| armcom | 34125 | 29854 | 95897 | "14.4 m/s " | "1.80 m/s/s" | "172 deg/s" |
| corcom | 35838 | 23512 | 97852 | "12.8 m/s " | "1.92 m/s/s" | "170 deg/s" |
| armpw | 697 | 53 | 1452 | "21.6 m/s " | "1.20 m/s/s" | "185 deg/s" |
| armfav | 564 | 37 | 1465 | "36.0 m/s " | "0.48 m/s/s" | "82 deg/s" |
| corvamp | 6973 | 257 | 15924 | "144.0 m/s " | "4.20 m/s/s" | "102 deg/s" |
| armatlas | 2479 | 107 | 5500 | "84.0 m/s " | "0.48 m/s/s" | "21 deg/s" |
| armsub | 3724 | 1151 | 9894 | "25.2 m/s " | "0.18 m/s/s" | "42 deg/s" |
| armsolar | 760 | 145 | 2495 | "N/A" | "N/A" | "N/A" |
| corlab | 1250 | 680 | 7000 | "N/A" | "N/A" | "N/A" |
| corthud | 1161 | 147 | 2171 | "13.6 m/s " | "1.10 m/s/s" | "165 deg/s" |

NAME from the same parse: armcom and corcom "Commander", armsolar "Solar Collector", corlab
"Kbot Lab", corthud "Thud".

**Closing (`0x494220`, GUI events `0x4aa660..0x4aa7e2`).** An activated gadget sets `ctx+0x60`
to its index and calls the top GUI's handler; if `ctx+0x60` is still set afterwards the
manager calls the handler again with -1 (the closing call), re-inits with 2, pops the GUI and
frees it. The handler's closing call frees the picture (`0x4c6ac0`) and clears bit 11; DONE
(`0x49fd60`) plays allsound `smlbutton` (`0x47f1a0`) and returns, so the dialog closes; any
other gadget goes to `0x4ab0a0`, which resets `ctx+0x60`, and it stays. DONE is reached by a
click, by Esc (`0x4a9b90` maps 0x1b to escdefault, `0x4a9c09`) and by Enter (the focused gadget
or crdefault, `0x4a9c80`). A click outside does nothing (only the top GUI is hit-tested,
`0x4aa15f`), and F1 again stacks another dialog. While it is on top the GUIs beneath (the
sidebar) take no mouse input, so with a dialog up F1 over a build picture finds no gadget of
the top GUI and takes the world path, which over the sidebar has no unit: nothing opens. Ours
lets a press off the dialog through to the game; its release goes to the game too, even over
the dialog (a right-click order still issues on it, `0x5281ad`); only the release of a press
the dialog took is the dialog's.

**Engine.** `Act::UnitInfo` (F1 by default, rebindable; a watcher may use it) runs the rules
above on our frame: the build row's pictures, the selection's type portraits and the IDLE
BUILDERS icons count as build pictures; the resource bar, the selection panel and the order
page as other gadgets; the view's pick (`hoveredUnit`) and the minimap's dot as `+0x2cba`, with
`canPickUnit` (our sight sharing) and no cloaked unit of a player we do not share sight with.
The dialog is placed by the 0x1000 rule in the world view beside the side column (either side)
at UI SCALE, and drawn by the .GUI runtime. It does not follow retail in three ways the
owner chose (docs/ta-port-plan.md "Known deviations"): F1 with the dialog up closes it
instead of stacking another, the container is a plain dark panel with a stone bevel instead
of BackTile tiled, and Build Time is the game time one builder takes, not the FBI number.
At the owner's request it also shows what retail's does not: the container widens to 480 px
for a Sensors column (sight, radar, sonar, jammers) beside Cost / Statistics, and grows
down for a Weapons table (damage, range, reload, splash and notes per distinct weapon;
splash is the area pass 529dc0's whole-pixel radius aoe >> 1, "-" for aoe 16 and under,
whose hit on a unit hurts only that unit, 529c10), DONE under it; all as the sim applies them, distances in metres at 0.4 m a pixel
(`client/unitinfo.h` `sheet`).
Test: `unit_info_dialog`. Other differences: docs/ta-port-plan.md.

### 3.x Chat commands (`+NAME args`) [S]

A chat line that begins with `+` (after spaces) runs through the command table
(0x493e04 → 0x417b50 → executor 0x4b7900; names `_stricmp`, arguments `atoi`). The
table has three groups of 12-byte records {name, handler, group}, registered at
0x4195c4..0x4195d8:

- **Group 1 (always on), 0x501d38:** NoShake, Contour, ScrollSpeed, IFace, Give,
  CDPlay, CDStop, Sound3D, Shading, AntiAlias, Shadow, Dither, SwitchAlt, TShadow,
  FShadow, LOSType, Light, RCache, Selectable, MusicMode, Logo, ScreenChat, Gamma, Clock,
  NetStats, Sing, NoMetal, NoEnergy, BigBrother, Now, Drop, ShootAll, ShareMetal,
  ShareEnergy, ShareMapping, ShareRadar, ShareAll, ShowRanges, SetShareMetal,
  SetShareEnergy, Compression, BPS, SFX.
- **Group 2 (cheats), 0x501f48:** Radar 0x417090, ATM 0x4170c0, View 0x416b50, LOS
  0x416d50, Mapping 0x416d80, DoubleShot 0x417030, HalfShot 0x417060, NowISee 0x417540,
  Meteor 0x417760, MakePoster 0x417600.
- **Group 4 (developer), 0x501fd0:** AI, Control, Kill, IWin, ILose, Film, FilmSpeed,
  Assert, Assign, BurnAll, BurnOne, DebugBreak, DPrint, Edge, Include, Mem, MemDump, Move,
  PrintWeights, Profile, Reload, ReloadAIProfiles, Save, SeaLevel, Search, SelBoxes,
  Senderror, TreeDeath, Feature, ZBuffer. An unknown name goes to 0x417890 when the group
  is in the mask (0x4b78e0(4, …)).

The mask is 1, or 7 with developer mode (game +0x37f2f bit 1); it adds 2 when global
0x5091cc is set. That global is set at game start by game type (0x4971c7): a campaign 0,
a skirmish 1, and a multiplayer game the host's "Cheat Codes" box (LOUNGE2.GUI
`CHEATING`, option word bit 13, 0x49730f). Handler effects:

- **ATM** adds 1000 to the stored energy and metal of the *viewed* player (+0x2a43).
- **View n** sets +0x2a43 = n when n < 10 is a human or AI player (+0x73 ∈ 1..3) that
  is not watching (+0x146 ≠ 10). +0x2a43 drives the presentation: LOS, radar, the
  resource bar. Orders still use +0x2a42.
- **LOS** and **Mapping** toggle game +0x14281 bits 1 and 0 and take no argument.
  **NowISee** clears both. **Radar** toggles +0x37f2f bit 9.
- **DoubleShot** and **HalfShot** toggle +0x37f2f bits 7 and 8 independently. Damage
  (0x499dee) doubles on the first, then halves (`cdq/sar`) on the second.
- **Meteor**: retail-campaign.md §2.3.1. **MakePoster [w h | all]**: a map picture.

## 4. Fonts, palette and cursor (summary)

See §1.5 and §1.6. In short:
- Menus use `guipal.pal`, the `hattfont11` / `12` GAF fonts, and commongui / screen GAF art.
- In-game uses `palette.pal`, `armbutt` / `corbutt` / `console` FNT fonts, and the
  `ARMINT` / `CORINT` frame.
- Cursors come from `cursors.gaf`.

## Engine implementation spec (priority order)

**P0: GUI runtime (needed by everything)**
1. A TDF `.GUI` loader for types 0-7 and 12, with the field semantics and limits from §1.1.
   Ignore -51 / 0xCDCD filler. Rename the container to the file basename.
2. Placement per §1.2: negative container y anchors to the bottom, -1 / -2 centring, child
   coordinates relative to the container, and PANEL embedding.
3. The art resolver from §1.4: screen GAF `anims\<gui>.gaf`, `anims\<name>_gadget.gaf`, then
   commongui fallbacks (CHECKBOX / stagebuttnN / BUTTONS0 best-size group with resize). Frame
   selection per the table. `|`-split stage labels. Panel / BackTile / backdrop-PCX background.
4. Widgets:
   - button: push, stage-cycle, radio by `assoc`, latch, tab;
   - listbox with SLIDERS scrollbar;
   - textfield (TEXTINPUT 3-slice, `maxchars`);
   - slider (`range` / `knobsize`);
   - label (`link` → hover help);
   - surface: a hook for code-drawn content.
5. Keyboard: `quickkey`, `crdefault` (Enter), `escdefault` (Esc), `defaultfocus`.
6. Fonts: the FNT and GAF-font renderers. `guipal` for menus.
7. GUI sounds through allsound.tdf, the BGM drone, and the cursors.gaf cursor set.

**P1: play skirmish**
1. MAINMENU (`frontendx`): SINGLE / MULTI / EXIT.
2. SINGLE (`singlebg`).
3. SKIRMISH (`Skirmsetup4x`): code-drawn player rows with `skirmish.gaf`; option buttons;
   defaults from §2; the validation messages; persist the settings.
4. SELMAP popup (`DSELECTMAP2`; map list + minimap preview).
5. In-game frame (INT gaf, top and bottom bars per sidedata).
6. `<SIDE>MAIN2` / `<SIDE>GEN` / `<UNIT>n.GUI` sidebar: ORDERS / BUILD tabs, PREV / NEXT
   paging, download MENUENTRY merging with `_gadget` art, IGPATCH fillers.
7. Order buttons and their hotkeys.
8. TABMENU.
9. ARMOPT → EXITMENU (Exit to Menu / Exit Game).

**P2: campaign**
1. NEWGAME (`newcampaign4x`; side, campaign list, difficulty).
2. MSNBRIEF (`mbriefarm` / `mbriefcor`, planet GAF animations, scrolling text, narration toggle).
3. ENDMSN (`outcome0` / `outcome1`).
4. RESTART.
5. BRIEFING (`igmbrief`).
6. LOADGAME (load and save, with the two backdrops).

**P3: multiplayer**
1. SELPROV → TCP → SELGAME → NEWMULTI → LOUNGE2 (`battleroom`; plus LOGOSEL, VIEWMAP,
   RESTRICT2 / SAVELIST / LOADLIST).
2. In game: TALK2, SHARE, ALLIES, CONTROL, SCORE.
3. Afterwards: ENDMULTI and REPORT.

**P4: polish**
1. STARTOPT + MUSIC / SOUNDS / VISUALS / SPEEDS (+SELVMODE).
2. The in-game PREFS with the `*RT` pages.
3. HELP, UNITINFOx (done, §3.2), credits / intro, YESORNO / MSGBOX / CDCHECK.

**Open questions [U]:**
- Whether the retail front end switches to 640×480 or centres the screens. The GUIs are 640×480
  either way, so centre or scale.
- The `fontnumber` → font mapping.
- Front-end states 0xE / 0xF / 0x10 and the credits / intro paths.
- Who opens TABMENU (a key or the bottom bar).
- Whether `ARMMAIN.GUI` / `SAVEGAME.GUI` / `ANYMSN.GUI` are still used.

## Selection box (main view) [S]

A selected unit (`+0x110` bit 4) is drawn by the unit pass (0x4699c3..0x4699eb for
`(flags&3)==1`, 0x469b6d..0x469b8a otherwise) through 0x46a530, which draws only while
`G+0x37f2f` bit 2 is set (on at game start, 0x430e84; the developer code "SelBoxes",
handler 0x416e00, toggles it). The box is 0x4cb650 -> 0x4cb6a0's min/max over the
ROOT piece's own vertices (recurse 0; min/max start at 0, so the origin is inside; a
piece of 2 vertices or fewer adds none), with no padding. 0x467a50 takes its footprint
at the bottom -- (minX,minY,minZ) (maxX,minY,minZ) (maxX,minY,maxZ) (minX,minY,maxZ) --
turns each corner by the unit's angles (0x4b6cc0, unit+0x64..+0x68), adds the unit's
position and joins the four with solid lines (0x4be950) in `G+0xdd5` = `G+0xdcb[10]`:
guipal 10 (85,255,85), nearest palette.pal 233 (83,223,79). No animation. Kingdoms'
two counter-rotating dashed ellipses at 1.2x the same box are not TA's.
