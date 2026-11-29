from __future__ import annotations

import datetime
import json
import socket
import threading
import time
from pathlib import Path
from typing import Optional

import pytest
from pydantic import BaseModel
import uvicorn

from research_bridge.bridge import ResearchBridge
from research_bridge.cache import AnswerCache
from research_bridge.locations import LocationSourceError, StaticLocationSource
from research_bridge.web_agent import WebAgentError

FIXTURES = Path(__file__).parent / "fixtures"
REPLIES = FIXTURES / "replies"
LOCATIONS_FILE = FIXTURES / "locations.json"

#: Every reject fixture puts this word inside the offending content. It must
#: never show up in anything the bridge returns.
CANARY = "CANARY"


@pytest.fixture
def anyio_backend():
    return "asyncio"


def read_reply(name: str) -> str:
    return (REPLIES / name).read_text(encoding="utf-8")


class FakeWebAgent:
    """Stands in for the web-enabled agent: returns canned replies and
    records the prompts it was sent."""

    def __init__(self, reply: str = "", error: Optional[str] = None):
        self.reply = reply
        self.error = error
        self.calls: list[tuple[str, str]] = []

    async def ask(self, system_prompt: str, user_prompt: str) -> str:
        self.calls.append((system_prompt, user_prompt))
        if self.error:
            raise WebAgentError(self.error)
        return self.reply


class FailingLocationSource:
    """A location source whose backend (PA's agent API) is down."""

    async def list_locations(self) -> dict[str, str]:
        raise LocationSourceError("could not reach PA's agent API for the location list")


class FakeClock:
    def __init__(self):
        self.now = datetime.datetime(2026, 11, 28, 12, 0, tzinfo=datetime.timezone.utc)

    def __call__(self) -> datetime.datetime:
        return self.now

    def advance(self, **kwargs) -> None:
        self.now += datetime.timedelta(**kwargs)


@pytest.fixture
def clock() -> FakeClock:
    return FakeClock()


@pytest.fixture
def locations() -> StaticLocationSource:
    return StaticLocationSource.from_json_file(LOCATIONS_FILE)


@pytest.fixture
def make_bridge(tmp_path, clock, locations):
    def make(web_agent: FakeWebAgent, ttl_hours: float = 24) -> ResearchBridge:
        cache = AnswerCache(tmp_path / "cache", datetime.timedelta(hours=ttl_hours), clock=clock)
        return ResearchBridge(web_agent, locations, cache)

    return make


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class ServerThread:
    """Runs an ASGI app with uvicorn on a loopback port in a background thread."""

    def __init__(self, app):
        self.port = free_port()
        self.server = uvicorn.Server(uvicorn.Config(app, host="127.0.0.1", port=self.port, log_level="warning"))
        self.thread = threading.Thread(target=self.server.run, daemon=True)

    def __enter__(self) -> "ServerThread":
        self.thread.start()
        deadline = time.monotonic() + 10
        while not self.server.started:
            if time.monotonic() > deadline:
                raise RuntimeError("test server did not start")
            time.sleep(0.02)
        return self

    def __exit__(self, *exc) -> None:
        self.server.should_exit = True
        self.thread.join(timeout=10)

    @property
    def base_url(self) -> str:
        return f"http://127.0.0.1:{self.port}"


def fake_chat_completions_app(reply_text, api_key: str, seen: list):
    """A minimal OpenAI-compatible /v1/chat/completions endpoint.

    `reply_text` is either one canned reply, or {species: reply} to pick the
    reply by the species named in the question."""
    from starlette.applications import Starlette
    from starlette.requests import Request
    from starlette.responses import JSONResponse, PlainTextResponse
    from starlette.routing import Route

    async def completions(request: Request):
        body = await request.json()
        seen.append({"authorization": request.headers.get("authorization"), "body": body})
        if request.headers.get("authorization") != f"Bearer {api_key}":
            return PlainTextResponse(f"bad key {CANARY}", status_code=401)
        reply = reply_text
        if isinstance(reply_text, dict):
            question = body["messages"][-1]["content"]
            reply = next(r for species, r in reply_text.items() if f"where can {species} " in question)
        if reply == "__500__":
            return PlainTextResponse(f"internal error {CANARY}", status_code=500)
        if reply == "__not_chat__":
            return JSONResponse({"message": CANARY})
        return JSONResponse(
            {
                "id": "chatcmpl-test",
                "object": "chat.completion",
                "model": body.get("model"),
                "choices": [{"index": 0, "message": {"role": "assistant", "content": reply}, "finish_reason": "stop"}],
            }
        )

    return Starlette(routes=[Route("/v1/chat/completions", completions, methods=["POST"])])


class FakePaLocation(BaseModel):
    slug: str
    display_name: str


class FakePaLocationList(BaseModel):
    locations: list[FakePaLocation]


def fake_pa_agent_app(token: str):
    """A stand-in for PA's agent API with only `list_locations` (ticket #7).

    It returns the agreed shape: structured content
    {"locations": [{"slug", "display_name"}, ...]} plus the same JSON as text."""
    from mcp.server.mcpserver import MCPServer

    from research_bridge.server import build_http_app

    data = FakePaLocationList.model_validate_json(LOCATIONS_FILE.read_text(encoding="utf-8"))
    pa = MCPServer("fake-pa-agent")

    @pa.tool(name="list_locations", description="Legends Z-A fast-travel locations")
    def list_locations() -> FakePaLocationList:
        return data

    return build_http_app(pa, token)
