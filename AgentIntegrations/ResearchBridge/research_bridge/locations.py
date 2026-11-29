"""Where the list of valid fast-travel slugs comes from.

In production this is PA's agent API tool `list_locations` (ticket #7). Its
result has exactly this structured content, with the same JSON also given
as the text content:

    {"locations": [{"slug": "vert-pokemon-center", "display_name": "Vert Pokémon Center"}, ...]}

The static source reads a JSON file in the same shape. Nothing else is
accepted.
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Optional, Protocol

from .contract import MAX_AREA_CHARS, is_name, is_slug

LIST_LOCATIONS_TOOL = "list_locations"
_MAX_LOCATIONS = 500


#: Fast-travel slug -> display name.
LocationList = dict[str, str]


class LocationSourceError(Exception):
    """The location list could not be read. The message is generated here."""


class LocationSource(Protocol):
    async def list_locations(self) -> LocationList:
        """Return {slug: display name}."""
        ...


def parse_location_list(data: object) -> LocationList:
    """Parse `{"locations": [{"slug", "display_name"}, ...]}`; reject anything else."""
    if not isinstance(data, dict) or set(data) != {"locations"} or not isinstance(data["locations"], list):
        raise LocationSourceError('location list must be {"locations": [...]}')
    items = data["locations"]
    if not items:
        raise LocationSourceError("location list is empty")
    if len(items) > _MAX_LOCATIONS:
        raise LocationSourceError("location list is too long")
    out: LocationList = {}
    for item in items:
        if not isinstance(item, dict) or set(item) != {"slug", "display_name"}:
            raise LocationSourceError('each location must be {"slug", "display_name"}')
        slug, name = item["slug"], item["display_name"]
        if not is_slug(slug) or not is_name(name, MAX_AREA_CHARS):
            raise LocationSourceError("location list has an invalid slug or display name")
        if slug in out:
            raise LocationSourceError("location list has a duplicated slug")
        out[slug] = name
    return out


@dataclass
class StaticLocationSource:
    locations: LocationList

    @classmethod
    def from_json_file(cls, path: Path) -> "StaticLocationSource":
        try:
            data = json.loads(Path(path).read_text(encoding="utf-8"))
        except (OSError, ValueError):
            raise LocationSourceError("could not read the locations file") from None
        return cls(parse_location_list(data))

    async def list_locations(self) -> LocationList:
        return dict(self.locations)


@dataclass
class McpLocationSource:
    """Calls `list_locations` on PA's agent API over MCP Streamable HTTP."""

    url: str
    # Secrets are kept out of reprs (and so out of logs) with repr=False.
    token: Optional[str] = field(default=None, repr=False)
    timeout_s: float = 30.0

    async def list_locations(self) -> LocationList:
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
                    result = await client.call_tool(LIST_LOCATIONS_TOOL, {})
        except Exception:
            raise LocationSourceError("could not reach PA's agent API for the location list") from None

        if result.is_error:
            raise LocationSourceError("PA's agent API returned an error for list_locations")
        if result.structured_content is None:
            raise LocationSourceError("list_locations returned no structured content")
        return parse_location_list(result.structured_content)
