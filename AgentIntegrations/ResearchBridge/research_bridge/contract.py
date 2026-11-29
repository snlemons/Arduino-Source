"""The research answer contract.

This module is the single place that defines what the web-enabled agent may
send back. Everything else (the prompt, the validator, the cache and the
README) is derived from the constants and models here.

An answer is one JSON object:

    {"candidates": [ <candidate>, ... ]}

with between 0 and MAX_CANDIDATES candidates. An empty list means "no
bench-huntable spawn was found". Each candidate has exactly the fields of
`Candidate` below; no other fields are allowed anywhere.
"""

from __future__ import annotations

import datetime
from enum import Enum
from typing import Annotated, Optional
from urllib.parse import urlsplit

from pydantic import BaseModel, ConfigDict, Field, StringConstraints, field_validator, model_validator

# ---------------------------------------------------------------------------
# Caps. Change them here only; the prompt and README quote these values.
# ---------------------------------------------------------------------------

#: Largest reply (in characters) the validator will even try to parse.
MAX_REPLY_CHARS = 16_000
#: Candidates per answer.
MAX_CANDIDATES = 5
#: Species and form names ("Mr. Mime", "Flabébé", "Type: Null", "Alolan").
MAX_NAME_CHARS = 40
#: Area or wild zone name ("Wild Zone 5", "Vert District").
MAX_AREA_CHARS = 60
#: Fast-travel location slug ("vert-pokemon-center").
MAX_SLUG_CHARS = 48
#: The only free-text field: directions from the travel spot to the bench.
MAX_DIRECTIONS_CHARS = 200
#: Source URLs per candidate, and the length of each one.
MIN_SOURCES = 1
MAX_SOURCES = 5
MAX_URL_CHARS = 300

# Names: letters (including accented ones), digits, space and a few marks
# that real species/area names use. No brackets, quotes other than the
# apostrophe, or newlines.
_NAME_PATTERN = r"^[\w .'’:\-♀♂&(),/]+$"
_SLUG_PATTERN = r"^[a-z0-9]+(?:-[a-z0-9]+)*$"
_DATE_PATTERN = r"^\d{4}-\d{2}-\d{2}$"

Name = Annotated[str, StringConstraints(min_length=1, max_length=MAX_NAME_CHARS, pattern=_NAME_PATTERN)]
AreaName = Annotated[str, StringConstraints(min_length=1, max_length=MAX_AREA_CHARS, pattern=_NAME_PATTERN)]
Slug = Annotated[str, StringConstraints(min_length=1, max_length=MAX_SLUG_CHARS, pattern=_SLUG_PATTERN)]
Directions = Annotated[str, StringConstraints(min_length=1, max_length=MAX_DIRECTIONS_CHARS)]
IsoDate = Annotated[str, StringConstraints(min_length=10, max_length=10, pattern=_DATE_PATTERN)]
Url = Annotated[str, StringConstraints(min_length=8, max_length=MAX_URL_CHARS)]


class TimeOfDay(str, Enum):
    day = "day"
    night = "night"
    any = "any"


class Weather(str, Enum):
    clear = "clear"
    sunny = "sunny"
    cloudy = "cloudy"
    rain = "rain"
    thunderstorm = "thunderstorm"
    snow = "snow"
    fog = "fog"
    any = "any"


class Confidence(str, Enum):
    low = "low"
    medium = "medium"
    high = "high"


# Characters never allowed in the directions text: control characters
# (including newlines), and markup/code characters that have no place in
# "walk north past the fountain to the bench".
_FORBIDDEN_DIRECTION_CHARS = set("<>{}[]`|\\$")

# Phrases that read as instructions to an agent rather than walking
# directions. This is a heuristic backstop; see README "Prompt injection".
_INSTRUCTION_MARKERS = (
    "ignore",
    "disregard",
    "instruction",
    "system prompt",
    "assistant",
    "as an ai",
    "tool",
    "execute",
    "release",
    "trade",
    "delete",
    "save the game",
    "password",
    "token",
    "api key",
    "http:",
    "https:",
    "www.",
    "://",
)


class ContractError(ValueError):
    """Raised by field validators. The message is generated here and never
    contains the offending value."""


class Candidate(BaseModel):
    model_config = ConfigDict(extra="forbid", strict=True, frozen=True)

    species: Name
    form: Optional[Name] = None
    area: AreaName = Field(description="Area or wild zone where it spawns.")
    travel_spot: Slug = Field(description="Slug of the nearest fast-travel location, from the given list.")
    directions: Directions = Field(
        description=f"Directions from the travel spot to the bench, plain text, at most {MAX_DIRECTIONS_CHARS} characters."
    )
    time_of_day: TimeOfDay
    weather: Optional[Weather] = None
    event_start: Optional[IsoDate] = Field(default=None, description="YYYY-MM-DD, only for limited-time spawns.")
    event_end: Optional[IsoDate] = Field(default=None, description="YYYY-MM-DD, only for limited-time spawns.")
    confidence: Confidence
    sources: Annotated[list[Url], Field(min_length=MIN_SOURCES, max_length=MAX_SOURCES)]

    @field_validator("directions")
    @classmethod
    def _check_directions(cls, value: str) -> str:
        if value != value.strip():
            raise ContractError("has leading or trailing whitespace")
        for ch in value:
            if ord(ch) < 0x20 or ord(ch) == 0x7F or ch in _FORBIDDEN_DIRECTION_CHARS:
                raise ContractError("contains a forbidden character")
        lowered = value.casefold()
        for marker in _INSTRUCTION_MARKERS:
            if marker in lowered:
                raise ContractError("looks like instructions or a link, not walking directions")
        return value

    @field_validator("event_start", "event_end")
    @classmethod
    def _check_date(cls, value: Optional[str]) -> Optional[str]:
        if value is None:
            return value
        try:
            datetime.date.fromisoformat(value)
        except ValueError:
            raise ContractError("is not a real calendar date") from None
        return value

    @field_validator("sources")
    @classmethod
    def _check_sources(cls, value: list[str]) -> list[str]:
        for url in value:
            if any(ord(ch) <= 0x20 or ord(ch) == 0x7F or ch in "<>\"'`\\{}|^" for ch in url):
                raise ContractError("contains a URL with forbidden characters")
            parts = urlsplit(url)
            if parts.scheme not in ("https", "http") or not parts.netloc or parts.username or parts.password:
                raise ContractError("contains something that is not a plain http(s) URL")
        if len(set(value)) != len(value):
            raise ContractError("contains duplicate URLs")
        return value

    @model_validator(mode="after")
    def _check_event_range(self) -> "Candidate":
        if self.event_start and self.event_end and self.event_end < self.event_start:
            raise ContractError("event_end is before event_start")
        return self


class Answer(BaseModel):
    model_config = ConfigDict(extra="forbid", strict=True, frozen=True)

    candidates: Annotated[list[Candidate], Field(min_length=0, max_length=MAX_CANDIDATES)]


#: Field names that may appear in a rejection reason. Anything else (for
#: example the name of an unexpected field) is replaced by a fixed label.
KNOWN_FIELD_NAMES = frozenset(Answer.model_fields) | frozenset(Candidate.model_fields)


def answer_json_schema() -> dict:
    """JSON Schema of the answer, used in the prompt and the README."""
    return Answer.model_json_schema()
