"""End-to-end check using the official MCP Python SDK against a private copy."""
import asyncio
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client
from jsonschema import Draft202012Validator


async def check(folder, target, read_only=False):
    arguments = [*target, *(["--read-only"] if read_only else [])]
    server = StdioServerParameters(command=str(folder / "rsl-mcp"), args=arguments)
    async with stdio_client(server) as streams, ClientSession(*streams) as client:
        info = await client.initialize()
        tools = {t.name: t for t in (await client.list_tools()).tools}
        print(info.protocolVersion, len(tools), "tools")
        for t in tools.values():
            Draft202012Validator.check_schema(t.inputSchema)

        async def call(tool, **kw):
            result = await client.call_tool(tool, kw)
            assert not result.isError, result
            return json.loads(result.content[0].text)

        state = (await call("get_project"))["status"]
        if read_only:
            assert "write_script" not in tools
            assert "save_project" not in tools
            nodes = await call("list_instances", query="Signal")
            assert nodes["total"] == 1
            assert (await call("read_script", id="ServerScriptService.Signal"))["source"] == "print(42)"
            return

        created = await call("batch_edit", expected_revision=state["revision"], operations=[
            {"op": "create", "class": "Model", "name": "Gate", "as": "model"},
            {"op": "create", "class": "Part", "name": "Lamp", "parent": "$model",
             "properties": {"Position": [0, 7, 0], "Color": "#0edeb7", "Material": "Neon"}},
            {"op": "create", "class": "Script", "name": "Signal", "parent": "ServerScriptService"},
        ])
        assert created["status"]["dirty"]
        props = (await call("get_instance", id="Workspace.Gate.Lamp"))["properties"]
        assert props["Color"]["value"] == "#0edeb7"
        stale = await client.call_tool("undo", {"expected_revision": state["revision"]})
        assert stale.isError
        await call("undo")
        assert (await call("list_instances", query="Lamp"))["total"] == 0
        await call("redo")
        await call("write_script", id="ServerScriptService.Signal", source="print(42)")
        assert (await call("search_scripts", query="42"))["matches"][0]["line"] == 1
        assert (await call("check_script", id="ServerScriptService.Signal"))["valid"]
        frame = await call("run_playtest", steps=15)
        assert any(m["text"] == "42" for m in frame["messages"])
        if "--socket" in arguments:
            await call("focus_instance", id="Workspace.Gate.Lamp")
            picture = await client.call_tool("get_viewport", {})
            assert not picture.isError and picture.content[0].data.startswith("iVBOR")
        else:
            assert not (await call("save_project"))["status"]["dirty"]


async def run():
    folder = Path(sys.argv[1]).absolute()
    if len(sys.argv) > 2:
        await check(folder, ["--socket", sys.argv[2]])
        return
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "demo.rbxl"
        output = subprocess.check_output(
            [folder / "rsl-engine", "serve"],
            input=json.dumps({"op": "save", "path": str(path)}) + "\n", text=True)
        assert not json.loads(output).get("error")
        await check(folder, ["--file", str(path)])
        await check(folder, ["--file", str(path)], read_only=True)


if __name__ == "__main__":
    asyncio.run(run())
