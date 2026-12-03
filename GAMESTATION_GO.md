# Atari GameStation Go controls

The Linux OpenBOR build recognizes the GameStation Go's verified SDL joystick
GUID (`1900e97c010000000100000000010000`) and applies the following native
OpenBOR control profile to player one:

| Device control | OpenBOR action | Menu behavior |
| --- | --- | --- |
| D-pad | Move | Navigate |
| A (`b0`) | Attack 1 | Accept/start selected game |
| B (`b1`) | Jump | Open the log viewer |
| X (`b2`) | Special | Back/close the BGM player |
| Y (`b3`) | Attack 2 | Open the BGM player |
| Start (`b9`) | Start | Accept/start selected game |
| Home (`b25`) | Exit (`FLAG_ESC`) | Exit OpenBOR |

The D-pad is read as SDL joystick hat 0, not emulated keyboard input. Its
raw offsets are derived at runtime from the controller's reported button and
axis counts. Home is the device's verified raw SDL joystick button 25, which
OpenBOR receives through `SDL_JOYBUTTONDOWN` and maps to its regular
`FLAG_ESC` action.

OpenBOR's standard **Options -> Control Options -> Player 1 Controls** menu
still exposes all actions, including Exit. That saved profile is used for
other controllers. The GameStation Go's identified profile deliberately
overrides player one's gameplay bindings after it is loaded, so it always
uses the device layout above. Keyboard fallback remains available when no
controller input is held: arrows move, `A` attacks, `S` is Attack 2, `Z` and
`X` are extra attacks, `D` jumps, `F` is special, Enter is Start, and Escape
is Exit.

There are unavoidable menu overlaps because OpenBOR has no separate
menu-only action set: B/Jump opens logs and Y/Attack 2 opens the BGM player
from the launcher, while X/Special is Back. These bindings retain their
requested gameplay meanings once a PAK is running. The Home button is the
dedicated clean exit binding.

## Bundle layout and diagnostics

Copy the complete deployment directory without flattening its `lib` symlinks,
place game archives directly in its `Paks` directory, and launch
`./run-openbor.sh` from any directory. The launcher changes into the bundle
directory before starting OpenBOR: on Linux, OpenBOR searches `Paks`, `Saves`,
and `Logs` relative to its current working directory, not relative to the
executable path.

The launcher appends the launch working directory, visible PAK filenames, and
OpenBOR's stdout/stderr to `Logs/OpenBOR-launch.log`. If OpenBOR exits with a
nonzero status, the launcher prints and logs the status. A PAK is discovered
by its `.pak` filename (other than `menu.pak`); the log distinguishes
directory/layout problems from errors while loading a selected PAK.
