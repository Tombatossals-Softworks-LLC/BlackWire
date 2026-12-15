#!/usr/bin/env python3
# =============================================================================
# bwmission - BLACK WIRE mission compiler (host-side reference tool).
#
# Parses a .mission script + its .map grid, validates them, resolves names to
# ids, and emits a big-endian BWAD container holding the gameplay tables (HDR,
# PAL, MAP[RLE], ROOM, ACTR, ROUT, EVID, OBJV, EVNT).  Tile graphics, the MOD,
# and the SFX bank are produced by the art/audio pipeline and merged into the
# same BWAD at packaging time; this tool owns the logic data.
#
# Layouts match docs/FILE_FORMATS.md and include/blackwire.h exactly.
#
#   python3 tools/bwmission.py data/missions/*.mission --maps data/maps --out build
#   python3 tools/bwmission.py file.mission --maps DIR --out DIR --validate
# =============================================================================
import sys, os, struct, glob
from collections import deque

# ---- enums / flags (must match include/blackwire.h) -------------------------
ACTOR = {'rookie':1, 'guard':2, 'civilian':3, 'suspect':4, 'corrupt_cop':5, 'witness':6}
STATE = {'IDLE':0,'PATROL':1,'SEARCHING':2,'ALERT':3,'CHASING':4,'FLEEING':5,
         'INTERROGATING':6,'HIDDEN':7,'ARRESTED':8,'DEAD':9}
DIRS  = {'N':0,'NE':1,'E':2,'SE':3,'S':4,'SW':5,'W':6,'NW':7}
ARC   = {'NONE':0,'NARROW':1,'WIDE':2,'FULL':3}
EVTYPE = {'PHOTO':0,'AUDIO':1,'DOCUMENT':2,'BUG_RECORDING':3,'WITNESS':4,
          'SERIAL_NUMBER':5,'PHONE_NUMBER':6,'CASH_LEDGER':7,'WEAPON':8,'REEL':9}
OBJTYPE = {'PLANT_BUG':0,'PHOTO':1,'EXTRACT':2,'INTERROGATE':3,'ARREST':4,
           'COLLECT':5,'AVOID_ALARM':6,'RECORD':7}
ETAG  = {'KEY':0x01,'CORRUPTION':0x02,'FINANCIAL':0x04,'VIOLENT':0x08,'HEARSAY':0x10,
         'UNWARRANTED':0x80}
RF    = {'LIT':0x01,'RESTRICTED':0x02,'HAS_PHONE':0x04,'OFFICE':0x08}
TF_SOLID,TF_DOOR,TF_COVER,TF_INTERACT,TF_EVIDENCE,TF_SENSOR,TF_EXIT,TF_SHADOW = \
    0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80
WKIND = {'BUG':0,'BODY':1,'TAP':2}
TRG = {'AT_TIME':0,'ON_ALARM':1,'ON_FLAG':2,'ON_OBJECTIVE':3}
ACT = {'NONE':0,'SPAWN_ACTOR':1,'CORRUPT_ARRIVE':2,'UNLOCK_EVIDENCE':3,
       'RADIO_LINE':4,'RAISE_ALARM':5,'SET_FLAG':6,'SWEEP':7}
ID_NONE = 255
MAX = dict(actors=24, rooms=32, evidence=32, routes=16, waypoints=16,
           objectives=8, events=32, channels=4, wire_lines=24, wire_text=44,
           doors=16)

# glyph -> (tile index, flags); tile indices per docs/04_ASSETS.md
GLYPH = {
    '#': (1, TF_SOLID), '.': (4, 0), '=': (21, TF_SHADOW), '+': (25, TF_DOOR),
    'o': (33, TF_COVER), 'F': (42, TF_COVER), 'L': (43, 0),
    'E': (49, TF_EVIDENCE | TF_INTERACT),
    'I': (49, TF_INTERACT), 'C': (57, TF_SENSOR), 'X': (61, TF_EXIT),
}

# In-game palette (mirrors src/renderer.c s_palette_ingame).
# Slot 14 is the WARM SKIN HIGHLIGHT (0x0fa7), not the old 0x0556 - that was
# one green step from slot 4's 0x0566 and bought nothing, while the portrait
# ramp had no warm highlight to land on.  This table is shipped in every BWAD
# and parse_pal() installs it at mission load, so it MUST match
# s_palette_ingame in src/renderer.c or the renderer's palette is overwritten.
PALETTE = [0x0000, 0x0112, 0x0124, 0x0246, 0x0579, 0x0abc, 0x0143, 0x03a9,
    0x07fc, 0x0a54, 0x0fd6, 0x0a23, 0x0f54, 0x0522, 0x0fa7, 0x0eff]


class MissionError(Exception):
    pass


# ---- map parsing ------------------------------------------------------------
def load_map(path):
    w = h = None
    grid = []
    in_grid = False
    with open(path) as f:
        for raw in f:
            line = raw.rstrip('\n')
            s = line.strip()
            if s.startswith(';') or s == '':
                if not in_grid:
                    continue
            if in_grid:
                if s == 'END':
                    break
                grid.append(line)
                continue
            if s.startswith('WIDTH'):
                w = int(s.split()[1])
            elif s.startswith('HEIGHT'):
                h = int(s.split()[1])
            elif s == 'GRID':
                in_grid = True
    if w is None or h is None:
        raise MissionError(f"{path}: missing WIDTH/HEIGHT")
    if len(grid) != h:
        raise MissionError(f"{path}: grid has {len(grid)} rows, expected {h}")
    for r, row in enumerate(grid):
        if len(row) != w:
            raise MissionError(f"{path}: row {r} is {len(row)} wide, expected {w}")
    return w, h, grid


# ---- mission parsing --------------------------------------------------------
def strip_comment(line):
    out, q = [], False
    for ch in line:
        if ch == '"':
            q = not q
        if ch == '#' and not q:
            break
        out.append(ch)
    return ''.join(out)


def quoted(s):
    a = s.find('"')
    b = s.rfind('"')
    return s[a + 1:b] if a != -1 and b > a else None


BLOCKS = {'ROOMS', 'ACTORS', 'ROUTES', 'OBJECTIVES', 'FAIL_CONDITIONS',
          'EVIDENCE', 'EVENTS', 'DIALOGUE', 'TUNING', 'CHANNELS', 'WIRE',
          'DOORS'}


def load_mission(path):
    m = dict(header={}, rooms=[], actors=[], routes=[], objectives=[],
             fails=[], evidence=[], events=[], dialogue={}, tuning={},
             channels=[], wire=[], doors=[])
    section = 'HEADER'
    pending = None  # accumulates multi-line EVIDENCE items

    def flush_evidence():
        nonlocal pending
        if pending is not None:
            m['evidence'].append(parse_evidence(pending))
            pending = None

    with open(path) as f:
        for raw in f:
            line = strip_comment(raw).rstrip()
            s = line.strip()
            if s == '':
                continue
            head = s.split(':', 1)[0].strip()
            if s == 'END':
                flush_evidence()
                break
            if head in BLOCKS and (s.endswith(':') or s.split(':', 1)[1].strip() == ''):
                flush_evidence()
                section = head
                continue

            if section == 'HEADER':
                if ':' in s:
                    k, v = s.split(':', 1)
                    m['header'][k.strip()] = v.strip()
            elif section == 'ROOMS':
                m['rooms'].append(parse_room(s))
            elif section == 'ACTORS':
                m['actors'].append(parse_actor(s))
            elif section == 'ROUTES':
                m['routes'].append(parse_route(s))
            elif section == 'OBJECTIVES':
                m['objectives'].append(parse_objective(s))
            elif section == 'FAIL_CONDITIONS':
                m['fails'].append(s.lstrip('- ').strip())
            elif section == 'EVIDENCE':
                if s.startswith('-'):
                    flush_evidence()
                    pending = s[1:].strip()
                elif pending is not None:
                    pending += ' ' + s
            elif section == 'EVENTS':
                m['events'].append(parse_event(s))
            elif section == 'CHANNELS':
                m['channels'].append(parse_channel(s))
            elif section == 'WIRE':
                m['wire'].append(parse_wire_line(s))
            elif section == 'DOORS':
                m['doors'].append(parse_door(s))
            elif section == 'DIALOGUE':
                if ':' in s:
                    k, v = s.split(':', 1)
                    m['dialogue'][k.strip()] = quoted(v) or v.strip()
            elif section == 'TUNING':
                if ':' in s:
                    k, v = s.split(':', 1)
                    m['tuning'][k.strip()] = v.strip()
    return m


def parse_room(s):
    # name: rect X Y W H flags A B C
    name, rest = s.split(':', 1)
    t = rest.split()
    i = t.index('rect')
    x, y, w, h = (int(t[i + 1]), int(t[i + 2]), int(t[i + 3]), int(t[i + 4]))
    flags = 0
    if 'flags' in t:
        for f in t[t.index('flags') + 1:]:
            flags |= RF.get(f, 0)
    return dict(name=name.strip(), x=x, y=y, w=w, h=h, flags=flags)


def parse_actor(s):
    t = s.lstrip('- ').split()
    a = dict(name=t[0], at=None, dir=DIRS['S'], route=None, state=STATE['IDLE'],
             vision=5, arc=ARC['WIDE'], hearing=3, escort=0)
    i = 1
    while i < len(t):
        k = t[i]
        if k == 'escort':
            a['escort'] = 1; i += 1          # the informant to rescue (doc 05 M07)
        elif k == 'at':
            x, y = t[i + 1].split(','); a['at'] = (int(x), int(y)); i += 2
        elif k == 'dir':
            a['dir'] = DIRS.get(t[i + 1], 4); i += 2
        elif k == 'route':
            a['route'] = t[i + 1]; i += 2
        elif k == 'state':
            a['state'] = STATE.get(t[i + 1], 0); i += 2
        elif k == 'vision':
            a['vision'] = int(t[i + 1]); i += 2
        elif k == 'arc':
            a['arc'] = ARC.get(t[i + 1], 2); i += 2
        elif k == 'hearing':
            a['hearing'] = int(t[i + 1]); i += 2
        else:
            i += 1
    return a


def parse_route(s):
    name, rest = s.split(':', 1)
    t = rest.split()
    loopmode = {'pingpong': 0, 'loop': 1, 'once': 2}.get(t[0], 1)
    pts = [tuple(int(n) for n in tok.split(',')) for tok in t[1:] if ',' in tok]
    return dict(name=name.strip(), loop=loopmode, pts=pts)


def parse_objective(s):
    parts = s.split('"')
    if len(parts) not in (1, 3):
        raise MissionError(f"invalid objective caption: {s}")
    label = parts[1] if len(parts) == 3 else ''
    t = parts[0].lstrip('- ').split()
    if 'hidden' in t:      flags = 0x02   # OF_HIDDEN: real, but off the checklist
    elif 'optional' in t:  flags = 0x04
    else:                  flags = 0x01   # OF_REQUIRED (default)
    return dict(type=t[0], target=t[1] if len(t) > 1 else '', flags=flags, label=label)


def parse_evidence(s):
    t = s.split()
    e = dict(name=t[0], type='DOCUMENT', room='', at=None,
             legal=100, reliability=150, risk=50, tags=0, locked=0)
    i = 1
    while i < len(t):
        k = t[i]
        if k == 'type':
            e['type'] = t[i + 1]; i += 2
        elif k == 'room':
            e['room'] = t[i + 1]; i += 2
        elif k == 'at':
            x, y = t[i + 1].split(','); e['at'] = (int(x), int(y)); i += 2
        elif k in ('legal', 'reliability', 'risk'):
            e[k] = int(t[i + 1]); i += 2
        elif k == 'tags':
            i += 1
            while i < len(t) and t[i] in ETAG:
                e['tags'] |= ETAG[t[i]]; i += 1
        elif k == 'locked':
            e['locked'] = 1; i += 1
        else:
            i += 1
    return e


def parse_channel(s):
    # "- ch_office BUG  room room_office  [live]"
    # "- ch_deacon BODY actor deacon      [live]"   (body wire rides an actor)
    t = s.lstrip('- ').split()
    c = dict(name=t[0], kind='BUG', room='', actor='', live=0)
    i = 1
    while i < len(t):
        if t[i] in WKIND:
            c['kind'] = t[i]; i += 1
        elif t[i] == 'room':
            c['room'] = t[i + 1]; i += 2
        elif t[i] == 'actor':
            c['actor'] = t[i + 1]; i += 2
        elif t[i] == 'live':
            c['live'] = 1; i += 1
        else:
            i += 1
    return c


def parse_wire_line(s):
    # "- 500..540 ch quality 140 elem name text \"...\" [alt \"WORD\"]*"
    import re
    body = s.lstrip('- ').strip()
    t = body.split()
    ln = dict(t0=0, t1=0, chan='', quality=200, elem=None, text='', alts=[])
    a, _, b = t[0].partition('..')
    ln['t0'] = int(a.rstrip('s')); ln['t1'] = int(b.rstrip('s'))
    ln['chan'] = t[1]
    i = 2
    while i < len(t):
        if t[i] == 'quality':
            ln['quality'] = int(t[i + 1]); i += 2
        elif t[i] == 'elem':
            ln['elem'] = t[i + 1]; i += 2
        else:
            i += 1
    for key, val in re.findall(r'(text|alt)\s+"([^"]*)"', body):
        if key == 'text':
            ln['text'] = val
        else:
            ln['alts'].append(val)
    return ln


DOOR_STATE = {'open': 0, 'locked': 1, 'wedged': 2}


def parse_door(s):
    # "- X Y [open|locked|wedged]"  (default locked - an open door is a no-op)
    t = s.lstrip('- ').split()
    d = dict(x=int(t[0]), y=int(t[1]), state='locked')
    if len(t) > 2:
        d['state'] = t[2].lower()
    if d['state'] not in DOOR_STATE:
        raise MissionError(f"door ({d['x']},{d['y']}) has unknown state {d['state']!r}")
    return d


def parse_event(s):
    # "- <trigger>: <action...>"
    body = s.lstrip('- ').strip()
    cond, _, action = body.partition(':')
    cond, action = cond.strip(), action.strip()
    ev = dict(trigger=TRG['AT_TIME'], when=0, action=ACT['NONE'],
              arg_a=0, arg_b=0, radio=None, unlock=None, sweep_room=None)
    ct = cond.split()
    if ct[0] == 'at':
        ev['trigger'] = TRG['AT_TIME']; ev['when'] = int(ct[1].rstrip('s'))
    elif ct[0] == 'if' and ct[1] == 'alarm':
        ev['trigger'] = TRG['ON_ALARM']; ev['when'] = int(ct[-1])
    elif ct[0] == 'if' and ct[1] == 'objective':
        ev['trigger'] = TRG['ON_OBJECTIVE']; ev['when'] = OBJTYPE.get(ct[2], 0)
    at = action.split()
    if at and at[0] == 'radio':
        ev['action'] = ACT['RADIO_LINE']; ev['radio'] = quoted(action) or ''
    elif at and at[0] == 'corrupt_police_arrive':
        ev['action'] = ACT['CORRUPT_ARRIVE']
        if 'after' in at:
            ev['arg_a'] = min(255, int(at[at.index('after') + 1].rstrip('s')))
    elif at and at[0] == 'unlock':
        ev['action'] = ACT['UNLOCK_EVIDENCE']; ev['unlock'] = at[1]
    elif at and at[0] == 'raise':
        ev['action'] = ACT['RAISE_ALARM']; ev['arg_a'] = int(at[1])
    elif at and at[0] == 'sweep':
        # "sweep <room> <secs>": a bug-sweep of <room> lasting <secs>.
        ev['action'] = ACT['SWEEP']; ev['sweep_room'] = at[1]
        ev['arg_b'] = min(255, int(at[2])) if len(at) > 2 else 30
    return ev


# ---- assembly + validation --------------------------------------------------
def assemble(mission, mapdir):
    h = mission['header']
    mapname = h.get('MAP', '')
    w, mh, grid = load_map(os.path.join(mapdir, mapname + '.map'))

    # room id resolution
    rooms = mission['rooms']
    room_id = {r['name']: i for i, r in enumerate(rooms)}
    if len(rooms) > MAX['rooms']:
        raise MissionError("too many rooms")

    # build cells: (tile, flags, room, fog)
    cells = []
    for y in range(mh):
        for x in range(w):
            g = grid[y][x]
            tile, flags = GLYPH.get(g, (4, 0))
            rid = ID_NONE
            for i, r in enumerate(rooms):
                if r['x'] <= x < r['x'] + r['w'] and r['y'] <= y < r['y'] + r['h']:
                    rid = i; break
            cells.append((tile, flags, rid, 0))

    def solid(x, y):
        if not (0 <= x < w and 0 <= y < mh):
            return True
        return bool(cells[y * w + x][1] & TF_SOLID)

    # room adjacency from door tiles
    neigh = {i: set() for i in range(len(rooms))}
    for y in range(mh):
        for x in range(w):
            if cells[y * w + x][1] & TF_DOOR:
                ids = set()
                for (dx, dy) in ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = x + dx, y + dy
                    if 0 <= nx < w and 0 <= ny < mh:
                        rid = cells[ny * w + nx][2]
                        if rid != ID_NONE:
                            ids.add(rid)
                for a in ids:
                    for b in ids:
                        if a != b:
                            neigh[a].add(b)

    # validate routes walkable + connected
    rname = {r['name']: i for i, r in enumerate(mission['routes'])}
    for rt in mission['routes']:
        if len(rt['pts']) > MAX['waypoints']:
            raise MissionError(f"route {rt['name']} exceeds {MAX['waypoints']} waypoints")
        for (x, y) in rt['pts']:
            if solid(x, y):
                raise MissionError(f"route {rt['name']} waypoint ({x},{y}) is solid")
        for a, b in zip(rt['pts'], rt['pts'][1:]):
            if not bfs_connected(a, b, solid, w, mh):
                raise MissionError(f"route {rt['name']} segment {a}->{b} not walkable")

    # actor id resolution (declaration order)
    aname = {a['name']: i for i, a in enumerate(mission['actors'])}
    if len(mission['actors']) > MAX['actors']:
        raise MissionError("too many actors")

    # evidence id resolution
    ename = {e['name']: i for i, e in enumerate(mission['evidence'])}
    if len(mission['evidence']) > MAX['evidence']:
        raise MissionError("too many evidence records")

    anchors = set()
    for e in mission['evidence']:
        if e['at'] is None:
            continue
        x, y = e['at']
        if (solid(x, y) or grid[y][x] != 'E' or
                cells[y * w + x][2] != room_id.get(e['room'])):
            raise MissionError(f"{e['name']}: expected E in {e['room']} at {x},{y}")
        if (x, y) in anchors:
            raise MissionError(f"duplicate evidence anchor at {x},{y}")
        anchors.add((x, y))
    for door in mission['doors']:
        x, y = door['x'], door['y']
        if solid(x, y) or grid[y][x] != '+':
            raise MissionError(f"expected a door at {x},{y}")

    for key in ('INTEL_1', 'INTEL_2'):
        if len(h.get(key, '')) > 33 or not h.get(key, '').isascii():
            raise MissionError(f"{key} must fit 33 ASCII characters")
    for obj in mission['objectives']:
        if len(obj['label']) > 16 or not obj['label'].isascii():
            raise MissionError(f"objective must fit 16 ASCII characters: {obj['label']}")

    # objective/evidence/actor name resolution sanity
    for o in mission['objectives']:
        if o['type'] not in OBJTYPE:
            raise MissionError(f"unknown objective type {o['type']}")
    for ev in mission['events']:
        if ev['unlock'] and ev['unlock'] not in ename:
            raise MissionError(f"event unlocks unknown evidence {ev['unlock']}")
        if ev['sweep_room'] and ev['sweep_room'] not in room_id:
            raise MissionError(f"sweep event targets unknown room {ev['sweep_room']}")

    # --- wire console: channels, script, tape economy ---
    channels = mission['channels']
    wire = mission['wire']
    cname = {c['name']: i for i, c in enumerate(channels)}
    tape = int(h.get('TAPE_SECONDS', '0'))
    if len(channels) > MAX['channels']:
        raise MissionError(f"too many wire channels (max {MAX['channels']})")
    if len(wire) > MAX['wire_lines']:
        raise MissionError(f"too many wire lines (max {MAX['wire_lines']})")
    for c in channels:
        if c['kind'] in ('BUG', 'TAP') and c['room'] not in room_id:
            raise MissionError(f"channel {c['name']} anchors unknown room {c['room']}")
        if c['kind'] == 'BODY' and c.get('actor', '') not in aname:
            raise MissionError(f"body-wire channel {c['name']} rides unknown actor {c.get('actor','')!r}")
    if channels and tape <= 0:
        raise MissionError("wire channels declared but no TAPE_SECONDS")
    if wire and not channels:
        raise MissionError("WIRE lines declared but no CHANNELS")
    req_dur = 0
    for ln in wire:
        if ln['chan'] not in cname:
            raise MissionError(f"wire line references unknown channel {ln['chan']}")
        if ln['t1'] <= ln['t0']:
            raise MissionError(f"wire line at {ln['t0']}s ends before it starts")
        if ln['t1'] > int(h.get('TIME_LIMIT', '900')):
            raise MissionError(f"wire line at {ln['t0']}s runs past the mission clock")
        if len(ln['text']) > MAX['wire_text']:
            raise MissionError(f"wire text too long ({len(ln['text'])} > {MAX['wire_text']}): {ln['text']!r}")
        if ln['elem'] is not None:
            if ln['elem'] not in ename:
                raise MissionError(f"wire line proves unknown evidence {ln['elem']}")
            req_dur += ln['t1'] - ln['t0']
        if len(ln['alts']) > 2:
            raise MissionError(f"wire line at {ln['t0']}s has more than 2 alt candidates")
        for alt in ln['alts']:
            if len(alt) > 12:
                raise MissionError(f"alt candidate too long ({alt!r} > 12 chars)")
        if ln['alts'] and '~' not in ln['text']:
            raise MissionError(f"wire line at {ln['t0']}s has alts but no ~redacted~ span")
    for o in mission['objectives']:
        if o['type'] == 'RECORD':
            if o['target'] not in ename:
                raise MissionError(f"RECORD objective targets unknown evidence {o['target']}")
            if not any(ln['elem'] == o['target'] for ln in wire):
                raise MissionError(f"RECORD {o['target']} is not covered by any wire line - unwinnable")
    if channels and tape < req_dur:
        raise MissionError(f"tape too short: {tape}s of tape vs {req_dur}s of evidence speech")

    # --- doors: each must sit on a TF_DOOR tile so the map art matches ---
    doors = mission['doors']
    if len(doors) > MAX['doors']:
        raise MissionError(f"too many doors (max {MAX['doors']})")
    for dr in doors:
        x, y = dr['x'], dr['y']
        if not (0 <= x < w and 0 <= y < mh):
            raise MissionError(f"door ({x},{y}) is off the map")
        if not (cells[y * w + x][1] & TF_DOOR):
            raise MissionError(f"door ({x},{y}) is not on a TF_DOOR (+) tile")

    # --- winnability: the rookie can physically reach every required
    # objective anchor and the exit, and the clock is not impossibly tight. ---
    def actor_tile(prefix):
        for a in mission['actors']:
            if a['name'].startswith(prefix):
                if a['at']:
                    return tuple(a['at'])
                if a['route'] and a['route'] in rname:
                    pts = mission['routes'][rname[a['route']]]['pts']
                    if pts:
                        return tuple(pts[0])
        return None

    rk = actor_tile('rookie')
    if rk is None:
        raise MissionError("winnability: no rookie start placement")
    seen = {rk}
    q = deque([rk])
    while q:
        x, y = q.popleft()
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = x + dx, y + dy
            if not solid(nx, ny) and (nx, ny) not in seen:
                seen.add((nx, ny)); q.append((nx, ny))

    exit_tiles = [(x, y) for y in range(mh) for x in range(w)
                  if cells[y * w + x][1] & TF_EXIT]
    if not exit_tiles:
        raise MissionError("winnability: no exit (TF_EXIT) tile")
    if not any(t in seen for t in exit_tiles):
        raise MissionError("winnability: exit unreachable from rookie start")

    for o in mission['objectives']:
        if not (o['flags'] & 0x01):        # required objectives only
            continue
        if o['type'] == 'PLANT_BUG':
            rid = room_id.get(o['target'], ID_NONE)
            in_room = [(x, y) for y in range(mh) for x in range(w)
                       if cells[y * w + x][2] == rid and
                       not (cells[y * w + x][1] & TF_SOLID)]
            if not any(c in seen for c in in_room):
                raise MissionError(f"winnability: PLANT_BUG room {o['target']} unreachable")
        elif o['type'] == 'PHOTO':
            pt = actor_tile(o['target']) or actor_tile('suspect')
            if pt is not None and pt not in seen:
                raise MissionError("winnability: PHOTO subject unreachable")
        elif o['type'] == 'COLLECT':
            for e in mission['evidence']:
                if e['name'] == o['target'] and e['at'] and tuple(e['at']) not in seen:
                    raise MissionError(f"winnability: COLLECT {o['target']} unreachable")

    def manh(a, b):
        return abs(a[0] - b[0]) + abs(a[1] - b[1])
    office = next((r for r in rooms if r['flags'] & RF['OFFICE']), None)
    oc = (office['x'] + office['w'] // 2, office['y'] + office['h'] // 2) if office else rk
    path = manh(rk, oc) + manh(oc, exit_tiles[0])
    tlim = int(h.get('TIME_LIMIT', '900'))
    # The agent WALKS: actor_step_period() in src/actors.c holds him to one
    # tile per STEP_LOADED ticks worst case (wounded / hauling the box), at the
    # 25 Hz logic rate.  Budget the whole path at that worst-case pace and
    # still demand 3x headroom for hesitation, waiting and detours.
    WALK_TICKS_PER_TILE = 11               # STEP_LOADED, the slowest gait
    if tlim * 25 < path * WALK_TICKS_PER_TILE * 3:
        raise MissionError(f"winnability: time_limit {tlim}s too tight "
                           f"(path ~{path} tiles at {WALK_TICKS_PER_TILE} ticks/tile)")

    # --- pacing: the dead-air contract -------------------------------------
    # docs/02 section 2 states the rule plainly: never let BOTH streams - the
    # wire and the van radio - stay calm for more than twenty seconds, and
    # "the compiler warns on dead air > 30 s".  That check was specified and
    # never written, so every mission in the game drifted past it unnoticed:
    # M01 shipped 300 seconds of silence before its first beat and 940 seconds
    # of nothing after its last, on a 1620-second clock, with the correct play
    # during the gaps being to press nothing at all.  A design contract that
    # nobody enforces is a design suggestion.  This is the enforcement.
    #
    # It counts scheduled beats only: wire lines and `at Ns` events.  The
    # conditional events (`if alarm > 60`) are responses to the player, not
    # content the mission is guaranteed to deliver, so they cannot be used to
    # paper over a silent stretch.
    MAX_DEAD = 30                      # seconds of silence on BOTH streams
    MIN_TAIL_FRAC = 0.65               # the last beat must land this deep in
    beats = sorted(set([ln['t0'] for ln in wire] +
                       [ev['when'] for ev in mission['events']
                        if ev['trigger'] == TRG['AT_TIME']]))
    if not beats:
        raise MissionError("pacing: no timed beats at all - nothing is ever "
                           "scheduled to happen on either stream")
    if beats[0] > MAX_DEAD:
        raise MissionError(f"pacing: {beats[0]}s of silence before the first "
                           f"beat (max {MAX_DEAD}s)")
    for a, b in zip(beats, beats[1:]):
        if b - a > MAX_DEAD:
            raise MissionError(f"pacing: {b - a}s of dead air between {a}s "
                               f"and {b}s (max {MAX_DEAD}s)")
    if beats[-1] < tlim * MIN_TAIL_FRAC:
        raise MissionError(
            f"pacing: last beat at {beats[-1]}s leaves {tlim - beats[-1]}s of "
            f"empty clock - only {100 * beats[-1] // tlim}% of {tlim}s is "
            f"scripted, need {int(MIN_TAIL_FRAC * 100)}%")

    return dict(w=w, h=mh, cells=cells, rooms=rooms, room_id=room_id,
                neigh=neigh, actors=mission['actors'], aname=aname,
                routes=mission['routes'], rname=rname,
                evidence=mission['evidence'], ename=ename,
                objectives=mission['objectives'], events=mission['events'],
                channels=channels, cname=cname, wire=wire, tape=tape,
                doors=doors, header=h, reach=len(seen), path=path)


def bfs_connected(a, b, solid, w, h):
    seen = {a}
    q = deque([a])
    while q:
        x, y = q.popleft()
        if (x, y) == b:
            return True
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = x + dx, y + dy
            if not solid(nx, ny) and (nx, ny) not in seen:
                seen.add((nx, ny)); q.append((nx, ny))
    return False


# ---- BWAD emission ----------------------------------------------------------
def pad(b, n):
    return b[:n] + b'\x00' * (n - len(b))


def emit_map(d):
    body = bytes([d['w'], d['h']])
    raw = b''.join(struct.pack('>BBBB', *c) for c in d['cells'])
    # RLE: {count:1, cell:4}
    rle, i = bytearray(), 0
    cell_bytes = [raw[k:k + 4] for k in range(0, len(raw), 4)]
    while i < len(cell_bytes):
        j = i
        while j < len(cell_bytes) and j - i < 255 and cell_bytes[j] == cell_bytes[i]:
            j += 1
        rle.append(j - i); rle += cell_bytes[i]; i = j
    return body + bytes(rle), 1  # flags bit0 = RLE


def emit_rooms(d):
    out = bytearray([len(d['rooms']), 0])
    for i, r in enumerate(d['rooms']):
        ns = sorted(d['neigh'].get(i, set()))[:6]
        nb = ns + [ID_NONE] * (6 - len(ns))
        out += struct.pack('>BBBBBBBB6BBB', i, r['flags'], r['x'], r['y'],
                           r['w'], r['h'], 30, len(ns), *nb, 20, 0)
    return bytes(out), 0


def emit_actors(d):
    out = bytearray([len(d['actors']), 0])
    for i, a in enumerate(d['actors']):
        atype = next((v for k, v in ACTOR.items() if a['name'].startswith(k)), 2)
        if a['name'].startswith('rookie'):
            atype = ACTOR['rookie']
        route = d['rname'].get(a['route'], ID_NONE) if a['route'] else ID_NONE
        # Start position: explicit 'at', else the assigned route's first waypoint.
        if a['at']:
            tx, ty = a['at']
        elif route != ID_NONE and d['routes'][route]['pts']:
            tx, ty = d['routes'][route]['pts'][0]
        else:
            tx, ty = (1, 1)
        rid = ID_NONE
        for ri, r in enumerate(d['rooms']):
            if r['x'] <= tx < r['x'] + r['w'] and r['y'] <= ty < r['y'] + r['h']:
                rid = ri; break
        state = 1 if atype == ACTOR['guard'] else a['state']  # guards patrol
        rec = struct.pack('>BBBB', i, atype, state, a['dir'])           # id..dir
        rec += struct.pack('>BB', tx, ty)                               # tx,ty
        rec += struct.pack('>hh', 0, 0)                                 # ox,oy
        rec += struct.pack('>BBBB', rid, route, 0, 0)                   # room,route,wp,wait
        rec += struct.pack('>BB', 0, ID_NONE)                          # suspicion,alert
        rec += struct.pack('>h', 0)                                     # timer
        rec += struct.pack('>BBBB', a['vision'], a['arc'], a['hearing'], 1)  # vis,arc,hear,speed
        inv = 0x01 if a.get('escort') else 0        # ESCF_ESCORTEE (doc 05 M07)
        rec += struct.pack('>HH', 0, inv)                               # script,inv
        rec += struct.pack('>BBBB', tx, ty, 100, 0)                     # target,hp,anim
        rec += b'\x00' * 34                                             # reserved
        assert len(rec) == 64
        out += rec
    return bytes(out), 0


def emit_routes(d):
    out = bytearray([len(d['routes']), 0])
    for i, rt in enumerate(d['routes']):
        pts = rt['pts'][:MAX['waypoints']]
        rec = struct.pack('>BBBB', i, len(pts), rt['loop'], 0)
        for (x, y) in pts:
            rec += struct.pack('>BB', x, y)
        rec += b'\x00' * (2 * (MAX['waypoints'] - len(pts)))
        assert len(rec) == 36
        out += rec
    return bytes(out), 0


def emit_evidence(d):
    out = bytearray([len(d['evidence']), 0])
    for i, e in enumerate(d['evidence']):
        et = EVTYPE.get(e['type'], 2)
        room = d['room_id'].get(e['room'], ID_NONE)
        collected = 0  # hidden; engine flips locked items via events
        rec = struct.pack('>BBBB', i, et, 1, ID_NONE)            # id,type,mission,src_actor
        rec += struct.pack('>B', room)                           # source_room
        rec += struct.pack('>BBB', e['legal'], e['reliability'], e['risk'])
        tags = e['tags'] | (0x20 if e['locked'] else 0)          # ETAG_LOCKED
        rec += struct.pack('>H', tags)                           # tags
        rec += struct.pack('>BBBB', 1, collected, 0, 0)          # chain,collected,tick hi/lo
        # V16 uses three reserved bytes. Old records have a zero flag.
        rec += bytes((1, *e['at'])) if e['at'] is not None else bytes(3)
        rec += bytes(15)
        assert len(rec) == 32
        out += rec
    return bytes(out), 0


def emit_objectives(d):
    out = bytearray([len(d['objectives']), 0])
    for o in d['objectives']:
        ot = OBJTYPE[o['type']]
        tgt = o['target']
        if ot == OBJTYPE['PLANT_BUG'] or ot == OBJTYPE['AVOID_ALARM']:
            param = d['room_id'].get(tgt, ID_NONE)
        elif ot == OBJTYPE['COLLECT'] or ot == OBJTYPE['RECORD']:
            param = d['ename'].get(tgt, ID_NONE)
        else:
            param = d['aname'].get(tgt, ID_NONE)
        out += struct.pack('>BBBBB3x', ot, param & 0xFF, 0, o['flags'], 0)
    return bytes(out), 0


def emit_events(d):
    radios = []
    out = bytearray([len(d['events']), 0])
    for ev in d['events']:
        arg_a = ev['arg_a']
        if ev['action'] == ACT['RADIO_LINE']:
            arg_a = len(radios); radios.append(ev['radio'] or '')
        elif ev['action'] == ACT['UNLOCK_EVIDENCE']:
            arg_a = d['ename'].get(ev['unlock'], ID_NONE)
        elif ev['action'] == ACT['SWEEP']:
            arg_a = d['room_id'].get(ev['sweep_room'], ID_NONE)
        out += struct.pack('>HBBBBBB', ev['when'] & 0xFFFF, ev['trigger'],
                           0, ev['action'], arg_a & 0xFF, ev['arg_b'] & 0xFF, 0)
    return bytes(out), 0, radios


def emit_dlg(radios):
    # Radio/dialogue strings referenced by event arg_a: count, pad, then each
    # {len:1, chars:len} (no NUL).  Loaded into the engine's string pool.
    out = bytearray([len(radios) & 0xFF, 0])
    for s in radios:
        b = s.encode('ascii', 'replace')
        if len(b) > 63:
            raise MissionError(f"radio line exceeds 63 characters: {s}")
        out += bytes([len(b)]) + b
    return bytes(out), 0


def emit_wire(d):
    # Matches src/wire.c wire_load: chan_count, line_count, tape_seconds, then
    # 16-byte channels and variable-length lines (docs/FILE_FORMATS.md).
    out = bytearray([len(d['channels']), len(d['wire'])])
    out += struct.pack('>H', d['tape'])
    for i, c in enumerate(d['channels']):
        # The anchor byte is a room id for a bug/tap, an actor id for a body
        # wire - wire.c reads it by kind (WK_BODY).
        if c['kind'] == 'BODY':
            anchor = d['aname'].get(c.get('actor', ''), ID_NONE)
        else:
            anchor = d['room_id'].get(c['room'], ID_NONE)
        out += struct.pack('>BBBB', i, WKIND[c['kind']], anchor,
                           1 if c['live'] else 0)
        out += pad(c['name'].encode('ascii', 'replace'), 12)
    for ln in d['wire']:
        txt = ln['text'].encode('ascii', 'replace')[:MAX['wire_text']]
        out += struct.pack('>HHBBBBB', ln['t0'], ln['t1'],
                           d['cname'][ln['chan']], ln['quality'] & 0xFF,
                           d['ename'].get(ln['elem'], ID_NONE)
                           if ln['elem'] else ID_NONE,
                           0, len(txt))
        out += txt
        out += bytes([len(ln['alts'])])          # Bench decoy candidates
        for alt in ln['alts']:
            ab = alt.encode('ascii', 'replace')[:12]
            out += bytes([len(ab)]) + ab
    return bytes(out), 0


def emit_doors(d):
    # Matches src/door.c door_load: count, pad, then {tx,ty,state} triples.
    out = bytearray([len(d['doors']), 0])
    for dr in d['doors']:
        out += struct.pack('>BBB', dr['x'], dr['y'], DOOR_STATE[dr['state']])
    return bytes(out), 0


def emit_header(d, counts):
    h = d['header']
    out = pad(h.get('MISSION_ID', '').encode(), 16)
    out += pad(h.get('TITLE', '').encode(), 24)
    out += pad(h.get('MAP', '').encode(), 16)
    out += struct.pack('>H', int(h.get('TIME_LIMIT', '900')))
    out += struct.pack('>H', int(h.get('SEED', '0'), 0) & 0xFFFF)
    out += struct.pack('>BB', 0, 0)  # tileset_id, mod_id (assigned by art tool)
    out += struct.pack('>BBBBBB', counts['actors'], counts['objectives'],
                       counts['events'], counts['evidence'], counts['routes'],
                       counts['rooms'])
    out += struct.pack('>H', int(h.get('WARRANT_SECONDS', '0')))  # legality window
    out += b'\x00' * 2
    assert len(out) == 72
    return out


def emit_palette():
    out = bytearray([len(PALETTE), 0])
    for c in PALETTE:
        out += struct.pack('>H', c)
    return bytes(out), 0


def build_bwad(d, tiles_body=None, sfx_body=None, mod_body=None,
               sprites_body=None, portraits_body=None):
    entries = []  # (tag, bytes, flags)
    counts = dict(actors=len(d['actors']), objectives=len(d['objectives']),
                  events=len(d['events']), evidence=len(d['evidence']),
                  routes=len(d['routes']), rooms=len(d['rooms']))
    entries.append(('HDR ', emit_header(d, counts), 0))
    pal, pf = emit_palette();            entries.append(('PAL ', pal, pf))
    if tiles_body:                       # planar tile graphics (chip on Amiga)
        entries.append(('TILE', tiles_body, 0))
    if sprites_body:                     # actor BOB sprite bank (chip on Amiga)
        entries.append(('SPGR', sprites_body, 0))
    if portraits_body:                   # rookie portrait bank (chunky, CPU)
        entries.append(('PORT', portraits_body, 0))
    if mod_body:                         # ProTracker module (chip on Amiga)
        entries.append(('MOD ', mod_body, 0))
    if sfx_body:                         # 8-bit SFX sample bank (chip on Amiga)
        entries.append(('SFX ', sfx_body, 0))
    mp, mf = emit_map(d);                entries.append(('MAP ', mp, mf))
    rm, rf = emit_rooms(d);              entries.append(('ROOM', rm, rf))
    ac, af = emit_actors(d);             entries.append(('ACTR', ac, af))
    ro, rof = emit_routes(d);            entries.append(('ROUT', ro, rof))
    ev, evf = emit_evidence(d);          entries.append(('EVID', ev, evf))
    ob, obf = emit_objectives(d);        entries.append(('OBJV', ob, obf))
    note = b''.join(d['header'].get(k, '').encode('ascii').ljust(34, b'\0')
                    for k in ('INTEL_1', 'INTEL_2'))
    note += b''.join(o['label'].encode('ascii').ljust(17, b'\0')
                     for o in d['objectives'])
    entries.append(('NOTE', note, 0))
    en, enf, radios = emit_events(d);    entries.append(('EVNT', en, enf))
    if d['channels']:                    # wire console: channels + script + tape
        wi, wif = emit_wire(d);          entries.append(('WIRE', wi, wif))
    if d['doors']:                       # locked/wedged door state table
        dr, drf = emit_doors(d);         entries.append(('DOOR', dr, drf))
    dl, dlf = emit_dlg(radios);          entries.append(('DLG ', dl, dlf))

    # directory
    head = b'BWAD' + struct.pack('>HH', 1, len(entries))
    dirsize = len(entries) * 16
    offset = len(head) + dirsize
    directory, payload = bytearray(), bytearray()
    for tag, body, flags in entries:
        directory += tag.encode('ascii')
        directory += struct.pack('>II', offset, len(body))
        directory += struct.pack('>B3x', flags)
        payload += body
        offset += len(body)
    return bytes(head + directory + payload), radios


# ---- driver -----------------------------------------------------------------
def main(argv):
    files, mapdir, outdir, validate = [], 'data/maps', 'build', False
    tilespath, sfxpath, modpath, spritespath = None, None, None, None
    portraitspath = None
    tileset_paths = {}          # TILESET name -> .bwtiles path (per-mission art)
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == '--maps':
            mapdir = argv[i + 1]; i += 2
        elif a == '--out':
            outdir = argv[i + 1]; i += 2
        elif a == '--tiles':
            tilespath = argv[i + 1]; i += 2
        elif a == '--tileset':
            name, _, tpath = argv[i + 1].partition('=')
            tileset_paths[name] = tpath; i += 2
        elif a == '--sprites':
            spritespath = argv[i + 1]; i += 2
        elif a == '--portraits':
            portraitspath = argv[i + 1]; i += 2
        elif a == '--sfx':
            sfxpath = argv[i + 1]; i += 2
        elif a == '--mod':
            modpath = argv[i + 1]; i += 2
        elif a == '--validate':
            validate = True; i += 1
        else:
            files.append(a); i += 1
    if not files:
        print("usage: bwmission FILE.mission [...] --maps DIR --out DIR "
              "[--tiles FILE.bwtiles] [--tileset NAME=FILE ...] "
              "[--sprites FILE.bwsprites] "
              "[--sfx FILE.bank] [--mod FILE.mod] [--validate]")
        return 2

    def read_opt(path, what):
        if not path:
            return None
        try:
            with open(path, 'rb') as f:
                return f.read()
        except OSError as e:
            print(f"warning: {what} '{path}' unreadable ({e}); building without it")
            return None

    tiles_body = read_opt(tilespath, 'tiles')
    tileset_bodies = {n: read_opt(p, f'tileset {n}')
                      for n, p in tileset_paths.items()}
    sprites_body = read_opt(spritespath, 'sprites')
    portraits_body = read_opt(portraitspath, 'portraits')
    sfx_body = read_opt(sfxpath, 'sfx')
    mod_body = read_opt(modpath, 'mod')

    os.makedirs(outdir, exist_ok=True)
    rc = 0
    for mf in files:
        for path in (glob.glob(mf) or [mf]):
            try:
                mission = load_mission(path)
                d = assemble(mission, mapdir)
                # per-mission tile art: the header's TILESET picks a named
                # bank when one was provided; otherwise the default --tiles.
                tsname = d['header'].get('TILESET', '')
                tbody = tileset_bodies.get(tsname, tiles_body) or tiles_body
                blob, radios = build_bwad(d, tbody, sfx_body, mod_body,
                                          sprites_body, portraits_body)
                name = os.path.splitext(os.path.basename(path))[0]
                out = os.path.join(outdir, name + '.bwad')
                if not validate:
                    with open(out, 'wb') as f:
                        f.write(blob)
                # Pressure: how much clock is left once the night's script has
                # actually run and the agent has walked out.
                #
                # This used to be tlim / (path * 12s) - twelve seconds of "real
                # op time" per tile.  The agent walks a tile in 0.44s at his
                # slowest gait, so that figure was never about walking: it was
                # a fudge absorbing all the time players spent WAITING for a
                # wire schedule that finished at 25-40% of the clock.  Once the
                # pacing gate above forced the script to fill its own night,
                # the fudge became meaningless and flagged every mission TIGHT.
                #
                # The honest model is what the player is actually up against:
                # the last scheduled beat, plus the walk out, doubled for
                # detours and evasion.  x1.0 means "no slack at all".
                tlim = int(d['header'].get('TIME_LIMIT', '900'))
                walk_s = max(d['path'], 1) * 11.0 / 25.0     # STEP_LOADED gait
                last_beat = max([ln['t0'] for ln in d['wire']] +
                                [ev['when'] for ev in d['events']
                                 if ev['trigger'] == TRG['AT_TIME']] + [0])
                press = tlim / max(last_beat + walk_s * 2.0, 1.0)
                tag = "  [TIGHT!]" if press < 1.05 else \
                      "  [LOOSE!]" if press > 1.75 else ""
                print(f"OK  {os.path.basename(path):24s} {len(blob):6d}B  "
                      f"WINNABLE(reach {d['reach']}, path~{d['path']})  "
                      f"{len(d['actors'])}a {len(d['rooms'])}r {len(d['routes'])}rt "
                      f"{len(d['evidence'])}ev {len(d['objectives'])}obj "
                      f"{len(d['channels'])}ch/{d['tape']}s "
                      f"press x{press:.1f}{tag}"
                      + ("" if validate else f"  -> {out}"))
                if radios:
                    print(f"    radio lines: {len(radios)}")
            except (MissionError, FileNotFoundError, OSError) as e:
                print(f"ERR {path}: {e}")
                rc = 1
    return rc


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
