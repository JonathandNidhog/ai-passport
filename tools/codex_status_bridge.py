#!/usr/bin/env python3
"""Serve sanitized Codex status to AI Passport over local-network UDP."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import socket
import time
from typing import Any

from codex_status_hook import default_state_path


PORT = 46831
QUERY = b"ARKCODEX/1 STATUS"
MAX_PACKET = 256
PUBLIC_STATES = {"offline", "idle", "working", "waiting", "complete", "failed"}


def _read_state(path: Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
        return value if isinstance(value, dict) else {}
    except (OSError, ValueError):
        return {}


def _bounded_text(value: Any, fallback: str, maximum: int) -> str:
    if not isinstance(value, str):
        return fallback
    value = " ".join(value.strip().split())
    return value[:maximum] or fallback


def _u32(value: Any) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        return 0
    return value if 0 <= value <= 0xFFFFFFFF else 0


def public_status(path: Path | None = None) -> dict[str, Any]:
    state = _read_state(path or default_state_path())
    now = time.monotonic()
    started = state.get("started_at", now)
    if isinstance(started, bool) or not isinstance(started, (int, float)) or started > now:
        started = now
    raw_state = state.get("state", "offline")
    if not isinstance(raw_state, str) or raw_state not in PUBLIC_STATES:
        raw_state = "offline"
    return {
        "v": 1,
        "seq": _u32(state.get("seq", 0)),
        "state": raw_state,
        "phase": _bounded_text(state.get("phase"), "offline", 31),
        "project": _bounded_text(state.get("project"), "LOCAL WORKSPACE", 39),
        "tool": _bounded_text(state.get("tool"), "--", 31),
        "elapsed_s": max(0, min(int(now - started), 0xFFFFFFFF)),
    }


def encode_status(path: Path | None = None) -> bytes:
    packet = json.dumps(public_status(path), ensure_ascii=True, separators=(",", ":")).encode()
    if len(packet) > MAX_PACKET:
        raise ValueError("status packet exceeds device protocol limit")
    return packet


def serve(bind: str, port: int, path: Path, once: bool = False) -> None:
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as server:
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind((bind, port))
        print(f"Aetherlink bridge listening on udp://{bind}:{port}")
        print(f"State file: {path}")
        last_report: tuple[str, int] | None = None
        while True:
            request, peer = server.recvfrom(128)
            if request == QUERY:
                packet = encode_status(path)
                server.sendto(packet, peer)
                status = json.loads(packet)
                report = (peer[0], status["seq"])
                if report != last_report:
                    print(
                        f"Status sent to {peer[0]}: "
                        f"{status['state']} / {status['phase']} / seq {status['seq']}",
                        flush=True,
                    )
                    last_report = report
                if once:
                    return


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=PORT)
    parser.add_argument("--state-file", type=Path, default=default_state_path())
    parser.add_argument("--once", action="store_true")
    args = parser.parse_args()
    serve(args.bind, args.port, args.state_file, args.once)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
