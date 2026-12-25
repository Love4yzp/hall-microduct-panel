#!/usr/bin/env python3
"""Gamepad guide on the panel: cases A1-A6 of docs/showroom-acceptance.md."""
import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FACTS = json.loads((ROOT / "docs/showroom-pad-keys.json").read_text(encoding="utf-8"))
STATIONS = (ROOT / "main/showroom/showroom_stations.h").read_text(encoding="utf-8")
PAGE = (ROOT / "main/pages/page_showroom.c").read_text(encoding="utf-8")
TEXT = (ROOT / "main/pages/page_showroom_text.c").read_text(encoding="utf-8")
MOCK = (ROOT / "sim/mock/mock_showroom.c").read_text(encoding="utf-8")
# A button named in visitor text: "A 键", "按 B", "Start 键", "按 Start".
KEY_NAME = re.compile(r"(?:按\s*(Start|Select|Home|LB|RB|[ABXY])(?![A-Za-z])|(Start|Select|Home|LB|RB|[ABXY])\s*(?:（\+）|\(\+\))?\s*键)")


def strip_comments(src):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", src, flags=re.S)


def macros():
    return dict(re.findall(r'#define\s+(SHOWROOM_\w+)\s+"([^"]*)"', STATIONS))


def zone(mode):
    body = strip_comments(PAGE).split("k_zone_texts[] = {", 1)[1].split("};", 1)[0]
    row = re.search(r'\{\s*"%s"(.*?)\}' % mode, body, re.S).group(1)
    for name, value in macros().items():
        row = re.sub(r"\b%s\b" % name, lambda _m, v=value: '"%s"' % v, row)
    return re.sub(r'"\s*"', "", row)


def allowed_keys():
    return {FACTS[a]["key"] for a in ("stand", "sit") if FACTS[a]["status"] == "confirmed"}


class GuideTest(unittest.TestCase):
    def test_a1_confirmed_keys_have_evidence_and_one_definition(self):
        for action in ("stand", "sit"):
            fact = FACTS[action]
            self.assertIn(fact["status"], ("confirmed", "unconfirmed"))
            macro = macros().get("SHOWROOM_KEY_" + action.upper())
            self.assertIsNotNone(macro, "showroom_stations.h needs SHOWROOM_KEY_" + action.upper())
            if fact["status"] == "confirmed":
                self.assertTrue(fact["key"] and fact["evidence"])
                self.assertEqual(macro, fact["key"])
            else:
                self.assertEqual(macro, "", "an unconfirmed key must stay empty")

    def test_a2_no_unconfirmed_key_in_visitor_text(self):
        for name, src in (("page", PAGE), ("text", TEXT), ("mock", MOCK)):
            for literal in re.findall(r'"((?:[^"\\]|\\.)*)"', strip_comments(src)):
                for m in KEY_NAME.finditer(literal):
                    key = m.group(1) or m.group(2)
                    if key == "Select" and "不要" in literal:
                        continue
                    self.assertTrue(any(key in k for k in allowed_keys()), f"{name}: {literal!r} names {key}")

    def test_a3_motion_guide_is_complete(self):
        guide = zone("motion")
        for part in (FACTS["duck"], "站", "坐", "Select"):
            self.assertIn(part, guide)
        for key in allowed_keys():
            self.assertIn(key, guide)

    def test_a4_light_guide_needs_no_pad(self):
        guide = zone("light")
        self.assertIn("#27", guide)
        self.assertIn("自动", guide)
        self.assertIn("不用手柄", guide)

    def test_a6_na_is_plain_language(self):
        self.assertNotIn("未判定", TEXT + PAGE)
        self.assertIn("没测成", TEXT)


if __name__ == "__main__":
    unittest.main()
