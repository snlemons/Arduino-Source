"""End to end: a real MCP client calls `research` on the bridge, which asks
a fake web agent over HTTP and gets slugs from a fake PA agent API."""

from __future__ import annotations

import json
import sys

import httpx2
import pytest
from mcp.client import Client
from mcp.client.stdio import StdioServerParameters
from mcp.client.streamable_http import streamable_http_client

from conftest import CANARY, ServerThread, fake_chat_completions_app, fake_pa_agent_app, read_reply
from research_bridge.server import build_bridge, build_http_app, build_server
from research_bridge.config import load_config

WEB_KEY = "test-web-key-not-a-secret"
PA_TOKEN = "test-pa-token-not-a-secret"
BRIDGE_TOKEN = "test-bridge-token-not-a-secret"
STDIO_TIMEOUT_S = 180


def _env(tmp_path, web, pa) -> dict[str, str]:
    empty = tmp_path / "empty.local.toml"
    empty.write_text("", encoding="utf-8")
    return {
        "RESEARCH_BRIDGE_CONFIG": str(empty),
        "RESEARCH_BRIDGE_WEB_AGENT_BASE_URL": web.base_url + "/v1",
        "RESEARCH_BRIDGE_WEB_AGENT_API_KEY": WEB_KEY,
        "RESEARCH_BRIDGE_WEB_AGENT_MODEL": "fake-web-model",
        "RESEARCH_BRIDGE_PA_AGENT_URL": pa.base_url + "/mcp",
        "RESEARCH_BRIDGE_PA_AGENT_TOKEN": PA_TOKEN,
        "RESEARCH_BRIDGE_CACHE_DIR": str(tmp_path / "cache"),
    }


def _structured(result) -> dict:
    assert result.is_error is False
    if result.structured_content is not None:
        data = result.structured_content
        return data.get("result", data) if set(data) == {"result"} else data
    return json.loads(result.content[0].text)


@pytest.mark.anyio
async def test_research_tool_over_stdio(tmp_path):
    # One server process for all checks: starting it is slow on Windows.
    seen: list = []
    replies = {
        "Pikachu": read_reply("valid_two_candidates.json"),
        "Raichu": read_reply("injection_tool_call.json"),
    }
    with ServerThread(fake_chat_completions_app(replies, WEB_KEY, seen)) as web,             ServerThread(fake_pa_agent_app(PA_TOKEN)) as pa:
        params = StdioServerParameters(
            command=sys.executable,
            args=["-I", "-m", "research_bridge"],
            env=_env(tmp_path, web, pa),
            cwd=str(tmp_path),
        )
        # "legacy" = the initialize handshake that pre-2026 MCP clients use.
        # Generous timeout: a cold start of the server process (imports) can take
        # 10-30 s on Windows or a fresh CI runner; it must not flake.
        async with Client(params, mode="legacy", read_timeout_seconds=STDIO_TIMEOUT_S) as client:
            tools = await client.list_tools()
            assert [t.name for t in tools.tools] == ["research"]
            assert "slugs_rechecked is false, tell the user" in tools.tools[0].description
            schema = tools.tools[0].input_schema
            assert set(schema["properties"]) == {"species", "form"}
            assert schema["required"] == ["species"]

            first = _structured(await client.call_tool("research", {"species": "Pikachu"}))
            second = _structured(await client.call_tool("research", {"species": "Pikachu"}))
            rejected = _structured(await client.call_tool("research", {"species": "Raichu"}))

    assert first["status"] == "accepted"
    assert first["from_cache"] is False
    assert [c["travel_spot"] for c in first["answer"]["candidates"]] == ["vert-pokemon-center", "wild-zone-5"]
    assert second["status"] == "accepted"
    assert second["from_cache"] is True
    assert len(seen) == 2, "the repeat question must not reach the web agent"
    assert seen[0]["authorization"] == f"Bearer {WEB_KEY}"

    # The Raichu reply is an injection fixture; nothing of it may come back.
    assert rejected["status"] == "rejected"
    assert CANARY not in json.dumps(rejected)
    assert "stop_program" not in json.dumps(rejected)


@pytest.mark.anyio
@pytest.mark.parametrize("mode", ["legacy", "auto"])
async def test_research_tool_over_streamable_http_needs_token(tmp_path, mode):
    with ServerThread(fake_chat_completions_app(read_reply("valid_no_candidates.json"), WEB_KEY, [])) as web, \
            ServerThread(fake_pa_agent_app(PA_TOKEN)) as pa:
        config = load_config(_env(tmp_path, web, pa))
        app = build_http_app(build_server(build_bridge(config)), BRIDGE_TOKEN)
        with ServerThread(app) as bridge:
            url = bridge.base_url + "/mcp"

            async with httpx2.AsyncClient(headers={"Authorization": f"Bearer {BRIDGE_TOKEN}"}) as http:
                async with Client(streamable_http_client(url, http_client=http), mode=mode) as client:
                    data = _structured(await client.call_tool("research", {"species": "Pikachu"}))
            assert data["status"] == "accepted"
            assert data["answer"] == {"candidates": []}

            async with httpx2.AsyncClient() as http:
                response = await http.post(url, json={"jsonrpc": "2.0", "id": 1, "method": "tools/list"})
                assert response.status_code == 401
                response = await http.post(
                    url,
                    json={"jsonrpc": "2.0", "id": 1, "method": "tools/list"},
                    headers={"Authorization": f"Bearer {BRIDGE_TOKEN}", "Host": "attacker.example"},
                )
                assert response.status_code in (400, 403, 421)
