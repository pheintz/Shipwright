#!/usr/bin/env python3
"""Static audits for the save-state capture system.

Run from the repo root:  python tools/savestate_audit/audit.py

Three checks, each targeting a bug class that has actually bitten this system:

  symmetry  Every SaveStateInfo field must be both saved and loaded. Save and Load are two hand-written
            mirrored functions, so a field can be added to one and forgotten in the other. It then silently
            keeps present-tense state across a restore. This check found sEnFrPointers and sSpawnNum
            saved-but-never-loaded.

  types     Every `extern "C"` in savestates_extern.inc must match the real definition's type. A mismatch
            reads or writes the wrong number of bytes and corrupts whatever sits next to it -- the
            sSoundRequests crash, where a decomp `// size = 0x18` comment described an N64 layout and the
            real x64 struct held four 8-byte pointers. Typedef aliases (s16/int16_t, f32/float) are
            equivalent and not reported. Object pointers declared void* are deliberate and not reported.

  handles   The crash-shaped subset of `coverage`: a global holding a HANDLE (pointer or index) into a pool
            the snapshot restores, while the handle itself is not captured. The pool rolls back, the handle
            does not, and the next structural operation through it -- an unlink, a remove -- hits the wrong
            slot. That is the Lights_BindAll null-deref (a stale LightNode* made LightContext_RemoveLight
            unlink a live node) and the sQuakeIndex case. These crash; plain uncaptured scalars only drift.

  coverage  File-scope variables in the decomp that are written at runtime but not captured. These are the
            out-of-heap globals a heap memcpy cannot restore -- the root cause behind the Bongo Bongo null
            deref, the system-arena corruption and the Barinade sub-camera crash.

Exit status is nonzero if symmetry or types report anything, so this can gate a build. Coverage is
informational: it stays large until the capture strategy changes from an allowlist to a section snapshot.
"""
import collections
import glob
import io
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CPP = os.path.join(ROOT, 'soh/soh/Enhancements/savestates.cpp')
INC = os.path.join(ROOT, 'soh/soh/Enhancements/savestates_extern.inc')
SRC = os.path.join(ROOT, 'soh/src')
BS = chr(92)

# s16 and int16_t are the same type; report only genuine differences.
ALIAS = {
    's8': 'int8_t', 'u8': 'uint8_t', 's16': 'int16_t', 'u16': 'uint16_t',
    's32': 'int32_t', 'u32': 'uint32_t', 's64': 'int64_t', 'u64': 'uint64_t',
    'f32': 'float', 'f64': 'double',
}


def norm(t):
    return ALIAS.get(t, t)


DECL = re.compile(r'^(static\s+)?((?:volatile\s+|unsigned\s+|signed\s+|struct\s+)*)'
                  r'([A-Za-z_]\w*)\s*(\**)\s*([A-Za-z_]\w*)\s*((?:\[[^\]]*\])*)\s*(=|;)')
SKIP_TY = {'return', 'if', 'else', 'for', 'while', 'switch', 'typedef', 'struct', 'union',
           'enum', 'extern', 'const', 'void', 'static', 'do', 'goto', 'sizeof'}


def decomp_decls():
    """name -> [(file, line, type, stars, dims, is_static)] for every file-scope decl in the decomp."""
    out = collections.defaultdict(list)
    for f in glob.glob(os.path.join(SRC, '**/*.c'), recursive=True):
        rel = os.path.relpath(f, ROOT).replace(BS, '/')
        for i, line in enumerate(io.open(f, encoding='utf-8', errors='ignore')):
            if line.startswith((' ', '\t', '}')) or line.lstrip().startswith('const '):
                continue
            m = DECL.match(line)
            if not m:
                continue
            st, _q, ty, star, nm, dims, _term = m.groups()
            if ty in SKIP_TY:
                continue
            out[nm].append((rel, i + 1, ty, star, dims, bool(st)))
    return out


def check_symmetry():
    s = io.open(CPP, encoding='utf-8').read()
    # Plain and array fields (any number of dimensions), plus the `void (*name)(void);` function-pointer form.
    decl = set(re.findall(r'^\s+(?:[A-Za-z_][\w:<>,\s\*]*?)\b(\w+_copy)\s*(?:\[[^\]]*\])*\s*;', s, re.M))
    decl |= set(re.findall(r'^\s+[A-Za-z_][\w:<>,\s]*\(\s*\*\s*(\w+_copy)\s*\)\s*\(', s, re.M))
    saved, loaded = collections.Counter(), collections.Counter()
    for pat, tgt in ((r'info->(\w+_copy)\s*(?:\[[^\]]*\])?\s*=', saved),
                     (r'memcpy\(\s*&?info->(\w+_copy)', saved),
                     (r'=\s*info->(\w+_copy)\s*(?:\[[^\]]*\])?\s*;', loaded),
                     (r'memcpy\([^,]+,\s*&?info->(\w+_copy)', loaded)):
        for n in re.findall(pat, s):
            tgt[n] += 1
    bad = []
    for f in sorted(decl | set(saved) | set(loaded)):
        if f not in decl:
            bad.append(('used but not declared', f))
        elif not saved[f] and not loaded[f]:
            bad.append(('declared but never used', f))
        elif not saved[f]:
            bad.append(('LOADED but never SAVED', f))
        elif not loaded[f]:
            bad.append(('SAVED but never LOADED', f))
    print('[symmetry] %d fields declared, %d problems' % (len(decl), len(bad)))
    for why, f in bad:
        print('    %-24s %s' % (why, f))
    return len(bad)


# Mismatches that were each checked by hand and are safe. Listed rather than silenced so a NEW mismatch
# stands out instead of drowning in known noise. Re-verify if any of these declarations ever change.
TYPE_OK = {
    # Signedness only. Same width, and the value is copied out and back verbatim, so the round trip is
    # bit-exact regardless of how either side reads it.
    'gGameOverTimer': 'uint16_t vs s16 -- same width, round trip is bit-exact',
    'sPrevFrameCs1100': 'uint32_t vs s32 -- same width',
    'sBossGanonSeed1': 'uint32_t vs s32 -- same width (RNG seed, bits are all that matter)',
    'sBossGanonSeed2': 'uint32_t vs s32 -- same width',
    'sBossGanonSeed3': 'uint32_t vs s32 -- same width',
    'D_80B5A4BC': 'int32_t vs u32 -- same width',
    # UNK_TYPE is the decomp's placeholder for an unidentified 4-byte type.
    'D_80880F30': 'UNK_TYPE is a 4-byte decomp placeholder',
    'D_80881014': 'UNK_TYPE is a 4-byte decomp placeholder',
    # Struct stand-in. SAFE ONLY BECAUSE the struct is two u8 fields = exactly 2 bytes with no padding and
    # no pointers, so u8[4][5][2] == Struct_8016E320[4][5] == 40 bytes on every target. This is the pattern
    # that crashed on sSoundRequests (four 8-byte pointers behind a `// size = 0x18` N64 comment) -- do not
    # copy it for any struct that is not verifiably pointer-free and size-exact.
    'D_8016E320': 'Struct_8016E320 is 2x u8 = 2 bytes exactly, pointer-free; u8[4][5][2] is size-exact',
    # Definition is `u8 D_80133410[] = { 0, 1, 2, 3 }` -- four elements, so u8[4] is right.
    'D_80133410': 'unsized definition has 4 initialisers; u8[4] matches',
}


def check_types(decls):
    inc = io.open(INC, encoding='utf-8').read()
    bad = 0
    n = 0
    known = 0
    for m in re.finditer(r'^extern\s+"C"\s+((?:volatile\s+|unsigned\s+|struct\s+)*[A-Za-z_]\w*)'
                         r'\s*(\**)\s*([A-Za-z_]\w*)\s*((?:\[[^\]]*\])*)\s*;', inc, re.M):
        ty, star, nm, dims = m.groups()
        n += 1
        # Bind the way the linker does: an extern resolves to the one definition with external linkage.
        cands = [d for d in decls.get(nm, []) if not d[5]] or decls.get(nm, [])
        if len(cands) != 1:
            continue  # declared in a header, or ambiguous -- not decidable from source alone
        f, ln, dty, dstar, ddims, _ = cands[0]
        if bool(star) and bool(dstar):
            continue  # void* stand-in for an object pointer: documented, same representation
        if norm(ty) != norm(dty) or bool(star) != bool(dstar) or dims.replace(' ', '') != ddims.replace(' ', ''):
            if nm in TYPE_OK:
                known += 1
                continue
            print('    %-30s extern=%-16s actual=%-16s %s:%d'
                  % (nm, ty + star + dims, dty + dstar + ddims, f, ln))
            bad += 1
    print('[types] %d externs checked, %d new mismatches (%d known-safe, see TYPE_OK)' % (n, bad, known))
    return bad


# Calls that hand back a handle into a pool the snapshot restores. A global assigned from one of these must be
# captured alongside the pool, or a restore desynchronises the two.
HANDLE_SOURCES = ('Quake_Add', 'LightContext_InsertLight', 'Play_CreateSubCamera', 'OnePointCutscene_Init',
                  'Effect_Add', 'Camera_Create')


def check_handles(decls):
    """Globals holding a handle into a restored pool, not themselves captured."""
    cpp = io.open(CPP, encoding='utf-8').read()
    inc = io.open(INC, encoding='utf-8').read()
    captured = (set(re.findall(r'\b(\w+)_copy\b', cpp))
                | set(re.findall(r'extern "C"[^;]*?\b(\w+)\s*(?:\[|;)', inc)))
    names = {nm for nm, ds in decls.items()}
    pat = re.compile(r'^\s*([A-Za-z_]\w*)\s*=\s*(' + '|'.join(HANDLE_SOURCES) + r')\w*\s*\(')
    bad = []
    for f in glob.glob(os.path.join(SRC, '**/*.c'), recursive=True):
        rel = os.path.relpath(f, ROOT).replace(BS, '/')
        for i, line in enumerate(io.open(f, encoding='utf-8', errors='ignore')):
            m = pat.match(line)
            if m and m.group(1) in names and m.group(1) not in captured:
                bad.append((rel, i + 1, m.group(1), m.group(2)))
    print('[handles] %d global(s) hold an uncaptured handle into a restored pool' % len(bad))
    for rel, ln, nm, src in bad:
        print('    %-30s:%-5d %-26s <- %s()' % (rel, ln, nm, src))
    return len(bad)


def check_coverage(decls):
    cpp = io.open(CPP, encoding='utf-8').read()
    inc = io.open(INC, encoding='utf-8').read()
    captured = (set(re.findall(r'\b(\w+)_copy\b', cpp))
                | set(re.findall(r'extern "C"[^;]*?\b(\w+)\s*(?:\[|;)', inc)))
    body = {}
    for f in glob.glob(os.path.join(SRC, '**/*.c'), recursive=True):
        rel = os.path.relpath(f, ROOT).replace(BS, '/')
        body[rel] = io.open(f, encoding='utf-8', errors='ignore').read().split('\n')
    gap = collections.Counter()
    total = 0
    for nm, ds in decls.items():
        if nm in captured:
            continue
        pat = re.compile(r'(?<![\w>.])' + re.escape(nm) +
                         r'\s*(?:\[[^\]]*\])?\s*(?:=[^=]|\+\+|--|\+=|-=|\*=|/=|\|=|&=|\^=|<<=|>>=)')
        for (f, ln, _ty, _star, _dims, _st) in ds:
            lines = body[f]
            if not any(pat.search(l) for j, l in enumerate(lines) if j != ln - 1):
                continue  # never written at runtime: const in practice, cannot drift
            grp = 'overlays' if '/overlays/' in f else ('code' if '/code/' in f else 'other')
            gap[grp] += 1
            total += 1
    print('[coverage] %d captured names; %d runtime-written file-scope vars still uncaptured'
          % (len(captured), total))
    for g, c in gap.most_common():
        print('    %-10s %d' % (g, c))
    return 0  # informational only


if __name__ == '__main__':
    d = decomp_decls()
    rc = check_symmetry()
    print()
    rc += check_types(d)
    print()
    rc += check_handles(d)
    print()
    check_coverage(d)
    sys.exit(1 if rc else 0)
