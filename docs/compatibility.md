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
