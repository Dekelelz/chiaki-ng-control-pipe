# The control pipe

This is an addition made in this copy of chiaki-ng on 24 November 2026. It is not part of the
official chiaki-ng and the official project does not support it.

Started with `--control-pipe <name>`, the program connects to the Windows named pipe
`\\.\pipe\<name>` and takes controller state from whatever program created that pipe. That state
is combined with the keyboard and with any real controller, the same way two controllers are
combined: it acts as one more controller. Without the option, nothing in this addition runs.

```
chiaki.exe --control-pipe my-pipe-name stream "<console nickname>" <console address>
```

Options go before the command. `<name>` is 1 to 128 characters of `A-Z a-z 0-9 _ -`. Windows only.

## Who can use it

Any program can, on the same PC. The program that wants to send input creates the pipe first and
then starts this one with the pipe's name. This program only ever connects out to that one pipe;
it opens nothing that others could connect to, and it does nothing over the network for this.

If you write such a program, protect your pipe: allow only your own Windows user, refuse remote
clients (`PIPE_REJECT_REMOTE_CLIENTS`), allow one instance, use a random name for every start,
and check that the process that connects is the one you started (`GetNamedPipeClientProcessId`).

The program reconnects by itself: if the pipe isn't there yet, or its owner goes away, it looks
for it again twice a second. Whenever the owner is gone, the state from the pipe is cleared, so
no button stays held.

## Messages

Both directions use the same frame: **type** (1 byte), **length** (1 byte), then **length** bytes
of payload. Numbers are little endian. A side that meets a type it doesn't know skips it.

### From the other program

| Type | Name | Payload |
|---|---|---|
| `0x01` | HELLO | `u8 version` (this document is version 5). Send it first; state is ignored until it arrives. |
| `0x02` | STATE | `u16 buttons, u8 l2, u8 r2, i16 left_x, i16 left_y, i16 right_x, i16 right_y` (12 bytes) |
| `0x03` | BYE | none. Lets go of everything; the connection may stay open. |
| `0x04` | SIGNIN | Version 2. `u8 part, u8 parts`, then up to 200 bytes: one part of the address PSN's sign-in page redirected to (it starts with `https://remoteplay.dl.playstation.net/remoteplay/redirect`). Parts in order from 0; a part out of order throws the parts so far away. |
| `0x05` | PICTURE | Version 4. `u8 on, u8 sharpness (0 to 100), i8 contrast, i8 colour, i8 brightness (each -50 to 50)`, and since version 5 also `i8 shadows, i8 highlights, i8 warmth, i8 tint, i8 dark, i8 bright` (each -50 to 50; not sent = 0): the picture controls, see below. Send it after HELLO and whenever it changes. |
| `0x06` | LINK | Version 4. 8 bytes: the PSN account's number, little endian (what Remote Play programs write in base64 as the "Account-ID"), then the 8 numbers the PS5 shows under Link Device, as ASCII digits. Links that PS5 to this PC, see below. |

**Buttons** use the common XInput bit layout, with the two bits that layout leaves free used for
the two buttons only a PlayStation controller has:

| Bit | Button | Bit | Button |
|---|---|---|---|
| `0x0001` | D-pad up | `0x0100` | L1 |
| `0x0002` | D-pad down | `0x0200` | R1 |
| `0x0004` | D-pad left | `0x0400` | PS |
| `0x0008` | D-pad right | `0x0800` | Touchpad click |
| `0x0010` | Options | `0x1000` | Cross |
| `0x0020` | Share / Create | `0x2000` | Circle |
| `0x0040` | L3 | `0x4000` | Square |
| `0x0080` | R3 | `0x8000` | Triangle |

**Triggers** are 0 to 255. Every change of a trigger value is sent to the console as its own
event, so prefer 0 and 255 over a stream of in-between values.

**Sticks** are -32767 to 32767; right is positive and **up is positive** (the program turns "up"
around for the console, which counts it as negative).

Send a STATE when something changes, and again a few times a second while nothing does.

### To the other program

| Type | Name | Payload |
|---|---|---|
| `0x81` | HELLO | `u8 version`. Sent as soon as the pipe is connected. |
| `0x82` | STREAM | `u8 on` (1 = the session is connected, 0 = it ended), `u8 reason` (a `ChiakiQuitReason`, 0 when on), then the console's reason as UTF-8 text, if any |
| `0x83` | RUMBLE | `u8 left, u8 right` |
| `0x84` | TRIGGERS | `u8 type_left, u8 type_right`, 10 bytes left, 10 bytes right (adaptive-trigger effects, as the console sent them) |
| `0x85` | HAPTICS | `u8 level`. Reserved; not sent yet. |
| `0x86` | BLOCKED | `u8 on`. 1 while this program holds all input back (its own menu is open), 0 when input passes again. Also sent once right after each STREAM with on = 1, with the state at that moment. |
| `0x87` | PIN | none. The console asks for its login PIN. |
| `0x88` | STAGE | Version 2. `u8 stage`, then UTF-8 text (up to 200 bytes). Sent once per change; the last one, and WINDOW if it was sent, again after every HELLO. |
| `0x89` | SIGNIN_URL | Version 2. `u8 part, u8 parts`, then up to 200 bytes: one part of the PSN sign-in address. Sent just before STAGE 2, and again with it after a HELLO. |
| `0x8A` | RENDERER | Version 3. `u8 way` (1 = Vulkan, 2 = OpenGL), `u8 chose` (0 = OpenGL was asked for or is the saved setting, 1 = this program chose OpenGL by itself for this run only, 2 = it chose OpenGL by itself and saved it; see below). Sent once the window knows how it draws, which is before its first picture, and again after every HELLO. |
| `0x8B` | RENDERER_LOST | Version 3, and only to a program whose HELLO said version 3 or more. UTF-8 text (up to 200 bytes): why Vulkan stopped working. This program closes after it and starts no copy of itself; see below. |
| `0x8C` | PICTURE | Version 4. `u8 state`: 1 = the picture controls are being drawn, 2 = this window can't draw them, 0 = off. Sent when that changes while a stream is shown, and again after a HELLO. |

**Stages:** 1 WINDOW (the window has shown its first picture, with either way of drawing), 2 SIGNIN
(PSN sign-in is needed: show the address from SIGNIN_URL), 3 SIGNED_IN, 4 SIGNIN_FAILED (text: why, with
any web address in it replaced by `<address>`: the address of a failed PSN request can hold a token),
5 LOOKING (the console list is showing and no PS5 was opened by itself; text: how many PS5s were found
awake or in rest mode, `0` or `2` and up), 6 WAKING, 7 LINKING, 8 LINKED, 9 CONNECTING, 10 ERROR (text:
the title and text this program showed), 11 LINK_FAILED (version 4; text: why LINK didn't work, as the
registration said it). A program that doesn't know a stage number can ignore it.

## Version 2: the sign-in in the other program's window

When the other program says version 2 or higher in its HELLO, and this program has no web view of its
own for PSN's sign-in page (the Windows builds), the PSN sign-in screen doesn't open the external
browser and shows no address to copy. It sends SIGNIN_URL and STAGE 2 instead, and says "Sign in to
PlayStation in the window that started this one." The other program shows that address in its own
window; the person signs in there, on PSN's own page, and the other program sends the address PSN
redirected to back in SIGNIN. This program then does what it does with a pasted address: it exchanges
the code for its PSN tokens itself, sends STAGE 3 or 4, and on success goes on to the console list.
Neither the person's password nor the tokens ever pass through the pipe; only the one-time redirect.
"Sign in another way" on that screen brings back the usual external-browser form. If the other program
hasn't said hello within 3 seconds, the usual form is shown as before.

## Version 3: the way of drawing

chiaki-ng draws with Vulkan, or with OpenGL after `--opengl` (which means "from now on": it is saved in
this program's settings) or after the player chose it under Settings > Video > Renderer Backend. It also
chooses OpenGL by itself when Vulkan can't start, and keeps OpenGL when the last start closed while it
was starting Vulkan. The other program's player never sees those settings, so:

- RENDERER tells the other program how the window draws in this run, and whether this program chose
  OpenGL by itself. It is sent as soon as the window knows, also when the window then shows nothing.
  `chose` is 1 when Vulkan could not start (no driver, no device): the saved setting is still Vulkan,
  and the next start tries it again. It is 2 when the last start closed while it was starting Vulkan:
  then OpenGL is saved, and stays until Vulkan is asked for again (next point). Any other value should
  be read as 0.
- Started with `--control-pipe`, without `--opengl`, and with the environment variable
  `CHIAKI_CONTROL_PIPE_RENDERER=vulkan`, this program puts its renderer setting back to Vulkan before the
  window starts: the way back from `--opengl`. It is an environment variable and not an option so that
  the same start also works with a build that doesn't know it (an unknown option would stop the start).
  The mark of a start that closed while starting Vulkan is not touched, so after such a start the
  window still chooses OpenGL by itself, and says so in RENDERER.
- When Vulkan stops working while the window is open (the device is lost, or the picture can't be put
  on the window for three seconds), chiaki-ng closes and starts a copy of itself that draws with OpenGL
  for that run. A copy is a process the other program did not start, and a pipe that checks who
  connects turns it away: a window that nobody can use. So when the other program's HELLO said version
  3 or more, this program sends RENDERER_LOST with the reason, ends the stream and closes without
  starting a copy. The other program starts it again, with `--opengl` if it wants what the copy would
  have done. With no other program attached, or an older one, the copy is started as before.
- Started with `--control-pipe`, the window doesn't show its "Renderer Fallback" dialog when it chose
  OpenGL by itself. RENDERER says the same, the reason is in the log, and the dialog's advice (Settings >
  Video) is not for a player whose other program decides the way of drawing at every start.

## Versions 4 and 5: the picture controls

chiaki-ng has many settings for how it draws, in its own menus. The other program's player never sees those,
so PICTURE offers ten plain ones, drawn in one pass over the finished picture at the size of the window
(`gui/res/shaders/PictureControls.glsl`), whatever video preset and upscaler are chosen. None of this
program's own settings is read or changed for it. Every control at 0 gives the picture back unchanged, and black
stays black. With `v` the number divided by 50, in the order they are drawn:

- **sharpness**: AMD's RCAS sharpening on the picture's brightness, at sharpness/100 of its full strength, and
  up to half of that where it finds noise instead of an edge.
- **warmth**, **dark**, **bright** (version 5): the colour of the light, above 0 towards orange and below 0 towards blue. With
  `s = smoothstep(0.2, 0.8, luma)`, the strength is `a = 0.3 * (warmth + 1.5 * dark * (1 - s) + bright * s)`, at most 0.7 either way.
  Orange: red goes up by `c * (1 + a) / (1 + c * a)`, green is multiplied by `1 - 0.4 * a` and blue by `1 - a`. Blue, with `a` as a
  positive number: blue goes up the same way, green is multiplied by `1 - 0.2 * a` and red by `1 - a`. So white gets the colour of the
  light, and nothing is cut off.
- **tint** (version 5): above 0 towards pink: red and blue go up by the same curve with `0.12 * v`, green is multiplied by `1 - 0.2 * v`.
  Below 0 towards green, with `v` as a positive number: green goes up with `0.2 * v`, red and blue are multiplied by `1 - 0.15 * v`.
- **shadows** (version 5): each channel becomes `c + k * v * c * (1 - c) ^ 3`, with `k` 1.8 above 0 and 0.9 below.
- **highlights** (version 5): `c + k * v * c ^ 3 * (1 - c)`, with `k` 0.9 above 0 and 1.8 below.
- **contrast**: each colour channel `c` moves by `0.7 * v` of the way to `smoothstep(0, 1, c)`.
- **brightness**: each channel becomes `c ^ (2 ^ (-0.6 * v))`.
- **colour**: the distance from grey grows or shrinks by `0.8 * v`; above 0, colours that are strong already get less.

On a window drawn in HDR only sharpness and colour are used, and on one drawn in linear light none of them.
When libplacebo can't run the shader on this PC's graphics card it goes on without it, and PICTURE says 2.

## Version 4: linking a PS5 without a PSN sign-in

A PS5 links a new device with two things: the 8 numbers it shows under Settings > System > Remote Play >
Link Device, and the number of the account that is signed in on it. The PSN sign-in finds the second by itself.
A player who would rather not sign in can give both to the other program, which sends them in LINK. This
program then registers the PS5 exactly as its Register Console screen does: at the one PS5 found awake on this
network, or, when none or several were found, at whichever answers (only a PS5 that shows its Link Device page
does). It says STAGE 7, then 8 and opens that PS5, or 11 with the reason. LINK can be sent at any time while no
stream runs; a second one while the first is still running is ignored. The account's number is used for this
and not kept, and it is not written to the log. How the other program learns it is its own business: this
program asks nobody for it.

Two things follow when this program was started with `--control-pipe`. With a PS5 already linked to this PC, the
PSN sign-in isn't asked for at the start, as playing on the same network doesn't need it. And opening a PS5 that
isn't linked, with no PSN sign-in saved, brings up the sign-in screen (on which the other program can offer
both ways) and not the form that asks for an account number.

## What it does not do

It does not record, replay or generate input by itself, it does not read the game, and it changes
nothing about how the stream, registration or sign-in work. While another program is attached to the
pipe, this program's own keyboard-as-controller and mouse-as-touchpad mapping stands aside, so input has
one source; its menus and shortcuts work as always. While this program's own menu is
open, input from the pipe is held back together with all other input.

Closing the window during a stream while it was started with `--control-pipe` ends the stream
properly and then the program itself, instead of going back to the console list. The "Action on
Disconnect" setting is not used then: no question is shown and the console is not put to sleep,
because the window may be closed by the other program and not by a person looking at it. This
holds for every way of closing it, the stream menu's close button included. A stream that ends any
other way (the console went to rest mode, the network dropped) still goes back to the console list.

Started with `--control-pipe`, the log describes the first picture of each stream once
("Control pipe: first picture ..."): its size, pixel format, colour range, colour space, primaries
and transfer, as the decoder reported them. Nothing is sent anywhere.

Started with `--control-pipe`, this program keeps its settings, registered consoles and logs under
its own name, `chiaki-ng-control-pipe`, instead of chiaki-ng's. A chiaki-ng installed on the same
computer is never read or changed, and a console has to be registered once for this program too.

Started with `--control-pipe`, the console list asks fewer questions, because one click in the other
program already meant "play": when no PSN sign-in is saved and no PS5 is linked yet, the PSN sign-in opens straight away instead
of the "Would you like to connect to PSN?" question (the Steam shortcut question isn't shown), and once
per run, when exactly one PS5 is found on this network (awake or in rest mode), it is opened as a
double-click would open it: connected, woken from rest mode first, or linked if it isn't yet. With two
or more, the player picks one as before. The log says "Control pipe: opening the one PS5 found". It
happens once per run only: after a stream ends, a wake that failed or a cancelled wait, the player picks, so
a PS5 put to rest from its own menu is never woken again by itself.
The one exception: when the first open had to link the PS5 (by PSN or with the PIN), the freshly
linked PS5 is opened once more right after, so a new buyer goes from sign-in to the game without a double-click.

One change in this fork applies with or without the pipe: when the console answers that Remote Play
is already in use, this program reports that at once and does not ask again. (Other failures before
the first connection are retried as before.)

Two fixes apply with or without the pipe: the `PSN Login` and `Public Lookup` buttons of the console
registration screen, and `Click to Paste URL` on the PSN sign-in screen, sat inside their text field and
outside its bounds, where Qt (6.12, the Windows builds) delivers no clicks: they lit up but did nothing.
They now sit beside the field. The registration screen's change is the one in the official project's
pull request #935.

## Licence

Like the rest of chiaki-ng: AGPL-3.0-only with the OpenSSL exception (`COPYING`). The code of this
addition is in `gui/include/controlchannel.h`, `gui/src/controlchannel.cpp` and
`gui/res/shaders/PictureControls.glsl` (its sharpening is AMD's, under the MIT licence printed in that file), with small hooks
in `gui/src/main.cpp`, `gui/src/streamsession.cpp`, `gui/include/streamsession.h`,
`gui/src/qmlbackend.cpp`, `gui/include/qmlbackend.h`, `gui/src/qmlmainwindow.cpp`, `gui/include/qmlmainwindow.h`, `gui/src/qml/Main.qml`,
`gui/src/qml/MainView.qml`, `gui/src/qml/PSNTokenDialog.qml` and `gui/src/qml/RegistDialog.qml`, each marked
"fork addition".
