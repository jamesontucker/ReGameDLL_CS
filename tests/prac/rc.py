#!/usr/bin/env python3
"""GoldSrc rcon over UDP for the practice bench tests. rc.py <cmd...>  (PORT, RCON env or ~/prac/rp)."""
import os, socket, sys, time

PORT = int(os.environ.get("PORT", "27450"))
HOST = "127.0.0.1"


def password():
    p = os.environ.get("RCON")
    if p:
        return p
    with open(os.path.expanduser("~/prac/rp")) as f:
        return f.read().strip()


class Rcon:
    def __init__(self, port=PORT):
        self.addr = (HOST, port)
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.settimeout(2.0)
        self.pw = password()
        self.ch = None

    def _challenge(self):
        self.s.sendto(b"\xff\xff\xff\xffchallenge rcon\n", self.addr)
        data, _ = self.s.recvfrom(4096)
        self.ch = data[4:].decode("latin1").split()[2]

    def _drain(self):
        """late answers to an earlier command: thrown away so they can't pass for this one's"""
        self.s.setblocking(False)
        try:
            while True:
                self.s.recvfrom(65535)
        except (BlockingIOError, socket.error):
            pass
        finally:
            self.s.settimeout(2.0)

    def cmd(self, c, wait=0.15):
        for attempt in range(3):
            try:
                if not self.ch:
                    self._challenge()
                self._drain()
                self.s.sendto(b"\xff\xff\xff\xffrcon %s \"%s\" %s\n" % (self.ch.encode(), self.pw.encode(), c.encode()), self.addr)
                out = []
                self.s.settimeout(2.0)
                data, _ = self.s.recvfrom(65535)
                out.append(data[5:].decode("latin1"))
                self.s.settimeout(wait)
                try:
                    while True:
                        data, _ = self.s.recvfrom(65535)
                        out.append(data[5:].decode("latin1"))
                except socket.timeout:
                    pass
                return "".join(out)
            except (socket.timeout, IndexError):
                self.ch = None
                time.sleep(0.5)
        return ""

    def send(self, c):
        """a command with no output (a cvar set): sent once, nothing waited on - a retry would only repeat it"""
        if not self.ch:
            self._challenge()
        self._drain()
        self.s.sendto(b"\xff\xff\xff\xffrcon %s \"%s\" %s\n" % (self.ch.encode(), self.pw.encode(), c.encode()), self.addr)
        time.sleep(0.05)

    def set(self, name, value):
        """a cvar set, then read back"""
        self.send("%s %s" % (name, value))
        return self.cmd(name, wait=0.05)

    def _ev(self):
        # '"ls_prac_ev" is "12 rethrow ok flash"' -> (12, "rethrow ok flash")
        v = self.cmd("ls_prac_ev", wait=0.05)
        if '" is "' not in v:
            return None
        v = v.split('" is "', 1)[1].rsplit('"', 1)[0]
        n, _, rest = v.partition(" ")
        try:
            return int(n), rest
        except ValueError:
            return None

    def ans(self, c):
        """an ls_prac command; its answer from ls_prac_ev (the words after the serial), checked to be a new one"""
        before = self._ev()
        self.cmd(c, wait=0.05)
        for _ in range(4):
            got = self._ev()
            if got and (not before or got[0] > before[0]):
                return got[1]
            time.sleep(0.1)
        return ""

    def events(self):
        out = []
        for _ in range(20):
            a = self.ans("ls_prac ev")
            if not a or a == "none":
                break
            out += a.split("|")
        return out


if __name__ == "__main__":
    print(Rcon().cmd(" ".join(sys.argv[1:])))
