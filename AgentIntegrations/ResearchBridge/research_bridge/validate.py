"""Turn the web agent's raw reply into either a validated `Answer` or a list
of rejection reasons.

Rejection reasons are built only from this module's own strings, field
names from the contract, and list indices. No part of the reply (values,
unexpected keys, parser excerpts) ever ends up in a reason.
"""

from __future__ import annotations

import json
import re
from dataclasses import dataclass, field
from typing import Iterable, Optional, Union

from pydantic import ValidationError

from .contract import KNOWN_FIELD_NAMES, MAX_REPLY_CHARS, Answer, ContractError
from .question import Question

#: At most this many reasons are returned for one reply.
MAX_REASONS = 10

# A reply may be wrapped in exactly one markdown code fence (```json ... ```)
# with nothing else around it. Anything outside the fence is prose and is
# rejected like any other non-JSON reply.
_FENCE = re.compile(r"\A```(?:json|JSON)?[ \t]*\r?\n(?P<body>.*?)\r?\n```\Z", re.DOTALL)


@dataclass(frozen=True)
class Accepted:
    answer: Answer


@dataclass(frozen=True)
class Rejected:
    reasons: list[str] = field(default_factory=list)


Result = Union[Accepted, Rejected]


class _DuplicateKey(Exception):
    pass


def _no_duplicates(pairs):
    seen = {}
    for key, value in pairs:
        if key in seen:
            raise _DuplicateKey()
        seen[key] = value
    return seen


def _reject_constant(_name):
    raise ValueError("non-finite number")


def _error_location(loc: Iterable[Union[str, int]]) -> str:
    out = ""
    for part in loc:
        if isinstance(part, int):
            out += f"[{part}]"
        elif part in KNOWN_FIELD_NAMES:
            out += ("." if out else "") + part
        else:
            # Pydantic adds internal parts such as "function-after[...]" or
            # an enum/union member name; drop those. Anything else is an
            # unexpected key from the reply and must not be echoed.
            continue
    return out or "answer"


_TYPE_MESSAGES = {
    "extra_forbidden": "unexpected field (only the documented fields are allowed)",
    "missing": "required field is missing",
    "string_type": "must be a string",
    "list_type": "must be a list",
    "model_type": "must be an object",
    "dict_type": "must be an object",
    "model_attributes_type": "must be an object",
    "enum": "is not one of the allowed values",
    "string_too_long": "is longer than allowed",
    "string_too_short": "is empty or too short",
    "too_long": "has too many items",
    "too_short": "has too few items",
    "string_pattern_mismatch": "contains characters or a format that is not allowed",
    "json_invalid": "is not valid JSON",
    "json_type": "is not valid JSON",
}


def _reason(error: dict) -> str:
    loc = list(error.get("loc", ()))
    kind = error.get("type", "")
    where = _error_location(loc)
    if kind == "extra_forbidden":
        # The last loc part is the unexpected key itself; report its parent.
        where = _error_location(loc[:-1]) if loc else "answer"
    if kind == "value_error":
        ctx = error.get("ctx") or {}
        exc = ctx.get("error")
        if isinstance(exc, ContractError):
            return f"{where}: {exc}"
        return f"{where}: is not valid"
    if kind == "too_short" and where.endswith("sources"):
        return f"{where}: at least one source URL is required"
    return f"{where}: {_TYPE_MESSAGES.get(kind, 'is not valid')}"


def _extract_json_text(reply: str) -> Optional[str]:
    text = reply.strip()
    match = _FENCE.match(text)
    if match:
        text = match.group("body").strip()
    if not text.startswith("{") or not text.endswith("}"):
        return None
    return text


def validate_reply(reply: object, question: Question, known_slugs: Iterable[str]) -> Result:
    """Validate one raw reply to `question` against the contract, then with
    `check_answer`."""
    if not isinstance(reply, str) or not reply.strip():
        return Rejected(["reply is empty"])
    if len(reply) > MAX_REPLY_CHARS:
        return Rejected([f"reply is longer than {MAX_REPLY_CHARS} characters"])

    text = _extract_json_text(reply)
    if text is None:
        return Rejected(["reply is not a single JSON object (prose or other text around it)"])

    try:
        json.loads(text, object_pairs_hook=_no_duplicates, parse_constant=_reject_constant)
    except _DuplicateKey:
        return Rejected(["reply contains a duplicated field name"])
    except (ValueError, RecursionError):
        return Rejected(["reply is not valid JSON"])

    try:
        answer = Answer.model_validate_json(text, strict=True)
    except ValidationError as exc:
        return Rejected(_capped(_reason(e) for e in exc.errors(include_url=False, include_input=False)))

    return check_answer(answer, question, known_slugs)


def check_answer(answer: Answer, question: Question, known_slugs: Iterable[str]) -> Result:
    """Checks that need more than the contract: every candidate is the
    species (and, if the question names one, the form) that was asked
    about, and every travel_spot is a known slug. Case-insensitive."""
    reasons = []
    slugs = set(known_slugs)
    wanted_species = question.species.casefold()
    wanted_form = question.form.casefold() if question.form else None
    for i, candidate in enumerate(answer.candidates):
        if candidate.species.casefold() != wanted_species:
            reasons.append(f"candidates[{i}].species: does not match the species that was asked about")
        if wanted_form is not None and (candidate.form or "").casefold() != wanted_form:
            reasons.append(f"candidates[{i}].form: does not match the form that was asked about")
        if candidate.travel_spot not in slugs:
            reasons.append(f"candidates[{i}].travel_spot: not a known fast-travel location")
    if reasons:
        return Rejected(_capped(reasons))
    return Accepted(answer)


def _capped(reasons: Iterable[str]) -> list[str]:
    """Remove duplicates (keeping order) and keep at most MAX_REASONS."""
    out: list[str] = []
    for reason in reasons:
        if reason not in out:
            out.append(reason)
            if len(out) >= MAX_REASONS:
                break
    return out
