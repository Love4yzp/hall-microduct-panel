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
I18N_DEF = (ROOT / "main/i18n/i18n_strings.def").read_text(encoding="utf-8")
MOCK = (ROOT / "sim/mock/mock_showroom.c").read_text(encoding="utf-8")
# A button named in visitor text: "A 键", "按 B", "Start 键", "按 Start".
KEY_NAME = re.compile(r"(?:按\s*(Start|Select|Home|LB|RB|[ABXY])(?![A-Za-z])|(Start|Select|Home|LB|RB|[ABXY])\s*(?:（\+）|\(\+\))?\s*键)")


def strip_comments(src):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", src, flags=re.S)


def macros():
    return dict(re.findall(r'#define\s+(SHOWROOM_\w+)\s+"([^"]*)"', STATIONS))


def i18n_entries():
    entries = {}
    for m in re.finditer(r'X\(\s*([A-Z0-9_]+)\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\)', strip_comments(I18N_DEF)):
        entries[m.group(1)] = (m.group(2), m.group(3))
    return entries


def zone_text(mode, lang_idx=0):
    entries = i18n_entries()
    ms = macros()
    if mode == "light":
        return entries["I18N_SR_GUIDE_LIGHT"][lang_idx] % ms["SHOWROOM_LIGHT_DUCK"]
    stand_k = ms["SHOWROOM_KEY_STAND"]
    sit_k = ms["SHOWROOM_KEY_SIT"]
    duck = ms["SHOWROOM_MOTION_DUCK"]
    if not stand_k and not sit_k:
        return entries["I18N_SR_GUIDE_MOTION_FALLBACK"][lang_idx] % duck
    if stand_k and stand_k == sit_k:
        return entries["I18N_SR_GUIDE_MOTION_SAME_KEY_FMT"][lang_idx] % (duck, stand_k)
    if stand_k and sit_k:
        return entries["I18N_SR_GUIDE_MOTION_TWO_KEYS_FMT"][lang_idx] % (duck, stand_k, sit_k)
    if stand_k:
        return entries["I18N_SR_GUIDE_MOTION_STAND_KEY_FMT"][lang_idx] % (duck, stand_k)
    return entries["I18N_SR_GUIDE_MOTION_SIT_KEY_FMT"][lang_idx] % (duck, sit_k)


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
        for name, src in (("page", PAGE), ("text", TEXT), ("i18n", I18N_DEF), ("mock", MOCK)):
            for literal in re.findall(r'"((?:[^"\\]|\\.)*)"', strip_comments(src)):
                for m in KEY_NAME.finditer(literal):
                    key = m.group(1) or m.group(2)
                    if key == "Select" and ("不要" in literal or "Do not hold" in literal):
                        continue
                    self.assertTrue(
                        any(key in k for k in allowed_keys()),
                        f"{name}: {literal!r} names unconfirmed gamepad key '{key}' "
                        f"(confirmed keys in docs/showroom-pad-keys.json: {sorted(allowed_keys())}). "
                        "Fix: either confirm the key with on-site evidence in docs/showroom-pad-keys.json "
                        "and main/showroom/showroom_stations.h, or remove the key name from visitor text.",
                    )

    def test_a3_motion_guide_is_complete(self):
        zh = zone_text("motion", 0)
        for part in (FACTS["duck"], "站", "坐", "Select"):
            self.assertIn(part, zh)
        en = zone_text("motion", 1)
        for part in (FACTS["duck"], "stand", "sit", "Do not hold Select"):
            self.assertIn(part, en)
        for key in allowed_keys():
            self.assertIn(key, zh)
            self.assertIn(key, en)

    def test_a4_light_guide_needs_no_pad(self):
        zh = zone_text("light", 0)
        self.assertIn("#27", zh)
        self.assertIn("自动", zh)
        self.assertIn("不用手柄", zh)
        en = zone_text("light", 1)
        self.assertIn("#27", en)
        self.assertIn("Auto", en)
        self.assertIn("no gamepad", en)

    def test_a6_na_is_plain_language(self):
        self.assertNotIn("未判定", TEXT + PAGE + I18N_DEF)
        self.assertIn("没测成", I18N_DEF)


if __name__ == "__main__":
    unittest.main()
