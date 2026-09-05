# Sophia downstream development

This fork is a reference consumer for developing Sophia's generic native shell
protocol. It currently contains upstream Quickshell plus preparation notes and
a downstream crash-report destination. **No Sophia backend or native content
capability is implemented.** X11 remains Sophia's application priority.

## Protocol ownership

Sophia defines `sophia_shell_v1`; Quickshell implements an adapter to it. Qt/QML
classes, rendering integration, configuration and widget behavior stay here.
Sophia must have no Quickshell or Qt dependency, and another language or native
toolkit must be able to implement the same contract from its published wire
specification. Narthex remains the independent descriptor shell. Noctalia's
native implementation remains another source of requirements.

The canonical documents live in
[sophia-stack](https://github.com/sophia-org/sophia-stack):

- [Building on Sophia](https://github.com/sophia-org/sophia-stack/blob/master/docs/building-on-sophia.md)
  explains role ownership and frontend/toolkit independence.
- [Shell direction](https://github.com/sophia-org/sophia-stack/blob/master/docs/sophia-shell-v1-direction.md)
  distinguishes descriptor revisions 1/2 from future content capabilities.
- [Reference-client audit](https://github.com/sophia-org/sophia-stack/blob/master/docs/shell-reference-client-audit.md)
  owns the generic panel/popout requirements and prototype acceptance gates.
- [Common wire contract](https://github.com/sophia-org/sophia-stack/blob/master/docs/sophia-policy-ipc.md)
  owns framing, negotiation, epochs, outcomes, and recovery.

During preparation, local edits to those documents are reviewable in the
Sophia checkout before their publication. This file records the adapter's
work; it does not duplicate or override the contract.

Engine owns physical target selection, authoritative geometry, frame pacing,
composition and presentation. The blind WM owns spatial policy. A future
content shell rasterizes its own widgets and consumes only explicitly granted
shell events. It cannot read other clients' pixels or gain WM authority.

## Repository workflow

- `origin`: `git@github.com:sophia-org/quickshell.git`.
- `upstream`: `https://git.outfoxxed.me/quickshell/quickshell.git`.
- `master` retains upstream history; downstream work uses `sophia`.
- Audited base: `2d3b3e9c70ef380dff751b61d334dc88df016c29`.

Fetch canonical upstream and review its changes before merging `upstream/master`
into `sophia`. Record each adopted base and rerun the build/tests. Keep adapter
changes modular so upstream updates remain reviewable. Preserve upstream
licenses, attribution and contribution instructions. Any upstream submission
follows that project's human-submission policy; creating this fork submits no
upstream change.

## First adapter experiment

The later, separately admitted prototype is one panel and an anchored popout.
A button opens/closes the popout; a control changes only its own visual state.
An independent C client must exercise the same generic content and interaction
contract without Sophia or toolkit libraries.

The audit identifies two adapter seams: native shell IPC and Qt window/render
lifecycle. `ProxyWindowBase` currently creates native `QQuickWindow` backing
objects; the X11 panel module alone does not abstract this away. Examine screen
models, exposure, geometry, scale, input masks, popup parenting, local focus,
QML generation replacement and scenegraph teardown together.

Use [QQuickRenderControl](https://doc.qt.io/qt-6/qquickrendercontrol.html) as the
candidate for a bounded offscreen-rendering probe. Device initialization without
an X11/Wayland connection, content transfer, resource retirement and Engine-paced
updates still require evidence. A full Qt QPA plugin is outside preparation.
Cached client textures are the initial generic transport direction; FD/DMA-BUF
transfer needs measured necessity and a separately specified lifecycle.

Existing X11 functionality is useful compatibility coverage. Passing an X11
panel smoke or offscreen Qt tests does not prove a native Sophia backend,
GPU content transport, or physical presentation/input correctness.

## Build baseline on Void Linux

The native build uses GCC 14.2.1 and Qt Core/Quick/ShaderTools 6.11.1. Follow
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

The next preparation follow-up is to characterize popup movement with an
isolated display backend before reusing native-window behavior in the adapter.
Broader content implementation follows Sophia's explicit roadmap admission.
