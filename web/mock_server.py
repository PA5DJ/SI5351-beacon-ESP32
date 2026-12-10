"""Mock of the SI5351 Beacon ESP32 web API, to work on web/index.html without hardware.

    python mock_server.py [port] [--at HH:MM:SS]     then open http://localhost:8351

--at starts the simulated UTC clock at that time of day (for repeatable screenshots).

Serves index.html and simulates /api/state, /api/live and the commands the page uses
(sequences on the PC clock, CW keying, WSPR slots, filter outputs). Standard library only.
"""
import json
import os
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs

HERE = os.path.dirname(os.path.abspath(__file__))
START = time.time()
CLOCK0 = START          # simulated UTC at START (see --at)


def now_t():
    return CLOCK0 + (time.time() - START)


def step(on, mode, freq_hz, filt, minutes=1, every=1, spread=0, text=""):
    return {"on": on, "mode": mode, "freq": str(int(round(freq_hz * 100))), "filter": filt, "min": minutes,
            "every": every, "spread": spread, "text": text}


def beacon(en, freq_hz, text, steps):
    return {"en": en, "mode": 0, "freq": str(int(freq_hz * 100)), "shift": -25000, "drive": 3, "wpm": 12, "carrier": 5,
            "pause": 3, "text": text, "steps": steps, "plan": {"st": 1, "pllB": 0, "a": "0", "b": "0"}, "cycle": 0, "mis": -1}


S = {
    "fw": "1.2.1", "variant": "ESP32", "textMax": 200, "nstep": 16, "nfilt": 16, "stepText": 64,
    "ref": {"xtal": 25000000, "load": 2, "corr": 127845, "pllMult": 36, "pllA": "90011506032"},
    "unsaved": 0,
    "b": [
        beacon(1, 14097100, "VVV DE PA5DJ JO22LO", [
            step(1, 1, 7040100, 1),
            step(1, 1, 10140200, 2),
            step(1, 1, 14097100, 3),
            step(1, 0, 28205000, 4, 2, text="VVV DE PA5DJ JO22LO 10M"),
            step(1, 1, 28126100, 4)]),
        beacon(1, 50053000, "VVV VVV DE PA5DJ JO22LO <AR>", []),
        beacon(1, 14080000, "RTTY BEACON DE PA5DJ JO22LO", [
            step(1, 3, 14075500, 3, 2, 2),
            step(1, 4, 14081500, 3, 1, 1, text="PA5DJ BEACON"),
            step(1, 2, 14085000, 3, 1),
            step(1, 5, 144471000, 0, 2)]),
    ],
    "wmsg": {"call": "PA5DJ", "loc": "JO22", "dbm": 10, "gps": 1, "ok": 1, "used": "JO22"},
    "filt": {"type": 1, "addr": 32, "activeLow": 1, "settle": 50,
             "names": ["LPF 40m", "LPF 30m", "LPF 20m", "LPF 10m", "LPF 6m"] + [""] * 11},
    "net": {"ssid": "HomeNet", "host": "si5351-beacon", "apAlways": 0, "passSet": 1, "apPassSet": 1, "webPassSet": 0,
            "apSsid": "SI5351-Beacon-615C"},
    "tcfg": {"ntp": 1, "server": "pool.ntp.org", "gps": 1, "baud": 9600, "rtc": 1},
}


def cfg_dump():
    """The settings only (no plan or derived values), to show unsaved changes."""
    c = json.loads(json.dumps(S))
    c.pop("unsaved", None)
    for b in c["b"]:
        for k in ("plan", "cycle", "mis"):
            b.pop(k, None)
    return json.dumps(c, sort_keys=True)


saved = cfg_dump()
hold = [0, 0, 0]
ftest = 0


def step_min(s):
    return 2 if s["mode"] == 1 else max(1, s["min"])


def seq_info(b):
    on = [s for s in b["steps"] if s["on"]]
    cyc = sum(step_min(s) for s in on)
    pos, mis = 0, -1
    for k, s in enumerate(b["steps"]):
        if not s["on"]:
            continue
        if len(on) > 1 and s["mode"] == 1 and ((pos & 1) or (cyc & 1)) and mis < 0:
            mis = k
        pos += step_min(s)
    b["cycle"], b["mis"] = cyc, mis


def current(i):
    """step index, step, seconds left, misaligned"""
    b = S["b"][i]
    if not b["en"]:
        return -2, None, 0, 0
    if not b["steps"]:
        return -1, None, 0, 0
    on = [(k, s) for k, s in enumerate(b["steps"]) if s["on"]]
    if not on:
        return -2, None, 0, 0
    if len(on) == 1:
        return on[0][0], on[0][1], 0, 0
    cyc = sum(step_min(s) for _, s in on)
    t = now_t()
    m = int(t // 60)
    pos, s0 = m % cyc, 0
    for k, s in on:
        d = step_min(s)
        if pos < s0 + d:
            end = (m - pos + s0 + d) * 60
            odd = s["mode"] == 1 and ((m - pos + s0) & 1)
            return k, s, int(end - t + 0.999), int(odd)
        s0 += d
    return -2, None, 0, 0


MODES = ["CW", "WSPR", "RTTY", "FT8", "FT4", "PI4"]
SLOT = {1: (120000, 1000, 162, 2048 / 3, 4), 3: (15000, 500, 79, 160, 8), 4: (7500, 500, 105, 48, 4), 5: (60000, 0, 146, 500 / 3, 4)}


def plan(i):
    b = S["b"][i]
    k, s, _, _ = current(i)
    if k == -2:
        b["plan"] = {"st": 1, "pllB": 0, "a": "0", "b": "0"}
        return
    f = int(s["freq"]) if s else int(b["freq"])
    if s and s["mode"] == 1:
        b["plan"] = {"st": 0, "pllB": int(f > 11250000000), "a": str(f - 220), "b": str(f + 220), "nt": 4}
    elif s and s["mode"] in SLOT:
        nt = SLOT[s["mode"]][4]
        sp = {3: 625, 4: 2083, 5: 23438}[s["mode"]]
        f0 = f - 11719 if s["mode"] == 5 else f
        b["plan"] = {"st": 0, "pllB": int(f > 11250000000), "a": str(f0), "b": str(f0 + sp * (nt - 1)), "nt": nt}
    elif s and s["mode"] == 2:
        b["plan"] = {"st": 0, "pllB": int(f > 11250000000), "a": str(f - 2), "b": str(f - 17002)}
    else:
        b["plan"] = {"st": 0, "pllB": int(f > 11250000000), "a": str(f - 2), "b": str(f - 2 + (0 if b["mode"] else b["shift"]))}


def command(line):
    global saved, ftest
    t = line.strip().split()
    if not t:
        return ""
    c = t[0].upper()
    if c == "FNAME":
        k = int(t[1])
        S["filt"]["names"][k - 1] = line.split(None, 2)[2] if len(t) > 2 else ""
        return "OK\n"
    if c == "TEXT":
        S["b"][int(t[1])]["text"] = line.split(None, 2)[2].upper() if len(t) > 2 else ""
        return "OK\n"
    if c == "BCN":
        b = S["b"][int(t[1])]
        b.update(en=int(t[2]), mode=int(t[3]), freq=t[4], shift=int(t[5]), drive=int(t[6]), wpm=int(t[7]),
                 carrier=int(t[8]), pause=int(t[9]))
        return "BCN ...\nOK\n"
    if c == "SEQ":
        b = S["b"][int(t[1])]
        op = t[2].upper()
        if op == "CLEAR":
            b["steps"] = []
        elif op == "ADD":
            text = line.split(None, 10)[10].upper() if len(t) > 10 else ""
            b["steps"].append({"on": int(t[3]), "mode": MODES.index(t[4].upper()) if t[4].upper() in MODES else int(t[4]), "freq": t[5],
                               "filter": int(t[6]), "min": int(t[7]), "every": int(t[8]), "spread": int(t[9]),
                               "text": text})
        seq_info(b)
        return "SEQ ...\nOK\n"
    if c == "FILT":
        S["filt"].update(type=int(t[1]), addr=int(t[2]), activeLow=int(t[3]), settle=int(t[4]))
        return "FILT ...\nOK\n"
    if c in ("FSCAN?", "FSCAN"):
        return "FSCAN 32\nOK\n"
    if c == "FTEST":
        ftest = int(t[1])
        return "OK\n"
    if c == "WMSG":
        S["wmsg"].update(call=t[1], loc=t[2], dbm=int(t[3]), gps=int(t[4]), ok=1, used=t[2][:4])
        return "WMSG ...\nOK\n"
    if c == "REF":
        S["ref"].update(xtal=int(t[1]), load=int(t[2]), corr=int(t[3]))
        return "OK\n"
    if c == "KEY":
        hold[int(t[1])] = int(t[2]) if int(t[2]) < 9 else 0
        return "OK\n"
    if c == "SAVE":
        saved = cfg_dump()
        return "OK\n"
    if c in ("HELP", "?"):
        return "# mock beacon\nOK\n"
    if c in ("ID?", "ID"):
        return "ID SI5351-BEACON 1.2.1 1 3 200 ESP32\nOK\n"
    return "ERR UNKNOWN\n"


def live():
    now = now_t()
    ms = int((now % 86400) * 1000)
    within = ms % 120000
    bs = []
    mask = ftest
    for i in range(3):
        b = S["b"][i]
        k, s, left, skip = current(i)
        plan(i)
        mode = s["mode"] if s else 0
        wspr = int(mode == 1)
        text = (s["text"] if s and s["text"] else b["text"]) or " "
        unit = 1.2 / max(5, b["wpm"])
        cyc = len(text) * 8 * unit + 8
        ph = (now - START) % cyc
        pos = min(len(text), int(ph / (8 * unit)) + 1)
        stage = 0 if ph < len(text) * 8 * unit else (1 if ph < len(text) * 8 * unit + 5 else 2)
        key = int((ph / unit) % 2 < 1) if stage == 0 else int(stage == 1)
        ws, sym, on, nt, nsym, msg = 0, 0, 0, 0, 0, ""
        if mode in SLOT and not skip:
            slot, start, nsym, symlen, nt = SLOT[mode]
            w = ms % slot
            n = int((w - start) / symlen) if w >= start else -1
            every = s["every"] if s else 1
            if (ms // slot) % max(1, every) == 0 and 0 <= n < nsym:
                ws, sym, on = 2, n, 1
            elif mode == 5 and 25000 <= w < 59500:
                ws, on = 3, 1
            if mode in (3, 4):
                msg = s["text"] or "CQ %s %s" % (S["wmsg"]["call"], S["wmsg"]["loc"][:4])
            elif mode == 5:
                msg = (s["text"] or S["wmsg"]["call"]) + " " + "JO22LO"
        if mode == 2:
            stage = 1
        filt = s["filter"] if s else 0
        if filt and k != -2:
            mask |= 1 << (filt - 1)
        bs.append({"st": b["plan"]["st"], "hold": hold[i], "key": key, "stage": stage, "pos": pos, "ws": ws, "sym": sym,
                   "tone": (sym * 7) % max(nt, 1) if ws == 2 else (hold[i] - 1 if hold[i] else -1), "offs": 0,
                   "step": k, "wspr": wspr, "mode": mode, "dig": int(mode in SLOT), "nt": nt, "nsym": nsym, "mok": 1,
                   "msg": msg, "on": on, "freq": s["freq"] if s else b["freq"], "filter": filt, "pending": 0,
                   "skip": skip, "left": left, "timed": 1})
    return {
        "chip": {"found": 1, "sysinit": 0, "lolA": 0, "lolB": 0, "los": 0, "keyErr": 0},
        "unsaved": int(cfg_dump() != saved), "filt": {"found": 1, "mask": mask, "test": ftest}, "b": bs,
        "wmsg": {"ok": S["wmsg"]["ok"], "used": S["wmsg"]["used"]}, "sent": 3,
        "time": {"set": 1, "valid": 1, "src": "GPS", "age": 0, "msDay": ms, "epoch": int(now),
                 "next": (120000 - within) // 1000, "rtc": 1, "rtcOk": 1},
        "gps": {"data": 1, "fix": 1, "sats": 8, "lat": 3123456, "lon": 285432, "loc": "JO22LO", "pps": 1, "bad": 0},
        "net": {"sta": 1, "ssid": "HomeNet", "ip": "192.168.1.77", "rssi": -61, "ap": 0, "apSsid": "SI5351-Beacon-615C",
                "apIp": "", "apClients": 0, "host": "si5351-beacon"},
        "heap": 201000, "up": int(time.time() - START) + 93784,
    }



def nmea(body):
    cs = 0
    for c in body:
        cs ^= ord(c)
    return "$%s*%02X" % (body, cs)


def nmea_second(sec):
    """The NMEA sentences the simulated GPS sends in second `sec` (UTC seconds since 1970)."""
    t = time.gmtime(sec)
    hms = time.strftime("%H%M%S", t) + ".00"
    dmy = time.strftime("%d%m%y", t)
    drift = (sec % 86400) / 240.0              # satellites move slowly across the sky
    # (prn, elevation, azimuth, C/N0 or None, used)
    gps_sats = [(2, 63, 112, 44, 1), (5, 41, 284, 38, 1), (12, 22, 51, 33, 1), (13, 74, 203, 46, 1),
                (15, 9, 320, 21, 0), (18, 35, 160, 40, 1), (25, 17, 15, None, 0), (29, 52, 240, 42, 1)]
    glo_sats = [(66, 48, 80, 39, 1), (67, 27, 140, 34, 1), (76, 61, 300, 41, 1), (82, 12, 200, None, 0)]

    def gsv(talker, sats):
        out = []
        n = (len(sats) + 3) // 4
        for m in range(n):
            part = sats[m * 4:m * 4 + 4]
            body = "%sGSV,%d,%d,%02d" % (talker, n, m + 1, len(sats))
            for prn, el, az, snr, _ in part:
                body += ",%02d,%02d,%03d,%s" % (prn, el, int(az + drift) % 360, "" if snr is None else "%02d" % snr)
            out.append(nmea(body))
        return out

    def gsa(sats, sysid):
        used = [("%02d" % p) for p, _, _, _, u in sats if u][:12]
        return nmea("GNGSA,A,3,%s,1.6,0.9,1.3,%d" % (",".join(used + [""] * (12 - len(used))), sysid))

    lines = [nmea("GNRMC,%s,A,5203.4560,N,00445.4320,E,0.02,,%s,,,A" % (hms, dmy)),
             nmea("GNGGA,%s,5203.4560,N,00445.4320,E,1,11,0.9,2.1,M,46.9,M,," % hms),
             gsa(gps_sats, 1), gsa(glo_sats, 2)] + gsv("GP", gps_sats) + gsv("GL", glo_sats)
    if sec % 37 == 0:                          # now and then a damaged sentence, as on a real serial line
        lines[-1] = lines[-1][:-2] + "00"
    return lines


PER_SEC = len(nmea_second(0))


def gps_monitor(since):
    now = now_t()
    first = int(CLOCK0)
    sec = int(now)
    seq = (sec - first) * PER_SEC
    lines = []
    for n in range(max(since + 1, seq - 24 + 1, 1), seq + 1):
        k = n - 1
        ts = first + 1 + k // PER_SEC
        bad = k % PER_SEC == PER_SEC - 1 and ts % 37 == 0
        lines.append({"n": n, "st": 2 if bad else 1, "t": nmea_second(ts)[k % PER_SEC]})
    nbad = sum(1 for ts in range(first + 1, sec + 1) if ts % 37 == 0)
    return {"on": 1, "baud": 9600, "bytes": seq * 62, "good": seq - nbad, "bad": nbad,
            "ppsCount": sec - first, "ppsAge": int((now - sec) * 1000), "ppsPeriod": 1000002, "ppsUsed": 1,
            "seq": seq, "lines": lines}

class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send(self, code, body, ctype="application/json"):
        data = body.encode() if isinstance(body, str) else body
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path.split("#")[0] in ("/", "/index.html"):
            with open(os.path.join(HERE, "index.html"), "rb") as f:
                self.send(200, f.read(), "text/html; charset=utf-8")
        elif self.path == "/api/state":
            for i in range(3):
                plan(i)
                seq_info(S["b"][i])
            S["unsaved"] = int(cfg_dump() != saved)
            self.send(200, json.dumps(S))
        elif self.path == "/api/live":
            self.send(200, json.dumps(live()))
        elif self.path.startswith("/api/gps"):
            q = parse_qs(self.path.split("?", 1)[1]) if "?" in self.path else {}
            self.send(200, json.dumps(gps_monitor(int(q.get("since", ["0"])[0] or 0))))
        else:
            self.send(404, "Not found", "text/plain")

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n).decode(errors="replace")
        form = {k: v[0] for k, v in parse_qs(body, keep_blank_values=True).items()}
        if self.path == "/api/cmd":
            out = "".join(command(l) for l in form.get("c", "").split("\n") if l.strip())
            self.send(200, out, "text/plain")
        elif self.path in ("/api/net", "/api/time", "/api/settime", "/api/reboot", "/api/update"):
            self.send(200, "OK", "text/plain")
        else:
            self.send(404, "Not found", "text/plain")


if __name__ == "__main__":
    args = sys.argv[1:]
    if "--at" in args:
        k = args.index("--at")
        h, m, sec = (int(x) for x in args[k + 1].split(":"))
        CLOCK0 = START - START % 86400 + h * 3600 + m * 60 + sec
        del args[k:k + 2]
    port = int(args[0]) if args else 8351
    print(f"Mock SI5351 Beacon on http://localhost:{port}")
    ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()
