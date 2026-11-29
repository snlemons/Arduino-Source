"""Where the list of valid fast-travel slugs comes from.

In production this is PA's agent API tool `list_locations` (Legends Z-A
fast-travel slugs with display names). Tests use a static list.
"""

from __future__ import annotations

import json
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Mapping, Optional, Protocol

from .contract import MAX_NAME_CHARS, MAX_SLUG_CHARS

_SLUG = re.compile(r"^[a-z0-9]+(?:-[a-z0-9]+)*$")
_DISPLAY = re.compile(r"^[\w .'’:\-&(),/]+$")
_MAX_LOCATIONS = 500


class LocationSourceError(Exception):
    """The location list could not be read. The message is generated here."""


class LocationSource(Protocol):
    async def list_locations(self) -> dict[str, str]:
        """Return {slug: display name}."""
        ...


def parse_location_list(data: object) -> dict[str, str]:
    """Accept either a list of {"slug", "display_name"} objects, a
    {"locations": [...]} wrapper around such a list, or a {slug: name} map.
    Entries that don't look like a slug/name pair are skipped."""
    if isinstance(data, Mapping) and "locations" in data:
        data = data["locations"]
    pairs: list[tuple[object, object]] = []
    if isinstance(data, list):
        for item in data:
            if isinstance(item, Mapping):
                pairs.append((item.get("slug"), item.get("display_name", item.get("name", ""))))
    elif isinstance(data, Mapping):
        pairs = list(data.items())
    else:
        raise LocationSourceError("location list has an unexpected shape")

    out: dict[str, str] = {}
    for slug, name in pairs[:_MAX_LOCATIONS]:
        if not isinstance(slug, str) or len(slug) > MAX_SLUG_CHARS or not _SLUG.match(slug):
            continue
        if not isinstance(name, str) or len(name) > MAX_NAME_CHARS * 2 or not _DISPLAY.match(name):
            name = ""
        out[slug] = name
    if not out:
        raise LocationSourceError("location list is empty")
    return out


@dataclass
class StaticLocationSource:
    locations: dict[str, str]

    @classmethod
    def from_json_file(cls, path: Path) -> "StaticLocationSource":
        try:
            data = json.loads(Path(path).read_text(encoding="utf-8"))
        except (OSError, ValueError):
            raise LocationSourceError("could not read the locations file") from None
        return cls(parse_location_list(data))

    async def list_locations(self) -> dict[str, str]:
        return dict(self.locations)


@dataclass
class McpLocationSource:
    """Calls `list_locations` on PA's agent API over MCP Streamable HTTP."""

    url: str
    token: Optional[str] = None
    tool_name: str = "list_locations"
    timeout_s: float = 30.0

    def __repr__(self) -> str:  # never show the token
        return f"McpLocationSource(url={self.url!r}, token={'***' if self.token else None})"

    async def list_locations(self) -> dict[str, str]:
        import httpx2
        from mcp.client import Client
        from mcp.client.streamable_http import streamable_http_client

        headers = {"Authorization": f"Bearer {self.token}"} if self.token else {}
        try:
            async with httpx2.AsyncClient(headers=headers, timeout=self.timeout_s) as http:
                # PA's agent API speaks the handshake-era protocol, so skip the
                # 2026 discovery probe.
                transport = streamable_http_client(self.url, http_client=http)
                async with Client(transport, mode="legacy", read_timeout_seconds=self.timeout_s) as client:
                    result = await client.call_tool(self.tool_name, {})
        except Exception:
            raise LocationSourceError("could not reach PA's agent API for the location list") from None

        if result.is_error:
            raise LocationSourceError("PA's agent API returned an error for list_locations")
        data: object = result.structured_content
        if isinstance(data, Mapping) and set(data) == {"result"}:
            data = data["result"]
        if data is None:
            texts = [c.text for c in result.content if getattr(c, "type", None) == "text"]
            try:
                data = json.loads("".join(texts))
            except ValueError:
                raise LocationSourceError("list_locations did not return JSON") from None
        return parse_location_list(data)
