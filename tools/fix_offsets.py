#!/usr/bin/env python3
"""Repare offsets.ini tout seul apres une mise a jour de Minecraft.

Principe : tant que offsets.ini marche, on garde une *reference* de la version
(octets des fonctions visees, chaines qu'elles utilisent, endroits ou les offsets de
champs et index de vtable apparaissent dans le code). Apres une mise a jour :
  1. chaque signature cassee (INTROUVABLE / AMBIGUE) est retrouvee en comparant la
     fonction de reference aux fonctions de la nouvelle version (forme des
     instructions, registres ignores ; chaines ; position par rapport aux
     signatures qui marchent encore) ;
  2. une nouvelle signature unique est generee au meme endroit (meme prefixe
     call: / ref: que l'ancienne, deplacements et constantes en jokers) ;
  3. les offsets de champs et index de vtable sont relus dans les instructions
     equivalentes de la nouvelle version ;
  4. offsets.ini est mis a jour (copie de l'ancien en .bak), puis reverifie.

Commandes :
  python tools/fix_offsets.py auto --ini offsets.ini --refs references --process
      tout en un (ce que lance verifier.bat) : verifie, repare si la version a
      change, et enregistre la reference quand tout est OK
  python tools/fix_offsets.py snapshot ...   enregistrer seulement la reference
  python tools/fix_offsets.py repair ...     reparer seulement (sans ecrire : --dry-run)

Les references contiennent des octets du jeu : garde-les dans le depot PRIVE
NexusOffsets, jamais dans NexusClient.

Dependance : iced-x86 (desassembleur), `pip install iced-x86`.
Code de sortie : 0 tout est bon, 1 il reste des choses a faire a la main, 2 probleme d'utilisation.
"""
from __future__ import annotations

import argparse
import bisect
import difflib
import gzip
import json
import os
import re
import shutil
import struct
import sys
from collections import Counter
from dataclasses import dataclass, field

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_offsets as co  # noqa: E402

try:
    import iced_x86 as iced
except ImportError:  # message clair plutot qu'une trace
    iced = None

REF_FORMAT = 1
MAX_FUNC = 0x2000          # octets gardes par fonction dans la reference
MAX_CALLEES = 48           # fonctions appelees explorees par fonction (offsets de champs)
MAX_USAGES = 24            # usages gardes par offset de champ
MIN_FIELD = 0x10           # en dessous, une valeur est trop commune pour etre suivie
ACCEPT = 0.55              # score mini pour accepter une fonction retrouvee
MARGIN = 0.06              # ecart mini avec la 2e meilleure


# ---------------------------------------------------------------------------
# Desassemblage
# ---------------------------------------------------------------------------
@dataclass
class Ins:
    off: int               # decalage dans la fonction
    length: int
    code: int              # forme exacte (MOV_R64_RM64 ...), registres non compris
    mnem: int
    mem: str               # '' pas de memoire, 's' pile, 'g' globale (rip), 'o' autre
    disp: int | None       # deplacement memoire signe (hors rip)
    disp_off: int
    disp_size: int
    imm: int | None
    imm_off: int
    imm_size: int
    branch: int | None     # cible RVA d'un call/jmp/jcc direct
    riprel: int | None     # cible RVA d'un operande [rip+x]
    is_call: bool

    @property
    def token(self) -> tuple:
        return (self.code, self.mem)


def need_iced():
    if iced is None:
        raise SystemExit("Il manque le module iced-x86 : lance  python -m pip install iced-x86  puis recommence.")


def decode(data: bytes, rva: int, max_ins: int = 100000) -> list[Ins]:
    need_iced()
    out = []
    dec = iced.Decoder(64, data, ip=rva)
    branchy = (iced.FlowControl.CALL, iced.FlowControl.UNCONDITIONAL_BRANCH, iced.FlowControl.CONDITIONAL_BRANCH)
    for ins in dec:
        if ins.is_invalid or len(out) >= max_ins:
            break
        c = dec.get_constant_offsets(ins)
        mem, disp, riprel = "", None, None
        for i in range(ins.op_count):
            if ins.op_kind(i) == iced.OpKind.MEMORY:
                if ins.is_ip_rel_memory_operand:
                    mem, riprel = "g", ins.ip_rel_memory_address
                else:
                    base = ins.memory_base
                    mem = "s" if base in (iced.Register.RSP, iced.Register.RBP, iced.Register.ESP) else "o"
                    d = ins.memory_displacement
                    disp = d - (1 << 64) if d >= 1 << 63 else d
                break
        branch = None
        if ins.flow_control in branchy and ins.op_count and ins.op_kind(0) in (
                iced.OpKind.NEAR_BRANCH64, iced.OpKind.NEAR_BRANCH32, iced.OpKind.NEAR_BRANCH16):
            branch = ins.near_branch_target
        imm = None
        if c.has_immediate and branch is None:
            for i in range(ins.op_count):
                if ins.op_kind(i) not in (iced.OpKind.REGISTER, iced.OpKind.MEMORY):
                    try:
                        imm = ins.immediate(i)
                    except (ValueError, TypeError):
                        pass
                    break
        out.append(Ins(ins.ip - rva, ins.len, ins.code, ins.mnemonic, mem, disp,
                       c.displacement_offset, c.displacement_size if c.has_displacement else 0,
                       imm, c.immediate_offset, c.immediate_size if c.has_immediate else 0,
                       branch, riprel, ins.flow_control == iced.FlowControl.CALL))
        if ins.flow_control == iced.FlowControl.INTERRUPT and data[ins.ip - rva] == 0xCC:
            # int3 de remplissage : fin de fonction (on garde l'instruction pour l'alignement)
            if ins.ip - rva + 1 < len(data) and data[ins.ip - rva + 1] == 0xCC:
                break
    return out


def masked(data: bytes, ins: Ins, keep_small_imm: bool = True) -> list[int | None]:
    """Octets de l'instruction, deplacements / cibles / grandes constantes en jokers."""
    b: list[int | None] = list(data[ins.off:ins.off + ins.length])
    if ins.disp_size:
        for i in range(ins.disp_off, ins.disp_off + ins.disp_size):
            b[i] = None
    if ins.imm_size:
        small = ins.imm is not None and (-16 <= _signed(ins.imm) <= 0x100)
        if ins.branch is not None or not (keep_small_imm and small):
            for i in range(ins.imm_off, ins.imm_off + ins.imm_size):
                b[i] = None
    return b


def _signed(v: int) -> int:
    v &= (1 << 64) - 1
    if v >= 1 << 63:
        v -= 1 << 64
    return v


def fmt_sig(pattern: list[int | None]) -> str:
    while pattern and pattern[-1] is None:
        pattern = pattern[:-1]
    return " ".join("?" if p is None else f"{p:02X}" for p in pattern)


# ---------------------------------------------------------------------------
# Vue d'une version du jeu : fonctions (.pdata), lectures, chaines
# ---------------------------------------------------------------------------
class Game:
    def __init__(self, img: co.Image):
        self.img = img
        self.version = co.file_version(img)
        self.text = img.text
        self.code = img.text_bytes
        self.begins: list[int] = []
        self.ends: list[int] = []
        self.unwind: list[int] = []
        rva, size = img.pdata
        if rva and size:
            raw = img.read(rva, size)
            rows = sorted(struct.iter_unpack("<III", raw[:len(raw) - len(raw) % 12]))
            for b, e, u in rows:
                if b and e > b:
                    self.begins.append(b)
                    self.ends.append(e)
                    self.unwind.append(u)
        self._lea = None
        self._data = None

    # -- fonctions --
    def func_at(self, rva: int) -> tuple[int, int]:
        """(debut, taille) de la fonction (ou du morceau de fonction) qui contient rva."""
        i = bisect.bisect_right(self.begins, rva) - 1
        if i >= 0 and self.begins[i] <= rva < self.ends[i]:
            return self.begins[i], self.ends[i] - self.begins[i]
        # fonction feuille sans .pdata : on borne par le remplissage CC
        start = rva
        while start > self.text.rva and self.read(start - 1, 1) not in (b"\xcc", b"") and rva - start < MAX_FUNC:
            start -= 1
        nxt = self.begins[i + 1] if i + 1 < len(self.begins) else rva + 0x200
        end = min(nxt, start + MAX_FUNC)
        data = self.read(start, end - start)
        k = data.find(b"\xcc\xcc", rva - start)
        if k > 0:
            end = start + k
        return start, end - start

    def is_chained(self, idx: int) -> bool:
        b = self.read(self.unwind[idx] & ~1, 1)
        return bool(b) and bool((b[0] >> 3) & 0x4)

    def functions_between(self, lo: int, hi: int) -> list[tuple[int, int]]:
        i = bisect.bisect_left(self.begins, lo)
        j = bisect.bisect_right(self.begins, hi)
        return [(self.begins[k], self.ends[k] - self.begins[k]) for k in range(i, j) if not self.is_chained(k)]

    def read(self, rva: int, n: int) -> bytes:
        return self.img.read(rva, n)

    def func_bytes(self, start: int, size: int) -> bytes:
        return self.read(start, min(size, MAX_FUNC))

    def in_code(self, rva: int) -> bool:
        return self.text.rva <= rva < self.text.rva + len(self.code)

    # -- chaines --
    def string_at(self, rva: int) -> str | None:
        sec = self.img.section_of(rva)
        if sec is None or sec.is_code:
            return None
        b = self.read(rva, 96)
        end = b.find(b"\0")
        if end < 5:
            return None
        s = b[:end]
        if all(32 <= c < 127 for c in s):
            return s.decode("ascii")
        return None

    def data_sections(self):
        if self._data is None:
            self._data = []
            for s in self.img.sections:
                if not s.is_code and s.name in (".rdata", ".data") and max(s.vsize, s.raw_size) < 256 << 20:
                    self._data.append((s.rva, self.read(s.rva, max(s.vsize, s.raw_size))))
        return self._data

    def string_refs(self, text: str) -> list[int]:
        """Fonctions qui chargent cette chaine avec lea reg, [rip+x]."""
        if self._lea is None:
            self._lea = {}
            rx = re.compile(rb"[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]", re.DOTALL)
            base = self.text.rva
            code = self.code
            for m in rx.finditer(code):
                p = m.start()
                if p + 7 > len(code):
                    break
                t = base + p + 7 + struct.unpack_from("<i", code, p + 3)[0]
                self._lea.setdefault(t, []).append(base + p)
        needle = text.encode() + b"\0"
        out = []
        for rva, blob in self.data_sections():
            for m in re.finditer(re.escape(needle), blob):
                if m.start() == 0 or blob[m.start() - 1] == 0:
                    out += self._lea.get(rva + m.start(), [])
        return out[:64]


# ---------------------------------------------------------------------------
# Reference : ce qu'on garde d'une version qui marche
# ---------------------------------------------------------------------------
def entry_name(e: co.Entry) -> str:
    return f"{e.section}.{e.key}"


def field_keys(ini: dict) -> dict[str, tuple[int, bool]]:
    """Offsets de champs et index de vtable de offsets.ini -> (valeur, est_vtable)."""
    out = {}
    skip = {"hook_argument", "actor_argument", "version"}
    for (sec, k), v in ini.items():
        if k in skip or sec in ("pointers", "game") or (sec, k) in co.KNOWN or k.endswith("_max"):
            continue
        if not re.fullmatch(r"0[xX][0-9A-Fa-f]+|\d+", v or ""):
            continue
        val = int(v, 0)
        is_vt = sec == "vtable" or "vtable" in k or k.endswith("_index")
        if (val * 8 if is_vt else val) < MIN_FIELD:
            continue
        out[f"{sec}.{k}"] = (val, is_vt)
    return out


class Snapshot:
    def __init__(self, g: Game, ini: dict):
        self.g = g
        self.ini = ini
        self.funcs: dict[int, dict] = {}

    def add_func(self, start: int, size: int) -> dict:
        if start not in self.funcs:
            data = self.g.func_bytes(start, size)
            ins = decode(data, start)
            strings = sorted({s for i in ins if i.riprel is not None for s in [self.g.string_at(i.riprel)] if s})
            self.funcs[start] = {"rva": start, "size": size, "hex": data.hex(), "strings": strings[:16],
                                 "_ins": ins}
        return self.funcs[start]

    def build(self, results: list[co.Result]) -> dict:
        g = self.g
        entries = {}
        for r in results:
            if r.status not in ("OK", "ATTENTION") or r.rva is None:
                continue
            e = next((x for x in co.ENTRIES if x.section == r.section and x.key == r.key), None)
            if e is None:      # cle inconnue du client
                continue
            if e.rva:
                fs, fz = g.func_at(r.rva)
                self.add_func(fs, fz)
                entries[entry_name(e)] = {"kind": "rva", "func": fs, "site_off": r.rva - fs}
                continue
            value = self.ini.get((e.section.lower(), e.key.lower())) or e.default
            mode, rel_off, instr_len, pattern = co.parse_sig(value)
            hits = co.find_all(g.code, pattern, limit=2)
            site = g.text.rva + hits[0]
            fs, fz = g.func_at(site)
            self.add_func(fs, fz)
            rec = {"kind": e.kind, "mode": mode, "func": fs, "site_off": site - fs, "target": None}
            if mode in ("call", "ref"):
                rec["target"] = r.rva
                if g.in_code(r.rva):
                    ts, tz = g.func_at(r.rva)
                    self.add_func(ts, tz)
                    rec["target"] = ts
                    rec["target_off"] = r.rva - ts
            entries[entry_name(e)] = rec

        fields = {}
        wanted = field_keys(self.ini)
        roots = [(n, "func", rec["func"]) for n, rec in entries.items()]
        roots += [(n, "target", rec["target"]) for n, rec in entries.items()
                  if rec.get("target") in self.funcs]
        usages: dict[str, list] = {k: [] for k in wanted}
        for name, which, start in roots:
            self._scan(start, [name, which, []], wanted, usages, depth=0)
        for k, (val, is_vt) in wanted.items():
            fields[k] = {"value": val, "vtable": is_vt, "usages": usages[k][:MAX_USAGES]}
        keep = {e["func"] for e in entries.values()} | {e["target"] for e in entries.values() if e.get("target") in self.funcs}
        keep |= {fs for us in usages.values() for u in us[:MAX_USAGES] for fs in u["chain"]}
        return {
            "format": REF_FORMAT,
            "version": g.version,
            "text": [g.text.rva, len(g.code)],
            "ini": {f"{s}.{k}": v for (s, k), v in self.ini.items()},
            "entries": entries,
            "fields": fields,
            "funcs": {f"{a:X}": {k: v for k, v in f.items() if not k.startswith("_")}
                      for a, f in self.funcs.items() if a in keep},
        }

    def _scan(self, start: int, path: list, wanted: dict, usages: dict, depth: int, chain=()):
        f = self.funcs[start]
        chain = chain + (start,)
        for i in f["_ins"]:
            if i.disp is None or i.mem != "o" or i.disp <= 0:
                continue
            for k, (val, is_vt) in wanted.items():
                if i.disp == (val * 8 if is_vt else val) and len(usages[k]) < MAX_USAGES:
                    usages[k].append({"root": path[:2], "calls": list(path[2]), "off": i.off, "chain": list(chain)})
        if depth >= 1:
            return
        n = 0
        for i in f["_ins"]:
            if i.is_call and i.branch is not None and self.g.in_code(i.branch) and n < MAX_CALLEES:
                n += 1
                cs, cz = self.g.func_at(i.branch)
                if cs != i.branch or cs in chain:
                    continue
                self.add_func(cs, cz)
                self._scan(cs, [path[0], path[1], path[2] + [i.off]], wanted, usages, depth + 1, chain)


def save_reference(ref: dict, folder: str) -> str:
    os.makedirs(folder, exist_ok=True)
    path = os.path.join(folder, f"{ref['version'] or 'inconnue'}.json.gz")
    with gzip.open(path, "wt", encoding="utf-8") as f:
        json.dump(ref, f, separators=(",", ":"))
    return path


def _vkey(v: str):
    return tuple(int(x) for x in re.findall(r"\d+", v or "0"))


def load_reference(folder: str, not_version: str | None = None) -> dict | None:
    """La reference la plus recente (hors not_version)."""
    if not os.path.isdir(folder):
        return None
    best = None
    for n in os.listdir(folder):
        if n.endswith(".json.gz"):
            v = n[:-8]
            if v != not_version and (best is None or _vkey(v) > _vkey(best)):
                best = v
    if best is None:
        return None
    with gzip.open(os.path.join(folder, best + ".json.gz"), "rt", encoding="utf-8") as f:
        ref = json.load(f)
    return ref if ref.get("format") == REF_FORMAT else None


# ---------------------------------------------------------------------------
# Retrouver une fonction de la reference dans la nouvelle version
# ---------------------------------------------------------------------------
@dataclass
class Match:
    rva: int | None
    score: float = 0.0
    second: float = 0.0
    how: str = ""
    candidates: list = field(default_factory=list)


class Matcher:
    def __init__(self, g: Game, ref: dict):
        self.g = g
        self.ref = ref
        self.old = {int(a, 16): f for a, f in ref["funcs"].items()}
        self.done: dict[int, Match] = {}
        self.anchors: list[tuple[int, int]] = []   # (ancienne RVA, nouvelle RVA) sures
        self._ins_cache: dict[int, list[Ins]] = {}

    def old_ins(self, start: int) -> list[Ins]:
        if ("o", start) not in self._ins_cache:
            f = self.old[start]
            self._ins_cache[("o", start)] = decode(bytes.fromhex(f["hex"]), start)
        return self._ins_cache[("o", start)]

    def new_ins(self, start: int, size: int) -> list[Ins]:
        if start not in self._ins_cache:
            self._ins_cache[start] = decode(self.g.func_bytes(start, size), start)
        return self._ins_cache[start]

    def anchor(self, old: int, new: int):
        self.done[old] = Match(new, 1.0, 0.0, "reperee par une signature valide")
        self.anchors.append((old, new))
        self.anchors.sort()

    def estimate(self, old: int) -> int:
        a = self.anchors
        tr, tl = self.ref["text"]
        if not a:
            return self.g.text.rva + int((old - tr) / max(tl, 1) * len(self.g.code))
        i = bisect.bisect_left(a, (old, -1))
        if i == 0:
            return a[0][1] + (old - a[0][0])
        if i >= len(a):
            return a[-1][1] + (old - a[-1][0])
        (o0, n0), (o1, n1) = a[i - 1], a[i]
        return n0 + int((old - o0) * (n1 - n0) / max(o1 - o0, 1))

    def score(self, old: int, new: int, size: int) -> float:
        oi = self.old_ins(old)
        ni = self.new_ins(new, size)
        if not oi or not ni:
            return 0.0
        sm = difflib.SequenceMatcher(None, [i.token for i in oi], [i.token for i in ni], autojunk=False)
        if sm.real_quick_ratio() < ACCEPT - 0.1 or sm.quick_ratio() < ACCEPT - 0.1:
            return 0.0
        s = sm.ratio()
        ostr = set(self.old[old]["strings"])
        if ostr:
            nstr = {x for i in ni if i.riprel is not None for x in [self.g.string_at(i.riprel)] if x}
            s = 0.75 * s + 0.25 * len(ostr & nstr) / len(ostr)
        return s

    def candidates(self, old: int) -> set[tuple[int, int]]:
        f = self.old[old]
        size = f["size"]
        data = bytes.fromhex(f["hex"])
        ins = self.old_ins(old)
        cands: set[tuple[int, int]] = set()
        # 1) morceaux du code de reference (constantes et deplacements en jokers)
        for pos in {0, len(ins) // 4, len(ins) // 2, (3 * len(ins)) // 4}:
            pat: list[int | None] = []
            for i in ins[pos:pos + 8]:
                pat += masked(data, i, keep_small_imm=False)
            if sum(p is not None for p in pat) < 10:
                continue
            for h in co.find_all(self.g.code, pat, limit=40):
                cands.add(self.g.func_at(self.g.text.rva + h))
        # 2) memes chaines
        for s in f["strings"]:
            for site in self.g.string_refs(s):
                cands.add(self.g.func_at(site))
        # 3) meme voisinage que dans l'ancienne version
        guess = self.estimate(old)
        span = 0x40000 if self.anchors else 0x200000
        near = [(abs(fs - guess), fs, fz) for fs, fz in self.g.functions_between(guess - span, guess + span)
                if 0.5 * size <= min(fz, MAX_FUNC) <= 2 * size + 16]
        cands.update((fs, fz) for _, fs, fz in sorted(near)[:1500])
        return cands

    def find(self, old: int, want_start: bool = True) -> Match:
        if old in self.done:
            return self.done[old]
        scored = []
        for fs, fz in self.candidates(old):
            s = self.score(old, fs, fz)
            if s > 0:
                scored.append((s, fs))
        scored.sort(reverse=True)
        m = Match(None, candidates=scored[:3])
        if scored:
            m.score = scored[0][0]
            m.second = scored[1][0] if len(scored) > 1 else 0.0
            if m.score >= ACCEPT and m.score - m.second >= MARGIN:
                m.rva, m.how = scored[0][1], "fonction retrouvee"
                self.anchors.append((old, m.rva))
                self.anchors.sort()
        self.done[old] = m
        return m

    def align(self, old: int, new: int) -> dict[int, int]:
        """index d'instruction ancien -> nouveau (blocs identiques + remplacements de meme taille)."""
        oi = self.old_ins(old)
        ni = self.new_ins(new, self.g.func_at(new)[1])
        sm = difflib.SequenceMatcher(None, [i.token for i in oi], [i.token for i in ni], autojunk=False)
        out = {}
        for tag, a0, a1, b0, b1 in sm.get_opcodes():
            if tag == "equal":
                out.update((a0 + k, b0 + k) for k in range(a1 - a0))
            elif tag == "replace":
                # bloc modifie : on aligne encore sur les mnemoniques seules (registres/formes changes)
                sub = difflib.SequenceMatcher(None, [i.mnem for i in oi[a0:a1]], [i.mnem for i in ni[b0:b1]],
                                              autojunk=False)
                for x, y, n in sub.get_matching_blocks():
                    out.update((a0 + x + k, b0 + y + k) for k in range(n))
        return out

    def map_site(self, old: int, new: int, site_off: int) -> Ins | None:
        oi = self.old_ins(old)
        idx = next((k for k, i in enumerate(oi) if i.off == site_off), None)
        if idx is None:
            return None
        j = self.align(old, new).get(idx)
        if j is None:
            return None
        ni = self.new_ins(new, self.g.func_at(new)[1])
        return ni[j]


# ---------------------------------------------------------------------------
# Generer une signature unique a un endroit
# ---------------------------------------------------------------------------
def make_sig(g: Game, site: int, mode: str, max_len: int = 72) -> tuple[str | None, str]:
    fs, fz = g.func_at(site)
    end = fs + fz if fs <= site < fs + fz else site + 0x400
    data = g.read(site, max(16, min(end - site, 0x400)))
    ins = decode(data, site, max_ins=64)
    if not ins:
        return None, "rien a decoder ici"
    prefix = ""
    first = ins[0]
    if mode == "call":
        if not first.is_call or data[0] != 0xE8:
            return None, "l'instruction equivalente n'est plus un call direct"
        prefix = "call:"
    elif mode == "ref":
        if first.riprel is None and not first.disp_size:
            return None, "l'instruction equivalente ne reference plus de globale"
        prefix = f"ref:{first.disp_off}:{first.length}:"
    pat: list[int | None] = []
    hits: list[int] | None = None
    fixed = 0
    for n, i in enumerate(ins):
        pat += masked(data, i)
        fixed = sum(p is not None for p in pat)
        if len(pat) > max_len:
            break
        if hits is None:
            if fixed < 6:
                continue
            hits = [g.text.rva + h for h in co.find_all(g.code, pat, limit=1_000_000)]
        else:
            hits = [h for h in hits if _match_at(g, h, pat)]
        if len(hits) == 1 and fixed >= 12:
            # 2 instructions de marge, sans deborder sur la fonction suivante
            for extra in ins[n + 1:n + 3]:
                if extra.off + extra.length > end - site or len(pat) + extra.length > max_len:
                    break
                pat += masked(data, extra)
            return prefix + fmt_sig(pat), "ok"
        if i.off + i.length >= end - site:
            break
    return None, f"pas de signature unique en {max_len} octets ({len(hits or [])} occurrences)"


def _match_at(g: Game, rva: int, pat: list[int | None]) -> bool:
    o = rva - g.text.rva
    b = g.code[o:o + len(pat)]
    return len(b) == len(pat) and all(p is None or p == x for p, x in zip(pat, b))


# ---------------------------------------------------------------------------
# Reparation
# ---------------------------------------------------------------------------
@dataclass
class Fix:
    key: str               # "section.cle"
    old: str
    new: str | None
    status: str            # REPAREE, A_FAIRE, INCHANGE, MODIFIE, A_VERIFIER
    detail: str = ""
    write: bool = False


def repair(g: Game, ini: dict, ref: dict) -> list[Fix]:
    results = co.run(g.img, ini)
    m = Matcher(g, ref)
    by_name = {f"{r.section}.{r.key}": r for r in results}
    entries = ref["entries"]

    # Les signatures qui marchent encore servent de reperes
    new_func: dict[str, int] = {}
    new_target: dict[str, int] = {}
    for name, rec in entries.items():
        r = by_name.get(name)
        if r is None or r.status not in ("OK", "ATTENTION") or r.rva is None or rec["kind"] == "rva":
            continue
        else:
            ent = next(e for e in co.ENTRIES if entry_name(e) == name)
            value = ini.get((ent.section.lower(), ent.key.lower())) or ent.default
            mode, *_ , pattern = co.parse_sig(value)
            fs = g.func_at(g.text.rva + co.find_all(g.code, pattern, limit=1)[0])[0]
        m.anchor(rec["func"], fs)
        new_func[name] = fs
        if rec.get("target") in m.old and g.in_code(r.rva):
            ts = g.func_at(r.rva)[0]
            m.anchor(rec["target"], ts)
            new_target[name] = ts

    fixes: list[Fix] = []
    for name, rec in entries.items():
        r = by_name.get(name)
        if r is None:
            continue
        sec, key = name.split(".", 1)
        old_val = ini.get((sec.lower(), key.lower()), "")
        if rec["kind"] == "rva":
            # une RVA brute "tombe" toujours quelque part : on verifie que c'est la meme fonction
            if r.rva is not None and g.in_code(r.rva):
                fs, fz = g.func_at(r.rva)
                same = m.score(rec["func"], fs, fz)
                if fs + rec["site_off"] == r.rva and same >= 0.9:
                    m.anchor(rec["func"], fs)
                    new_func[name] = fs
                    fixes.append(Fix(name, old_val, old_val, "INCHANGE", f"meme fonction (score {same:.2f})"))
                    continue
        elif r.status in ("OK", "ATTENTION"):
            continue
        fx = Fix(name, old_val, None, "A_FAIRE")
        fixes.append(fx)
        fm = m.find(rec["func"])
        if fm.rva is None:
            fx.detail = _why(fm, "fonction")
            continue
        new_func[name] = fm.rva
        if rec["kind"] == "rva":
            site = m.map_site(rec["func"], fm.rva, rec["site_off"])
            if site is None:
                fx.detail = "fonction retrouvee mais pas l'instruction"
                continue
            fx.new, fx.status, fx.write = f"0x{fm.rva + site.off:X}", "REPAREE", True
            fx.detail = f"score {fm.score:.2f} ({fm.how})"
            continue
        if rec["site_off"] == 0:
            site_rva = fm.rva
        else:
            ins = m.map_site(rec["func"], fm.rva, rec["site_off"])
            if ins is None:
                fx.detail = f"fonction retrouvee (+0x{fm.rva:X}, score {fm.score:.2f}) mais pas l'instruction visee"
                continue
            site_rva = fm.rva + ins.off
            # call: / ref: -> la cible doit ressembler a l'ancienne
            if rec["mode"] == "call" and rec.get("target") in m.old and ins.branch is not None:
                tm = m.find(rec["target"])
                if tm.rva is not None and tm.rva != ins.branch:
                    fx.detail = (f"l'appel equivalent vise +0x{ins.branch:X} mais la fonction cible "
                                 f"ressemble plutot a +0x{tm.rva:X}")
                    continue
                new_target[name] = ins.branch
        if rec["kind"] == "patch74" and g.read(site_rva, 1) != b"\x74":
            fx.detail = "l'instruction equivalente n'est plus un saut 74 ??"
            continue
        sig, why = make_sig(g, site_rva, rec["mode"])
        if sig is None:
            fx.detail = why
            continue
        fx.new, fx.status, fx.write = sig, "REPAREE", True
        fx.detail = f"+0x{site_rva:X}, score {fm.score:.2f} ({fm.how})"

    fixes += repair_fields(g, m, ref, new_func, new_target, ini)
    return fixes


def _why(mt: Match, what: str) -> str:
    if not mt.candidates:
        return f"{what} introuvable (aucune candidate ressemblante)"
    c = ", ".join(f"+0x{a:X} ({s:.2f})" for s, a in mt.candidates)
    if mt.score >= ACCEPT:
        return f"{what} ambigue, plusieurs candidates proches : {c}"
    return f"{what} pas retrouvee avec assez de certitude ; meilleures pistes : {c}"


def repair_fields(g: Game, m: Matcher, ref: dict, new_func: dict, new_target: dict, ini: dict) -> list[Fix]:
    out = []
    for name, fd in ref["fields"].items():
        sec, key = name.split(".", 1)
        cur = ini.get((sec.lower(), key.lower()))
        if cur is None:
            continue
        old_val, is_vt = fd["value"], fd["vtable"]
        votes: Counter = Counter()
        for u in fd["usages"]:
            root_name, which = u["root"]
            start = (new_func if which == "func" else new_target).get(root_name)
            old = u["chain"][0]
            if start is None:
                continue
            ok = True
            for k, call_off in enumerate(u["calls"]):
                ins = m.map_site(old, start, call_off)
                if ins is None or not ins.is_call or ins.branch is None:
                    ok = False
                    break
                old = u["chain"][k + 1]
                start = ins.branch
                if old not in m.done:
                    m.done[old] = Match(start, 1.0, 0, "suivi d'appel")
            if not ok:
                continue
            ins = m.map_site(old, start, u["off"])
            if ins is None or ins.disp is None or ins.mem != "o" or ins.disp <= 0:
                continue
            if is_vt:
                if ins.disp % 8:
                    continue
                votes[ins.disp // 8] += 1
            else:
                votes[ins.disp] += 1
        fx = Fix(name, cur, None, "A_VERIFIER")
        if not fd["usages"]:
            fx.detail = "pas retrouve dans le code des fonctions connues : a verifier en jeu (page Diagnostic)"
            out.append(fx)
            continue
        if not votes:
            fx.detail = f"{len(fd['usages'])} usage(s) connu(s), aucun retrouve dans la nouvelle version"
            out.append(fx)
            continue
        best, n = votes.most_common(1)[0]
        total = sum(votes.values())
        sure = n / total >= 0.75 and (n >= 2 or best * (8 if is_vt else 1) >= 0x100)
        fx.new = f"0x{best:X}"
        detail = f"{n}/{total} usage(s) d'accord" + ("" if total == n else f" ({dict(votes)})")
        if best == old_val:
            fx.status, fx.detail, fx.new = "INCHANGE", detail, cur
        elif sure:
            fx.status, fx.detail, fx.write = "MODIFIE", detail + " ; a confirmer en jeu", True
        else:
            fx.status, fx.detail = "A_VERIFIER", f"peut-etre {fx.new} : {detail}"
            fx.new = None
        out.append(fx)
    return out


# ---------------------------------------------------------------------------
# Ecriture de offsets.ini (commentaires et ordre gardes)
# ---------------------------------------------------------------------------
def write_ini(path: str, updates: dict[tuple[str, str], str]) -> None:
    with open(path, "rb") as f:
        raw = f.read()
    text = raw.decode("utf-8-sig", errors="replace")
    nl = "\r\n" if "\r\n" in text else "\n"
    lines = text.split(nl)
    todo = {(s.lower(), k.lower()): v for (s, k), v in updates.items()}
    section = ""
    last_line_of = {}
    for idx, line in enumerate(lines):
        s = line.strip()
        if s.startswith("[") and "]" in s:
            section = s[1:s.index("]")].strip().lower()
            last_line_of[section] = idx
            continue
        if section:
            last_line_of[section] = idx if s else last_line_of.get(section, idx)
        if s and not s.startswith((";", "#")) and "=" in s:
            k = s.split("=", 1)[0].strip().lower()
            if (section, k) in todo:
                v = todo.pop((section, k))
                lines[idx] = f"{line.split('=', 1)[0].rstrip()} = {v}"
    # cles absentes : ajoutees a la fin de leur section (ou dans une nouvelle section)
    for (sec, k), v in todo.items():
        if sec in last_line_of:
            i = last_line_of[sec] + 1
            lines.insert(i, f"{k} = {v}")
            for s2 in last_line_of:
                if last_line_of[s2] >= i:
                    last_line_of[s2] += 1
            last_line_of[sec] = i
        else:
            lines += ["", f"[{sec}]", f"{k} = {v}"]
            last_line_of[sec] = len(lines) - 1
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(nl.join(lines))


# ---------------------------------------------------------------------------
# Interface
# ---------------------------------------------------------------------------
def open_game(a) -> co.Image:
    if a.exe:
        img = co.load_file(a.exe)
    elif a.process or os.name == "nt":
        img = co.load_process(a.process or co.DEFAULT_PROCESS)
    else:
        raise LookupError("passe --exe CHEMIN ou --process")
    if co.looks_encrypted(img.text_bytes):
        raise RuntimeError("le code de l'exe semble chiffre : lance le jeu et utilise --process")
    return img


def print_fixes(fixes: list[Fix], out=sys.stdout):
    order = {"REPAREE": 0, "MODIFIE": 1, "A_FAIRE": 2, "A_VERIFIER": 3, "INCHANGE": 4}
    for fx in sorted(fixes, key=lambda f: (order[f.status], f.key)):
        print(f"  {fx.status:<10} {fx.key}", file=out)
        if fx.new and fx.new != fx.old:
            print(f"  {'':<10}   avant : {fx.old or '(vide / defaut)'}", file=out)
            print(f"  {'':<10}   apres : {fx.new}", file=out)
        if fx.detail:
            print(f"  {'':<10}   {fx.detail}", file=out)


def cmd_snapshot(g: Game, ini: dict, refs: str, quiet=False) -> int:
    results = co.run(g.img, ini)
    broken = [r for r in results if r.status in co.FAILING]
    if broken and not quiet:
        print("Attention, signatures cassees non gardees dans la reference : "
              + ", ".join(r.label for r in broken))
    ref = Snapshot(g, ini).build(results)
    path = save_reference(ref, refs)
    nf = sum(1 for f in ref["fields"].values() if f["usages"])
    if not quiet:
        print(f"Reference {ref['version']} enregistree : {path}")
        print(f"  {len(ref['entries'])} signature(s), {nf}/{len(ref['fields'])} offset(s) de champs/vtable suivis.")
    return 0


def cmd_repair(g: Game, ini_path: str, ini: dict, refs: str, dry: bool) -> int:
    ref = load_reference(refs, not_version=g.version)
    if ref is None:
        print(f"Aucune reference d'une autre version dans {refs} : rien a comparer.")
        print("(Une reference s'enregistre toute seule quand verifier.bat trouve tout OK.)")
        return 1
    print(f"Comparaison : reference {ref['version']}  ->  jeu {g.version}\n")
    fixes = repair(g, ini, ref)
    print_fixes(fixes)
    updates = {tuple(f.key.split(".", 1)): f.new for f in fixes if f.write and f.new}
    todo = [f for f in fixes if f.status in ("A_FAIRE", "A_VERIFIER")]
    if dry or not updates:
        print("\n(rien d'ecrit)" if dry else "\nRien a changer dans offsets.ini.")
    else:
        bak = f"{ini_path}.{ref['version']}.bak"
        shutil.copyfile(ini_path, bak)
        updates[("game", "version")] = g.version or ""
        write_ini(ini_path, updates)
        print(f"\noffsets.ini mis a jour ({len(updates) - 1} valeur(s)) ; ancienne version copiee dans {bak}")
        res = co.run(g.img, co.read_ini(ini_path))
        bad = [r for r in res if r.status in co.FAILING]
        print("Reverification : " + ("toutes les signatures sont OK." if not bad else
                                     "encore cassees : " + ", ".join(r.label for r in bad)))
        # tout ce que la reference connaissait marche de nouveau : on la renouvelle
        if not [r for r in bad if f"{r.section}.{r.key}" in ref["entries"]]:
            cmd_snapshot(g, co.read_ini(ini_path), refs, quiet=True)
    if todo:
        print(f"\n{len(todo)} point(s) a faire ou verifier a la main (voir ci-dessus).")
    return 1 if any(f.status == "A_FAIRE" for f in fixes) else 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Repare offsets.ini apres une mise a jour de Minecraft.")
    ap.add_argument("command", choices=["auto", "snapshot", "repair"])
    ap.add_argument("--ini", default="offsets.ini")
    ap.add_argument("--refs", default="references", help="dossier des references (depot prive)")
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--exe")
    src.add_argument("--process", nargs="?", const=co.DEFAULT_PROCESS)
    ap.add_argument("--dry-run", action="store_true", help="montrer sans ecrire offsets.ini")
    ap.add_argument("--game-version", help="forcer le numero de version (dump sans ressources)")
    a = ap.parse_args(argv)
    need_iced()
    if not os.path.isfile(a.ini):
        print(f"{a.ini} introuvable", file=sys.stderr)
        return 2
    try:
        img = open_game(a)
    except (OSError, ValueError, LookupError, RuntimeError, PermissionError) as ex:
        print(f"Impossible de lire le jeu : {ex}", file=sys.stderr)
        return 2
    g = Game(img)
    if a.game_version:
        g.version = a.game_version
    if not g.version:
        print("Version du jeu illisible : passe --game-version X.Y.Z", file=sys.stderr)
        return 2
    ini = co.read_ini(a.ini)
    if a.command == "snapshot":
        return cmd_snapshot(g, ini, a.refs)
    if a.command == "repair":
        return cmd_repair(g, a.ini, ini, a.refs, a.dry_run)

    # auto
    results = co.run(img, ini)
    broken = [r for r in results if r.status in co.FAILING]
    ref_same = os.path.isfile(os.path.join(a.refs, f"{g.version}.json.gz"))
    if not broken and ref_same:
        print(f"Tout est OK pour {g.version} (reference deja enregistree).")
        return 0
    older = load_reference(a.refs, not_version=g.version)
    if older is None:
        if broken:
            print("Signatures cassees et aucune reference d'une version precedente :")
            print("reparation automatique impossible cette fois-ci (corrige a la main, la suivante le sera).")
            return 1
        return cmd_snapshot(g, ini, a.refs)
    if not broken:
        # meme si les signatures marchent, les offsets de champs ont pu bouger
        print("Les signatures marchent ; controle des offsets de champs / vtable :\n")
    return cmd_repair(g, a.ini, ini, a.refs, a.dry_run)


if __name__ == "__main__":
    sys.exit(main())
