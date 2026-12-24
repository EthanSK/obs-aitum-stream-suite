# Verified Aitum++ lessons

## Stop old Properties/Transform notifications before collection teardown

On 19 October 2026, switching `coffee shop coding` to `3000ad v3 new` reproduced
OBS's source-cleanup error even after the separate Qt cursor crash was fixed.
Temporary libobs ownership traces proved that `PropertiesDock::scene_item_remove`
queued `TransformDock::unsetItem` with a strong `OBSSceneItem` while the old scene
was being destroyed. That message outlived OBS's cleanup check and held the macOS
screen-capture source alive. Its final release appeared in Aitum's metatype
destructor inside `QQueuedMetaCallEvent`, after the failure dialog began.

Use the existing `SCENE_COLLECTION_CHANGING` / `SCENE_COLLECTION_CHANGED` events
to suspend old Properties callbacks during teardown. Cancel pending notifications
only on the three persistent Properties, Filters and Transform receivers and
clear their selected objects on the UI thread before OBS removes sources.
Callbacks can originate on OBS's destruction thread, so the collection-changing
flag is atomic. Resume ordinary selection/removal updates after the collection
loads. Never remove OBS's source-cleanup/data-corruption guard or add a timed retry
to conceal a retained reference.

`tests/test-scene-cleanup.py --qt-prefix QT_PREFIX` compiles the actual lifecycle
method and removal callback against Qt's event queue. It verifies cancellation of
already queued ownership, 100 teardown removals without retaining an item, normal
removal after loading, and absent optional dock receivers. Supplying
`--callback-ref 88487e55cd185fc9827dd555fae87ad6b069bc3f` reproduces the old
callback's failed ownership assertion. The separate screen-capture restart tests
must still pass; healthy capture must not be forcibly rebuilt.

## Check the Outputs toolbar at dock width

The OBS toolbar theme limits icon buttons. Qt treated `max-width: none` as zero
in the local override and elided the Start All Outputs label. Check the label
and arrow together, and keep Stop All in place when the pending label is shorter.

Run `python3 tests/test-start-all.py --qt-prefix QT_PREFIX` on macOS after
configuring the project. It compiles the production toolbar code with
offscreen Qt and records requests instead of connecting to OBS. Add
`--preview toolbar.png` for a visual check. The fixture uses the OBS dark theme icons.

Qt's split-button menu can be only a few pixels wide. Widening the menu
subcontrol alone overlaps the end of the label. Reserve space for it on
the main button too. Verify actual clicks at both corners, the centre and
just across the divider. A click near the right edge alone misses a tiny
target, and an incorrect split could start a broadcast.

For the local OBS++ 32.2.2 build with Qt 6.11.1, use that host's Qt dependency
directory as QT_PREFIX. When switching from the preset's older Qt, append
`-U 'Qt6*_DIR' -DQt6_DIR="$QT_PREFIX/lib/cmake/Qt6" -DQt6_ROOT="$QT_PREFIX"`
to the configure command. Check the linked Qt frameworks with `otool -L`.

## Recover an extra canvas when a profile loads during output shutdown

A saved canvas can exist without video. A profile and scene collection change
can finish before the previous recording stops. OBS 32 refuses a canvas
reset while video is active. OBS 33 permits it on an idle secondary canvas,
but Aitum++ still defers initialization while the main video is active. The encoder then sees 0 × 0. Rounding that up
to 8 × 8 never supplies the missing video.

Check the actual canvas and its dimensions when loading or updating the
dock. Retry pending work when video is idle and before the grouped start
queue takes the main output live. A healthy second canvas can be used while
the first stream is active. Never substitute the main picture or reset a
live canvas. Recovery restores video only. The user still starts the stream.

On macOS, run the isolated regression with the matching OBS source tree,
app frameworks, native dependencies and Qt directory.

```sh
python3 tests/test-output-canvas.py --obs-source "$OBS_SOURCE" \
  --frameworks "$OBS_APP/Contents/Frameworks" --obs-deps "$OBS_DEPS" \
  --qt-prefix "$QT_PREFIX"
```

It starts a private libobs context, uses a raw video callback to hold the
main video active, and checks real canvas dimensions and encoder binding.
Qt runs offscreen. The encoder is a stand-in and no service is contacted.

## Keep remote storefronts out of the workspace

Upstream exposed Extensions when the metadata response contained partners.
Its reset handler added custom browser docks without close buttons. Loading
an older Live layout left those new docks visible. The separate toolbar
dismissal expired after 14 days. Keep only the overlay availability flag
when updating from upstream. Ignore partner data before creating any widgets.
The two overlay URLs are local constants.

Run the workspace regression with the same paths as the canvas test.

```sh
python3 tests/test-workspace-promotions.py --obs-source "$OBS_SOURCE" \
  --frameworks "$OBS_APP/Contents/Frameworks" --obs-deps "$OBS_DEPS" \
  --qt-prefix "$QT_PREFIX"
```

The test uses Qt offscreen, libobs settings and synthetic feeds. Browser
creation is recorded in memory without visiting any web pages. Check both
a saved Extensions selection and a custom layout with the same name.

After an Xcode SDK change, a cached CMake compiler search path can cause
missing libc++ headers such as `fenv.h`. Reconfigure with `cmake --fresh`,
the current `xcrun --sdk macosx --show-sdk-path` as `CMAKE_OSX_SYSROOT`,
the matching SDK include path for curl and the intended Qt prefix.
