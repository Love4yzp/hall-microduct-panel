#!/usr/bin/env python3
"""Verify that every bad-sample fixture trips its validator with actionable output."""

from __future__ import annotations

import re
import tempfile
import unittest
from pathlib import Path

from architecture_scan import (
    ROOT,
    scan_lvgl_calls,
    scan_page_boundary_imports,
    scan_view_event_seam,
)
from test_i18n import find_hardcoded_ui_strings
from test_pages_layout_and_fonts import (
    find_absolute_pos_calls,
    parse_lv_conf_montserrat_fonts,
    parse_sdkconfig_montserrat_fonts,
)
from test_showroom_guide import KEY_NAME, allowed_keys, strip_comments


FIXTURES_DIR = ROOT / "scripts" / "fixtures" / "bad_samples"


class BadSampleFixtureTests(unittest.TestCase):
    def test_bad_page_boundary_and_absolute_pos_fail_with_actionable_fix(self) -> None:
        source = (FIXTURES_DIR / "bad_page_boundary_and_pos.c").read_text(encoding="utf-8")

        findings = []
        scan_page_boundary_imports(ROOT / "main/pages/page_bad.c", source, findings)
        self.assertEqual([f.rule for f in findings], ["page-boundary-import"])
        formatted = findings[0].format()
        self.assertIn("mqtt_client.h", formatted)
        self.assertIn("fix:", formatted)

        with tempfile.TemporaryDirectory() as tmp:
            pages_dir = Path(tmp) / "main" / "pages"
            pages_dir.mkdir(parents=True)
            (pages_dir / "page_bad.c").write_text(source, encoding="utf-8")
            offenders = find_absolute_pos_calls(pages_dir)
            self.assertEqual(len(offenders), 1)
            self.assertEqual(offenders[0][0], "main/pages/page_bad.c")

    def test_bad_model_lvgl_and_legacy_event_fail_with_actionable_fix(self) -> None:
        source = (FIXTURES_DIR / "bad_model_lvgl_and_legacy_event.c").read_text(encoding="utf-8")
        virtual_path = ROOT / "main/sensor/bad_model.c"

        findings = []
        scan_lvgl_calls(virtual_path, source, findings)
        scan_view_event_seam(virtual_path, source, findings)

        rules = {f.rule for f in findings}
        self.assertEqual(
            rules,
            {
                "lvgl-outside-view",
                "view-event-legacy-transport",
                "view-event-command-result",
            },
        )
        for finding in findings:
            with self.subTest(rule=finding.rule):
                self.assertTrue(
                    finding.fix,
                    f"Rule {finding.rule} must include an actionable fix hint",
                )
                self.assertIn("fix:", finding.format())

    def test_bad_hardcoded_cjk_ui_is_caught_by_i18n_scanner(self) -> None:
        bad_file = FIXTURES_DIR / "bad_hardcoded_cjk_ui.c"
        offenders = find_hardcoded_ui_strings([bad_file])
        self.assertTrue(offenders, "Expected hardcoded CJK literal to be flagged")
        self.assertTrue(any("未国际化文案" in lit for _, _, lit in offenders))

    def test_bad_font_parity_config_is_detected(self) -> None:
        sdk_enabled, sdk_default = parse_sdkconfig_montserrat_fonts(
            (FIXTURES_DIR / "bad_font_parity_sdkconfig.defaults").read_text(encoding="utf-8")
        )
        sim_enabled, sim_default = parse_lv_conf_montserrat_fonts(
            (FIXTURES_DIR / "bad_font_parity_lv_conf.h").read_text(encoding="utf-8")
        )
        self.assertEqual(sdk_default, sim_default)
        self.assertNotEqual(sdk_enabled, sim_enabled)
        self.assertEqual(sdk_enabled - sim_enabled, {24})
        self.assertEqual(sim_enabled - sdk_enabled, {28})

    def test_bad_unconfirmed_pad_key_is_caught_by_guide_regex(self) -> None:
        source = (FIXTURES_DIR / "bad_unconfirmed_pad_key.c").read_text(encoding="utf-8")
        literals = re.findall(r'"((?:[^"\\]|\\.)*)"', strip_comments(source))
        found_unconfirmed: list[str] = []
        confirmed = allowed_keys()
        for lit in literals:
            for match in KEY_NAME.finditer(lit):
                key = match.group(1) or match.group(2)
                if not any(key in k for k in confirmed):
                    found_unconfirmed.append(key)
        self.assertEqual(found_unconfirmed, ["A"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
