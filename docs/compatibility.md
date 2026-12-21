# Windows reference and Linux implementation

The Windows reference was the public Studio package for version `0.751.0.7511598`, obtained from the WindowsStudio64 version endpoint and the Roblox CDN. The analysis covered the PE headers, imports, distribution manifest and organization of the menu and reflection metadata. The executable was never run. No vendor executable, artwork, shader or private source file is part of this repository.

| Observed boundary | Native implementation |
| --- | --- |
| x86-64 Windows GUI, Qt 5 Core, Gui, Widgets, Network and Xml | Linux ELF, Qt 6 widgets and networking |
| Qtitan docking and office-style controls | Qt dock windows and a compact action bar |
| D3D11 and DXGI imports | OpenGL 3.3 core viewport |
| Separate console executable for Studio MCP | A stdio server with a local editor connection |
| Class and property metadata, menus and separate plugin packages | Reflection database, native actions and explicit capability checks |

Imports identify dependencies. They do not describe the engine's algorithms, physics or networking. Matching the reflection version helps interpret serialized data, but cannot establish full runtime parity. The design is an independent implementation guided by the [Studio reference](https://create.roblox.com/docs/studio/overview), [class API](https://create.roblox.com/docs/reference/engine/classes) and [rbx-dom](https://github.com/rojo-rbx/rbx-dom).

## Verification approach

1. Read a place into a typed instance tree. Keep non-visual instances and properties in the document even if the viewport cannot display them.
2. Exercise edits, including invalid requests, and check history and references.
3. Save to a disposable path and read it again. Compare hierarchy, transforms, scripts, typed attributes and links.
4. Exercise MCP with a real client over standard I/O and compare the resulting project with the desktop view.
5. Exercise the desktop under Linux with an OpenGL context. Check both interface languages.
6. Verify cloud requests without publishing private content or storing a key in the repository.

## File tests

Run `python3 tests/corpus.py target/debug/rsl-engine /path/to/rbx-test-files` against [the external corpus](https://github.com/rojo-rbx/rbx-test-files/tree/59479fd). The script only writes temporary copies.

The initial pass opened 119 files and produced 119 byte-identical unmodified copies. All 119 parsed trees could be encoded again in the original format. Converting between binary and XML succeeded for 118. The published terrain place includes a bundle asset reference that the XML writer cannot represent. The synthetic unknown XML type triggers an import warning and blocks in-place editing of the original file.

The verification pass compares the tree, scripts, tags, attributes and internal references. It does not prove that every property or proprietary feature will behave identically in Studio. Keep a separate original.

## Local test runtime

`rsl-engine test FILE 120 --play` runs two seconds of fixed-step simulation. Omit `--play` for a server-only Run. The interactive worker uses `simulate` and consumes frame requests on stdin. The working document is not modified.

The worker uses a Luau VM, local ModuleScripts, a cooperative task scheduler, signals, a subset of services and rigid-body physics. The player controller uses an upright collision shape. Parts support basic collision geometry, gravity, sensors, touch events and fixed welds. Complex meshes use proxy collision volumes. The worker limits Lua allocation and interrupts long-running Luau code. Do not treat it as an OS sandbox for hostile files.

The simulator does not implement a production server, replication, a Roblox network connection, persistent data stores, full humanoid behavior, avatar animation or every API. A script that runs here still needs testing on Roblox. The local client and server share a process and instance tree.
