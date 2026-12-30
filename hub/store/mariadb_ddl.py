"""Single-source-of-truth InnoDB DDL and table metadata for all three MariaDB schemas.

Covers:
  - `hub`       (`hub.db`, schema v4 + additive/lazy tables: 38 tables)
  - `analytics` (`analytics.db`, schema v1: 5 tables)
  - `server`    (`ants.db`, schema v14: 17 active tables)

Design invariants:
  - Every table uses InnoDB, `utf8mb4` character set, and `utf8mb4_nopad_bin` collation by default
    (fixed-format ASCII/hex keys use `ascii_nopad_bin`) so unique keys, usernames, hashes, and
    identifiers preserve exact case and trailing-space semantics matching SQLite.
  - Every table name, column name, and index name is backtick-quoted to prevent MariaDB
    reserved-keyword collisions (`lines`, `mod`, `by`, `key`, `show`, `system`, etc.).
  - Every indexed VARCHAR column stays well below InnoDB's 3,072-byte key limit; large
    JSON/text blobs use TEXT/MEDIUMTEXT and binary payloads use MEDIUMBLOB.
  - All 64-bit Unix timestamps and counters use BIGINT.
  - Tables in each `*_TABLE_SPECS` tuple are ordered parent-before-child so foreign-key
    imports succeed cleanly in sequence.
"""
import dataclasses
from typing import Optional

SCHEMA_VERSIONS = {
    "hub": 4,
    "analytics": 1,
    "server": 14,
}


@dataclasses.dataclass(frozen=True)
class TableSpec:
    """Canonical schema metadata shared by MariaDB backends and the SQLite importer."""

    name: str
    columns: tuple
    primary_key: tuple
    ddl: str
    autoincrement: Optional[str] = None
    rowid_column: Optional[str] = None
    lazy: bool = False
    blob_columns: tuple = ()
    int_columns: tuple = ()

    @property
    def target_columns(self):
        """Columns written to MariaDB (canonical SQLite columns plus any rowid preservation column)."""
        if self.rowid_column:
            return self.columns + (self.rowid_column,)
        return self.columns


# =============================================================================
# Schema 1: `hub` (hub/store/sqlite.py, schema v4 + additive/lazy tables)
# =============================================================================

HUB_TABLE_SPECS = (
    TableSpec(
        name="email_accounts",
        columns=('account', 'email', 'password_hash', 'created', 'email_verified_at'),
        primary_key=('account',),
        int_columns=('created', 'email_verified_at'),
        lazy=True,
        ddl="""\
CREATE TABLE IF NOT EXISTS `email_accounts` (
    `account` VARCHAR(20) PRIMARY KEY,
    `email` VARCHAR(254) NOT NULL UNIQUE,
    `password_hash` VARCHAR(180) NOT NULL,
    `created` BIGINT NOT NULL,
    `email_verified_at` BIGINT NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="email_tokens",
        columns=('digest', 'account', 'purpose', 'expires'),
        primary_key=('digest',),
        int_columns=('expires',),
        lazy=True,
        ddl="""\
CREATE TABLE IF NOT EXISTS `email_tokens` (
    `digest` VARCHAR(64) PRIMARY KEY,
    `account` VARCHAR(20) NOT NULL,
    `purpose` VARCHAR(10) NOT NULL,
    `expires` BIGINT NOT NULL,
    KEY `tokens_account` (`account`),
    KEY `tokens_expiry` (`expires`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="discord_links",
        columns=('discord_id', 'account'),
        primary_key=('discord_id',),
        int_columns=(),
        lazy=True,
        ddl="""\
CREATE TABLE IF NOT EXISTS `discord_links` (
    `discord_id` VARCHAR(20) PRIMARY KEY,
    `account` VARCHAR(20) NOT NULL UNIQUE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="discord_unlinked",
        columns=('discord_id', 'account'),
        primary_key=('discord_id',),
        lazy=True,
        ddl="""\
CREATE TABLE IF NOT EXISTS `discord_unlinked` (
    `discord_id` VARCHAR(20) PRIMARY KEY,
    `account` VARCHAR(20) NOT NULL,
    KEY `discord_unlinked_account` (`account`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="challenge_names",
        columns=('name', 'account', 'issued'),
        primary_key=("name",),
        lazy=True,
        int_columns=('issued',),
        ddl="""CREATE TABLE IF NOT EXISTS `challenge_names` (
    `name` VARCHAR(64) NOT NULL,
    `account` VARCHAR(64) NOT NULL,
    `issued` BIGINT NOT NULL,
    PRIMARY KEY (`name`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="challenge_players",
        columns=('account', 'name', 'bot_challenge_rating', 'wins', 'losses', 'streak', 'splits_json'),
        primary_key=("account",),
        lazy=True,
        int_columns=('bot_challenge_rating', 'wins', 'losses', 'streak'),
        ddl="""CREATE TABLE IF NOT EXISTS `challenge_players` (
    `account` VARCHAR(64) NOT NULL,
    `name` VARCHAR(64) NOT NULL,
    `bot_challenge_rating` INT NOT NULL,
    `wins` INT NOT NULL,
    `losses` INT NOT NULL,
    `streak` INT NOT NULL,
    `splits_json` VARCHAR(2048) NOT NULL DEFAULT '{}',
    PRIMARY KEY (`account`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="challenge_matches",
        columns=('match_id', 'bot_tier', 'map_name', 'mode', 'human_won', 'ended', 'match_format'),
        primary_key=("match_id",),
        lazy=True,
        int_columns=('human_won', 'ended'),
        ddl="""CREATE TABLE IF NOT EXISTS `challenge_matches` (
    `match_id` VARCHAR(128) NOT NULL,
    `bot_tier` VARCHAR(32) NOT NULL,
    `map_name` VARCHAR(128) NOT NULL,
    `mode` VARCHAR(32) NOT NULL,
    `human_won` INT NOT NULL,
    `ended` BIGINT NOT NULL,
    `match_format` VARCHAR(3) NOT NULL DEFAULT '1v1',
    PRIMARY KEY (`match_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="account_merge_tokens",
        columns=('digest', 'target_account', 'source_account', 'email', 'expires'),
        primary_key=('digest',),
        int_columns=('expires',),
        lazy=True,
        ddl="""\
CREATE TABLE IF NOT EXISTS `account_merge_tokens` (
    `digest` VARCHAR(64) PRIMARY KEY,
    `target_account` VARCHAR(20) NOT NULL,
    `source_account` VARCHAR(20) NOT NULL,
    `email` VARCHAR(254) NOT NULL,
    `expires` BIGINT NOT NULL,
    KEY `merge_tokens_target` (`target_account`),
    KEY `merge_tokens_source` (`source_account`),
    KEY `merge_tokens_expiry` (`expires`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="meta",
        columns=("k", "v"),
        primary_key=("k",),
        int_columns=("v",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `meta` (
    `k` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `v` BIGINT NOT NULL,
    PRIMARY KEY (`k`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="secrets",
        columns=("k", "v"),
        primary_key=("k",),
        blob_columns=("v",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `secrets` (
    `k` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `v` MEDIUMBLOB NOT NULL,
    PRIMARY KEY (`k`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="lines",
        columns=("id", "at", "account", "name", "text", "mod", "deleted", "del_seq", "del_by", "tag", "reply_to"),
        primary_key=("id",),
        autoincrement="id",
        int_columns=("id", "at", "mod", "deleted", "del_seq", "reply_to"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `lines` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `at` BIGINT NOT NULL,
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    `text` MEDIUMTEXT NOT NULL,
    `mod` TINYINT NOT NULL DEFAULT 0,
    `deleted` TINYINT NOT NULL DEFAULT 0,
    `del_seq` BIGINT NOT NULL DEFAULT 0,
    `del_by` VARCHAR(64) NULL DEFAULT NULL,
    `tag` VARCHAR(32) NOT NULL DEFAULT '',
    `reply_to` BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (`id`),
    KEY `lines_at` (`at`),
    KEY `lines_name` (`name`),
    KEY `lines_del_seq` (`del_seq`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="mutes",
        columns=("account", "until", "at", "by", "name"),
        primary_key=("account",),
        int_columns=("until", "at"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `mutes` (
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `until` BIGINT NOT NULL,
    `at` BIGINT NOT NULL,
    `by` VARCHAR(64) NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    PRIMARY KEY (`account`),
    KEY `mutes_until` (`until`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="ip_bans",
        columns=("address", "name"),
        primary_key=("address",),
        lazy=True,
        ddl="""CREATE TABLE IF NOT EXISTS `ip_bans` (
    `address` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    PRIMARY KEY (`address`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="guest_bans",
        columns=("address", "until", "name"),
        primary_key=("address",),
        int_columns=("until",),
        lazy=True,
        ddl="""\
CREATE TABLE IF NOT EXISTS `guest_bans` (
    `address` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `until` BIGINT NOT NULL,
    `name` VARCHAR(128) NOT NULL DEFAULT '',
    PRIMARY KEY (`address`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="bans",
        columns=("account", "at", "by", "name"),
        primary_key=("account",),
        int_columns=("at",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `bans` (
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `at` BIGINT NOT NULL,
    `by` VARCHAR(64) NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    PRIMARY KEY (`account`),
    KEY `bans_at` (`at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="sessions",
        columns=("id", "account", "name", "created", "expires", "kind"),
        primary_key=("id",),
        int_columns=("created", "expires"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `sessions` (
    `id` VARCHAR(128) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    `created` BIGINT NOT NULL,
    `expires` BIGINT NOT NULL,
    `kind` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT 'web',
    PRIMARY KEY (`id`),
    KEY `sessions_account` (`account`),
    KEY `sessions_expires` (`expires`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="modlog",
        columns=("id", "at", "actor", "action", "target", "detail"),
        primary_key=("id",),
        autoincrement="id",
        int_columns=("id", "at"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `modlog` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `at` BIGINT NOT NULL,
    `actor` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `action` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `target` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `detail` VARCHAR(128) NOT NULL DEFAULT '',
    PRIMARY KEY (`id`),
    KEY `modlog_at` (`at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="profiles",
        columns=("account", "username", "display", "pick", "updated"),
        primary_key=("account",),
        int_columns=("updated",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `profiles` (
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `username` VARCHAR(128) NOT NULL,
    `display` VARCHAR(128) NOT NULL DEFAULT '',
    `pick` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `updated` BIGINT NOT NULL,
    PRIMARY KEY (`account`),
    KEY `profiles_username` (`username`),
    KEY `profiles_updated` (`updated`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="pictures",
        columns=("ref", "show", "name", "png", "until", "at"),
        primary_key=("ref",),
        blob_columns=("png",),
        int_columns=("show", "until", "at"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `pictures` (
    `ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `show` TINYINT NOT NULL DEFAULT 1,
    `name` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NULL DEFAULT NULL,
    `png` MEDIUMBLOB NULL,
    `until` BIGINT NOT NULL DEFAULT 0,
    `at` BIGINT NOT NULL,
    PRIMARY KEY (`ref`),
    UNIQUE KEY `pictures_name` (`name`),
    KEY `pictures_at` (`at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="images",
        columns=("name", "ref", "line", "x", "w", "h", "tw", "th", "anim", "bytes", "at"),
        primary_key=("name",),
        int_columns=("line", "w", "h", "tw", "th", "anim", "bytes", "at"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `images` (
    `name` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `line` BIGINT NULL DEFAULT NULL,
    `x` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `w` INT NOT NULL,
    `h` INT NOT NULL,
    `tw` INT NOT NULL,
    `th` INT NOT NULL,
    `anim` TINYINT NOT NULL DEFAULT 0,
    `bytes` BIGINT NOT NULL,
    `at` BIGINT NOT NULL,
    PRIMARY KEY (`name`),
    KEY `images_line` (`line`),
    KEY `images_ref` (`ref`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="noimages",
        columns=("ref", "at", "by"),
        primary_key=("ref",),
        int_columns=("at",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `noimages` (
    `ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `at` BIGINT NOT NULL,
    `by` VARCHAR(64) NOT NULL,
    PRIMARY KEY (`ref`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="alerts",
        columns=("id", "ref", "at", "kind", "body", "from_ref", "line", "unread"),
        primary_key=("id",),
        autoincrement="id",
        lazy=True,
        int_columns=("id", "at", "line", "unread"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `alerts` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `at` BIGINT NOT NULL,
    `kind` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `body` TEXT NOT NULL,
    `from_ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '',
    `line` BIGINT NULL DEFAULT NULL,
    `unread` TINYINT NOT NULL DEFAULT 1,
    PRIMARY KEY (`id`),
    KEY `alerts_ref` (`ref`, `id`),
    KEY `alerts_line` (`line`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="ignores",
        columns=("ref", "other", "name", "at"),
        primary_key=("ref", "other"),
        autoincrement="seq",
        rowid_column="seq",
        lazy=True,
        int_columns=("at",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `ignores` (
    `ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `other` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    `at` BIGINT NOT NULL,
    `seq` BIGINT NOT NULL AUTO_INCREMENT,
    PRIMARY KEY (`ref`, `other`),
    UNIQUE KEY `ignores_seq` (`seq`),
    KEY `ignores_other` (`other`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="nicknames",
        columns=("account", "nick", "folded", "key", "nick_at", "tag", "tag_at"),
        primary_key=("account",),
        lazy=True,
        int_columns=("nick_at", "tag_at"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `nicknames` (
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `nick` VARCHAR(128) NOT NULL,
    `folded` VARCHAR(128) NOT NULL,
    `key` VARCHAR(128) NOT NULL,
    `nick_at` BIGINT NOT NULL,
    `tag` VARCHAR(32) NOT NULL DEFAULT '',
    `tag_at` BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (`account`),
    UNIQUE KEY `nicknames_key` (`key`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="nick_hold",
        columns=("key", "folded", "account", "until"),
        primary_key=("key",),
        lazy=True,
        int_columns=("until",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `nick_hold` (
    `key` VARCHAR(128) NOT NULL,
    `folded` VARCHAR(128) NOT NULL,
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `until` BIGINT NOT NULL,
    PRIMARY KEY (`key`),
    KEY `nick_hold_account` (`account`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="login_claim",
        columns=("account", "key", "until"),
        primary_key=("account",),
        lazy=True,
        int_columns=("until",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `login_claim` (
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `key` VARCHAR(128) NOT NULL,
    `until` BIGINT NOT NULL,
    PRIMARY KEY (`account`),
    UNIQUE KEY `login_claim_key` (`key`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="follows",
        columns=("ref", "other", "name", "at"),
        primary_key=("ref", "other"),
        autoincrement="seq",
        rowid_column="seq",
        lazy=True,
        int_columns=("at",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `follows` (
    `ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `other` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    `at` BIGINT NOT NULL,
    `seq` BIGINT NOT NULL AUTO_INCREMENT,
    PRIMARY KEY (`ref`, `other`),
    UNIQUE KEY `follows_seq` (`seq`),
    KEY `follows_other` (`other`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="dms",
        columns=("id", "at", "frm", "tor", "frm_name", "to_name", "text", "hide", "gone_frm", "gone_to", "unread"),
        primary_key=("id",),
        autoincrement="id",
        lazy=True,
        int_columns=("id", "at", "hide", "gone_frm", "gone_to", "unread"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `dms` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `at` BIGINT NOT NULL,
    `frm` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `tor` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `frm_name` VARCHAR(128) NOT NULL,
    `to_name` VARCHAR(128) NOT NULL,
    `text` MEDIUMTEXT NOT NULL,
    `hide` TINYINT NOT NULL DEFAULT 0,
    `gone_frm` TINYINT NOT NULL DEFAULT 0,
    `gone_to` TINYINT NOT NULL DEFAULT 0,
    `unread` TINYINT NOT NULL DEFAULT 1,
    PRIMARY KEY (`id`),
    KEY `dms_frm` (`frm`, `tor`, `id`),
    KEY `dms_to` (`tor`, `frm`, `id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="reports",
        columns=("id", "at", "reporter", "reported", "reporter_name", "reported_name", "why", "msg", "copy", "closed"),
        primary_key=("id",),
        autoincrement="id",
        lazy=True,
        int_columns=("id", "at", "msg", "closed"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `reports` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `at` BIGINT NOT NULL,
    `reporter` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `reported` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `reporter_name` VARCHAR(128) NOT NULL,
    `reported_name` VARCHAR(128) NOT NULL,
    `why` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `msg` BIGINT NOT NULL,
    `copy` MEDIUMTEXT NOT NULL,
    `closed` BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (`id`),
    KEY `reports_reporter` (`reporter`, `msg`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="ai_keys",
        columns=("id", "ref", "name", "scope", "digest", "made", "ends", "used", "calls", "revoked"),
        primary_key=("id",),
        autoincrement="seq",
        rowid_column="seq",
        lazy=True,
        int_columns=("made", "ends", "used", "calls", "revoked"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `ai_keys` (
    `id` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    `scope` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `digest` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `made` BIGINT NOT NULL,
    `ends` BIGINT NOT NULL,
    `used` BIGINT NOT NULL DEFAULT 0,
    `calls` BIGINT NOT NULL DEFAULT 0,
    `revoked` BIGINT NOT NULL DEFAULT 0,
    `seq` BIGINT NOT NULL AUTO_INCREMENT,
    PRIMARY KEY (`id`),
    UNIQUE KEY `ai_keys_seq` (`seq`),
    KEY `ai_keys_ref` (`ref`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="ai_log",
        columns=("id", "at", "key", "ref", "tool", "cells", "ok", "ms"),
        primary_key=("id",),
        autoincrement="id",
        lazy=True,
        int_columns=("id", "at", "cells", "ok", "ms"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `ai_log` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `at` BIGINT NOT NULL,
    `key` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `tool` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `cells` BIGINT NOT NULL,
    `ok` TINYINT NOT NULL,
    `ms` BIGINT NOT NULL,
    PRIMARY KEY (`id`),
    KEY `ai_log_at` (`at`),
    KEY `ai_log_ref` (`ref`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="discord_bridge_keys",
        columns=("id", "name", "scope", "digest", "made", "ends", "used", "calls", "revoked"),
        primary_key=("id",),
        autoincrement="seq",
        rowid_column="seq",
        lazy=True,
        int_columns=("made", "ends", "used", "calls", "revoked"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `discord_bridge_keys` (
    `id` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    `scope` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `digest` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `made` BIGINT NOT NULL,
    `ends` BIGINT NOT NULL,
    `used` BIGINT NOT NULL DEFAULT 0,
    `calls` BIGINT NOT NULL DEFAULT 0,
    `revoked` BIGINT NOT NULL DEFAULT 0,
    `seq` BIGINT NOT NULL AUTO_INCREMENT,
    PRIMARY KEY (`id`),
    UNIQUE KEY `discord_bridge_keys_seq` (`seq`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="discord_bridge_channels",
        columns=("channel_id", "label", "allow_write", "added"),
        primary_key=("channel_id",),
        lazy=True,
        int_columns=("allow_write", "added"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `discord_bridge_channels` (
    `channel_id` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `label` VARCHAR(128) NOT NULL,
    `allow_write` TINYINT NOT NULL DEFAULT 0,
    `added` BIGINT NOT NULL,
    PRIMARY KEY (`channel_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="discord_bridge_log",
        columns=(
            "id", "at", "key_id", "tool", "channel_id", "ok", "ms",
            "key_name", "channel_name", "thread_id", "thread_name", "message_id", "status", "summary",
        ),
        primary_key=("id",),
        autoincrement="id",
        lazy=True,
        int_columns=("id", "at", "ok", "ms"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `discord_bridge_log` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `at` BIGINT NOT NULL,
    `key_id` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `tool` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `channel_id` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '',
    `ok` TINYINT NOT NULL,
    `ms` BIGINT NOT NULL,
    `key_name` VARCHAR(128) NOT NULL DEFAULT '',
    `channel_name` VARCHAR(128) NOT NULL DEFAULT '',
    `thread_id` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '',
    `thread_name` VARCHAR(128) NOT NULL DEFAULT '',
    `message_id` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '',
    `status` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '',
    `summary` VARCHAR(1024) NOT NULL DEFAULT '',
    PRIMARY KEY (`id`),
    KEY `discord_bridge_log_at` (`at`),
    KEY `discord_bridge_log_tool` (`tool`, `id`),
    KEY `discord_bridge_log_channel` (`channel_id`, `id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="active_matches",
        columns=("account", "room", "seat", "seat_key", "server", "map", "updated", "expires"),
        primary_key=("account",),
        lazy=True,
        int_columns=("seat", "updated", "expires"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `active_matches` (
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `room` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `seat` TINYINT NOT NULL,
    `seat_key` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `server` VARCHAR(255) NOT NULL DEFAULT '',
    `map` VARCHAR(128) NOT NULL DEFAULT '',
    `updated` BIGINT NOT NULL,
    `expires` BIGINT NOT NULL,
    PRIMARY KEY (`account`),
    KEY `active_matches_expires` (`expires`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="user_settings",
        columns=("account", "data", "updated"),
        primary_key=("account",),
        lazy=True,
        int_columns=("updated",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `user_settings` (
    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `data` MEDIUMTEXT NOT NULL,
    `updated` BIGINT NOT NULL,
    PRIMARY KEY (`account`),
    KEY `user_settings_updated` (`updated`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="reactions",
        columns=("line_id", "emoji", "ref", "name", "at"),
        primary_key=("line_id", "emoji", "ref"),
        lazy=True,
        int_columns=("line_id", "at"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `reactions` (
    `line_id` BIGINT NOT NULL,
    `emoji` VARCHAR(32) NOT NULL,
    `ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    `at` BIGINT NOT NULL,
    PRIMARY KEY (`line_id`, `emoji`, `ref`),
    KEY `reactions_ref` (`ref`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="pins",
        columns=("k", "text", "by_name", "by_ref", "at"),
        primary_key=("k",),
        lazy=True,
        int_columns=("at",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `pins` (
    `k` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `text` VARCHAR(320) NOT NULL,
    `by_name` VARCHAR(128) NOT NULL,
    `by_ref` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `at` BIGINT NOT NULL,
    PRIMARY KEY (`k`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
)

# =============================================================================
# Schema 2: `analytics` (hub/analytics_store.py, schema v1)
# =============================================================================

ANALYTICS_TABLE_SPECS = (
    TableSpec(
        name="meta",
        columns=("k", "v"),
        primary_key=("k",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `meta` (
    `k` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `v` VARCHAR(255) NOT NULL,
    PRIMARY KEY (`k`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="salt",
        columns=("day", "salt"),
        primary_key=("day",),
        blob_columns=("salt",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `salt` (
    `day` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `salt` MEDIUMBLOB NOT NULL,
    PRIMARY KEY (`day`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="counters",
        columns=("day", "name", "n"),
        primary_key=("day", "name"),
        int_columns=("n",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `counters` (
    `day` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `n` BIGINT NOT NULL,
    PRIMARY KEY (`day`, `name`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="days",
        columns=("day", "sums"),
        primary_key=("day",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `days` (
    `day` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `sums` MEDIUMTEXT NOT NULL,
    PRIMARY KEY (`day`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="events",
        columns=(
            "id", "at", "day", "kind", "vis", "ret", "vs", "lb", "country", "browser",
            "system", "device", "wb", "lang", "path", "ref", "ms", "name", "msg", "src", "ver",
        ),
        primary_key=("id",),
        autoincrement="id",
        int_columns=("id", "at", "ret", "vs", "lb", "wb", "ms"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `events` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `at` BIGINT NOT NULL,
    `day` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `kind` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `vis` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '',
    `ret` TINYINT NOT NULL DEFAULT 0,
    `vs` TINYINT NOT NULL DEFAULT 0,
    `lb` INT NOT NULL DEFAULT 0,
    `country` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '',
    `browser` VARCHAR(64) NOT NULL DEFAULT '',
    `system` VARCHAR(64) NOT NULL DEFAULT '',
    `device` VARCHAR(32) NOT NULL DEFAULT '',
    `wb` INT NOT NULL DEFAULT -1,
    `lang` VARCHAR(64) NOT NULL DEFAULT '',
    `path` VARCHAR(255) NOT NULL DEFAULT '',
    `ref` VARCHAR(128) NOT NULL DEFAULT '',
    `ms` BIGINT NOT NULL DEFAULT 0,
    `name` VARCHAR(64) NOT NULL DEFAULT '',
    `msg` VARCHAR(255) NOT NULL DEFAULT '',
    `src` VARCHAR(128) NOT NULL DEFAULT '',
    `ver` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '',
    PRIMARY KEY (`id`),
    KEY `events_day` (`day`, `vis`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
)

# =============================================================================
# Schema 3: `server` (src/ants_server/db_schema.cpp v14 + schema_version)
# Ordered strictly parent-before-child for foreign-key safe imports.
# =============================================================================

SERVER_TABLE_SPECS = (
    TableSpec(
        name="schema_version",
        columns=("version", "name", "applied_at"),
        primary_key=("version",),
        int_columns=("version",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `schema_version` (
    `version` INT NOT NULL,
    `name` VARCHAR(64) NOT NULL,
    `applied_at` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    PRIMARY KEY (`version`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="meta",
        columns=("key", "value"),
        primary_key=("key",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `meta` (
    `key` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `value` VARCHAR(512) NOT NULL,
    PRIMARY KEY (`key`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="history_matches",
        columns=(
            "id", "ended", "map", "game", "turns", "finished", "quitter", "mode", "format",
            "result", "computers_only", "best_score", "best_kills", "best_hatched",
            "search", "rows_json", "details", "counted_at", "plays", "likes", "bot_challenge",
        ),
        primary_key=("id",),
        int_columns=(
            "ended", "turns", "finished", "quitter", "computers_only",
            "best_score", "best_kills", "best_hatched", "counted_at", "plays", "likes", "bot_challenge",
        ),
        ddl="""\
CREATE TABLE IF NOT EXISTS `history_matches` (
    `id` VARCHAR(128) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `ended` BIGINT NOT NULL,
    `map` VARCHAR(128) NOT NULL,
    `game` VARCHAR(64) NOT NULL,
    `turns` BIGINT NOT NULL,
    `finished` TINYINT NOT NULL,
    `quitter` TINYINT NULL DEFAULT NULL,
    `mode` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `format` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `result` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `computers_only` TINYINT NOT NULL,
    `best_score` BIGINT NOT NULL,
    `best_kills` BIGINT NOT NULL,
    `best_hatched` BIGINT NOT NULL,
    `search` TEXT NOT NULL,
    `rows_json` MEDIUMTEXT NOT NULL,
    `details` MEDIUMTEXT NULL,
    `counted_at` BIGINT NOT NULL,
    `plays` BIGINT NOT NULL DEFAULT 0,
    `likes` BIGINT NOT NULL DEFAULT 0,
    `bot_challenge` TINYINT NOT NULL DEFAULT 0,
    PRIMARY KEY (`id`),
    KEY `history_matches_challenge` (`bot_challenge`, `ended`, `id`),
    KEY `history_matches_ended` (`ended`, `id`),
    KEY `history_matches_mode` (`mode`, `ended`, `id`),
    KEY `history_matches_format` (`format`, `ended`, `id`),
    KEY `history_matches_result` (`result`, `ended`, `id`),
    KEY `history_matches_computers` (`computers_only`, `ended`, `id`),
    KEY `history_matches_score` (`best_score`, `ended`, `id`),
    KEY `history_matches_kills` (`best_kills`, `ended`, `id`),
    KEY `history_matches_hatched` (`best_hatched`, `ended`, `id`),
    KEY `history_matches_turns` (`turns`, `ended`, `id`),
    KEY `history_matches_turns_short` (`turns`, `ended` DESC, `id` DESC),
    KEY `history_matches_plays` (`plays` DESC, `ended` DESC, `id` DESC),
    KEY `history_matches_likes` (`likes` DESC, `ended` DESC, `id` DESC),
    CHECK (`turns` >= 0),
    CHECK (`finished` IN (0, 1)),
    CHECK (`quitter` IS NULL OR (`quitter` >= 0 AND `quitter` <= 3)),
    CHECK (`mode` IN ('highest-score', '187')),
    CHECK (`result` IN ('decided', 'draw', 'cut')),
    CHECK (`computers_only` IN (0, 1)),
    CHECK (`plays` BETWEEN 0 AND 1000000),
    CHECK (`likes` BETWEEN 0 AND 1000000)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="history_seats",
        columns=(
            "match_id", "seat", "name", "bot", "score", "killed", "lost", "hatched",
            "bombs_planted", "bombs_defused", "fires_lit", "left_early", "winner",
        ),
        primary_key=("match_id", "seat"),
        int_columns=(
            "seat", "score", "killed", "lost", "hatched",
            "bombs_planted", "bombs_defused", "fires_lit", "left_early", "winner",
        ),
        ddl="""\
CREATE TABLE IF NOT EXISTS `history_seats` (
    `match_id` VARCHAR(128) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `seat` TINYINT NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    `bot` VARCHAR(64) NOT NULL,
    `score` BIGINT NOT NULL,
    `killed` BIGINT NOT NULL,
    `lost` BIGINT NOT NULL,
    `hatched` BIGINT NOT NULL,
    `bombs_planted` BIGINT NOT NULL,
    `bombs_defused` BIGINT NOT NULL,
    `fires_lit` BIGINT NOT NULL,
    `left_early` TINYINT NOT NULL,
    `winner` TINYINT NOT NULL,
    PRIMARY KEY (`match_id`, `seat`),
    CONSTRAINT `fk_history_seats_match` FOREIGN KEY (`match_id`) REFERENCES `history_matches` (`id`) ON DELETE CASCADE,
    CHECK (`seat` >= 0 AND `seat` <= 3),
    CHECK (`left_early` IN (0, 1)),
    CHECK (`winner` IN (0, 1))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="history_markers",
        columns=("id", "deleted_at"),
        primary_key=("id",),
        int_columns=("deleted_at",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `history_markers` (
    `id` VARCHAR(128) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `deleted_at` BIGINT NOT NULL,
    PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="history_deaths",
        columns=("id", "map", "hash", "ended", "w", "h", "n", "deaths"),
        primary_key=("id",),
        int_columns=("ended", "w", "h", "n"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `history_deaths` (
    `id` VARCHAR(128) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `map` VARCHAR(128) NOT NULL,
    `hash` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `ended` BIGINT NOT NULL,
    `w` INT NOT NULL,
    `h` INT NOT NULL,
    `n` BIGINT NOT NULL,
    `deaths` MEDIUMTEXT NOT NULL,
    PRIMARY KEY (`id`),
    KEY `history_deaths_map` (`map`, `hash`, `ended`, `id`),
    CONSTRAINT `fk_history_deaths_match` FOREIGN KEY (`id`) REFERENCES `history_matches` (`id`) ON DELETE CASCADE,
    CHECK (CHAR_LENGTH(`hash`) = 16),
    CHECK (`w` >= 1),
    CHECK (`h` >= 1),
    CHECK (`n` >= 1),
    CHECK (CHAR_LENGTH(`deaths`) <= 3000)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="history_action",
        columns=("id", "action"),
        primary_key=("id",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `history_action` (
    `id` VARCHAR(128) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `action` TEXT NOT NULL,
    PRIMARY KEY (`id`),
    CONSTRAINT `fk_history_action_match` FOREIGN KEY (`id`) REFERENCES `history_matches` (`id`) ON DELETE CASCADE,
    CHECK (CHAR_LENGTH(`action`) <= 1500)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="map_plays",
        columns=("map", "hash", "plays", "last_played"),
        primary_key=("map", "hash"),
        int_columns=("plays", "last_played"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `map_plays` (
    `map` VARCHAR(128) NOT NULL,
    `hash` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `plays` BIGINT NOT NULL,
    `last_played` BIGINT NOT NULL,
    PRIMARY KEY (`map`, `hash`),
    CHECK (CHAR_LENGTH(`hash`) = 16),
    CHECK (`plays` >= 1)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="replay_likes",
        columns=("id", "ref"),
        primary_key=("id", "ref"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `replay_likes` (
    `id` VARCHAR(128) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `ref` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    PRIMARY KEY (`id`, `ref`),
    KEY `replay_likes_ref` (`ref`, `id`),
    CHECK (CHAR_LENGTH(`ref`) = 16)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="site_stats",
        columns=("kind", "total"),
        primary_key=("kind",),
        int_columns=("total",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `site_stats` (
    `kind` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `total` BIGINT NOT NULL,
    PRIMARY KEY (`kind`),
    CHECK (`kind` IN ('online', 'local')),
    CHECK (`total` >= 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="site_stats_hours",
        columns=("kind", "hour", "games"),
        primary_key=("kind", "hour"),
        int_columns=("hour", "games"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `site_stats_hours` (
    `kind` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `hour` BIGINT NOT NULL,
    `games` BIGINT NOT NULL,
    PRIMARY KEY (`kind`, `hour`),
    CONSTRAINT `fk_site_stats_hours_kind` FOREIGN KEY (`kind`) REFERENCES `site_stats` (`kind`) ON DELETE CASCADE,
    CHECK (`games` >= 1)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="map_submissions",
        columns=(
            "id", "token_hash", "state", "kind", "name", "name_key", "final_name", "final_key",
            "renamed", "maker", "note", "owner_message", "width", "height", "minutes", "players",
            "description", "size", "hash", "findings", "file", "file_kept", "created_at",
            "decided_at", "decided_by",
        ),
        primary_key=("id",),
        int_columns=(
            "renamed", "width", "height", "minutes", "players",
            "size", "file_kept", "created_at", "decided_at",
        ),
        ddl="""\
CREATE TABLE IF NOT EXISTS `map_submissions` (
    `id` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `token_hash` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `state` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `kind` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `name` VARCHAR(128) NOT NULL,
    `name_key` VARCHAR(128) NOT NULL,
    `final_name` VARCHAR(128) NULL DEFAULT NULL,
    `final_key` VARCHAR(128) NULL DEFAULT NULL,
    `renamed` TINYINT NOT NULL DEFAULT 0,
    `maker` VARCHAR(128) NOT NULL,
    `note` TEXT NOT NULL,
    `owner_message` VARCHAR(512) NOT NULL DEFAULT '',
    `width` INT NOT NULL,
    `height` INT NOT NULL,
    `minutes` INT NOT NULL,
    `players` INT NOT NULL,
    `description` VARCHAR(512) NOT NULL,
    `size` BIGINT NOT NULL,
    `hash` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `findings` MEDIUMTEXT NOT NULL,
    `file` VARCHAR(128) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `file_kept` TINYINT NOT NULL DEFAULT 1,
    `created_at` BIGINT NOT NULL,
    `decided_at` BIGINT NULL DEFAULT NULL,
    `decided_by` VARCHAR(128) NOT NULL DEFAULT '',
    PRIMARY KEY (`id`),
    UNIQUE KEY `map_submissions_final` (`final_key`),
    KEY `map_submissions_state` (`state`, `created_at`, `id`),
    KEY `map_submissions_token` (`token_hash`, `created_at`, `id`),
    CHECK (CHAR_LENGTH(`id`) = 32),
    CHECK (CHAR_LENGTH(`token_hash`) = 64),
    CHECK (`state` IN ('waiting', 'approved', 'declined', 'taken_down', 'withdrawn')),
    CHECK (`kind` IN ('classic', 'extended')),
    CHECK (`renamed` IN (0, 1)),
    CHECK (`size` > 0),
    CHECK (CHAR_LENGTH(`hash`) = 16),
    CHECK (`file_kept` IN (0, 1)),
    CHECK ((`state` IN ('approved', 'taken_down')) = (`final_key` IS NOT NULL))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="submission_limits",
        columns=("addr_key", "day", "submitted"),
        primary_key=("addr_key", "day"),
        int_columns=("day", "submitted"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `submission_limits` (
    `addr_key` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `day` BIGINT NOT NULL,
    `submitted` BIGINT NOT NULL,
    PRIMARY KEY (`addr_key`, `day`),
    CHECK (`submitted` >= 1)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="review_log",
        columns=("id", "at", "actor_id", "actor_name", "action", "submission", "detail"),
        primary_key=("id",),
        autoincrement="id",
        int_columns=("id", "at"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `review_log` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `at` BIGINT NOT NULL,
    `actor_id` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `actor_name` VARCHAR(128) NOT NULL,
    `action` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `submission` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `detail` TEXT NOT NULL,
    PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="admin_audit",
        columns=("id", "at", "actor", "actor_ref", "action", "target", "detail"),
        primary_key=("id",),
        autoincrement="id",
        int_columns=("id", "at"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `admin_audit` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `at` BIGINT NOT NULL,
    `actor` VARCHAR(128) NOT NULL,
    `actor_ref` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '',
    `action` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `target` VARCHAR(255) NOT NULL DEFAULT '',
    `detail` VARCHAR(1024) NOT NULL DEFAULT '',
    PRIMARY KEY (`id`),
    KEY `admin_audit_at` (`at`, `id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="bot_schedules",
        columns=("id", "name", "enabled", "is_default", "kind", "minutes", "times", "what", "last_run", "next_run", "created_at"),
        primary_key=("id",),
        autoincrement="id",
        int_columns=("id", "enabled", "is_default", "minutes", "last_run", "next_run", "created_at"),
        ddl="""\
CREATE TABLE IF NOT EXISTS `bot_schedules` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `name` VARCHAR(255) NOT NULL,
    `enabled` TINYINT NOT NULL DEFAULT 1,
    `is_default` TINYINT NOT NULL DEFAULT 0,
    `kind` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `minutes` INT NOT NULL DEFAULT 60,
    `times` VARCHAR(512) NOT NULL DEFAULT '[]',
    `what` VARCHAR(1024) NOT NULL,
    `last_run` BIGINT NOT NULL DEFAULT 0,
    `next_run` BIGINT NOT NULL DEFAULT 0,
    `created_at` BIGINT NOT NULL,
    PRIMARY KEY (`id`),
    CHECK (CHAR_LENGTH(`name`) BETWEEN 1 AND 200),
    CHECK (`enabled` IN (0, 1)),
    CHECK (`is_default` IN (0, 1)),
    CHECK (`kind` IN ('every', 'times')),
    CHECK (`minutes` BETWEEN 5 AND 1440),
    CHECK (CHAR_LENGTH(`times`) <= 400),
    CHECK (CHAR_LENGTH(`what`) <= 1000)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
    TableSpec(
        name="bot_rotation",
        columns=("rules", "maps", "updated_at"),
        primary_key=("rules",),
        int_columns=("updated_at",),
        ddl="""\
CREATE TABLE IF NOT EXISTS `bot_rotation` (
    `rules` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
    `maps` MEDIUMTEXT NOT NULL,
    `updated_at` BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (`rules`),
    CHECK (`rules` IN ('highest-score', '187')),
    CHECK (CHAR_LENGTH(`maps`) <= 16000)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin""",
    ),
)

HUB_DDL = tuple(spec.ddl for spec in HUB_TABLE_SPECS)
ANALYTICS_DDL = tuple(spec.ddl for spec in ANALYTICS_TABLE_SPECS)
SERVER_DDL = tuple(spec.ddl for spec in SERVER_TABLE_SPECS)

TABLE_SPECS = {
    "hub": HUB_TABLE_SPECS,
    "analytics": ANALYTICS_TABLE_SPECS,
    "server": SERVER_TABLE_SPECS,
}

DDL_BY_SCHEMA = {
    "hub": HUB_DDL,
    "analytics": ANALYTICS_DDL,
    "server": SERVER_DDL,
}


def spec_by_name(schema, table_name):
    """Return the TableSpec for `(schema, table_name)`, raising KeyError if unknown."""
    if schema not in TABLE_SPECS:
        raise KeyError("unknown schema %r" % schema)
    for spec in TABLE_SPECS[schema]:
        if spec.name == table_name:
            return spec
    raise KeyError("unknown table %r in schema %r" % (table_name, schema))


def apply_ddl(conn, schema):
    """Execute every CREATE TABLE IF NOT EXISTS statement for `schema` on an open connection."""
    if schema not in DDL_BY_SCHEMA:
        raise ValueError("unknown schema %r" % schema)
    cur = conn.cursor()
    try:
        for stmt in DDL_BY_SCHEMA[schema]:
            cur.execute(stmt)
    finally:
        cur.close()
    if hasattr(conn, "commit"):
        conn.commit()
