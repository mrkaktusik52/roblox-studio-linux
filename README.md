# Studio for Linux

An independent, native Linux editor for Roblox place and model files. The goal is to take a project from a local file through scene editing, Luau playtesting and an explicit Open Cloud publish. A local Model Context Protocol server shares editing operations with the desktop app.

**Early development.** Work on copies of your places. This project is unaffiliated with Roblox Corporation. It does not redistribute Studio or run the Windows executable. The local simulator and Roblox's production engine have different behavior.

## Architecture

- A Qt 6 desktop application owns the 3D viewport, Explorer, Properties, script tabs and Output.
- A Rust process owns the instance tree and file I/O, using [rbx-dom](https://github.com/rojo-rbx/rbx-dom) and Roblox reflection data. Both the desktop and MCP clients use this process.
- Local tests use [Luau](https://github.com/luau-lang/luau), [Lune's Roblox types](https://github.com/lune-org/lune) and [Rapier](https://rapier.rs/). No Windows runtime is required.
- The [Open Cloud API](https://create.roblox.com/docs/cloud/guides/usage-place-publishing) is the intended boundary for publishing. Credentials and private project files stay outside this repository.

## Development

The Rust workspace uses the 2024 edition. Use a current stable Rust toolchain, a C++ compiler, CMake, Ninja and Qt 6 development packages.

```sh
cargo build --locked
cargo test --locked
```

See [product goals](PRODUCT.md) and [interface conventions](DESIGN.md). Check each change against a project that can be discarded. Please keep private place files, API keys and vendor binaries out of issues and pull requests.
