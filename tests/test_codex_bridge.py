#!/usr/bin/env python3

import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from codex_status_bridge import encode_status, public_status
from codex_status_ble_bridge import DEVICE_NAME, SERVICE_UUID, device_matches
from codex_status_hook import apply_hook


class _Device:
    name = DEVICE_NAME


class _Advertisement:
    local_name = None
    service_uuids = [SERVICE_UUID.upper()]


def main() -> None:
    assert device_matches(_Device(), _Advertisement())
    assert not device_matches(
        type("Device", (), {"name": "unrelated"})(),
        type("Advertisement", (), {"local_name": None, "service_uuids": []})(),
    )
    with tempfile.TemporaryDirectory() as directory:
        state_file = Path(directory) / "status.json"

        state = apply_hook(
            {
                "hook_event_name": "UserPromptSubmit",
                "cwd": "/work/ai_passport",
                "session_id": "session-1",
                "turn_id": "turn-1",
            },
            state_file,
        )
        assert state["state"] == "working"
        assert state["phase"] == "thinking"
        assert state["project"] == "ai_passport"
        assert "session" not in state
        assert "turn" not in state

        state = apply_hook(
            {
                "hook_event_name": "PreToolUse",
                "cwd": "/work/ai_passport",
                "tool_name": "Bash",
                "session_id": "session-1",
                "turn_id": "turn-1",
            },
            state_file,
        )
        assert state["phase"] == "tool"
        assert state["tool"] == "TERMINAL"

        packet = encode_status(state_file)
        assert len(packet) <= 256
        decoded = json.loads(packet)
        assert decoded["v"] == 1
        assert decoded["state"] == "working"
        assert decoded["project"] == "ai_passport"
        assert decoded["elapsed_s"] >= 0
        assert "session" not in decoded
        assert "turn" not in decoded

        state = apply_hook(
            {
                "hook_event_name": "PermissionRequest",
                "cwd": "/work/ai_passport",
                "tool_name": "apply_patch",
            },
            state_file,
        )
        assert state["state"] == "waiting"
        assert public_status(state_file)["tool"] == "PATCH"

        previous_sequence = state["seq"]
        state = apply_hook(
            {"hook_event_name": "Stop", "cwd": "/work/ai_passport"}, state_file
        )
        assert state["state"] == "complete"
        assert state["seq"] == previous_sequence + 1

        state_file.write_text(
            json.dumps(
                {
                    "seq": "not-an-integer",
                    "state": ["working"],
                    "phase": {"unexpected": "secret"},
                    "project": "  ",
                    "tool": True,
                    "started_at": "invalid",
                }
            ),
            encoding="utf-8",
        )
        packet = encode_status(state_file)
        decoded = json.loads(packet)
        assert decoded == {
            "v": 1,
            "seq": 0,
            "state": "offline",
            "phase": "offline",
            "project": "LOCAL WORKSPACE",
            "tool": "--",
            "elapsed_s": 0,
        }
        assert b"secret" not in packet

    print("Codex bridge tests: PASS")


if __name__ == "__main__":
    main()
