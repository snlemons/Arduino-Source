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
DEFAULT_CACHE_DIR = PROJECT_DIR / "cache"
DEFAULT_TTL_HOURS = 24.0

# (env var, section, key)
_SETTINGS = {
    "web_agent_base_url": ("RESEARCH_BRIDGE_WEB_AGENT_BASE_URL", "web_agent", "base_url"),
    "web_agent_api_key": ("RESEARCH_BRIDGE_WEB_AGENT_API_KEY", "web_agent", "api_key"),
    "web_agent_model": ("RESEARCH_BRIDGE_WEB_AGENT_MODEL", "web_agent", "model"),
    "web_agent_timeout_s": ("RESEARCH_BRIDGE_WEB_AGENT_TIMEOUT_S", "web_agent", "timeout_s"),
    "web_agent_json_mode": ("RESEARCH_BRIDGE_WEB_AGENT_JSON_MODE", "web_agent", "json_response_format"),
    "pa_agent_url": ("RESEARCH_BRIDGE_PA_AGENT_URL", "pa_agent", "url"),
    "pa_agent_token": ("RESEARCH_BRIDGE_PA_AGENT_TOKEN", "pa_agent", "token"),
    "locations_file": ("RESEARCH_BRIDGE_LOCATIONS_FILE", "locations", "file"),
    "cache_dir": ("RESEARCH_BRIDGE_CACHE_DIR", "cache", "dir"),
    "cache_ttl_hours": ("RESEARCH_BRIDGE_CACHE_TTL_HOURS", "cache", "ttl_hours"),
    "http_host": ("RESEARCH_BRIDGE_HTTP_HOST", "server", "host"),
    "http_port": ("RESEARCH_BRIDGE_HTTP_PORT", "server", "port"),
    "http_token": ("RESEARCH_BRIDGE_HTTP_TOKEN", "server", "token"),
    "http_allowed_hosts": ("RESEARCH_BRIDGE_HTTP_ALLOWED_HOSTS", "server", "allowed_hosts"),
}


class ConfigError(Exception):
    pass


@dataclass
class Config:
    web_agent_base_url: str
    web_agent_model: str
    web_agent_api_key: Optional[str] = field(default=None, repr=False)
    web_agent_timeout_s: float = 300.0
    web_agent_json_mode: bool = False
    pa_agent_url: Optional[str] = None
    pa_agent_token: Optional[str] = field(default=None, repr=False)
    locations_file: Optional[Path] = None
    cache_dir: Path = DEFAULT_CACHE_DIR
    cache_ttl: datetime.timedelta = datetime.timedelta(hours=DEFAULT_TTL_HOURS)
    http_host: str = "127.0.0.1"
    http_port: int = 8766
    http_token: Optional[str] = field(default=None, repr=False)
    #: Extra Host header values accepted in HTTP mode, as "name:port" or
    #: "name:*" (loopback is always accepted).
    http_allowed_hosts: list[str] = field(default_factory=list)


def _bool(value: object) -> bool:
    if isinstance(value, bool):
        return value
    return str(value).strip().lower() in ("1", "true", "yes", "on")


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
    for name, (var, section, key) in _SETTINGS.items():
        if env.get(var, "") != "":
            values[name] = env[var]
        else:
            section_data = file_data.get(section)
            if isinstance(section_data, dict) and key in section_data and section_data[key] != "":
                value = section_data[key]
                # Relative paths in the file are relative to the file.
                if name in ("cache_dir", "locations_file") and not Path(str(value)).is_absolute():
                    value = file_path.parent / str(value)
                values[name] = value

    missing = [_SETTINGS[n][0] for n in ("web_agent_base_url", "web_agent_model") if n not in values]
    if missing:
        raise ConfigError("missing setting(s): " + ", ".join(missing))
    if "pa_agent_url" not in values and "locations_file" not in values:
        raise ConfigError(
            "set RESEARCH_BRIDGE_PA_AGENT_URL (PA's agent API) or RESEARCH_BRIDGE_LOCATIONS_FILE (static list)"
        )

    try:
        return Config(
            web_agent_base_url=str(values["web_agent_base_url"]),
            web_agent_model=str(values["web_agent_model"]),
            web_agent_api_key=_opt_str(values.get("web_agent_api_key")),
            web_agent_timeout_s=float(values.get("web_agent_timeout_s", 300.0)),
            web_agent_json_mode=_bool(values.get("web_agent_json_mode", False)),
            pa_agent_url=_opt_str(values.get("pa_agent_url")),
            pa_agent_token=_opt_str(values.get("pa_agent_token")),
            locations_file=Path(str(values["locations_file"])) if "locations_file" in values else None,
            cache_dir=Path(str(values["cache_dir"])) if "cache_dir" in values else DEFAULT_CACHE_DIR,
            cache_ttl=datetime.timedelta(hours=float(values.get("cache_ttl_hours", DEFAULT_TTL_HOURS))),
            http_host=str(values.get("http_host", "127.0.0.1")),
            http_port=int(values.get("http_port", 8766)),
            http_token=_opt_str(values.get("http_token")),
            http_allowed_hosts=_str_list(values.get("http_allowed_hosts")),
        )
    except (TypeError, ValueError):
        raise ConfigError("a numeric setting has an invalid value") from None


def _opt_str(value: object) -> Optional[str]:
    return None if value is None else str(value)


def _str_list(value: object) -> list[str]:
    if value is None:
        return []
    if isinstance(value, list):
        return [str(v).strip() for v in value if str(v).strip()]
    return [v.strip() for v in str(value).split(",") if v.strip()]
