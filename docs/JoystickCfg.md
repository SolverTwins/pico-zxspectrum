# The joystick of each game: .cfg files

Read by picoSpectrum and picoSpectrum50. The same files as for the earlier version, based on fruit-bat's emulator.

A text file with the name of the game and the extension `.cfg`, in the same folder:

```
/zxspectrum/snapshots/Game.z80
/zxspectrum/snapshots/Game.cfg
```

It is read when the snapshot or the tape is loaded. Without a file the game gets a Kempston joystick, or the one
chosen in the settings (*Pad plays as*). The settings can also give a key to Start, X, Y, L and R.

```
# one setting per line, name=value
joy=sinclair1      # kempston, sinclair1 (67890), sinclair2 (12345), cursor (5678 0), qaop, none
up=q               # then, button by button, what is different
down=a
left=o
right=p
fire=space         # a, b, x and y at once
b=kfire+m          # two things together
select=keyboard    # Select always shows the keyboard here
machine=48         # tapes: 48 or 128. The tape then starts on its own when chosen
start=1,0          # typed one after another
auto=2,0           # typed when the snapshot has been loaded
autowait=100       # after so many frames (50)
p2.joy=sinclair2   # the second pad: p2. before any of the above but auto
```

* Buttons: `up down left right a b x y l r select start`, and `fire`.
* `keys=OPQAM`: five keys at once, in the order left, right, up, down, fire. Also `keys=o,p,q,a,space`.
* Keys: letters, digits, `enter`, `space`, `caps`, `sym`. Kempston: `kup kdown kleft kright kfire kfire2`. `none`: nothing.
* `name: value` and `name value` are read as well, `#` and `;` start a comment, and capitals do not matter.
* `joy=` sets every button, so it goes first.
* A line that is not understood is skipped.

## RetroArch files

Without a `.cfg`, a `.opt` file with the name of the game is read: the options of RetroArch's Fuse core (`fuse_joypad_up = "q"`, `fuse_machine`). Buttons that say `<none>` are Sinclair 1, with B as Up, as RetroBat sets them.

## Other buttons

Without a file Start is Enter, L Enter, R Space, and Select shows the on-screen keyboard. Select + Start opens the settings.
