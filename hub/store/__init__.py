"""The hub's data. `Store` is the default backend (SQLite, one file); `MariaDbStore` targets an external MariaDB server; base.py is the contract that every backend keeps (docs/HUB_LOGIN.md, "Data")."""
from .base import PICKS, PICTURE_DAYS, PROFILE_DAYS, PUBLIC, ActiveMatch, Line, Profile, StoreBase, StoreError, StoreUnavailable, Usage
from .mariadb import MariaDbStore
from .mariadb_conn import AsyncStoreAdapter, MariaDbConfig, config_from_env, parse_mariadb_url
from .sqlite import SCHEMA, Store

__all__ = [
    "PICKS",
    "PICTURE_DAYS",
    "PROFILE_DAYS",
    "PUBLIC",
    "SCHEMA",
    "ActiveMatch",
    "AsyncStoreAdapter",
    "Line",
    "MariaDbConfig",
    "MariaDbStore",
    "Profile",
    "Store",
    "StoreBase",
    "StoreError",
    "StoreUnavailable",
    "Usage",
    "config_from_env",
    "parse_mariadb_url",
]
