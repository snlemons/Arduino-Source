"""Client for the separate, web-enabled agent.

It speaks the OpenAI-compatible chat-completions API (Hermes Agent exposes
one). Only the assistant message text is returned; it is untrusted and goes
straight to the validator.
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from typing import Optional, Protocol

import httpx2

from .contract import MAX_REPLY_CHARS

# The HTTP response is capped well above the reply cap so that the JSON
# envelope around the message fits.
_MAX_RESPONSE_BYTES = MAX_REPLY_CHARS * 8


class WebAgentError(Exception):
    """The web agent could not be asked. The message is generated here and
    never contains the response body."""


class WebAgent(Protocol):
    async def ask(self, system_prompt: str, user_prompt: str) -> str:
        ...


@dataclass
class ChatCompletionsWebAgent:
    base_url: str
    model: str
    # Secrets are kept out of reprs (and so out of logs) with repr=False.
    # No defaults here: they live in Config.
    api_key: Optional[str] = field(repr=False)
    timeout_s: float
    json_response_format: bool

    async def ask(self, system_prompt: str, user_prompt: str) -> str:
        url = self.base_url.rstrip("/") + "/chat/completions"
        headers = {"Content-Type": "application/json"}
        if self.api_key:
            headers["Authorization"] = f"Bearer {self.api_key}"
        body: dict = {
            "model": self.model,
            "messages": [
                {"role": "system", "content": system_prompt},
                {"role": "user", "content": user_prompt},
            ],
            "temperature": 0,
            "stream": False,
        }
        if self.json_response_format:
            body["response_format"] = {"type": "json_object"}

        try:
            async with httpx2.AsyncClient(timeout=self.timeout_s, follow_redirects=False) as client:
                async with client.stream("POST", url, headers=headers, json=body) as response:
                    if response.status_code != 200:
                        raise WebAgentError(f"web agent returned HTTP {response.status_code}")
                    raw = b""
                    async for chunk in response.aiter_bytes():
                        raw += chunk
                        if len(raw) > _MAX_RESPONSE_BYTES:
                            raise WebAgentError("web agent response is too large")
        except WebAgentError:
            raise
        except httpx2.TimeoutException:
            raise WebAgentError("web agent timed out") from None
        except httpx2.HTTPError:
            raise WebAgentError("could not reach the web agent") from None

        try:
            data = json.loads(raw)
            content = data["choices"][0]["message"]["content"]
        except (ValueError, KeyError, IndexError, TypeError):
            raise WebAgentError("web agent response is not a chat-completions reply") from None
        if not isinstance(content, str):
            raise WebAgentError("web agent reply has no text content")
        return content
