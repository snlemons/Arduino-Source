"""The fixed-format question sent to the web agent."""

from __future__ import annotations

import json
from typing import Optional

from . import contract

SYSTEM_PROMPT = (
    "You are a research assistant for Pokemon Legends: Z-A shiny hunting. "
    "Use web search to find where and when a Pokemon spawns near a bench "
    "(the bench-sit method: sitting on a bench respawns the nearby spawns). "
    "Your reply is read by a program, not a person: reply with exactly one "
    "JSON object that follows the given JSON Schema, and nothing else. "
    "No prose, no markdown, no code fences, no extra fields."
)


def build_user_prompt(species: str, form: Optional[str], locations: dict[str, str]) -> str:
    target = species if not form else f"{species} ({form} form)"
    location_lines = "\n".join(
        f"- {slug}" + (f": {name}" if name else "") for slug, name in sorted(locations.items())
    )
    schema = json.dumps(contract.answer_json_schema(), ensure_ascii=False, separators=(",", ":"))
    return f"""Research question: where can {target} be found in Pokemon Legends: Z-A, close to a bench?

Rules for the answer:
- Reply with ONE JSON object of the form {{"candidates": [...]}} that matches the JSON Schema below. Nothing before or after it.
- One candidate per spawn spot, at most {contract.MAX_CANDIDATES}. Use an empty list if you find no bench-huntable spawn.
- species must be "{species}". Include "form" only if it matters.
- travel_spot must be the nearest fast-travel location to the bench, chosen ONLY from the slug list below (use the slug, not the display name).
- directions: how to walk from that travel spot to the bench, plain text, at most {contract.MAX_DIRECTIONS_CHARS} characters, no links.
- time_of_day: "day", "night" or "any". weather: only if the spawn needs a specific weather.
- event_start / event_end: YYYY-MM-DD, only if the spawn is limited to an event.
- confidence: "low", "medium" or "high". Use "low" if sources disagree or are old.
- sources: {contract.MIN_SOURCES} to {contract.MAX_SOURCES} URLs of the pages you used.
- No other fields.

Fast-travel slugs:
{location_lines}

JSON Schema:
{schema}
"""
