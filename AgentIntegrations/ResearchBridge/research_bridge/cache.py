"""On-disk cache of accepted answers.

One JSON file per question, named by `Question.cache_key`:

    {
      "version": 1,
      "question": {"species": "...", "form": null},
      "retrieved_at": "2026-11-28T12:00:00+00:00",
      "expires_at": "2026-11-29T12:00:00+00:00",
      "sources": ["https://..."],
      "answer": {"candidates": [...]}
    }

Entries are re-validated against the contract when read, so a damaged or
hand-edited file is treated as a miss, never passed on.
"""

from __future__ import annotations

import datetime
import json
import os
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Optional

from pydantic import ValidationError

from .contract import Answer
from .question import Question

_VERSION = 1

Clock = Callable[[], datetime.datetime]


def utc_now() -> datetime.datetime:
    return datetime.datetime.now(datetime.timezone.utc)


@dataclass(frozen=True)
class CacheEntry:
    answer: Answer
    retrieved_at: datetime.datetime
    expires_at: datetime.datetime

    @property
    def sources(self) -> list[str]:
        seen: list[str] = []
        for candidate in self.answer.candidates:
            for url in candidate.sources:
                if url not in seen:
                    seen.append(url)
        return seen

    def to_result(self, *, from_cache: bool, slugs_rechecked: bool) -> dict:
        """The accepted-answer shape the `research` tool returns."""
        return {
            "status": "accepted",
            "from_cache": from_cache,
            "slugs_rechecked": slugs_rechecked,
            "retrieved_at": self.retrieved_at.isoformat(),
            "expires_at": self.expires_at.isoformat(),
            "sources": self.sources,
            "answer": self.answer.model_dump(mode="json", exclude_none=True),
        }


class AnswerCache:
    def __init__(self, directory: Path, ttl: datetime.timedelta, clock: Clock = utc_now):
        self.directory = Path(directory)
        self.ttl = ttl
        self.clock = clock

    def _path(self, question: Question) -> Path:
        return self.directory / f"{question.cache_key}.json"

    def get(self, question: Question) -> Optional[CacheEntry]:
        """Return a fresh entry, or None if missing, expired or damaged."""
        try:
            data = json.loads(self._path(question).read_text(encoding="utf-8"))
            if data.get("version") != _VERSION:
                return None
            retrieved_at = datetime.datetime.fromisoformat(data["retrieved_at"])
            expires_at = datetime.datetime.fromisoformat(data["expires_at"])
            answer = Answer.model_validate_json(json.dumps(data["answer"]), strict=True)
        except (OSError, ValueError, KeyError, TypeError, AttributeError, ValidationError):
            return None
        if retrieved_at.tzinfo is None or expires_at.tzinfo is None:
            return None
        if self.clock() >= expires_at:
            return None
        return CacheEntry(answer, retrieved_at, expires_at)

    def put(self, question: Question, answer: Answer) -> CacheEntry:
        now = self.clock()
        entry = CacheEntry(answer, now, now + self.ttl)
        data = {
            "version": _VERSION,
            "question": question.to_json(),
            "retrieved_at": entry.retrieved_at.isoformat(),
            "expires_at": entry.expires_at.isoformat(),
            "sources": entry.sources,
            "answer": answer.model_dump(mode="json", exclude_none=True),
        }
        self.directory.mkdir(parents=True, exist_ok=True)
        path = self._path(question)
        tmp = path.with_suffix(".tmp")
        tmp.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")
        os.replace(tmp, path)
        return entry
