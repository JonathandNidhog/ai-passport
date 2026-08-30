#!/usr/bin/env python3
"""Convert Codex lifecycle hooks into a small, privacy-preserving state file."""

from __future__ import annotations

import json
import os
from pathlib import Path
import sys
import tempfile
import time
from typing import Any
from contextlib import contextmanager


STATE_DIRECTORY = "Aetherlink"
STATE_FILENAME = "codex_status.json"


def default_state_path() -> Path:
    override = os.environ.get("AETHERLINK_STATE_FILE")
    if override:
        return Path(override)
    root = os.environ.get("LOCALAPPDATA") or tempfile.gettempdir()
    return Path(root) / STATE_DIRECTORY / STATE_FILENAME


def _safe_component(value: Any, fallback: str, maximum: int) -> str:
    if not isinstance(value, str):
        return fallback
    value = " ".join(value.strip().split())
    return value[:maximum] or fallback


def _project_name(payload: dict[str, Any], fallback: str = "LOCAL WORKSPACE") -> str:
    cwd = payload.get("cwd")
    if not isinstance(cwd, str) or not cwd:
        return _safe_component(fallback, "LOCAL WORKSPACE", 39)
    return _safe_component(Path(cwd).name, fallback, 39)


def _tool_name(payload: dict[str, Any]) -> str:
    raw = _safe_component(payload.get("tool_name"), "", 80)
    aliases = {
        "Bash": "TERMINAL",
        "apply_patch": "PATCH",
        "Edit": "PATCH",
        "Write": "PATCH",
        "Agent": "SUBAGENT",
        "update_plan": "MISSION PLAN",
    }
    if raw in aliases:
        return aliases[raw]
    if raw.startswith("mcp__"):
        parts = raw.split("__")
        return _safe_component(parts[-1].replace("_", " ").upper(), "MCP", 31)
    return _safe_component(raw.replace("_", " ").upper(), "--", 31)


def _read_state(path: Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
        return value if isinstance(value, dict) else {}
    except (OSError, ValueError):
        return {}


def _write_state(path: Path, state: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f".{path.name}.{os.getpid()}.tmp")
    temporary.write_text(
        json.dumps(state, ensure_ascii=True, separators=(",", ":")),
        encoding="utf-8",
    )
    os.replace(temporary, path)


@contextmanager
def _state_lock(path: Path):
    """Serialize hook processes without adding a third-party dependency."""
    lock_path = path.with_suffix(path.suffix + ".lock")
    lock_path.parent.mkdir(parents=True, exist_ok=True)
    with lock_path.open("a+b") as handle:
        if handle.tell() == 0:
            handle.write(b"0")
            handle.flush()
        handle.seek(0)
        if os.name == "nt":
            import msvcrt

            for _ in range(100):
                try:
                    msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
                    break
                except OSError:
                    time.sleep(0.01)
            else:
                raise TimeoutError("could not lock Codex status state")
            try:
                yield
            finally:
                handle.seek(0)
                msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)
        else:
            import fcntl

            fcntl.flock(handle.fileno(), fcntl.LOCK_EX)
            try:
                yield
            finally:
                fcntl.flock(handle.fileno(), fcntl.LOCK_UN)


def apply_hook(payload: dict[str, Any], path: Path | None = None) -> dict[str, Any]:
    path = path or default_state_path()
    with _state_lock(path):
        previous = _read_state(path)
        event = _safe_component(payload.get("hook_event_name"), "Unknown", 40)
        now_wall = time.time()
        now_monotonic = time.monotonic()
        sequence = (int(previous.get("seq", 0)) + 1) & 0xFFFFFFFF
        if sequence == 0:
            sequence = 1

        state: dict[str, Any] = {
            "v": 1,
            "seq": sequence,
            "state": previous.get("state", "offline"),
            "phase": previous.get("phase", "offline"),
            "project": _project_name(payload, previous.get("project", "LOCAL WORKSPACE")),
            "tool": previous.get("tool", "--"),
            "updated_at": now_wall,
            "started_at": previous.get("started_at", now_monotonic),
        }

        if event == "SessionStart":
            state.update(state="idle", phase="standby", tool="--", started_at=now_monotonic)
        elif event == "UserPromptSubmit":
            state.update(state="working", phase="thinking", tool="--", started_at=now_monotonic)
        elif event == "PreToolUse":
            state.update(state="working", phase="tool", tool=_tool_name(payload))
        elif event == "PostToolUse":
            state.update(state="working", phase="thinking", tool="--")
        elif event == "PermissionRequest":
            state.update(state="waiting", phase="approval", tool=_tool_name(payload))
        elif event == "SubagentStart":
            state.update(state="working", phase="subagent", tool="SUBAGENT")
        elif event == "SubagentStop":
            state.update(state="working", phase="thinking", tool="--")
        elif event == "Stop":
            state.update(state="complete", phase="complete", tool="--")
        elif event == "SessionEnd":
            state.update(state="offline", phase="session ended", tool="--")

        _write_state(path, state)
        return state


def main() -> int:
    try:
        payload = json.load(sys.stdin)
        if not isinstance(payload, dict):
            payload = {}
        apply_hook(payload)
        # Stop hooks require valid JSON on stdout. An empty object has no effect.
        if payload.get("hook_event_name") in {"Stop", "SubagentStop"}:
            print("{}")
    except Exception:
        # Telemetry must never interrupt the Codex turn it observes.
        return 0
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
