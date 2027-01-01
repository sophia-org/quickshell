# Sophia downstream development

This fork is a reference consumer for developing Sophia's generic native shell
protocol. It currently contains upstream Quickshell plus preparation notes and
a downstream crash-report destination. **No Sophia backend is implemented
yet.** The plan below starts one.

## Protocol ownership

Sophia defines the shell role and its file contracts. Quickshell implements an
adapter to them. Qt and QML classes, rendering, configuration and widget
behaviour stay here. Sophia has no Quickshell or Qt dependency, and nothing
specific to this fork goes into the Sophia tree. Another toolkit can
implement the same contract from the published wire specification.

The adapter links the installed
[C SDK](https://github.com/sophia-org/sophia-desktop-sdk-c) through its public
headers. The SDK is the 9P client: it carries the record codecs, the pixel
source mapping and the loan and credit handling. The adapter does not write
them again.

The contracts it follows, in the [Sophia repository](https://github.com/sophia-org/sophia):

- [Building on Sophia](https://github.com/sophia-org/sophia/blob/master/docs/building-on-sophia.md) for role ownership.
- [Shell files](https://github.com/sophia-org/sophia/blob/master/docs/sophia-shell-files.md) and the
  [pull profile](https://github.com/sophia-org/sophia/blob/master/docs/sophia-shell-pull-v1.md): a bar with one popout,
  drawn by the client into a sealed memory source. Shell revision 19.
- [Shell revision 20](https://github.com/sophia-org/sophia/blob/master/docs/sophia-shell-r20.md), a draft that no host
  offers yet: hover, press, drag and steps by target, and a click-through
  overlay.
- The decisions on [one transient owner](https://github.com/sophia-org/sophia/blob/master/docs/notes/decisions/p7n4xw9c-let-one-component-at-a-time-hold-interactive-transients.md),
  [keys in a popout](https://github.com/sophia-org/sophia/blob/master/docs/notes/decisions/207bij6b-let-a-popout-hold-the-keys-while-the-user-types-in-it.md),
  [named openings](https://github.com/sophia-org/sophia/blob/master/docs/notes/decisions/ei8cndcv-let-a-key-or-a-granted-caller-ask-a-component-for-a-named-opening.md)
  and the shared theme, which have no contract yet or no host.

Engine owns input, geometry, frame pacing, composition and presentation. The
blind WM owns spatial policy. A shell component draws its own widgets and
receives only what its grants allow. It cannot read other clients' pixels,
learn pointer coordinates or gain WM authority.

## Repository workflow

- `origin`: `git@github.com:sophia-org/quickshell.git`.
- `upstream`: `https://git.outfoxxed.me/quickshell/quickshell.git`.
- `master` retains upstream history; downstream work uses `sophia`.
- Audited bases: `2d3b3e9c70ef380dff751b61d334dc88df016c29` (2026-09-05),
  `9b0f339b19057f4731bf3b48293307d7ef241671` (2026-12-31).

Fetch canonical upstream and review its changes before merging `upstream/master`
into `sophia`. Record each adopted base and rerun the build/tests. Keep adapter
changes modular so upstream updates remain reviewable. Preserve upstream
licenses, attribution and contribution instructions. Any upstream submission
follows that project's human-submission policy; creating this fork submits no
upstream change.

## Portability

A desktop built on this adapter has to run wherever Sophia runs. The adapter
therefore draws through Qt's offscreen platform and talks to Sophia through
its SDK, and uses no Wayland, X11 or Linux interface on the path a bar needs
to start. Two things are Linux-only today and are kept behind seams:

- **The picture hand-off.** The pull profile passes pixels in a sealed
  memory file, which Sophia's Session serves on Linux x86-64 only. The
  adapter keeps that in one place, so that another host's hand-off replaces
  it without touching rendering or input.
- **Quickshell's services.** PipeWire, the system tray and the other D-Bus
  services are optional modules. A shell must start without them.

## The adapter

One module, `src/sophia/`, beside `src/wayland/` and `src/x11/`. It is not a
Qt platform plugin. Qt runs on its stock `offscreen` platform, and the module
registers `PanelWindow` when an environment variable says that Sophia started
the process.

**First milestone:** one QML bar and one popout on a disposable Sophia
desktop, opened and dismissed by clicks.

Steps, each ending in signed commits pushed to `origin/sophia`:

1. **Offscreen render probe, no Sophia connection.** `ProxyWindowBase`
   assumes a natively shown `QQuickWindow`, and exposure, polish and popup
   display depend on visibility. Give `ProxiedWindow` a constructor that takes
   a `QQuickRenderControl`, drive polish, sync and render with the software
   backend into a `QImage`, and check the incubation controller, which follows
   the render loop that a render control bypasses. Exit: a test renders a known
   panel under `QT_QPA_PLATFORM=offscreen` and compares pixels.
2. **Bind the SDK and show the bar.** Waits for the C SDK to publish the pull
   profile for its ordinary session. One output, as the profile requires.
3. **Targets and clicks.** Sophia reports that a target was activated and
   never a position. Declare a target for each visible, enabled item that
   accepts mouse buttons, at most 64, and turn an activation into a press and
   release at the item's centre.
4. **The popout.** A popup's anchor becomes a popout allocation request, and
   a dismissal hides the popup.
5. **Run it** on a private display with a build of Sophia from its checkout.

What a bar cannot do until Sophia's side exists: hover styling and sliders
(revision 20), text fields and key-opened popouts (the two decisions above),
a second output, and GPU rendering.

A passing offscreen test or an injected click proves the software path. It
proves nothing about a physical display, pointer or keyboard.

## Build baseline on Void Linux

The native build used GCC 14.2.1 and Qt Core/Quick/ShaderTools 6.11.1 in
September and Qt 6.11.2 in December. Follow
[BUILD.md](BUILD.md) for dependencies and rebuild when Qt changes: Quickshell
uses private Qt APIs. Void's
[package recipe](https://github.com/void-linux/void-packages/blob/master/srcpkgs/quickshell/template)
provides the distribution-specific dependency starting point. The SPIR-V tool
package is named `SPIRV-Tools` on Void.

From this checkout:

```sh
cmake -S . -B build/sophia-baseline -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
  -DDISTRIBUTOR=Sophia-Development \
  -DCRASHREPORT_URL=https://github.com/sophia-org/quickshell/issues/new
cmake --build build/sophia-baseline --parallel 6
env -u DISPLAY -u WAYLAND_DISPLAY \
  QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
  ctest --test-dir build/sophia-baseline --output-on-failure
```

Default upstream features remain enabled, including X11, Wayland and services.
No install step is needed. CMake's unset QML-install-directory warning is
expected for this local-only build. The pinned Nix environment remains an
alternative: prefix configuration/build/test commands with
`nix --extra-experimental-features 'nix-command flakes' develop --no-write-lock-file --command`.
The first Nix attempt on this host stopped before configuration because
`/var/nix/daemon-socket/socket` was absent; the operator supplied Void packages
instead. The flake lock was not changed.

## A bar on each output

This is a trial of shell revision 22. It needs a C SDK installed with
`OUTPUT_BAR=1`, in a prefix of its own that `PKG_CONFIG_PATH` names, and a
Session that asks for a bar on each output. Such an SDK has
`sophia_shell_output_bar.h`, and the build takes up `src/sophia/outputs.c` when
it finds that. With another SDK, or where Session supplies one pixel source,
there is one bar as before.

One process and one connection then serve up to three bars. Sophia's outputs
are the entries of `Quickshell.screens`, so a shell needs nothing of its own:

```qml
Variants {
  model: Quickshell.screens
  PanelWindow {
    required property var modelData
    screen: modelData
    // ...
  }
}
```

- A screen has the size of the output's desktop, and `devicePixelRatio` is how many
  pixels one unit of it has. Sophia tells a shell neither the
  connector nor the position. So the name is `sophia-` and Sophia's number for
  the output, and `x` and `y` are 0.
- There is no screen before Sophia has said which outputs there are. An output
  that changes its size or scale, or comes back, is a new screen.
- All bars share one popup: opening one closes the other.
- `SophiaWorkspaces.workspaces` has those of every screen. `screen` of each is
  the name of its screen.
- A bar and its popup are drawn at the scale of their screen, and sizes in QML are
  in units of the desktop. So a bar that is 26 high has 52 rows of pixels at
  scale 2, and takes as much of the desktop as one at scale 1.
- A popup's picture is at most 2,048 pixels a side and the bytes that Session
  allows, now 2 MiB. At scale 2 that is 131,072 units of area, such as 512 by 256. A
  larger popup is not shown.

With one bar on one output, pictures are still drawn at scale 1, and so is the
application launcher.

`test/outputs.cpp` runs the Qt side with two outputs. With `SOPHIA_TEST_SDK`,
`test/outputs_session.c` runs `outputs.c` and the real SDK against a scripted
Session. Neither has met Sophia's own Session yet.

## The application launcher

Session starts the launcher as a component of its own, so it is a second
Quickshell process with its own configuration. A process has one role: it is
the launcher if Session launched it without `SOPHIA_SHELL_BAR_THICKNESS`, which
only a bar, dock or edge gets. No panel or popup is shown in it.

It is in every Sophia build. It needs a C SDK with `sophia_shell_launcher.h`.

```qml
import Quickshell
import Quickshell.Services.Sophia

SophiaLauncherWindow {
  implicitWidth: 644
  implicitHeight: 480
  color: "transparent"
  // ... for each application shown:
  // SophiaLauncherRow { anchors.fill: parent; slot: app.slot; selected: isCurrent }
}
```

- `SophiaLauncher` has `opened`, `query`, `cursor` and `applications`, each
  application with `slot`, `label`, `keywords` and `available`. Its signals are
  `previous`, `next`, `previousPage`, `nextPage`, `first` and `last`.
- Sophia sends edits and never keys. The adapter applies those that change the
  text. Escape, Enter and clicks on a row are Sophia's own: it closes the
  launcher or starts the application, and the shell hears only that it closed.
- `SophiaLauncherRow` marks what shows an application. Sophia refuses a picture
  with a row that is not available, is there twice or overlaps another, so
  those are left out, and so are rows after the first 32. It also wants one row
  selected. If none that can be seen is, no rows are sent and Enter does nothing.
- The window is asked for in the middle of the screen, at its implicit size
  when the launcher opens. It is at most 1,024 pixels a side, 4 MiB and half of
  the screen, and keeps its size until the launcher closes. Bind the implicit
  size directly: one that only a layout's next pass knows comes too late.
- A picture is drawn right after the edits that it shows, so an animation would
  be caught at its start. Each later change is another picture, for which
  Sophia gives the keys anew. Animate nothing, not even the cursor.
- While it is closed it draws nothing and has no timer.

Session reads the applications once at its start. A program installed later is
in the launcher after the next login. There are no icons in the list.

With `-DSOPHIA_TEST_SDK=<source of the SDK in use>`,
`src/sophia/test/launcher.c` runs `launcher.c` and the real SDK against a small
Session on a socket: opening, typing, Enter, a click, closing, opening again, a
new list while open, refused space, a cancelled loan, a refused picture, a lock
during a loan and typing faster than pictures. `launcher_window.cpp` runs the Qt
side. The launcher has run in Session
guests, with typing, the mouse, a lock and many openings. It has not run on a
real screen yet.

## Results retained on 2026-12-31

**Workspaces.** They ran in a Session guest on 2026-12-31. The bar's connection already carries
them: `Quickshell.Services.Sophia` has `SophiaWorkspaces.workspaces`, each with
`name`, `active`, `occupied` and `urgent`. Sophia changes workspace only for a
click that the user made on that workspace's own target, so there is no
function for it. A `SophiaWorkspaceArea` laid over what shows a workspace makes
that target. It lies above every other item, because Omarchy's bar covers each
widget with one press handler, and no item sees the click. The wheel does
nothing: it needs a permission that the bar does not have.

**A panel that Sophia cannot show.** Sophia gives the bar one strip that
reserves the top edge. Every other `PanelWindow`, a second such strip too, is
shown nowhere. Under Session the adapter says so once for each and does not draw
it. The window and its items
still exist, because the shell's own QML makes them.

**A popup as the bar's popout.** It ran in a Session guest on 2026-12-31.
`PopupWindow` anchored to the bar is shown as Sophia's one popout. The newest popup closes
the one before it. Sophia opens a popout below the bar and keeps it on the
output, so only the anchor's left edge and the gap below the bar are used. It
is at most 1,024 pixels a side and 4 MiB, and its size and place are
fixed while it is open: a popup that changes either is closed and opened again.
One without a size waits for it. A popup on a popup
is hidden with a warning. When Sophia ends a popout (a press outside, a lock,
the launcher or a refusal), the popup hides, its `closed` signal is sent and
an active `HyprlandFocusGrab` that lists it sends `cleared`. Sophia uses up
the press outside, so going from one popup to another by the bar takes two
clicks.

`src/sophia/test/session.c` runs `session.c` against a small fake Session that
checks each request and frame. `src/sophia/test/bar.cpp` runs the Qt side.
Neither shows how a real Session answers.

**A bar on a running Sophia.** The module links the installed C SDK
(`sophia-desktop` through pkg-config) and, when Session's launcher has
supplied its descriptors, signs in as the bar on the protected pull path.
`session.c` follows the SDK's own panel example. The
first visible panel that reserves space and is anchored as a strip along one
edge becomes the bar. Its picture is copied into the lent source at the
granted size, its clickable items go out as targets and a click comes back as
a press and release at the centre of the target's rectangle. Sophia refuses
overlapping targets and Qt's items nest, so the item on top keeps its whole
rectangle and one beneath keeps what is left of its own. On SIGTERM the
session closes and Quickshell leaves by its own quit path with status 0.

In a KVM guest, with Session built for the popout profile, Quickshell loaded
Konche's copy of Omarchy's shell as the `bar` component. Session logged
revision 19 with capabilities `0x30040783`, granted 1280 by 26, and the
guest's screen showed the workspace numbers, the day and time and the
widget slots. An injected click was accepted as target 5. Logout ended with
`exit=success` and `desktop exit=0`. The evidence is in
`~/.local/state/sophia/development-evidence/quickshell-konche-guest-20261231`.

What that run needed, and what it does not show. Omarchy's bar takes its
list of widgets from `shell/services/scan-plugins`, a Perl script: without
Perl the bar is transparent and empty. The component sees a private `/tmp`
in which the home directory that Session names may be absent, so the wrapper
makes one. Fonts had to be supplied with `FONTCONFIG_FILE`; the icon font
was not there, so the icons drew as boxes. The run had one output at scale 1,
no popout, no hover and no keys. Nothing checked what the click did inside
the shell. Injected input proves the software path only.

The order in which C evaluates a call's arguments is unspecified. Passing
`sophia_ss_panel_open(..., &ticket)` and `ticket` to one call, as the SDK's
example does, read the ticket before it was written in this build.

**A build without Wayland or X11.** Configured with `-DWAYLAND=OFF -DX11=OFF
-DI3=OFF -DSOPHIA=ON` in `build/sophia-portable`, Quickshell builds and its
12 suites pass offscreen. In such a build the Sophia module supplies small
`Quickshell.Wayland` and `Quickshell.Hyprland` modules of its own, under
`src/sophia/compat/`, so that a shell written for those two still loads
unchanged. The first accepts the layer-shell values set on a panel (layer,
namespace, keyboard focus, cursor shape) and keeps them on the panel; nothing
reads them yet. The second answers the Hyprland names with empty lists and
commands that do nothing. A build with the real modules gets neither.

Omarchy's Quickshell shell (its `quattro` branch, unmodified) loaded on that
build in an empty home directory and reached "Configuration Loaded" with no
failed component. What it still reported: `ToplevelManager` is not defined,
two Hyprland signals the stand-in lacks, a missing default `shell.json`, and
six commands that were not installed. The stand-ins have no test of their
own beyond that load.

With `OMARCHY_PATH` pointing at the whole Omarchy tree, so that the shell
finds its defaults, the bar draws: an 800 by 26 picture with workspace
numbers 1 to 5, the day and time, and seven icons, on a transparent
background. `QS_SOPHIA_DUMP_DIR` names a directory in which each Sophia panel
keeps its newest picture as a PNG file, which is how the picture was taken.
None of Omarchy's own commands were on the path, so every part of the bar
that asks one of them showed its empty state. The lock plugin and the voice
plugin failed on `WlSessionLock` and `IdleInhibitor`, which the Wayland
stand-in does not have.

**A panel window without a connection.** With `SOPHIA_SHELL_9P_SOCKET` set,
the module registers `PanelWindow`. Such a panel is never shown natively. It
spans its output along an axis anchored at both ends, draws when its scene
changes and emits each picture that differs from the last. The built
`quickshell` loaded a configuration with one `PanelWindow` under the
offscreen platform in that mode, and refused the same file with "No
PanelWindow backend loaded" without the variable. Its log says that the
render loop has no animation driver. Asynchronous loading still completes:
a configuration with an asynchronous `Loader` of 200 items and a
`LazyLoader` finished both in that mode, driven from the event loop. The panel's edge,
exclusive zone and margins are stored and not yet sent anywhere.

**Targets and clicks without a connection.** `src/sophia/` (CMake option
`-DSOPHIA=ON`, off by default) collects a window's clickable items with
their bounds and turns an activation into a left click at an item's centre.
Its test covers hidden, disabled, nested, off-window and partly visible
items, the limit, and a click that reaches a `MouseArea`. It does not yet
respect clipping by an ancestor or an item covered by another. Nothing
connects it to Sophia yet.

**Step 1, the offscreen render probe, passes.** `ProxiedWindow` has a second
constructor that takes a `QQuickRenderControl`. A `ProxyWindowBase` whose
`createQQuickWindow()` uses it is shown and reloaded as any other, so
visibility and polish behave as before, and it is drawn only when asked:
`grabWindow()` returns the picture from the software backend.
`src/window/test/offscreenrender.cpp` renders a panel with one rectangle,
compares pixels, changes the rectangle and compares again. It does not cover
the incubation controller, a reload across generations, or a popup.

Base: upstream `9b0f339b19057f4731bf3b48293307d7ef241671` merged into `sophia`.
Qt 6.11.2.

- Native Debug build with tests enabled: passed.
- Qt offscreen and software CTest: 8 of 9 suites passed on the merged base,
  as in September, and **all 10 pass now**. `TestPopupWindow::moveWithParent`
  failed because a popup follows its parent at the next polish, and the test
  compared within the same call. Printed positions showed the popup at 12
  before an event loop turn and at 20 after one. The test now waits with
  `QTRY_COMPARE`. The popup code is unchanged.
- Log: `build/sophia-baseline/a0-2026-12-31.log`, a build artifact.

## Results retained on 2026-09-05

- Native Debug build with tests enabled: passed all 1,361 initial build steps.
- Qt offscreen/software CTest: **8 of 9 suites passed**. The popup suite's
  `TestPopupWindow::moveWithParent` failed at
  `src/window/test/popupwindow.cpp:115`: actual x = 12, expected x = 20.
  Across the suites QtTest reported 68 passes and one failure, including
  setup/cleanup rows.
- A focused run of that same case with `QT_QPA_PLATFORM=minimal` also failed:
  actual x = 10, expected x = 20. No test or production source was changed to
  suppress it. Whether it also fails under an isolated X11 server is untested;
  its cause is not established by these runs.
- The build emits upstream warnings about return paths, Qt deprecations,
  PipeWire initializers, and precompiled headers. They remain baseline debt.
- Local build log: `build/sophia-baseline/build.log`; complete test log:
  `build/sophia-baseline/Testing/Temporary/LastTest.log`. These are build
  artifacts, not checked-in claims of native shell conformance.

Task limit. A protected Sophia login gives a bar 24 tasks and 128 MiB. With
Qt's default pool the bar reached that task limit on 4 processors, and Session
then failed its cleanup at logout. The plugin caps the pool at two threads.
In the guest with 16 processors the bar peaked at 20 tasks and 79 MiB, with
no limit event (`quickshell-konche-guest-20261231`, runs 110427 and 110615).

Children. A shell that starts many programs at once can pass the task limit
for a moment, which is enough for Session to fail its cleanup. Setting
`QS_MAX_PROCESSES` bounds how many children of `Process` run together; the
rest wait their turn. With a bound of two, the guest's bar peaked at 14 tasks
on 4 and on 16 processors (runs 111358 onward).

Session signs in only the process that it started, so the bar must be process 1
of its sandbox and cannot run under a shell. It collects the children that
detached and stopped commands leave behind.

Nix. `nix build .#sophia` builds this variant with no Wayland, X11, Hyprland
or I3, against the C SDK revision that the flake names.

Bar and connection. Each target keeps its id for as long as its item lives. A
click is delivered only when the clicked item is still on top at that place.
When the bar's panel goes away, as on a reload, another panel that qualifies
takes over on the same connection; with none, the bar's space is drawn empty.
Changing only whether an item is enabled, with no change to the picture, sends
no new targets, but the check at delivery still applies.

`QS_MAX_PROCESSES` bounds starts within two seconds, not the number of
children: a child that stays gives its place back. Detached processes are not
counted. A shell's long-lived children therefore count against the 24 tasks.

**Host services.** `src/sophia/services/` reads processor, memory, battery,
volume and network facts from Sophia's
[services role](https://github.com/sophia-org/sophia/blob/master/docs/sophia-service-files.md).
`import Quickshell.Services.Sophia` gives the singletons `SophiaSystem`,
`SophiaBattery`, `SophiaVolume` and `SophiaNetwork`. Each has `available`, which
is false without a grant or a provider, during a lock, and on a host that cannot
supply the service. An unknown number is -1, never 0.

The reader starts when Session sets `SOPHIA_SERVICE_9P_SOCKET`. It signs in on
the launch channel as soon as the bar's own login is done, because Session
allows ten seconds from launch to the end of negotiation. It then has its own
connection and runs from the event loop, with no threads and no children. If
that connection ends, the values become unavailable and the bar carries on. It
does not sign in again. Being connected makes the providers sample, so grant
only the services that the shell shows. It does not support
`SOPHIA_SERVICE_9P_FD`.

**Volume controls, not yet run in a Session.** With `service-actions "volume"`
in the profile, `SophiaVolume` can set a level, mute and choose the default
device. Each change names the target and the device that were shown. One is
outstanding at a time. Until it ends, only the newest one waits for each
control, and what waits is dropped when the devices change or the screen locks.
None is sent twice, whatever its result, and the properties follow only the next
`volume` object. The contract does not tell a reader that it has no such grant.
The first refusal does, and after it nothing can be changed.

`src/sophia/test/services.cpp` runs both logins and the reader against a fake
Session in the same process. It proves nothing about Sophia's own Session.
