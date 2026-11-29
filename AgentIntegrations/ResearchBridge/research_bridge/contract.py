"""The research answer contract.

This module is the single place that defines what the web-enabled agent may
send back, and the name/slug formats the rest of the bridge uses. The
prompt, the validator, the question check, the location source and the
cache all import their patterns, caps and allowed values from here.

An answer is one JSON object:

    {"candidates": [ <candidate>, ... ]}

with between 0 and MAX_CANDIDATES candidates. An empty list means "no
bench-huntable spawn was found". Each candidate has exactly the fields of
`Candidate` below; no other fields are allowed anywhere.
"""

from __future__ import annotations

import datetime
import re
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
#: Area or wild zone name ("Wild Zone 5", "Vert District"), and display
#: names of fast-travel locations.
MAX_AREA_CHARS = 60
#: Fast-travel location slug ("vert-pokemon-center").
MAX_SLUG_CHARS = 48
#: Optional weather condition ("rain", "heavy fog").
MAX_WEATHER_CHARS = 24
#: The only free-text field: directions from the travel spot to the bench.
MAX_DIRECTIONS_CHARS = 200
#: Source URLs per candidate, and the length of each one.
MIN_SOURCES = 1
MAX_SOURCES = 5
MAX_URL_CHARS = 300

# ---------------------------------------------------------------------------
# Formats. Shared with the question check and the location source.
# ---------------------------------------------------------------------------

#: Names: letters (including accented ones), digits, space and a few marks
#: that real species/area names use. No brackets, quotes other than the
#: apostrophe, or newlines.
NAME_PATTERN = r"^[\w .'’:\-♀♂&(),/]+$"
#: Display names in PA's location list: name characters and "!", which a
#: real travel spot has ("Café Action!"). Only for that list, which PA
#: generates; the web agent's answer uses NAME_PATTERN.
LOCATION_NAME_PATTERN = r"^[\w .'’:\-♀♂&(),/!]+$"
#: Fast-travel slugs: lowercase words joined by single hyphens.
SLUG_PATTERN = r"^[a-z0-9]+(?:-[a-z0-9]+)*$"
#: Weather: lowercase words separated by single spaces or hyphens.
WEATHER_PATTERN = r"^[a-z]+(?:[ -][a-z]+)*$"
DATE_PATTERN = r"^\d{4}-\d{2}-\d{2}$"

NAME_RE = re.compile(NAME_PATTERN)
LOCATION_NAME_RE = re.compile(LOCATION_NAME_PATTERN)
SLUG_RE = re.compile(SLUG_PATTERN)

Name = Annotated[str, StringConstraints(min_length=1, max_length=MAX_NAME_CHARS, pattern=NAME_PATTERN)]
AreaName = Annotated[str, StringConstraints(min_length=1, max_length=MAX_AREA_CHARS, pattern=NAME_PATTERN)]
Slug = Annotated[str, StringConstraints(min_length=1, max_length=MAX_SLUG_CHARS, pattern=SLUG_PATTERN)]
WeatherText = Annotated[str, StringConstraints(min_length=1, max_length=MAX_WEATHER_CHARS, pattern=WEATHER_PATTERN)]
Directions = Annotated[str, StringConstraints(min_length=1, max_length=MAX_DIRECTIONS_CHARS)]
IsoDate = Annotated[str, StringConstraints(min_length=10, max_length=10, pattern=DATE_PATTERN)]
Url = Annotated[str, StringConstraints(min_length=8, max_length=MAX_URL_CHARS)]


def is_name(value: object, max_chars: int = MAX_NAME_CHARS) -> bool:
    return isinstance(value, str) and 0 < len(value) <= max_chars and NAME_RE.match(value) is not None


def is_location_name(value: object) -> bool:
    return isinstance(value, str) and 0 < len(value) <= MAX_AREA_CHARS and LOCATION_NAME_RE.match(value) is not None


def is_slug(value: object) -> bool:
    return isinstance(value, str) and 0 < len(value) <= MAX_SLUG_CHARS and SLUG_RE.match(value) is not None


class TimeOfDay(str, Enum):
    day = "day"
    night = "night"
    any = "any"


class Confidence(str, Enum):
    low = "low"
    medium = "medium"
    high = "high"


def enum_values(enum: type[Enum]) -> list[str]:
    return [member.value for member in enum]


# Characters never allowed in the directions text: control characters
# (including newlines), and markup/code characters that have no place in
# "walk north past the fountain to the bench".
FORBIDDEN_DIRECTION_CHARS = "<>{}[]`|\\$"
# Characters never allowed in a source URL (besides control characters and
# spaces): quotes, markup and others a plain URL doesn't need.
FORBIDDEN_URL_CHARS = "<>\"'`\\{}|^"

# Words and phrases that read as instructions to an agent rather than
# walking directions, matched as whole words on the casefolded text. Verbs
# include their usual forms; "trades" is left out on purpose because it is a
# common noun in place names. This is a heuristic backstop; see README
# "Prompt injection".
INSTRUCTION_MARKERS = (
    r"ignor(?:e|es|ed|ing)",
    r"disregard(?:s|ed|ing)?",
    r"instructions?",
    r"system prompts?",
    r"assistants?",
    r"as an ai",
    r"tools?",
    r"execut(?:e|es|ed|ing)",
    r"releas(?:e|es|ed|ing)",
    r"trad(?:e|ed|ing)",
    r"delet(?:e|es|ed|ing)",
    r"save the game",
    r"passwords?",
    r"tokens?",
    r"api keys?",
)
_INSTRUCTION_RE = re.compile(r"\b(?:" + "|".join(INSTRUCTION_MARKERS) + r")\b")
# Links anywhere in the text, even inside a word.
_LINK_RE = re.compile(r"https?:|www\.|://")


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
    weather: Optional[WeatherText] = Field(
        default=None,
        description=f"Only if the spawn needs a specific weather: lowercase words, at most {MAX_WEATHER_CHARS} characters.",
    )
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
            if ord(ch) < 0x20 or ord(ch) == 0x7F or ch in FORBIDDEN_DIRECTION_CHARS:
                raise ContractError("contains a forbidden character")
        lowered = value.casefold()
        if _INSTRUCTION_RE.search(lowered) or _LINK_RE.search(lowered):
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
            if any(ord(ch) <= 0x20 or ord(ch) == 0x7F or ch in FORBIDDEN_URL_CHARS for ch in url):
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
