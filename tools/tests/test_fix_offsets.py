"""Tests de fix_offsets.py sur un faux jeu compile en deux versions (MinGW).

    python -m unittest discover tools/tests

Saute si x86_64-w64-mingw32-gcc ou iced-x86 manquent.
"""
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import check_offsets as co  # noqa: E402
import fix_offsets as fo  # noqa: E402
import synth_game  # noqa: E402

GCC = shutil.which("x86_64-w64-mingw32-gcc")
NM = shutil.which("x86_64-w64-mingw32-nm")


@unittest.skipUnless(GCC and NM and fo.iced, "MinGW ou iced-x86 absent")
class FixOffsetsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp()
        cls.exe = {}
        for v in (1, 3):
            c = os.path.join(cls.tmp, f"v{v}.c")
            with open(c, "w") as f:
                f.write(synth_game.source(v))
            cls.exe[v] = os.path.join(cls.tmp, f"v{v}.exe")
            subprocess.check_call([GCC, "-O2", "-fno-inline", "-o", cls.exe[v], c])

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def syms(self, v):
        out = {}
        for line in subprocess.check_output([NM, self.exe[v]], text=True).splitlines():
            p = line.split()
            if len(p) == 3:
                out[p[2]] = int(p[0], 16) - 0x140000000
        return out

    def write_v1_ini(self, path):
        g = fo.Game(co.load_file(self.exe[1]))
        s = self.syms(1)
        rf = s["renderFrame"]
        ins = fo.decode(g.read(rf, 0x80), rf)
        call = next(i for i in ins if i.is_call)
        je = next(i for i in ins if g.read(rf + i.off, 1) == b"\x74")
        glob = next(i for i in ins if i.riprel is not None and g.read(rf + i.off, 2) == b"\x48\x83")

        def sig(at, mode="direct"):
            r, why = fo.make_sig(g, at, mode)
            self.assertIsNotNone(r, why)
            return r

        with open(path, "w", newline="\r\n") as f:
            f.write(f"""; commentaire garde
[game]
version = 1.0.0
[player]
; hook
hook_signature = {sig(s['applyTurnDelta'])}
hook_argument = 0
[functions]
ItemStackBase_getDamageValue = {sig(s['getDamageValue'])}
[render]
setupandrender_sig = {sig(rf + call.off, 'call')}
[client]
platform_gamecore_sig = {sig(rf + glob.off, 'ref')}
[nametag]
thirdperson_signature = {sig(rf + je.off)}
[entities]
actor_resolver_rva = 0x{s['resolveActor']:X}
actor_aabb = 0x248
actor_health = 0x578
[vtable]
Item_getMaxDamage = 0x22
""")

    def run_tool(self, *args):
        buf = io.StringIO()
        with redirect_stdout(buf):
            code = fo.main(list(args))
        return code, buf.getvalue()

    def test_repare_v1_vers_v3(self):
        d = tempfile.mkdtemp(dir=self.tmp)
        ini, refs = os.path.join(d, "offsets.ini"), os.path.join(d, "refs")
        self.write_v1_ini(ini)
        code, out = self.run_tool("snapshot", "--ini", ini, "--refs", refs, "--exe", self.exe[1], "--game-version", "1.0.0")
        self.assertEqual(code, 0, out)
        self.assertTrue(os.path.isfile(os.path.join(refs, "1.0.0.json.gz")))

        # en v3 le hook joueur et l'appel a setupAndRender ne matchent plus
        before = {f"{r.section}.{r.key}": r.status for r in co.run(co.load_file(self.exe[3]), co.read_ini(ini))}
        self.assertEqual(before["player.hook_signature"], "INTROUVABLE")
        self.assertEqual(before["render.setupandrender_sig"], "INTROUVABLE")

        code, out = self.run_tool("auto", "--ini", ini, "--refs", refs, "--exe", self.exe[3], "--game-version", "3.0.0")
        s3 = self.syms(3)
        after = {f"{r.section}.{r.key}": r for r in co.run(co.load_file(self.exe[3]), co.read_ini(ini))}
        self.assertEqual(after["player.hook_signature"].status, "OK", out)
        self.assertEqual(after["player.hook_signature"].rva, s3["applyTurnDelta"])
        self.assertEqual(after["render.setupandrender_sig"].rva, s3["setupAndRender"])
        self.assertEqual(after["nametag.thirdperson_signature"].status, "OK")
        self.assertEqual(after["client.platform_gamecore_sig"].status, "OK")

        new = co.read_ini(ini)
        self.assertEqual(int(new[("entities", "actor_resolver_rva")], 16), s3["resolveActor"])
        self.assertEqual(new[("entities", "actor_aabb")], "0x260")       # +0x18
        self.assertEqual(new[("entities", "actor_health")], "0x5A8")
        self.assertEqual(new[("vtable", "item_getmaxdamage")], "0x23")   # entree de vtable inseree
        self.assertEqual(new[("game", "version")], "3.0.0")
        with open(ini, "rb") as f:
            raw = f.read()
        self.assertIn(b"; commentaire garde\r\n", raw)                 # commentaires et CRLF gardes
        self.assertTrue(os.path.isfile(ini + ".1.0.0.bak"))
        self.assertTrue(os.path.isfile(os.path.join(refs, "3.0.0.json.gz")))  # nouvelle reference

    def test_meme_binaire_rien_ne_change(self):
        d = tempfile.mkdtemp(dir=self.tmp)
        ini, refs = os.path.join(d, "offsets.ini"), os.path.join(d, "refs")
        self.write_v1_ini(ini)
        self.run_tool("snapshot", "--ini", ini, "--refs", refs, "--exe", self.exe[1], "--game-version", "1.0.0")
        with open(ini, "rb") as f:
            before = f.read()
        code, out = self.run_tool("repair", "--ini", ini, "--refs", refs, "--exe", self.exe[1], "--game-version", "1.0.1")
        self.assertEqual(code, 0, out)
        self.assertNotIn("MODIFIE", out)
        self.assertNotIn("REPAREE", out)
        with open(ini, "rb") as f:
            self.assertEqual(f.read(), before)


if __name__ == "__main__":
    unittest.main()
