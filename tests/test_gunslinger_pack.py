"""Rebuild the clean-room pack in temporary directories and check its containers and bindings."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import wave

TOOL = Path(__file__).resolve().parents[1] / "tools" / "gen_gunslinger_pack.py"


class PackTest(unittest.TestCase):
    def generate(self, out, *extra):
        return subprocess.run(
            [sys.executable, str(TOOL), str(out), "--revolver", "90001", "--long-barrel", "90002", *extra],
            capture_output=True, text=True, check=False)

    def test_reproducible_and_opt_in(self):
        with tempfile.TemporaryDirectory() as temp:
            a, b = Path(temp) / "a", Path(temp) / "b"
            for target in (a, b):
                result = self.generate(target, "--fan-spell", "60042", "--dead-eye-spell", "60043")
                self.assertEqual(result.returncode, 0, result.stderr)
            files = {p.relative_to(a): p.read_bytes() for p in a.rglob("*") if p.is_file()}
            self.assertEqual(files, {p.relative_to(b): p.read_bytes() for p in b.rglob("*") if p.is_file()})
            self.assertEqual({p.name for p in (a/"models/items").glob("*.glb")}, {"it90001.glb", "it90002.glb"})
            self.assertEqual((a/"models/items/held_pitch.txt").read_text().splitlines()[1:], ["90001 90", "90002 90"])
            self.assertEqual({p.name for p in (a/"unmapped").iterdir()}, {"bullet.glb", "sawed_off.glb"})
            for f in a.rglob("*.glb"):
                data = f.read_bytes()
                self.assertEqual(struct.unpack_from("<4sII", data), (b"glTF", 2, len(data)))
                size, magic = struct.unpack_from("<I4s", data, 12)
                self.assertEqual(magic, b"JSON")
                mesh = json.loads(data[20:20+size])
                self.assertGreater(len(mesh["materials"]), 1)
                self.assertTrue(all((a/"item-materials"/image["uri"]).is_file() for image in mesh["images"]))
            self.assertEqual(len(list((a/"ui/icons").glob("*.png"))), 9)
            self.assertIn("[spell 60042]", (a/"m2/eqspell_overrides.txt").read_text())
            self.assertIn("cast_leftweapon_m2model = gs_pack_burst.hfx", (a/"m2/spell_visuals.txt").read_text())
            with wave.open(str(a/"m2/gs_pack_fan_burst.wav")) as burst:
                with wave.open(str(a/"m2/gs_pack_gunshot.wav")) as regular:
                    self.assertEqual(burst.getnframes()-regular.getnframes(), round(burst.getframerate()*.15))
            with wave.open(str(a/"m2/gs_pack_dead_eye.wav")) as aimed:
                with wave.open(str(a/"m2/gs_pack_gunshot.wav")) as regular:
                    self.assertEqual(aimed.getnframes()-regular.getnframes(), round(aimed.getframerate()*.16))
            self.assertIn("cast_sound = gs_pack_dead_eye.wav", (a/"m2/spell_visuals.txt").read_text())
            self.assertNotEqual(self.generate(a).returncode, 0)

    def test_ordinary_shots_are_opt_in_and_scoped_to_the_mapped_models(self):
        with tempfile.TemporaryDirectory() as temp:
            a = Path(temp) / "a"
            result = self.generate(a, "--ordinary-shot", "--bullet", "90010")
            self.assertEqual(result.returncode, 0, result.stderr)
            launch = (a/"m2/ranged_launch.txt").read_text().splitlines()
            self.assertEqual(launch[1:], ["90001 90010 1000000009", "90002 90010 1000000009"])
            self.assertIn("[effect 1000000009]", (a/"m2/eqspell_overrides.txt").read_text())
            self.assertNotEqual(self.generate(Path(temp)/"b", "--ordinary-shot").returncode, 0)
            self.assertNotEqual(self.generate(Path(temp)/"c", "--ordinary-shot", "--bullet", "90010",
                                              "--ranged-spell", "60001").returncode, 0)

    def test_no_unknown_ids_are_invented(self):
        with tempfile.TemporaryDirectory() as temp:
            a = Path(temp) / "a"
            result = self.generate(a)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertFalse((a/"m2/eqspell_overrides.txt").exists())
            self.assertFalse((a/"m2/spell_visuals.txt").exists())
            result = self.generate(Path(temp)/"bad", "--bullet", "90001")
            self.assertNotEqual(result.returncode, 0)


if __name__ == "__main__":
    unittest.main()
