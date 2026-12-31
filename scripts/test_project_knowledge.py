#!/usr/bin/env python3
"""Regression tests for event-reliability architecture guidance."""

from __future__ import annotations

import unittest
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent

# Scripts intentionally excluded from scripts/dev_check.py:HOST_CHECKS.
# Keep this list minimal; every entry needs an explicit reason.
UNWIRED_SCRIPTS_ALLOWLIST: dict[str, str] = {
    "scripts/test_native_api_integration.py": (
        "requires a live hardware device and optional aioesphomeapi dependency"
    ),
}


class ProjectKnowledgeTests(unittest.TestCase):
    def test_all_host_checks_are_registered_in_single_entry_point(self) -> None:
        dev_check_text = (ROOT / "scripts" / "dev_check.py").read_text(encoding="utf-8")
        wired = set(re.findall(r"scripts/[a-zA-Z0-9_]+\.py", dev_check_text))
        discovered = {
            f"scripts/{p.name}"
            for pattern in ("test_*.py", "verify_*.py")
            for p in sorted((ROOT / "scripts").glob(pattern))
        }
        unwired = sorted(discovered - wired - set(UNWIRED_SCRIPTS_ALLOWLIST))
        self.assertEqual(
            [],
            unwired,
            f"Test/verify script(s) not registered in scripts/dev_check.py:HOST_CHECKS: {unwired}. "
            "Fix: add them to HOST_CHECKS in scripts/dev_check.py so local checks and CI run "
            "everything from one entry point (or document an explicit exception in "
            "scripts/test_project_knowledge.py:UNWIRED_SCRIPTS_ALLOWLIST).",
        )

        stale_allowlist = sorted(set(UNWIRED_SCRIPTS_ALLOWLIST) - discovered)
        self.assertEqual(
            [],
            stale_allowlist,
            f"Stale entries in UNWIRED_SCRIPTS_ALLOWLIST (files no longer exist): {stale_allowlist}. "
            "Fix: remove them from scripts/test_project_knowledge.py.",
        )

    def test_event_seam_and_authority_are_consistent(self) -> None:
        paths = (
            ROOT / "AGENTS.md",
            ROOT / "main" / "AGENTS.md",
            ROOT / "main" / "ARCHITECTURE.md",
            ROOT / "docs" / "stability" / "hardware-smoke-checklist.md",
        )
        texts = {path: path.read_text(encoding="utf-8") for path in paths}
        combined = "\n".join(texts.values())

        for path, text in texts.items():
            with self.subTest(path=path):
                self.assertIn("view_event_init()", text)

        self.assertIn("view_event.h", combined)
        self.assertIn("view_data_types.h", combined)
        for legacy in (
            r"\bview_event_handle\b",
            r"\bVIEW_EVENT_BASE\b",
            r"\besp_event_post_to\b",
        ):
            self.assertIsNone(re.search(legacy, combined))

    def test_hardware_checklist_covers_event_reliability(self) -> None:
        text = (
            ROOT / "docs" / "stability" / "hardware-smoke-checklist.md"
        ).read_text(encoding="utf-8")
        for phrase in (
            "queue pressure",
            "exactly one shutdown",
            "rejected shutdown",
            "short-press wake",
            "Wi-Fi/MQTT",
            "sensor input",
        ):
            with self.subTest(phrase=phrase):
                self.assertIn(phrase, text)


if __name__ == "__main__":
    unittest.main(verbosity=2)
