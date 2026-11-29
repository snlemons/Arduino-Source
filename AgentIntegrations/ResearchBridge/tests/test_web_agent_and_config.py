from __future__ import annotations

import pytest

from conftest import CANARY, LOCATIONS_FILE, ServerThread, fake_chat_completions_app, fake_pa_agent_app, read_reply
from research_bridge.config import ConfigError, load_config
from research_bridge.locations import LocationSourceError, McpLocationSource, StaticLocationSource, parse_location_list
from research_bridge.web_agent import ChatCompletionsWebAgent, WebAgentError

TEST_KEY = "test-key-not-a-secret"
TEST_TOKEN = "test-token-not-a-secret"


@pytest.mark.anyio
async def test_chat_completions_client_sends_key_and_returns_content():
    seen: list = []
    reply = read_reply("valid_no_candidates.json")
    with ServerThread(fake_chat_completions_app(reply, TEST_KEY, seen)) as server:
        agent = ChatCompletionsWebAgent(server.base_url + "/v1", "web-model", TEST_KEY, 10, False)
        assert await agent.ask("sys", "user") == reply
    assert seen[0]["authorization"] == f"Bearer {TEST_KEY}"
    assert seen[0]["body"]["model"] == "web-model"
    assert [m["role"] for m in seen[0]["body"]["messages"]] == ["system", "user"]
    assert TEST_KEY not in repr(agent)


@pytest.mark.anyio
@pytest.mark.parametrize(
    "mode,key,message",
    [
        ("__500__", TEST_KEY, "web agent returned HTTP 500"),
        ("__not_chat__", TEST_KEY, "web agent response is not a chat-completions reply"),
        ("ok", "wrong-key", "web agent returned HTTP 401"),
    ],
)
async def test_chat_completions_errors_do_not_include_the_body(mode, key, message):
    with ServerThread(fake_chat_completions_app(mode, TEST_KEY, [])) as server:
        agent = ChatCompletionsWebAgent(server.base_url + "/v1", "web-model", key, 10, False)
        with pytest.raises(WebAgentError) as info:
            await agent.ask("sys", "user")
    assert str(info.value) == message
    assert CANARY not in str(info.value)


@pytest.mark.anyio
async def test_unreachable_web_agent():
    from conftest import free_port

    agent = ChatCompletionsWebAgent(f"http://127.0.0.1:{free_port()}/v1", "m", TEST_KEY, 5, False)
    with pytest.raises(WebAgentError, match="could not reach the web agent"):
        await agent.ask("sys", "user")


@pytest.mark.anyio
async def test_mcp_location_source_calls_list_locations_with_token():
    expected = await StaticLocationSource.from_json_file(LOCATIONS_FILE).list_locations()
    with ServerThread(fake_pa_agent_app(TEST_TOKEN)) as pa:
        good = McpLocationSource(pa.base_url + "/mcp", TEST_TOKEN, timeout_s=10)
        assert await good.list_locations() == expected
        assert TEST_TOKEN not in repr(good)

        bad = McpLocationSource(pa.base_url + "/mcp", "wrong-token", timeout_s=10)
        with pytest.raises(LocationSourceError):
            await bad.list_locations()


def test_location_list_keeps_names_the_contract_allows():
    # Same name format as the contract: a ♀ in a display name is kept, not blanked.
    data = {"locations": [{"slug": "nidoran-garden", "display_name": "Nidoran♀ Garden"}]}
    assert parse_location_list(data) == {"nidoran-garden": "Nidoran♀ Garden"}


def test_location_list_allows_an_exclamation_mark():
    # A real travel spot name in PA's location database.
    data = {"locations": [{"slug": "cafe-action", "display_name": "Café Action!"}]}
    assert parse_location_list(data) == {"cafe-action": "Café Action!"}


@pytest.mark.parametrize(
    "data",
    [
        [{"slug": "a", "display_name": "A"}],
        {"a": "A"},
        {"locations": []},
        {"locations": [{"slug": "a", "display_name": "A"}], "extra": 1},
        {"locations": [{"slug": "a", "name": "A"}]},
        {"locations": [{"slug": "a", "display_name": "A", "x": 1}]},
        {"locations": [{"slug": "Not A Slug", "display_name": "A"}]},
        {"locations": [{"slug": "a", "display_name": "<b>A</b>"}]},
        {"locations": [{"slug": "a", "display_name": "A"}, {"slug": "a", "display_name": "B"}]},
    ],
)
def test_location_list_accepts_only_the_agreed_shape(data):
    with pytest.raises(LocationSourceError):
        parse_location_list(data)


def test_static_location_source_rejects_bad_file(tmp_path):
    (tmp_path / "bad.json").write_text("[1, 2, 3]", encoding="utf-8")
    with pytest.raises(LocationSourceError):
        StaticLocationSource.from_json_file(tmp_path / "bad.json")
    with pytest.raises(LocationSourceError):
        StaticLocationSource.from_json_file(tmp_path / "missing.json")


def test_config_env_overrides_file(tmp_path):
    cfg = tmp_path / "rb.local.toml"
    cfg.write_text(
        '[web_agent]\nbase_url = "http://127.0.0.1:1/v1"\nmodel = "file-model"\napi_key = "file-key"\n'
        '[locations]\nfile = "locs.json"\n[cache]\nttl_hours = 6\n',
        encoding="utf-8",
    )
    config = load_config({"RESEARCH_BRIDGE_CONFIG": str(cfg), "RESEARCH_BRIDGE_WEB_AGENT_MODEL": "env-model"})
    assert config.web_agent_model == "env-model"
    assert config.web_agent_api_key == "file-key"
    assert config.cache_ttl.total_seconds() == 6 * 3600
    assert "file-key" not in repr(config)
    # Relative paths in the file are relative to the file.
    assert config.locations_file == tmp_path / "locs.json"


def test_config_requires_web_agent_and_locations(tmp_path):
    empty = tmp_path / "empty.toml"
    empty.write_text("", encoding="utf-8")
    with pytest.raises(ConfigError, match="RESEARCH_BRIDGE_WEB_AGENT_BASE_URL"):
        load_config({"RESEARCH_BRIDGE_CONFIG": str(empty)})
    with pytest.raises(ConfigError, match="RESEARCH_BRIDGE_PA_AGENT_URL"):
        load_config(
            {
                "RESEARCH_BRIDGE_CONFIG": str(empty),
                "RESEARCH_BRIDGE_WEB_AGENT_BASE_URL": "http://127.0.0.1:1/v1",
                "RESEARCH_BRIDGE_WEB_AGENT_MODEL": "m",
            }
        )
