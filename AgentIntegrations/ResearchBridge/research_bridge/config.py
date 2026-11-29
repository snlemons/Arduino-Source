"""Configuration from environment variables and an optional local TOML file.

Environment variables win over the file. The file defaults to
`research_bridge.local.toml` next to this package's folder (gitignored) and
can be moved with RESEARCH_BRIDGE_CONFIG. Secrets are never logged or shown
in reprs.
"""

from __future__ import annotations

import datetime
import os
import tomllib
from dataclasses import dataclass, field
from pathlib import Path
from typing import Mapping, Optional

PROJECT_DIR = Path(__file__).resolve().parent.parent
DEFAULT_CONFIG_FILE = PROJECT_DIR / "research_bridge.local.toml"


class ConfigError(Exception):
    pass


@dataclass
class Config:
    """The field defaults below are the only place defaults are defined."""

    web_agent_base_url: str
    web_agent_model: str
    # Secrets are kept out of reprs (and so out of logs) with repr=False.
    web_agent_api_key: Optional[str] = field(default=None, repr=False)
    web_agent_timeout_s: float = 300.0
    web_agent_json_mode: bool = False
    pa_agent_url: Optional[str] = None
    pa_agent_token: Optional[str] = field(default=None, repr=False)
    locations_file: Optional[Path] = None
    cache_dir: Path = PROJECT_DIR / "cache"
    cache_ttl_hours: float = 24.0
    http_host: str = "127.0.0.1"
    http_port: int = 8766
    http_token: Optional[str] = field(default=None, repr=False)
    #: Extra Host header values accepted in HTTP mode, as "name:port" or
    #: "name:*" (loopback is always accepted).
    http_allowed_hosts: list[str] = field(default_factory=list)

    @property
    def cache_ttl(self) -> datetime.timedelta:
        return datetime.timedelta(hours=self.cache_ttl_hours)


def _parse_bool(value: object) -> bool:
    if isinstance(value, bool):
        return value
    return str(value).strip().lower() in ("1", "true", "yes", "on")


def _parse_str_list(value: object) -> list[str]:
    if isinstance(value, list):
        return [str(v).strip() for v in value if str(v).strip()]
    return [v.strip() for v in str(value).split(",") if v.strip()]


def _parse_path(value: object) -> Path:
    return Path(str(value))


# Config field -> (env var, file section, file key, parser)
_SETTINGS = {
    "web_agent_base_url": ("RESEARCH_BRIDGE_WEB_AGENT_BASE_URL", "web_agent", "base_url", str),
    "web_agent_api_key": ("RESEARCH_BRIDGE_WEB_AGENT_API_KEY", "web_agent", "api_key", str),
    "web_agent_model": ("RESEARCH_BRIDGE_WEB_AGENT_MODEL", "web_agent", "model", str),
    "web_agent_timeout_s": ("RESEARCH_BRIDGE_WEB_AGENT_TIMEOUT_S", "web_agent", "timeout_s", float),
    "web_agent_json_mode": ("RESEARCH_BRIDGE_WEB_AGENT_JSON_MODE", "web_agent", "json_response_format", _parse_bool),
    "pa_agent_url": ("RESEARCH_BRIDGE_PA_AGENT_URL", "pa_agent", "url", str),
    "pa_agent_token": ("RESEARCH_BRIDGE_PA_AGENT_TOKEN", "pa_agent", "token", str),
    "locations_file": ("RESEARCH_BRIDGE_LOCATIONS_FILE", "locations", "file", _parse_path),
    "cache_dir": ("RESEARCH_BRIDGE_CACHE_DIR", "cache", "dir", _parse_path),
    "cache_ttl_hours": ("RESEARCH_BRIDGE_CACHE_TTL_HOURS", "cache", "ttl_hours", float),
    "http_host": ("RESEARCH_BRIDGE_HTTP_HOST", "server", "host", str),
    "http_port": ("RESEARCH_BRIDGE_HTTP_PORT", "server", "port", int),
    "http_token": ("RESEARCH_BRIDGE_HTTP_TOKEN", "server", "token", str),
    "http_allowed_hosts": ("RESEARCH_BRIDGE_HTTP_ALLOWED_HOSTS", "server", "allowed_hosts", _parse_str_list),
}
_FILE_RELATIVE_PATHS = ("cache_dir", "locations_file")


def load_config(env: Optional[Mapping[str, str]] = None) -> Config:
    env = os.environ if env is None else env
    file_path = Path(env["RESEARCH_BRIDGE_CONFIG"]) if env.get("RESEARCH_BRIDGE_CONFIG") else DEFAULT_CONFIG_FILE
    file_data: dict = {}
    if file_path.is_file():
        try:
            file_data = tomllib.loads(file_path.read_text(encoding="utf-8"))
        except (OSError, tomllib.TOMLDecodeError):
            raise ConfigError("could not read the local config file") from None
    elif env.get("RESEARCH_BRIDGE_CONFIG"):
        raise ConfigError("RESEARCH_BRIDGE_CONFIG points to a file that does not exist")

    values: dict[str, object] = {}
    for name, (var, section, key, _) in _SETTINGS.items():
        if env.get(var, "") != "":
            values[name] = env[var]
        else:
            section_data = file_data.get(section)
            if isinstance(section_data, dict) and key in section_data and section_data[key] != "":
                value = section_data[key]
                # Relative paths in the file are relative to the file.
                if name in _FILE_RELATIVE_PATHS and not Path(str(value)).is_absolute():
                    value = file_path.parent / str(value)
                values[name] = value

    missing = [_SETTINGS[n][0] for n in ("web_agent_base_url", "web_agent_model") if n not in values]
    if missing:
        raise ConfigError("missing setting(s): " + ", ".join(missing))
    if "pa_agent_url" not in values and "locations_file" not in values:
        raise ConfigError(
            "set RESEARCH_BRIDGE_PA_AGENT_URL (PA's agent API) or RESEARCH_BRIDGE_LOCATIONS_FILE (static list)"
        )

    kwargs = {}
    for name, value in values.items():
        parse = _SETTINGS[name][3]
        try:
            kwargs[name] = parse(value)
        except (TypeError, ValueError):
            raise ConfigError(f"{_SETTINGS[name][0]} has an invalid value") from None
    return Config(**kwargs)
