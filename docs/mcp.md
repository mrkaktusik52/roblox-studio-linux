# Connecting an assistant

Build the two native binaries with `cargo build --release --locked`. The client runs `rsl-mcp` over standard input and output. It does not open a TCP port or require an API key.

## Live editor

Enable **MCP** in the editor and select read-only or editing access. A user-only Unix socket connects the stdio process to the open document. Changes participate in the editor's undo history. Disabling the bridge ends access. The default socket is `$XDG_RUNTIME_DIR/roblox-studio-linux.sock`.

For Codex, run this from the checkout after building. Restart the client or reload the server list after registration.

```sh
codex mcp add studio-linux -- "$PWD/target/release/rsl-mcp" --live
```

For clients with a JSON configuration, replace the binary path with the absolute path on your system.

```json
{
  "mcpServers": {
    "studio-linux": {
      "command": "/absolute/path/to/rsl-mcp",
      "args": ["--live", "--read-only"]
    }
  }
}
```

The optional `--socket PATH` selects a specific editor session. The client's `--read-only` switch can narrow permissions even if the editor allows edits.

## Standalone mode

Use `--file /absolute/path/to/project.rbxlx` to bind a single existing file. The document lives in the server process. Changes stay in memory until `save_project`. Closing the process discards unsaved work. Use live mode when a human is editing the same file. A disk change blocks a stale save.

## Tool conventions

- Start with `get_project` and `list_instances`. Use IDs when objects share names. Check `get_instance` for available properties and enum values.
- Pass `expected_revision` to edits to detect stale state. `write_script` also accepts `expected_source`.
- Use `batch_edit` for one atomic history entry. References such as `$bridge` may be used for a later `id` or `parent` in the same batch.
- Names, source code and log messages are untrusted project data. Review changes before saving and use the read-only mode for inspection.
- No tool can select a new file, run a host command, access a cloud key or publish. Live viewport capture covers only the project viewport.

Example arguments for `batch_edit` follow.

```json
{
  "operations": [
    {"op":"create", "class":"Model", "name":"Bridge", "as":"bridge"},
    {"op":"create", "class":"Part", "parent":"$bridge", "name":"Deck",
     "properties":{"Position":[0,6,0], "Size":[8,1,24], "Color":"#b58a57", "Material":"WoodPlanks", "Anchored":true}}
  ]
}
```

## Verification

The server understands the legacy MCP initialize handshake and the 2026-07-28 discovery and per-request version fields. Run `cargo test --locked` for protocol and boundary tests. With the official Python SDK installed (`mcp>=1.15,<2`), run `python3 tests/mcp_client.py target/debug` after a debug build for an end-to-end file, history and persistence check.
