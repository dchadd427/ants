import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.mine_human_replays import records, summary


class Miner(unittest.TestCase):
    def test_decisions_and_deduplication(self):
        win = dict(id="win", map="SMALL", mode="187", turns=1240,
                   seats=[dict(bot="Hard", winner=False, score=8), dict(bot="", winner=True, score=5)])
        loss = dict(win, id="loss", seats=[dict(s, winner=not s["winner"]) for s in win["seats"]])
        report = summary([win, win, loss, dict(win, id="cut", result="cut"), dict(win, id="ai", seats=[win["seats"][0]]*2)])
        self.assertIn("1 / 2 | 50.0%", report)
        self.assertIn("-3 | 1:02 | win.antsrep", report)
        self.assertNotIn("loss.antsrep", report)

    def test_team_margins_and_mixed_sides(self):
        seats = [dict(seat=i, score=10+i, bot="Hard" if i < 2 else "", winner=i >= 2) for i in range(4)]
        coop = dict(id="pair", map="TREASURE", mode="187", seconds=65, seats=seats,
                    rows=[dict(seats=[0, 1]), dict(seats=[2, 3])])
        solo = dict(coop, id="solo", format="2v1", seats=seats[:3], rows=[dict(seats=[0, 1]), dict(seats=[2])])
        mixed = dict(coop, id="mixed", rows=[dict(seats=[0, 2]), dict(seats=[1, 3])])
        report = summary([coop, solo, mixed])
        self.assertIn("2v2 | Hard | +4 | 1:05", report)
        self.assertIn("1v2 | Hard | -9 | 1:05", report)
        self.assertNotIn("mixed", report)

    def test_json_and_directory(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            page = root / "page.json"
            page.write_text(json.dumps({"history": [{"id": "one"}]}))
            self.assertEqual(list(records(page, "", None)), [{"id": "one"}])
            (root / "one.antsrep").touch()
            with patch("tools.mine_human_replays.subprocess.run") as run:
                run.return_value.returncode = 0
                run.return_value.stdout = "{}"
                self.assertEqual(list(records(root, "engine", None)), [{"id": "one", "file": "one.antsrep"}])
