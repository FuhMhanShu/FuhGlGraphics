# 6 — Control the engine with AI

**Goal:** drive the engine from outside — a script or an LLM client — through the Model Context Protocol:
list the tools, change render settings, generate a world.

## What you need to know

The engine exposes **57 tools** over MCP (JSON-RPC 2.0, one message per line on stdio). A tool call becomes
a `command::Command` where the host has a command stack, so edits are undoable and logged:
`AI → MCP → Command → Engine`. What a tool can reach depends on what the host binds
([Automation](../editor/automation.md) has the table):

| Host | Can do |
| --- | --- |
| `fuhglgraphics_mcp_server` (headless) | scene graph data, render settings, water parameters, all `procedural_*` generators, **weather and the world simulation** (`weather_*`, `sim_init`, `sim_*`) |
| editor console | additionally undo/redo, GL meshes (`scene_add_shape` with geometry, `scene_set_material`), water, the simulation (`sim_init` ...) and the weather of a Weather node |
| `asset_*` | only in an application that binds an asset database into `mcp::ToolHost` |

## A scripted session

A minimal client in Python (standard library only; run from the repository root after building):

```python
import json, subprocess

server = subprocess.Popen(["./build/tools/mcp_server/fuhglgraphics_mcp_server"],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
_id = 0

def rpc(method, params=None):
    global _id
    _id += 1
    server.stdin.write(json.dumps({"jsonrpc": "2.0", "id": _id, "method": method, "params": params or {}}) + "\n")
    server.stdin.flush()
    return json.loads(server.stdout.readline())["result"]

def call(tool, **arguments):
    res = rpc("tools/call", {"name": tool, "arguments": arguments})
    return res["isError"], json.loads(res["content"][0]["text"])

rpc("initialize", {"protocolVersion": "2024-11-05", "capabilities": {},
                   "clientInfo": {"name": "demo", "version": "0"}})
tools = rpc("tools/list")["tools"]
print(len(tools), "tools, e.g.", [t["name"] for t in tools[:4]])

print(call("render_set_effect", effect="bloom", enabled=True)[1])
err, world = call("procedural_worldgen", mode="landscape", seed=7, stopAfter="terrain", terrainGrid=65)
print("worldgen:", world["mode"], world["gridW"], "x", world["gridH"], "seed", world["seed"])
print(call("sim_stats")[1]["error"][:40])                 # the grid does not exist yet
print(call("sim_init", seed=7, worldSize=60)[1]["cells"], "cells")
call("weather_set", type="rain")
print(call("sim_step", steps=100, advanceWeather=True)[1]["meanMoisture"] > 0.3)
server.stdin.close()
```

Output of one real run:

```
57 tools, e.g. ['scene_list_nodes', 'scene_find', 'scene_select', 'scene_inspect']
{'effect': 'bloom', 'enabled': True, 'supported': True}
worldgen: landscape 65 x 65 seed 7
simulation not started: call sim_init fi
16384 cells
True
```

The `sim_stats` line is intentional: it shows that the simulation grid starts empty and `sim_init` builds it on a generated world (here a fresh one from the seed). `advanceWeather` lets the weather run alongside, because a headless server has no renderer that would tick it. Tool results are JSON text in
`content[0].text`; `isError` marks failures with a readable message.

## In the editor

`./build/tools/editor/fuhglgraphics_editor`, tab **Console**: type `tools` for the catalogue, then for
example

```
scene_add_shape {"shape":"sphere","name":"Ball","radius":1.0,"translation":[0,1,0]}
scene_set_material {"name":"Ball","metallic":1.0,"roughness":0.2}
procedural_worldgen {"mode":"landscape","seed":7,"attach":true}
command_undo {}
```

Here the shape has geometry (the editor binds the GL resolvers), the material edit works, the generated
terrain appears as nodes and `command_undo` reverts the last command. The log tab shows every command.

## Connect an LLM

Any MCP client that can start a stdio server works: configure `./build/tools/mcp_server/fuhglgraphics_mcp_server`
as the server command. `tools/mcp_reference/mcp_server.py` is a stdlib-only Python reference server with a
chat tool (Mistral API or an offline stub), `list_assets`, `inspect_gltf` and `render_preview`; its tests run with
`python3 tools/mcp_reference/test_mcp_server.py`.

## Limits

The server has no authentication and trusts its peer. There is no tool that returns a rendered frame; use the
editor's `--screenshot` or your own host for that.

Back to the [journey overview](README.md) · [Showcase](../showcase.md).
