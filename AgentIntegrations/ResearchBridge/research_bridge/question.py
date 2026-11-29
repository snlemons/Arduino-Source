"""The research question: which species (and form) to look up."""

from __future__ import annotations

import hashlib
import json
from dataclasses import dataclass
from typing import Optional

from .contract import MAX_NAME_CHARS, is_name


class QuestionError(ValueError):
    """The question is not acceptable. The message is generated here."""


@dataclass(frozen=True)
class Question:
    species: str
    form: Optional[str] = None

    @classmethod
    def parse(cls, species: object, form: object = None) -> "Question":
        """Normalise and check the controlling agent's input. Names must use
        the contract's name format, so no instructions can be smuggled into
        the prompt sent to the web agent."""
        species = species.strip() if isinstance(species, str) else species
        form = form.strip() if isinstance(form, str) else form
        if not species:
            raise QuestionError("species is required")
        if not is_name(species):
            raise QuestionError(f"species must be a plain name of at most {MAX_NAME_CHARS} characters")
        if form == "":
            form = None
        if form is not None and not is_name(form):
            raise QuestionError(f"form must be a plain name of at most {MAX_NAME_CHARS} characters")
        return cls(species, form)

    @property
    def label(self) -> str:
        return self.species if not self.form else f"{self.species} ({self.form} form)"

    @property
    def cache_key(self) -> str:
        normalized = json.dumps([self.species.casefold(), (self.form or "").casefold()])
        return hashlib.sha256(normalized.encode("utf-8")).hexdigest()[:32]

    def to_json(self) -> dict:
        return {"species": self.species, "form": self.form}
