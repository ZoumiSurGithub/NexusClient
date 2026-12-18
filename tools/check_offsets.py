#!/usr/bin/env python3
"""Verifie les signatures et RVA de offsets.ini contre une version de Minecraft.

Pour chaque signature lue par le client (meme format que client/core/SigScan.cpp :
octets hexa, "?" = joker, prefixes "call:" et "ref:RELOFF:INSTRLEN:"), l'outil :
  - cherche toutes les occurrences dans la section .text ;
  - signale INTROUVABLE (0 occurrence) et AMBIGUE (plusieurs : le client prend la
    1re, qui n'est peut-etre pas la bonne fonction) ;
  - resout call:/ref: et verifie que la cible tombe au bon endroit (code ou donnees) ;
  - controle que les hooks pointent sur un debut de fonction plausible et que le
    patch du nametag 3e personne vise bien un saut "74 ??".
Les RVA brutes (actor_resolver_rva) sont aussi controlees.

Il ne verifie PAS les offsets de champs (ex. options_offset = 0xE00) ni les index
de vtable : ceux-la ne se valident qu'en jeu (page Diagnostic du menu).

Sources possibles pour le jeu :
  --process [NOM]  lit la memoire du jeu lance (Windows ; marche meme si l'exe
                   installe est chiffre). Par defaut : Minecraft.Windows.exe
  --exe CHEMIN     lit un Minecraft.Windows.exe (ou un dump) sur disque
Sans l'un ou l'autre : jeu lance s'il est trouve, sinon l'exe GDK par defaut.

Exemples :
  python tools/check_offsets.py
  python tools/check_offsets.py --ini offsets.ini --exe "C:/XboxGames/Minecraft for Windows/Content/Minecraft.Windows.exe"
  python tools/check_offsets.py --json > rapport.json
  python tools/check_offsets.py --lint        (format seul, sans le jeu : pour la CI)

Code de sortie : 0 tout est bon, 1 au moins une erreur, 2 probleme d'utilisation.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import struct
import sys
from dataclasses import dataclass, field

DEFAULT_GDK_EXE = r"C:\XboxGames\Minecraft for Windows\Content\Minecraft.Windows.exe"
DEFAULT_PROCESS = "Minecraft.Windows.exe"

# ---------------------------------------------------------------------------
# Ce que le client lit dans offsets.ini (doit suivre client/core/Config.cpp).
# kind : "func"   -> doit pointer sur un debut de fonction (hook / appel direct)
#        "patch74"-> doit pointer sur un saut court JE (74 ??) a NOP
#        "data"   -> ref: vers une variable globale (hors .text)
#        "site"   -> emplacement quelconque dans le code
# default : valeur utilisee par le client si la cle est absente.
# ---------------------------------------------------------------------------
@dataclass(frozen=True)
class Entry:
    section: str
    key: str
    label: str
    kind: str = "func"
    default: str = ""
    rva: bool = False   # valeur numerique (RVA) et non signature


ENTRIES = [
    Entry("player", "hook_signature", "Hook joueur"),
    Entry("functions", "Actor_getArmor", "Actor::getArmor"),
    Entry("functions", "Player_getSelectedItem", "Player::getSelectedItem"),
    Entry("functions", "ItemStackBase_getDamageValue", "ItemStackBase::getDamageValue"),
    Entry("functions", "ItemStackBase_getHoverName", "ItemStackBase::getHoverName"),
    Entry("entities", "hook_signature", "Hook entites"),
    Entry("entities", "Actor_getHealth", "Actor::getHealth"),
    Entry("entities", "Actor_getMaxHealth", "Actor::getMaxHealth"),
    Entry("entities", "Actor_canSee", "Actor::canSee"),
    Entry("entities", "actor_resolver_rva", "Resolveur d'Actor (RVA)", default="0x32B47A0", rva=True),
    Entry("zoom", "renderlevel_signature", "LevelRenderer::renderLevel",
          default="call:E8 ? ? ? ? 31 FF 48 8B 86 ? ? ? ? 48 85 C0"),
    Entry("combo", "attack_signature", "Actor::attack",
          default="55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC ? ? ? ? 48 8D AC 24 ? ? ? ? 0F 29 B5 ? ? ? ? "
                  "48 C7 85 ? ? ? ? ? ? ? ? 4D 89 CD 4D 89 C6 48 89 D6 48 89 CF"),
    Entry("nametag", "hook_signature", "Nametag F5 (hook)"),
    Entry("nametag", "thirdperson_signature", "Nametag 3e personne (patch)", kind="patch74",
          default="74 ? 48 8B 03 48 8B 80 ? ? ? ? 48 89 D9 FF 15 ? ? ? ? 90 84 C0 75 ? 48 8B 4B"),
    Entry("nametag", "getperspective_signature", "Options::getPerspective",
          default="48 83 EC 38 48 8B 05 ? ? ? ? 48 31 E0 48 89 44 24 ? 48 8B 01 48 8B 40 08 48 8D 54 24 ? 41 B8 03 00 00 00"),
    Entry("autosprint", "hook_signature", "Auto-sprint (hook)"),
    Entry("client", "platform_gamecore_sig", "Platform_GameCore (global)", kind="data"),
    Entry("render", "setupandrender_sig", "ScreenView::setupAndRender"),
    Entry("render", "renderguiitem_sig", "ItemRenderer::renderGuiItemNew"),
    Entry("render", "baseactorctx_sig", "BaseActorRenderContext::ctor"),
]
KNOWN = {(e.section.lower(), e.key.lower()) for e in ENTRIES}
SIG_LIKE = re.compile(r"^(call:|ref:\d+:\d+:)?\s*([0-9A-Fa-f]{2}|\?{1,2})(\s+([0-9A-Fa-f]{2}|\?{1,2})){3,}\s*$")


# ---------------------------------------------------------------------------
# offsets.ini (meme lecture que GetPrivateProfileString + retrait des ";")
# ---------------------------------------------------------------------------
def read_ini(path: str) -> dict[tuple[str, str], str]:
    with open(path, "rb") as f:
        raw = f.read()
    for enc in ("utf-8-sig", "utf-16", "latin-1"):
        try:
            text = raw.decode(enc)
            break
        except UnicodeDecodeError:
            continue
    values: dict[tuple[str, str], str] = {}
    section = ""
    for line in text.splitlines():
        s = line.strip()
        if not s or s.startswith(";") or s.startswith("#"):
            continue
        if s.startswith("[") and "]" in s:
            section = s[1:s.index("]")].strip().lower()
            continue
        if "=" not in s:
            continue
        k, v = s.split("=", 1)
        k = k.strip().lower()
        if ";" in v:
            v = v[:v.index(";")]
        v = v.strip().strip('"')
        values.setdefault((section, k), v)   # 1re occurrence, comme Windows
    return values


# ---------------------------------------------------------------------------
# Image PE : sections + lecture par RVA (fichier sur disque ou processus)
# ---------------------------------------------------------------------------
@dataclass
class Section:
    name: str
    rva: int
    vsize: int
    raw_off: int
    raw_size: int
    chars: int

    @property
    def is_code(self) -> bool:
        return bool(self.chars & 0x20000000)   # IMAGE_SCN_MEM_EXECUTE


@dataclass
class Image:
    source: str
    size_of_image: int
    sections: list[Section]
    text: Section
    text_bytes: bytes
    reader: object = field(repr=False, default=None)  # fn(rva, n) -> bytes
    pdata: tuple[int, int] = (0, 0)   # repertoire d'exceptions (RVA, taille) : limites des fonctions

    def section_of(self, rva: int) -> Section | None:
        for s in self.sections:
            if s.rva <= rva < s.rva + max(s.vsize, s.raw_size):
                return s
        return None

    def read(self, rva: int, n: int) -> bytes:
        t = self.text
        if t.rva <= rva and rva + n <= t.rva + len(self.text_bytes):
            o = rva - t.rva
            return self.text_bytes[o:o + n]
        return self.reader(rva, n)


def exception_dir(read_at) -> tuple[int, int]:
    """(RVA, taille) de .pdata (data directory 3), (0, 0) si absent."""
    e_lfanew = struct.unpack_from("<I", read_at(0, 0x40), 0x3C)[0]
    nt = read_at(e_lfanew, 0x108)
    if struct.unpack_from("<I", nt, 24 + 108)[0] <= 3:   # NumberOfRvaAndSizes
        return 0, 0
    return struct.unpack_from("<II", nt, 24 + 112 + 3 * 8)


def parse_headers(read_at) -> tuple[int, list[Section]]:
    """read_at(offset, n) lit l'en-tete (offset fichier == RVA pour les en-tetes)."""
    dos = read_at(0, 0x40)
    if dos[:2] != b"MZ":
        raise ValueError("pas un executable Windows (en-tete MZ absent)")
    e_lfanew = struct.unpack_from("<I", dos, 0x3C)[0]
    nt = read_at(e_lfanew, 0x108)
    if nt[:4] != b"PE\0\0":
        raise ValueError("en-tete PE invalide")
    nsec, opt_size = struct.unpack_from("<H", nt, 6)[0], struct.unpack_from("<H", nt, 20)[0]
    magic = struct.unpack_from("<H", nt, 24)[0]
    if magic != 0x20B:
        raise ValueError("ce n'est pas un executable 64 bits")
    size_of_image = struct.unpack_from("<I", nt, 24 + 56)[0]
    sec_off = e_lfanew + 24 + opt_size
    tbl = read_at(sec_off, 40 * nsec)
    sections = []
    for i in range(nsec):
        name, vsize, rva, raw_size, raw_off = struct.unpack_from("<8sIIII", tbl, i * 40)
        chars = struct.unpack_from("<I", tbl, i * 40 + 36)[0]
        sections.append(Section(name.rstrip(b"\0").decode("ascii", "replace"), rva, vsize, raw_off, raw_size, chars))
    return size_of_image, sections


def pick_text(sections: list[Section]) -> Section:
    for s in sections:
        if s.name == ".text":
            return s
    for s in sections:
        if s.is_code:
            return s
    raise ValueError("aucune section de code trouvee")


def load_file(path: str) -> Image:
    f = open(path, "rb")

    def read_at(off, n):
        f.seek(off)
        return f.read(n)

    size_of_image, sections = parse_headers(read_at)
    text = pick_text(sections)
    # Un dump memoire (Scylla, CE) a souvent raw_off == rva : les deux cas sont geres par le PE.
    text_bytes = read_at(text.raw_off, min(text.raw_size, max(text.vsize, text.raw_size)))

    def reader(rva, n):
        s = next((s for s in sections if s.rva <= rva < s.rva + max(s.vsize, s.raw_size)), None)
        if not s or rva - s.rva >= s.raw_size:
            return b""
        return read_at(s.raw_off + (rva - s.rva), min(n, s.raw_size - (rva - s.rva)))

    return Image(path, size_of_image, sections, text, text_bytes, reader, exception_dir(read_at))


def load_process(name: str) -> Image:
    if os.name != "nt":
        raise RuntimeError("--process ne marche que sous Windows")
    import ctypes
    from ctypes import wintypes as wt

    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    TH32CS_SNAPPROCESS, TH32CS_SNAPMODULE, TH32CS_SNAPMODULE32 = 0x2, 0x8, 0x10

    class PROCESSENTRY32W(ctypes.Structure):
        _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ProcessID", wt.DWORD),
                    ("th32DefaultHeapID", ctypes.c_size_t), ("th32ModuleID", wt.DWORD),
                    ("cntThreads", wt.DWORD), ("th32ParentProcessID", wt.DWORD),
                    ("pcPriClassBase", ctypes.c_long), ("dwFlags", wt.DWORD),
                    ("szExeFile", ctypes.c_wchar * 260)]

    class MODULEENTRY32W(ctypes.Structure):
        _fields_ = [("dwSize", wt.DWORD), ("th32ModuleID", wt.DWORD), ("th32ProcessID", wt.DWORD),
                    ("GlblcntUsage", wt.DWORD), ("ProccntUsage", wt.DWORD),
                    ("modBaseAddr", ctypes.c_void_p), ("modBaseSize", wt.DWORD),
                    ("hModule", wt.HMODULE), ("szModule", ctypes.c_wchar * 256),
                    ("szExePath", ctypes.c_wchar * 260)]

    k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
    k32.OpenProcess.restype = wt.HANDLE
    k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                                      ctypes.POINTER(ctypes.c_size_t)]
    INVALID = wt.HANDLE(-1).value

    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    pe = PROCESSENTRY32W(dwSize=ctypes.sizeof(PROCESSENTRY32W))
    pid = None
    ok = k32.Process32FirstW(snap, ctypes.byref(pe))
    while ok:
        if pe.szExeFile.lower() == name.lower():
            pid = pe.th32ProcessID
            break
        ok = k32.Process32NextW(snap, ctypes.byref(pe))
    k32.CloseHandle(snap)
    if pid is None:
        raise LookupError(f"{name} n'est pas lance")

    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    if snap == INVALID:
        raise PermissionError("impossible de lister les modules du jeu (relance en administrateur ?)")
    me = MODULEENTRY32W(dwSize=ctypes.sizeof(MODULEENTRY32W))
    base = None
    ok = k32.Module32FirstW(snap, ctypes.byref(me))
    while ok:
        if me.szModule.lower() == name.lower():
            base = me.modBaseAddr
            break
        ok = k32.Module32NextW(snap, ctypes.byref(me))
    k32.CloseHandle(snap)
    if base is None:
        raise LookupError(f"module {name} introuvable dans le processus {pid}")

    PROCESS_VM_READ, PROCESS_QUERY_LIMITED_INFORMATION = 0x10, 0x1000
    h = k32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        raise PermissionError("acces au processus refuse (relance en administrateur ?)")

    def read_mem(addr, n):
        out = bytearray()
        chunk = 1 << 20
        while n > 0:
            m = min(chunk, n)
            buf = ctypes.create_string_buffer(m)
            got = ctypes.c_size_t(0)
            if k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, m, ctypes.byref(got)) and got.value == m:
                out += buf.raw
            else:
                out += b"\0" * m   # page illisible : zeros (aucune signature n'y matchera)
            addr += m
            n -= m
        return bytes(out)

    size_of_image, sections = parse_headers(lambda off, n: read_mem(base + off, n))
    text = pick_text(sections)
    text_bytes = read_mem(base + text.rva, text.vsize)
    return Image(f"{name} (PID {pid})", size_of_image, sections, text, text_bytes,
                 lambda rva, n: read_mem(base + rva, n), exception_dir(lambda off, n: read_mem(base + off, n)))


def file_version(img: Image) -> str | None:
    rsrc = next((s for s in img.sections if s.name == ".rsrc"), None)
    if not rsrc:
        return None
    data = img.read(rsrc.rva, min(max(rsrc.vsize, rsrc.raw_size), 8 << 20))
    i = data.find(b"\xbd\x04\xef\xfe")   # VS_FIXEDFILEINFO.dwSignature
    if i < 0 or i + 16 > len(data):
        return None
    ms, ls = struct.unpack_from("<II", data, i + 8)
    return f"{ms >> 16}.{ms & 0xFFFF}.{ls >> 16}.{ls & 0xFFFF}"


def looks_encrypted(code: bytes) -> bool:
    """Du code x64 compile contient beaucoup de CC/00/48 ; des octets chiffres sont uniformes."""
    sample = code[:1 << 20]
    if len(sample) < 4096:
        return False
    common = sample.count(b"\xcc") + sample.count(b"\x00") + sample.count(b"\x48")
    return common / len(sample) < 0.04   # ~3/256 = 1.2 % si uniforme, > 10 % pour du vrai code


# ---------------------------------------------------------------------------
# Signatures
# ---------------------------------------------------------------------------
class BadSig(ValueError):
    pass


def parse_sig(sig: str) -> tuple[str, int, int, list[int | None]]:
    mode, rel_off, instr_len = "direct", 0, 0
    s = sig.strip()
    if s.startswith("call:"):
        mode, s = "call", s[5:]
    elif s.startswith("ref:"):
        parts = s[4:].split(":", 2)
        if len(parts) != 3:
            raise BadSig("prefixe ref: attendu sous la forme ref:DECALAGE:TAILLE:octets")
        try:
            rel_off, instr_len = int(parts[0]), int(parts[1])
        except ValueError:
            raise BadSig("ref: decalage/taille non numeriques")
        mode, s = "ref", parts[2]
    pattern: list[int | None] = []
    for tok in s.split():
        if tok.startswith("?"):
            pattern.append(None)
        else:
            try:
                b = int(tok, 16)
            except ValueError:
                raise BadSig(f"octet invalide '{tok}'")
            if not 0 <= b <= 0xFF or len(tok) > 2:
                raise BadSig(f"octet invalide '{tok}'")
            pattern.append(b)
    if not pattern:
        raise BadSig("signature vide")
    if all(p is None for p in pattern):
        raise BadSig("que des jokers")
    if mode == "call" and (pattern[0] not in (0xE8, None) or len(pattern) < 5):
        raise BadSig("call: doit commencer par E8 suivi de 4 octets")
    if mode == "ref" and rel_off + 4 > len(pattern):
        raise BadSig("ref: le rel32 depasse la fin de la signature")
    return mode, rel_off, instr_len, pattern


def find_all(code: bytes, pattern: list[int | None], limit: int = 50) -> list[int]:
    # Les jokers en tete ralentissent la regex : on cherche a partir du 1er octet fixe.
    lead = next(i for i, p in enumerate(pattern) if p is not None)
    body = b"".join(b"." if p is None else re.escape(bytes([p])) for p in pattern[lead:])
    rx = re.compile(b"(?=" + body + b")", re.DOTALL)
    out = []
    for m in rx.finditer(code, lead):
        out.append(m.start() - lead)
        if len(out) >= limit:
            break
    return out


def looks_like_func_start(img: Image, rva: int) -> bool:
    prev = img.read(rva - 1, 1)
    return rva % 16 == 0 or prev in (b"\xcc", b"\xc3", b"\x90")


@dataclass
class Result:
    section: str
    key: str
    label: str
    status: str            # OK, ATTENTION, AMBIGUE, INTROUVABLE, ERREUR, ABSENTE
    source: str            # ini, defaut, absente
    rva: int | None = None
    matches: int = 0
    notes: list[str] = field(default_factory=list)


def check_sig(img: Image, e: Entry, sig: str, source: str) -> Result:
    r = Result(e.section, e.key, e.label, "OK", source)
    try:
        mode, rel_off, instr_len, pattern = parse_sig(sig)
    except BadSig as ex:
        r.status, r.notes = "ERREUR", [f"signature mal formee : {ex}"]
        return r

    hits = find_all(img.text_bytes, pattern)
    r.matches = len(hits)
    if not hits:
        r.status = "INTROUVABLE"
        r.notes.append("aucune occurrence dans .text : signature a refaire pour cette version")
        return r
    if len(hits) > 1:
        r.status = "AMBIGUE"
        shown = ", ".join(f"+0x{img.text.rva + h:X}" for h in hits[:5])
        more = "+" if len(hits) >= 50 else ""
        r.notes.append(f"{len(hits)}{more} occurrences ({shown}{' ...' if len(hits) > 5 else ''}) : "
                       "le client prend la 1re, allonge la signature")

    site = img.text.rva + hits[0]
    target = site
    if mode in ("call", "ref"):
        off, length = (1, 5) if mode == "call" else (rel_off, instr_len)
        rel = struct.unpack_from("<i", img.text_bytes, hits[0] + off)[0]
        target = site + length + rel
        if mode == "call" and img.text_bytes[hits[0]] != 0xE8:
            r.status = "ERREUR"
            r.notes.append("call: le 1er octet trouve n'est pas E8")
    r.rva = target

    sec = img.section_of(target)
    if not (0 < target < img.size_of_image) or sec is None:
        r.status = "ERREUR"
        r.notes.append(f"la cible 0x{target:X} sort de l'image : decalage call:/ref: faux ?")
        return r

    if e.kind == "data":
        if sec.is_code:
            _warn(r, f"la cible est dans {sec.name} (code) alors qu'on attend une variable globale")
    else:
        if not sec.is_code:
            r.status = "ERREUR"
            r.notes.append(f"la cible est dans {sec.name}, pas dans du code")
            return r
        if e.kind == "func" and not looks_like_func_start(img, target):
            _warn(r, "la cible ne ressemble pas a un debut de fonction (pas alignee, pas precedee de CC/C3)")
        if e.kind == "patch74":
            b = img.read(target, 2)
            if not b or b[0] != 0x74:
                if b[:2] == b"\x90\x90":
                    _warn(r, "deja patche (90 90) : le jeu lu a ete modifie par le client")
                else:
                    r.status = "ERREUR"
                    r.notes.append(f"attendu un saut 74 ?? a patcher, trouve {b.hex(' ').upper()}")
    return r


def check_rva(img: Image, e: Entry, value: str, source: str) -> Result:
    r = Result(e.section, e.key, e.label, "OK", source)
    try:
        rva = int(value, 0)
    except ValueError:
        r.status, r.notes = "ERREUR", [f"valeur non numerique '{value}'"]
        return r
    r.rva = rva
    sec = img.section_of(rva)
    if sec is None or not sec.is_code:
        r.status = "ERREUR"
        r.notes.append("la RVA n'est pas dans le code de cette version")
    elif not looks_like_func_start(img, rva):
        r.status = "ERREUR"
        r.notes.append("la RVA ne tombe pas sur un debut de fonction : elle date d'une autre version")
    else:
        r.notes.append("debut de fonction plausible ; une RVA brute change a chaque version, prefere une signature")
    return r


def lint(ini: dict[tuple[str, str], str]) -> list[Result]:
    """Verifie le format seul (sans le jeu) : utile en CI."""
    results = []
    for e in ENTRIES:
        v = ini.get((e.section.lower(), e.key.lower()))
        if not v:
            results.append(Result(e.section, e.key, e.label, "ABSENTE", "absente",
                                  notes=["non renseignee" + (" (le client utilise sa valeur par defaut)" if e.default else "")]))
            continue
        r = Result(e.section, e.key, e.label, "OK", "ini")
        try:
            int(v, 0) if e.rva else parse_sig(v)
        except (BadSig, ValueError) as ex:
            r.status, r.notes = "ERREUR", [f"valeur mal formee : {ex}"]
        results.append(r)
    for (sec, k), v in ini.items():
        if (sec, k) not in KNOWN and SIG_LIKE.match(v):
            r = Result(sec, k, f"[{sec}] {k}", "ATTENTION", "ini",
                       notes=["cle inconnue du client (faute de frappe ? elle est ignoree en jeu)"])
            results.append(r)
    return results


def _warn(r: Result, msg: str):
    if r.status == "OK":
        r.status = "ATTENTION"
    r.notes.append(msg)


def run(img: Image, ini: dict[tuple[str, str], str]) -> list[Result]:
    results = []
    for e in ENTRIES:
        key = (e.section.lower(), e.key.lower())
        if ini.get(key):
            value, source = ini[key], "ini"
        elif e.default:
            value, source = e.default, "defaut"
        else:
            results.append(Result(e.section, e.key, e.label, "ABSENTE", "absente",
                                  notes=["non renseignee : le module correspondant reste inactif"]))
            continue
        results.append(check_rva(img, e, value, source) if e.rva else check_sig(img, e, value, source))

    # Cles qui ressemblent a une signature mais que le client ne lit pas (faute de frappe ?)
    for (sec, k), v in ini.items():
        if (sec, k) not in KNOWN and SIG_LIKE.match(v):
            e = Entry(sec, k, f"[{sec}] {k}", kind="site")
            r = check_sig(img, e, v, "ini")
            _warn(r, "cle inconnue du client (faute de frappe ? elle est ignoree en jeu)")
            results.append(r)
    return results


# ---------------------------------------------------------------------------
# Affichage
# ---------------------------------------------------------------------------
COLORS = {"OK": "32", "ATTENTION": "33", "AMBIGUE": "33", "ABSENTE": "90", "INTROUVABLE": "31", "ERREUR": "31"}
FAILING = {"INTROUVABLE", "ERREUR", "AMBIGUE"}


def print_report(img: Image, version: str | None, ini_path: str, results: list[Result], color: bool):
    def c(code, s):
        return f"\x1b[{code}m{s}\x1b[0m" if color else s

    print(f"Jeu      : {img.source}")
    print(f"Version  : {version or 'inconnue'}")
    print(f"Offsets  : {ini_path}")
    print()
    w = max(len(r.label) for r in results)
    for r in results:
        where = f"+0x{r.rva:X}" if r.rva is not None else ""
        src = " (valeur par defaut)" if r.source == "defaut" else ""
        print(f"  {c(COLORS[r.status], f'{r.status:<11}')} {r.label:<{w}}  {where}{src}")
        for n in r.notes:
            print(f"  {'':<11} {'':<{w}}  - {n}")
    counts = {}
    for r in results:
        counts[r.status] = counts.get(r.status, 0) + 1
    print()
    print("Bilan : " + ", ".join(f"{v} {k.lower()}" for k, v in counts.items()))
    print("Les offsets de champs (options_offset, ...) et index de vtable ne se verifient qu'en jeu.")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Verifie offsets.ini contre une version de Minecraft Bedrock.")
    ap.add_argument("--ini", help="chemin de offsets.ini (defaut : ./offsets.ini puis celui a la racine du depot)")
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--exe", help="Minecraft.Windows.exe ou dump memoire a analyser")
    src.add_argument("--process", nargs="?", const=DEFAULT_PROCESS, help="lire le jeu lance (Windows)")
    src.add_argument("--lint", action="store_true", help="verifier seulement le format, sans le jeu (CI)")
    ap.add_argument("--json", action="store_true", help="sortie JSON")
    ap.add_argument("--no-color", action="store_true")
    a = ap.parse_args(argv)

    ini_path = a.ini
    if not ini_path:
        here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "offsets.ini")
        ini_path = next((p for p in ("offsets.ini", here) if os.path.isfile(p)), None)
    if not ini_path or not os.path.isfile(ini_path):
        print("offsets.ini introuvable : passe --ini CHEMIN", file=sys.stderr)
        return 2
    ini = read_ini(ini_path)

    if a.lint:
        results = lint(ini)
        for r in results:
            print(f"  {r.status:<11} [{r.section}] {r.key}" + "".join(f"\n  {'':<11} - {n}" for n in r.notes))
        bad = [r for r in results if r.status == "ERREUR"]
        print(f"\n{len(bad)} erreur(s) de format.")
        return 1 if bad else 0

    try:
        if a.exe:
            img = load_file(a.exe)
        elif a.process:
            img = load_process(a.process)
        else:
            img = None
            if os.name == "nt":
                try:
                    img = load_process(DEFAULT_PROCESS)
                except LookupError:
                    pass
            if img is None:
                if not os.path.isfile(DEFAULT_GDK_EXE):
                    print("Jeu non lance et exe introuvable : passe --exe CHEMIN ou lance le jeu.", file=sys.stderr)
                    return 2
                img = load_file(DEFAULT_GDK_EXE)
    except (OSError, ValueError, LookupError, RuntimeError) as ex:
        print(f"Impossible de lire le jeu : {ex}", file=sys.stderr)
        return 2

    if looks_encrypted(img.text_bytes):
        print("Le code de l'exe semble chiffre : lance le jeu et utilise --process (ou un dump memoire).",
              file=sys.stderr)
        return 2

    version = file_version(img)
    results = run(img, ini)
    if a.json:
        json.dump({"game": img.source, "version": version, "ini": os.path.abspath(ini_path),
                   "results": [{**r.__dict__, "rva": (f"0x{r.rva:X}" if r.rva is not None else None)}
                               for r in results]}, sys.stdout, indent=2, ensure_ascii=False)
        print()
    else:
        color = not a.no_color and sys.stdout.isatty()
        if color and os.name == "nt":
            os.system("")   # active les sequences ANSI dans la console Windows
        print_report(img, version, ini_path, results, color)
    return 1 if any(r.status in FAILING for r in results) else 0


if __name__ == "__main__":
    sys.exit(main())
