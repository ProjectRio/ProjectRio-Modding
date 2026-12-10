#!/usr/bin/env python3
"""
Follow decomp renames into the mod sources.

When a sync replaces Include/, a name a mod uses can disappear because the
decomp renamed it. In a decomp the thing itself rarely moves: a global keeps its
address, a struct field its offset, an enum constant its value. So for every
name a mod uses that the old headers had and the new ones lack, this looks up
where it lived in the old headers and what the new headers call that place:

    global / function   same address              g_Strikes -> g_BallsStrikesOuts
    sym.field           same absolute address     inningSetting.rel -> g_MenuControl.rel
    .field / ->field    same struct, same offset  runnerOnFieldOrOutOrScored -> runnerStatus
    enum constant       same enum, same value     AUTO_MOVEMENT_GOING_TO_BALL -> ..._GO_TO_BALL_HUMAN
    type                type of the global at the same address
    X_ADDR binding      whatever now names that address
    #include of a       the new header(s) declaring what the mod used from it
    deleted header

A name is only rewritten when every place it could have meant agrees on one
replacement. Everything else is reported, for a person to fix.

SyncFromDecomp.py runs this after every sync. Standalone, against two header
trees:

    python DecompRenames.py --old old/Include --new Include [--dry-run]
"""
import argparse
import re
import sys
from collections import defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent

# Mod sources the fixer may rewrite. Include/Rio/ is hand-written mod code.
# Shared headers go first, so the files including them see them already fixed.
MOD_ROOTS = ("Include/Rio", "Gecko Codes", "RioModPack")
MOD_SUFFIXES = (".c", ".h")
HAND_WRITTEN = {"Rio"}   # entries of Include/ that are not generated

IDENT = r"[A-Za-z_]\w*"
ADDR_MACRO_RE = re.compile(
    r"^[ \t]*#[ \t]*define[ \t]+(%s)[ \t]+(VAR_ADDRESS|ARRAY_\dD_ADDRESS)\((.*)\)[ \t]*$" % IDENT, re.M)
FUNC_MACRO_RE = re.compile(
    r"^[ \t]*#[ \t]*define[ \t]+(%s)[ \t]+FUNCTION_ADDRESS\(\s*[^,]+,\s*(0x[0-9A-Fa-f]+)" % IDENT, re.M)
INLINE_RE = re.compile(
    r"^static inline [^{;\n]*?\b(%s)\s*\([^;{\n]*\)\s*\{[^\n]*?\)\s*(0x[0-9A-Fa-f]+)\)" % IDENT, re.M)
BINDING_RE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+(%s)_ADDR[ \t]+(0x[0-9A-Fa-f]+)" % IDENT, re.M)
OFFSET_RE = re.compile(
    r"_Static_assert\(offsetof\(\s*(?:struct\s+)?(%s)\s*,\s*(%s)\s*\)\s*==\s*(0x[0-9A-Fa-f]+|\d+)"
    % (IDENT, IDENT))
SIZEOF_RE = re.compile(
    r"_Static_assert\(sizeof\(\s*(?:struct\s+)?(%s)\s*\)\s*==\s*(0x[0-9A-Fa-f]+|\d+)" % IDENT)
DEFINE_RE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+(%s)" % IDENT, re.M)
TYPEDEF_END_RE = re.compile(r"\}\s*(%s)\s*;" % IDENT)
TYPEDEF_RE = re.compile(r"^[ \t]*typedef\b[^;{}]*?\b(%s)\s*(?:\[[^\]]*\]\s*)*;" % IDENT, re.M)
TYPEDEF_FN_RE = re.compile(r"^[ \t]*typedef\b[^;{}]*\(\s*\*\s*(%s)\s*\)" % IDENT, re.M)
ENUM_RE = re.compile(r"\benum\s*(%s)?\s*\{([^{}]*)\}\s*(%s)?" % (IDENT, IDENT), re.S)
COMMENT_RE = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
# The line's own \r, if any, stays outside the match so rewrites keep it.
INCLUDE_RE = re.compile(r'^([ \t]*#[ \t]*include[ \t]*")Include/([^"]+)("[^\r\n]*)(?=\r?$)', re.M)
WORD_RE = re.compile(r"\b%s\b" % IDENT)
CONST_EXPR_RE = re.compile(r"[\s()+\-*<>|&~]*(?:(?:0x[0-9A-Fa-f]+|\d+)[uUlL]*[\s()+\-*<>|&~]*)+")
PRIMITIVE_SIZES = {"u8": 1, "s8": 1, "bool": 1, "char": 1, "u16": 2, "s16": 2,
                   "u32": 4, "s32": 4, "f32": 4, "f64": 8}


def num(s):
    return int(s, 0)


def const_expr(expr):
    """The value of a plain integer expression (3 * 2, 1 << 4, 0x10u), else None."""
    if not CONST_EXPR_RE.fullmatch(expr):
        return None
    try:
        return int(eval(re.sub(r"(?<=[0-9A-Fa-f])[uUlL]+", "", expr), {"__builtins__": {}}, {}))
    except Exception:
        return None


def bare(replacement):
    """The name a replacement brings in: ((u32)&x) -> x, g.f -> g."""
    words = [w for w in re.findall(IDENT, replacement.split(".")[0]) if w != "u32"]
    return words[-1] if words else replacement


def strip_comments(text):
    return COMMENT_RE.sub(" ", text)


class HeaderIndex:
    """What a tree of generated headers says about each name."""

    def __init__(self, root: Path):
        self.globals = {}                    # name -> (addr, kind, type, size or None)
        self.by_addr = defaultdict(set)      # addr -> {(name, kind)}
        self.fields = defaultdict(dict)      # struct -> {field: offset}
        self.sizes = {}                      # struct -> size
        self.enums = {}                      # enum key -> {const: value}
        self.const_enum = {}                 # const -> enum key
        self.declared_in = defaultdict(set)  # header (relative path) -> names
        self.names = set()                   # every identifier outside comments
        self.headers = set()
        self.types = set()
        self.includes = defaultdict(list)    # header -> generated headers it includes
        self.homes = defaultdict(set)        # name -> headers declaring it
        if not root.is_dir():
            return
        for p in sorted(root.rglob("*.h")):
            rel = p.relative_to(root).as_posix()
            if rel.split("/", 1)[0] in HAND_WRITTEN:
                continue
            self.headers.add(rel)
            self._index(rel, p.read_text(encoding="utf-8", errors="replace"))
        self.types = {g[2] for g in self.globals.values() if g[2]} | set(self.sizes)
        for rel, names in self.declared_in.items():
            for n in names:
                self.homes[n].add(rel)

    def _add_global(self, rel, name, addr, kind, typ=None, size=None):
        self.globals[name] = (addr, kind, typ, size)
        self.by_addr[addr].add((name, kind))
        self.declared_in[rel].add(name)

    def _index(self, rel, text):
        code = strip_comments(text)
        self.names.update(WORD_RE.findall(code))
        decl = self.declared_in[rel]
        self.includes[rel] = [m.group(2) for m in INCLUDE_RE.finditer(code)]
        for m in ADDR_MACRO_RE.finditer(code):
            name, macro = m.group(1), m.group(2)
            args = [a.strip() for a in m.group(3).split(",")]
            try:
                addr = num(args[-1])
            except ValueError:
                continue
            typ = args[0].replace("struct ", "").strip()
            count = None
            if macro != "VAR_ADDRESS":
                dims = [const_expr(d) for d in args[1:-1]]
                if all(d is not None for d in dims):
                    count = 1
                    for d in dims:
                        count *= d
            self._add_global(rel, name, addr, "data", typ, count)
        for m in FUNC_MACRO_RE.finditer(code):
            self._add_global(rel, m.group(1), num(m.group(2)), "func")
        for m in INLINE_RE.finditer(code):
            self._add_global(rel, m.group(1), num(m.group(2)), "func")
        for m in BINDING_RE.finditer(code):
            self._add_global(rel, m.group(1) + "_ADDR", num(m.group(2)), "binding")
        for m in OFFSET_RE.finditer(code):
            self.fields[m.group(1)][m.group(2)] = num(m.group(3))
        for m in SIZEOF_RE.finditer(code):
            self.sizes[m.group(1)] = num(m.group(2))
        for m in ENUM_RE.finditer(code):
            key = m.group(3) or m.group(1) or "%s:%d" % (rel, m.start())
            consts, value = {}, -1
            for item in m.group(2).split(","):
                mm = re.match(r"\s*(%s)\s*(?:=\s*(.+?))?\s*$" % IDENT, item, re.S)
                if not mm:
                    continue
                if mm.group(2) is None:
                    value = None if value is None else value + 1
                else:
                    value = const_expr(mm.group(2))
                consts[mm.group(1)] = value
                self.const_enum[mm.group(1)] = key
                decl.add(mm.group(1))
            self.enums[key] = consts
            decl.update(n for n in (m.group(1), m.group(3)) if n)
        for rx in (DEFINE_RE, TYPEDEF_END_RE, TYPEDEF_RE, TYPEDEF_FN_RE):
            decl.update(rx.findall(code))

    def extent(self, name):
        """(start, size in bytes) of a data global; size None when unknown."""
        addr, kind, typ, count = self.globals[name]
        elem = self.sizes.get(typ) or PRIMITIVE_SIZES.get(typ)
        if elem is None:
            return addr, None
        return addr, elem * (count if count is not None else 1)

    def name_at(self, addr, kinds):
        """The one name of a wanted kind at exactly this address, or None."""
        hits = sorted(n for n, k in self.by_addr.get(addr, ()) if k in kinds)
        return hits[0] if len(hits) == 1 else None

    def field_at(self, struct, offset):
        hits = [f for f, o in self.fields.get(struct, {}).items() if o == offset]
        return hits[0] if len(hits) == 1 else None

    def containing(self, addr):
        """(global, offset) of the one non-array struct global whose extent holds addr."""
        hits = []
        for name, (start, kind, typ, count) in self.globals.items():
            if kind != "data" or count is not None or typ not in self.fields:
                continue
            _, size = self.extent(name)
            if size and start <= addr < start + size:
                hits.append((name, addr - start))
        return hits[0] if len(hits) == 1 else None


def mod_files(root: Path):
    for top in MOD_ROOTS:
        base = root / top
        if base.is_dir():
            for p in sorted(base.rglob("*"), key=lambda p: (p.suffix != ".h", p.as_posix())):
                if p.suffix in MOD_SUFFIXES and p.is_file():
                    yield p


class Fixer:
    def __init__(self, old: HeaderIndex, new: HeaderIndex, repo: Path):
        self.old, self.new, self.repo = old, new, repo
        self.fixed = defaultdict(list)       # file -> ["old -> new", ...]
        self.unresolved = defaultdict(set)   # name -> {file}
        self.old_field_names = {f for fs in old.fields.values() for f in fs}
        self.old_declared = set().union(*old.declared_in.values()) if old.declared_in else set()
        # Names a mod defines for itself are the mod's, whatever the decomp does.
        self.mod_defined = set()
        for p in mod_files(repo):
            code = strip_comments(p.read_text(encoding="utf-8", errors="replace"))
            for rx in (DEFINE_RE, TYPEDEF_END_RE, TYPEDEF_RE, TYPEDEF_FN_RE):
                self.mod_defined.update(rx.findall(code))

    def vanished(self, name):
        return (name in self.old.names and name not in self.new.names
                and name not in self.mod_defined)

    # ---- one replacement per kind of name -------------------------------
    def rename_global(self, name):
        addr, kind, _, _ = self.old.globals[name]
        if kind == "binding":
            hit = self.new.name_at(addr, {"binding"})
            if hit:
                return hit
            hit = self.new.name_at(addr, {"data"})
            if hit:
                return "((u32)&%s)" % hit
            hit = self.new.name_at(addr, {"func"})
            return "((u32)%s)" % hit if hit else None
        return self.new.name_at(addr, {kind})

    def renamed_struct(self, struct):
        if struct in self.new.fields:
            return struct
        hits = set()
        for addr, kind, typ, _ in self.old.globals.values():
            if typ == struct:
                new_name = self.new.name_at(addr, {"data"})
                if new_name:
                    hits.add(self.new.globals[new_name][2])
        return hits.pop() if len(hits) == 1 else None

    def rename_field(self, field):
        hits = set()
        for struct, fields in self.old.fields.items():
            if field in fields:
                new_struct = self.renamed_struct(struct)
                hits.add(self.new.field_at(new_struct, fields[field]) if new_struct else None)
        return hits.pop() if len(hits) == 1 else None

    def rename_member_access(self, sym, field):
        """sym.field -> NEWSYM.NEWFIELD, by the absolute address of the field."""
        g = self.old.globals.get(sym)
        if not g or g[1] != "data" or g[3] is not None:
            return None
        off = self.old.fields.get(g[2], {}).get(field)
        if off is None:
            return None
        hit = self.new.containing(g[0] + off)
        if not hit:
            return None
        new_sym, new_off = hit
        new_field = self.new.field_at(self.new.globals[new_sym][2], new_off)
        return "%s.%s" % (new_sym, new_field) if new_field else None

    def rename_const(self, const):
        key = self.old.const_enum[const]
        value = self.old.enums[key].get(const)
        if value is None:
            return None
        new_key = key if key in self.new.enums else None
        if new_key is None:   # the enum itself was renamed: the one sharing most names
            old_names = set(self.old.enums[key])
            best = max(self.new.enums, key=lambda k: len(old_names & set(self.new.enums[k])), default=None)
            if best and len(old_names & set(self.new.enums[best])) * 2 >= len(old_names):
                new_key = best
        if new_key is None:
            return None
        hits = [c for c, v in self.new.enums[new_key].items() if v == value]
        return hits[0] if len(hits) == 1 else None

    def rename_type(self, typ):
        hits = set()
        for addr, kind, t, _ in self.old.globals.values():
            if t == typ:
                new_name = self.new.name_at(addr, {"data"})
                if new_name and self.new.globals[new_name][2] != typ:
                    hits.add(self.new.globals[new_name][2])
        return hits.pop() if len(hits) == 1 else None

    def rename_word(self, name):
        if name in self.old.globals:
            return self.rename_global(name)
        if name in self.old.const_enum:
            return self.rename_const(name)
        if name in self.old.types:
            return self.rename_type(name)
        return None

    # ---- rewriting -------------------------------------------------------
    def new_headers_for(self, old_header, used):
        """New headers that declare what a file used from a deleted header.

        A file that used nothing from it directly (it relied on what the header
        pulled in) gets the one new header that took over most of its names."""
        found = []
        for name in sorted(n for n in self.old.declared_in.get(old_header, ()) if n in used):
            target = name if name in self.new.names else self.rename_word(name)
            if not target:
                continue
            target = bare(target)
            homes = sorted(h for h, names in self.new.declared_in.items() if target in names)
            if homes and homes[0] not in found:
                found.append(homes[0])
        if not found:
            votes = defaultdict(int)
            for name in self.old.declared_in.get(old_header, ()):
                target = name if name in self.new.names else self.rename_word(name)
                if target:
                    target = bare(target)
                    for h, names in self.new.declared_in.items():
                        if target in names:
                            votes[h] += 1
            if votes:
                found.append(max(sorted(votes), key=lambda h: votes[h]))
        return found


    def visible(self, index, path: Path, text: str):
        """Generated headers of `index` reachable through the file's #include chain.

        Generated headers are followed through the index's own include graph,
        so this works for the old tree after it has been deleted; mod headers
        are read from disk."""
        out, seen, queue = set(), set(), [(path.parent, text)]
        while queue:
            base, body = queue.pop()
            for inc in re.findall(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+)"', body, re.M):
                if inc.startswith("Include/") and inc.split("/")[1] not in HAND_WRITTEN:
                    stack = [inc[len("Include/"):]]
                    while stack:
                        h = stack.pop()
                        if h in index.headers and h not in out:
                            out.add(h)
                            stack.extend(index.includes.get(h, ()))
                    continue
                for cand in (self.repo / inc, base / inc):
                    key = cand.resolve()
                    if cand.is_file():
                        if key not in seen:
                            seen.add(key)
                            queue.append((cand.parent, cand.read_text(encoding="utf-8", errors="replace")))
                        break
        return out

    def fix_file(self, path: Path, dry_run: bool):
        original = path.read_text(encoding="utf-8", errors="replace")
        rel = path.relative_to(self.repo).as_posix()
        used = set(WORD_RE.findall(strip_comments(original)))
        nl = "\r\n" if "\r\n" in original else "\n"
        log = []
        introduced = set()   # names a rewrite brought in, which must be visible

        # 1. includes of headers the sync deleted
        def sub_include(m):
            hdr = m.group(2)
            if (hdr.split("/", 1)[0] in HAND_WRITTEN or hdr in self.new.headers
                    or hdr not in self.old.headers):
                return m.group(0)
            homes = self.new_headers_for(hdr, used)
            if not homes:
                if not any(n in used for n in self.old.declared_in.get(hdr, ())):
                    log.append("#include Include/%s -> removed (nothing in it survives)" % hdr)
                    return ""
                self.unresolved["#include Include/" + hdr].add(rel)
                return m.group(0)
            log.append("#include Include/%s -> %s" % (hdr, ", ".join(homes)))
            return nl.join(m.group(1) + "Include/" + h + (m.group(3) if i == 0 else '"')
                             for i, h in enumerate(homes))
        text = INCLUDE_RE.sub(sub_include, original)
        if text != original:   # drop includes the rewrite made duplicates of
            lines, seen = [], set()
            for ln in text.split("\n"):
                m = INCLUDE_RE.match(ln)
                if m and m.group(2) in seen:
                    continue
                if m:
                    seen.add(m.group(2))
                lines.append(ln)
            text = "\n".join(lines)   # split on \n keeps any \r with its line

        # 2. sym.field where the field moved, possibly into another global
        def sub_member(m):
            sym, field = m.group(1), m.group(2)
            if sym not in self.old.globals or field not in self.old.fields.get(self.old.globals[sym][2], {}):
                return m.group(0)
            g = self.new.globals.get(sym)
            if g and field in self.new.fields.get(g[2], {}):
                return m.group(0)
            new = self.rename_member_access(sym, field)
            if new and new != m.group(0):
                introduced.add(bare(new))
                log.append("%s.%s -> %s" % (sym, field, new))
                return new
            return m.group(0)
        text = re.sub(r"(?<![.>\w])(%s)\.(%s)\b" % (IDENT, IDENT), sub_member, text)

        # 3. remaining .field / ->field
        def sub_field(m):
            field = m.group(2)
            if field not in self.old_field_names or not self.vanished(field):
                return m.group(0)
            new = self.rename_field(field)
            if new:
                log.append("%s -> %s" % (field, new))
                return m.group(1) + new
            self.unresolved["." + field].add(rel)
            return m.group(0)
        text = re.sub(r"(\.|->)(%s)\b" % IDENT, sub_field, text)

        # 4. globals, functions, bindings, enum constants, types
        def sub_word(m):
            name = m.group(0)
            if not self.vanished(name):
                return name
            new = self.rename_word(name)
            if new:
                log.append("%s -> %s" % (name, new))
                introduced.add(bare(new))
                return new
            if name in self.old_declared and name in used:
                self.unresolved[name].add(rel)
            return name
        text = re.sub(r"(?<![.>\w])%s\b" % IDENT, sub_word, text)

        code_now = strip_comments(text)
        words_now = set(WORD_RE.findall(code_now))
        needed = introduced & words_now   # a rename inside a comment needs no header
        if any(n in self.old_declared for n in WORD_RE.findall(code_now)):
            old_seen = self.visible(self.old, path, original)
            for n in set(WORD_RE.findall(code_now)):
                if n not in self.mod_defined and self.old.homes.get(n, set()) & old_seen:
                    needed.add(n)
        if needed:
            have = self.visible(self.new, path, text)
            missing = []
            for name in sorted(needed):
                homes = self.new.homes.get(name, set())
                if homes and not homes & have:
                    home = sorted(homes)[0]
                    if home not in missing:
                        missing.append(home)
                        have |= self.visible(self.new, path, '#include "Include/%s"' % home)
            if missing:
                incs = list(INCLUDE_RE.finditer(text))
                at = incs[-1].end() if incs else 0
                add = "".join('%s#include "Include/%s"' % (nl, h) for h in missing)
                text = text[:at] + add + text[at:] if incs else add[len(nl):] + nl + text
                log.append("added #include of %s" % ", ".join(missing))

        if text != original:
            self.fixed[rel] = log
            if not dry_run:
                path.write_text(text, encoding="utf-8", newline="")

    def run(self, dry_run=False):
        for p in mod_files(self.repo):
            self.fix_file(p, dry_run)
        return self

    def report(self):
        out = []
        if self.fixed:
            out.append("### Renames followed into the mods\n")
            for rel in sorted(self.fixed):
                changes = sorted(set(self.fixed[rel]))
                out.append("- `%s`: %s" % (rel, "; ".join("`%s`" % c for c in changes)))
            out.append("")
        if self.unresolved:
            out.append("### Names the mods use that the new headers lack, with no rename found\n")
            for name in sorted(self.unresolved):
                files = ", ".join("`%s`" % f for f in sorted(self.unresolved[name]))
                out.append("- `%s` in %s" % (name, files))
            out.append("")
        return "\n".join(out) if out else "No mod uses a name the sync removed.\n"


def snapshot(include: Path):
    """Index Include/ as it stands, before a sync overwrites it."""
    return HeaderIndex(include)


def follow_renames(old: HeaderIndex, include: Path, repo: Path, dry_run=False):
    return Fixer(old, HeaderIndex(include), repo).run(dry_run)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--old", required=True, help="the Include/ tree before the sync")
    ap.add_argument("--new", default=str(HERE / "Include"), help="the Include/ tree after it")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--report", help="also write the report (markdown) here")
    args = ap.parse_args()
    fixer = follow_renames(HeaderIndex(Path(args.old)), Path(args.new), HERE, args.dry_run)
    text = fixer.report()
    print(text)
    if args.report:
        Path(args.report).write_text(text, encoding="utf-8")
    return 1 if fixer.unresolved else 0


if __name__ == "__main__":
    sys.exit(main())
