# Advanced controls files

Normal controls work without these files. For individual N64 buttons and directions, copy
[controls.example.txt](controls.example.txt) to `sdmc:/3ds/ctr64/controls.txt` and uncomment or
write the overrides you want. This file is optional and is never written by the controls menu.
Changes load the next time a game starts.

For a particular game, use `sdmc:/3ds/ctr64/controls/<ROM id>.advanced.txt`. The ROM id is the
same name used by its existing controls file: use **Controls > START Game** once to create
`controls/<ROM id>.txt`, then use that name with `.advanced.txt` instead of `.txt`. The id also
appears in `core.log` and the game's `jit/` list filename. The shared advanced file loads first;
the game's advanced file replaces only the outputs it mentions. Existing menu controls and
per-game menu controls are applied before either file. You do not need a menu controls file to
use a game's advanced file.

Each line is `N64 output = 3DS input`. Whitespace is optional; `#` starts a comment. Names are
case-sensitive. A repeated output uses its last value. Unlisted outputs retain the normal menu
mapping or the shared advanced override. `none` disables an output; `default` removes an
advanced override and restores that output's normal menu mapping, including in a game file.
A blank or comments-only file changes nothing.

| N64 outputs | Names |
| --- | --- |
| Buttons | `A`, `B`, `Z`, `L`, `R`, `Start` |
| C buttons | `C-Up`, `C-Down`, `C-Left`, `C-Right` |
| D-pad | `D-Up`, `D-Down`, `D-Left`, `D-Right` |
| Control stick | `Stick-Up`, `Stick-Down`, `Stick-Left`, `Stick-Right` |

| Physical 3DS inputs | Names |
| --- | --- |
| Buttons | `A`, `B`, `X`, `Y`, `L`, `R`, `ZL`, `ZR`, `START` |
| D-pad | `D-Up`, `D-Down`, `D-Left`, `D-Right` |
| Circle Pad | `CPad-Up`, `CPad-Down`, `CPad-Left`, `CPad-Right` |
| C-Stick | `CStick-Up`, `CStick-Down`, `CStick-Left`, `CStick-Right` |

ZL, ZR and C-Stick inputs require a New 3DS. Select and bottom-screen touch remain reserved
for opening the menu; system buttons remain under the system's control.

Use `+` for alternatives: `Z = L + ZL` means either button, matching normal control mappings.
It does not require holding both. Any input may drive multiple outputs. A source is not
removed from its original action automatically: disable that output with `none`, or remap it.

When a stick direction supplies an N64 button, it uses the system's directional threshold.
When it supplies an N64 control-stick direction, it retains analog magnitude. Physical buttons
supply full deflection. The menu's stick range also applies to remapped stick directions.
Opposing stick or C-button directions cancel equally strong inputs. Menu navigation uses the
normal 3DS controls, regardless of these mappings. The Controls header shows **file overrides**
when any are active; edits made in the menu still affect only the underlying normal mappings.

For example, assign B to C-Down, remove B's old action, and rotate the main stick's axes:

```ini
C-Down = B
B = none
Stick-Up = CPad-Left
Stick-Down = CPad-Right
Stick-Left = CPad-Down
Stick-Right = CPad-Up
```

A game can then change only two of those outputs:

```ini
C-Down = ZR
B = default
```

A malformed line or unknown name rejects that entire file, preserving the earlier layer.
`core.log` records the filename and failing line. Lines must be shorter than 511 characters.
Delete or rename the files to return to normal menu controls. Menu reset and START Game/All
never modify these hand-edited files.
