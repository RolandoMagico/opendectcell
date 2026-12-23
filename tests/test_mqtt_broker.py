#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""dect-mqtt against a real broker (make check-mqtt): mosquitto on 127.0.0.1, a fake dect-stubd on a
control socket, and a small MQTT client in Home Assistant's place. No radio, nothing outside this
machine. Usage: test_mqtt_broker.py DECT-MQTT; the environment's MOSQUITTO names another broker."""
import json
import os
import queue
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

BASE = 'ab12cd34'
TOP = 'opendectcell/%s/' % BASE
SET = TOP + '0012/set'
PLUG = 'ule device=2 id=0012 kind=plug seen=0 switch=%s power=464 current=381 voltage=231058 energy=854306 factor=532 temp=230'
THERMO = 'ule device=3 id=0010 kind=thermostat seen=0 temp=225 target=%s battery=70 low=0 lock=0 sleep=15'
CONTACT = 'ule device=1 id=0011 kind=contact seen=3 open=%d battery=100'
failed = 0
checks = 0


def check(cond, what):
    global failed, checks
    checks += 1
    if not cond:
        failed += 1
        print('FAIL:', what)


class Client:
    """MQTT 3.1.1, QoS 0: enough to stand in for Home Assistant."""

    def __init__(self, port, user, password, topics):
        self.s = socket.create_connection(('127.0.0.1', port), 5)
        self.buf = b''
        self.q = queue.Queue()
        self.last = {}
        f = lambda b: len(b).to_bytes(2, 'big') + b
        self.send(0x10, f(b'MQTT') + b'\x04\xc2\x00\x3c' + f(b'ha-test') + f(user.encode()) + f(password.encode()))
        t, body = self.packet()
        if t != 0x20 or body[1]:
            raise SystemExit('the test client was refused')
        for n, t in enumerate(topics):
            self.send(0x82, (n + 1).to_bytes(2, 'big') + f(t.encode()) + b'\0')
        self.s.settimeout(None)
        threading.Thread(target=self.run, daemon=True).start()

    def send(self, head, body):
        n, l = len(body), b''
        while True:
            l += bytes([n % 128 | (128 if n > 127 else 0)])
            n //= 128
            if not n:
                break
        self.s.sendall(bytes([head]) + l + body)

    def read(self, n):
        while len(self.buf) < n:
            d = self.s.recv(65536)
            if not d:
                raise EOFError
            self.buf += d
        r, self.buf = self.buf[:n], self.buf[n:]
        return r

    def packet(self):
        t = self.read(1)[0]
        n = shift = 0
        while True:
            b = self.read(1)[0]
            n |= (b & 127) << shift
            shift += 7
            if b < 128:
                break
        return t, self.read(n)

    def run(self):
        try:
            while True:
                t, b = self.packet()
                if t & 0xf0 == 0x30:
                    n = int.from_bytes(b[:2], 'big')
                    self.q.put((b[2:2 + n].decode(), b[2 + n:].decode(), t & 1))
        except (EOFError, OSError):
            pass

    def publish(self, topic, payload, retain=False):
        t = topic.encode()
        self.send(0x31 if retain else 0x30, len(t).to_bytes(2, 'big') + t + payload.encode())

    def wait(self, topic, want=None, secs=10):
        """The next message on topic (with this payload); None after secs."""
        end = time.time() + secs
        while time.time() < end:
            try:
                m = self.q.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                return None
            self.last[m[0]] = m
            if m[0] == topic and (want is None or want(m[1])):
                return m
        return None

    def drain(self, secs=0.5):
        time.sleep(secs)
        r = []
        while not self.q.empty():
            r.append(self.q.get())
        return r

    def close(self):
        self.s.close()


class Stubd:
    """dect-stubd's control socket, one client."""

    def __init__(self, path):
        self.path = path
        self.l = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        if os.path.exists(path):
            os.unlink(path)
        self.l.bind(path)
        self.l.listen(4)
        self.c = None
        self.buf = b''

    def accept(self, lines, secs=10):
        self.l.settimeout(secs)
        self.c, _ = self.l.accept()
        self.c.settimeout(secs)
        self.say('hello api=165 lines=1 hs=0')
        first = self.line()
        for x in lines:
            self.say(x)
        self.say('ok verb=ule-watch devices=%d' % len(lines))
        return first

    def say(self, line):
        self.c.sendall(line.encode() + b'\n')

    def line(self, secs=10):
        self.c.settimeout(secs)
        try:
            while b'\n' not in self.buf:
                d = self.c.recv(4096)
                if not d:
                    return None
                self.buf += d
        except (socket.timeout, OSError):
            return None
        r, self.buf = self.buf.split(b'\n', 1)
        return r.decode()

    def close(self):
        if self.c:
            self.c.close()
        self.l.close()
        os.unlink(self.path)


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    p = s.getsockname()[1]
    s.close()
    return p


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    broker = os.environ.get('MOSQUITTO') or shutil.which('mosquitto', path=os.environ.get('PATH', '') + ':/usr/sbin')
    if not broker:
        raise SystemExit('no mosquitto here: install it, or name it in MOSQUITTO')
    d = tempfile.mkdtemp(prefix='odc')
    port = free_port()
    passwd, conf = os.path.join(d, 'passwd'), os.path.join(d, 'broker.conf')
    tool = shutil.which('mosquitto_passwd')
    open(passwd, 'w').close()
    os.chmod(passwd, 0o600)
    if tool:
        for u in ('box', 'ha'):
            subprocess.run([tool, '-b', passwd, u, 'pw-' + u], check=True, capture_output=True)
    with open(conf, 'w') as f:
        f.write('listener %d 127.0.0.1\npersistence false\n' % port)
        if tool:
            f.write('allow_anonymous false\npassword_file %s\n' % passwd)
        else:
            f.write('allow_anonymous true\n')
        if os.getuid() == 0:
            f.write('user root\n')

    def start_broker():
        p = subprocess.Popen([broker, '-c', conf], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(50):
            try:
                socket.create_connection(('127.0.0.1', port), 1).close()
                return p
            except OSError:
                time.sleep(0.1)
        raise SystemExit('the broker does not start')

    def start_box(password='pw-box', p=None):
        c = os.path.join(d, 'mqtt.conf')
        with open(c, 'w') as f:
            f.write('host 127.0.0.1\nport %d\nuser box\npassword %s\nbase %s\nheating_from 50\n'
                    'device 0011\nname Example\nclass door\n' % (p or port, password, BASE))
        log = open(os.path.join(d, 'log'), 'a')
        return subprocess.Popen([sys.argv[1], '-c', c, '-s', sock, '-f', os.path.join(d, 'status'), '-t', os.path.join(d, 'time-valid')], stdout=log, stderr=log)

    def log():
        with open(os.path.join(d, 'log')) as f:
            return f.read()

    def status(want, secs=5):
        end = time.time() + secs
        while True:
            try:
                with open(os.path.join(d, 'status')) as f:
                    st = json.loads(f.read())
            except (OSError, ValueError):
                st = {}
            if all(st.get(k) == v for k, v in want.items()):
                return st
            if time.time() > end:
                print('status:', st)
                return None
            time.sleep(0.1)

    def ha():
        return Client(port, 'ha', 'pw-ha', ['opendectcell/#', 'homeassistant/#'])

    sock = os.path.join(d, 'ctl.sock')
    stubd = box = b = None
    try:
        b = start_broker()

        # a wrong password: said once, the password itself never
        if tool:
            box = start_box('pw-wrong')
            time.sleep(4)
            check(log().count('no connection to the broker') == 1, 'a refused login is said once: ' + log())
            check('pw-wrong' not in log(), 'the password is in the log')
            st = status({'connected': False, 'base': False})
            check(st and st['error'] and 'pw-' not in json.dumps(st), 'the status says why: %r' % st)
            box.send_signal(signal.SIGTERM)
            check(box.wait(5) == 0, 'it ends on SIGTERM while refused')

        # the broker first, then the box, with no dect-stubd yet
        c = ha()
        box = start_box()
        check(c.wait(TOP + 'status', lambda p: p == 'offline'), 'without dect-stubd: offline')
        st = status({'connected': True, 'base': False, 'error': ''})
        check(st and st['since'] == 0, 'the clock is not set yet: no date')
        t0 = time.time()
        ps = subprocess.run(['ps', '-ax', '-o', 'args'], capture_output=True, text=True).stdout
        mine = [x for x in ps.split('\n') if x.startswith(sys.argv[1])]
        check(len(mine) == 2 and not any('pw-' in x for x in mine), 'two processes, no password: %r' % mine)

        stubd = Stubd(sock)
        check(stubd.accept([CONTACT % 0, PLUG % 'off'], 10) == 'ule-watch', 'it says ule-watch first')
        m = c.wait('homeassistant/device/odc_%s_0011/config' % BASE)
        check(m and json.loads(m[1])['device']['name'] == 'Example', 'the contact is described: %r' % (m,))
        check(m and json.loads(m[1])['components']['open']['device_class'] == 'door', 'the contact is a door')
        m = c.wait('homeassistant/device/odc_%s_0012/config' % BASE)
        check(m and json.loads(m[1])['components']['switch']['command_topic'] == SET, 'the plug is described')
        check(c.wait(TOP + 'status', lambda p: p == 'online'), 'the base is online')
        check(status({'connected': True, 'base': True}), 'the status: the base is there')
        st = json.loads(c.last[TOP + '0012/state'][1])
        check(st['last_report'] is None, 'no date for the last report either')
        check(st['switch'] == 'OFF' and st['power'] == 4.64 and st['voltage'] == 231.058, 'the plug: %r' % st)

        # a report comes through at once
        t = time.time()
        stubd.say(CONTACT % 1)
        check(c.wait(TOP + '0011/state', lambda p: json.loads(p)['open'] == 'ON', 3), 'the door opens')
        check(time.time() - t < 0.5, 'within half a second')

        # NTP sets the clock
        open(os.path.join(d, 'time-valid'), 'w').close()
        m = c.wait(TOP + '0011/state', lambda p: json.loads(p)['last_report'], 8)
        check(m and json.loads(m[1])['last_report'].startswith(time.strftime('%Y-%m-%dT%H', time.gmtime(t0))),
              'the last report again, with its date: %r' % (m,))
        st = status({'connected': True})
        check(st and abs(st['since'] - t0) < 10, 'connected since then: %r' % st)

        # switching, and a retained command that must not count
        c.publish(SET, 'ON')
        check(stubd.line() == 'ule-switch id=0012 state=on', 'the command reaches dect-stubd')
        stubd.say('ok verb=ule-switch job=1')
        stubd.say(PLUG % 'on')
        stubd.say('ule-job id=0012 job=1 result=confirmed')
        check(c.wait(TOP + '0012/state', lambda p: json.loads(p)['switch'] == 'ON'), 'the new state')

        # the LEDs of the plug, on the same topic
        led = json.loads(c.last['homeassistant/device/odc_%s_0012/config' % BASE][1])['components']['led']
        check(led['command_topic'] == SET and led['entity_category'] == 'config' and len(led['availability']) == 3,
              'its LEDs are described: %r' % led)
        c.publish(SET, led['payload_off'])
        check(stubd.line() == 'ule-led id=0012 state=off', 'the command for the LEDs reaches dect-stubd')
        stubd.say('ok verb=ule-led queued=1')
        stubd.say('ule-info id=0012 led=off led_order=done')
        stubd.say(PLUG % 'on')
        check(c.wait(TOP + '0012/state', lambda p: json.loads(p)['led'] == 'OFF'), 'the state of the LEDs')

        # a radiator controller: its target is not the new one until it says so
        tset = TOP + '0010/set'
        stubd.say(THERMO % '180')
        m = c.wait('homeassistant/device/odc_%s_0010/config' % BASE)
        cl = json.loads(m[1])['components']['climate'] if m else {}
        check(cl.get('temperature_command_topic') == tset and cl.get('min_temp') == 8 and cl.get('max_temp') == 28,
              'the radiator controller is described: %r' % (cl,))
        check(cl.get('mode_command_topic') == tset and cl.get('modes') == ['off', 'heat'], 'its mode can be set')
        c.publish(tset, '29.0')
        c.publish(tset, '19.0')
        check(stubd.line() == 'ule-target id=0010 temp=190', 'the target reaches dect-stubd, the bad one does not')
        stubd.say('ok verb=ule-target queued=1')
        stubd.say(THERMO % '180' + ' order=waiting wanted=190')
        m = c.wait(TOP + '0010/state', lambda p: json.loads(p)['order'] == 'waiting')
        st = json.loads(m[1]) if m else {}
        check(st.get('target') == 18.0 and st.get('wanted') == 19.0 and st.get('mode') == 'heat', 'it waits: %r' % st)
        stubd.say('ule-info id=0010 economy=160 comfort=210 window=8 window_min=10 firmware=5.35')
        stubd.say(THERMO % '190' + ' valve=57 fault=0 order=taken')
        m = c.wait(TOP + '0010/state', lambda p: json.loads(p)['target'] == 19.0 and json.loads(p)['wanted'] is None)
        check(m, 'it has the target')
        st = json.loads(m[1]) if m else {}
        check(st.get('action') == 'heating' and st.get('valve') == 57 and st.get('valve_status') == 'ok', 'its valve: %r' % st)
        check(st.get('economy') == 16.0 and st.get('comfort') == 21.0 and st.get('window_duration') == 10, 'its settings: %r' % st)
        stubd.say(THERMO % '190' + ' valve=49 fault=0')
        m = c.wait(TOP + '0010/state', lambda p: json.loads(p)['valve'] == 49)
        check(m and json.loads(m[1])['action'] == 'idle', 'below the set 50 %% it does not heat: %r' % (m,))
        c.publish(tset, 'off')
        check(stubd.line() == 'ule-target id=0010 mode=off', 'off reaches dect-stubd')
        stubd.say('ok verb=ule-target queued=1')
        stubd.say(THERMO % '190' + ' order=waiting wanted=off')
        m = c.wait(TOP + '0010/state', lambda p: json.loads(p)['wanted_setting'] == 'off')
        check(m and json.loads(m[1])['mode'] == 'heat', 'off waits, the mode is still the device\'s: %r' % (m,))
        stubd.say(THERMO % 'off')
        check(c.wait(TOP + '0010/state', lambda p: json.loads(p)['mode'] == 'off'), 'it is off')

        # Home Assistant restarts: described again, within 5 s
        c.drain()
        c.publish('homeassistant/status', 'online')
        check(c.wait('homeassistant/device/odc_%s_0012/config' % BASE, None, 7), 'described again after its birth')

        # a new client finds the states at the broker, but no description
        c.drain(1)
        c.close()
        c = ha()
        got = {x[0]: x for x in c.drain(1)}
        check(got.get(TOP + 'status', ('', ''))[1] == 'online', 'the status is retained')
        check(TOP + '0011/state' in got and TOP + '0012/availability' in got, 'the states are retained')
        check(not [x for x in got if x.startswith('homeassistant/device')], 'the descriptions are not')

        # the broker restarts and has lost all; a command retained meanwhile does not count
        c.close()
        b.terminate()
        b.wait()
        time.sleep(2)
        check(status({'connected': False, 'base': True}), 'the status: the broker is gone')
        b = start_broker()
        c = ha()
        c.publish(SET, 'OFF', True)
        c.publish(tset, '20.0', True)
        check(c.wait(TOP + 'status', lambda p: p == 'online', 15), 'back after the broker')
        check(TOP + '0011/state' in c.last and 'homeassistant/device/odc_%s_0011/config' % BASE in c.last,
              'all said again')
        check(stubd.line(1.5) is None, 'the retained commands are not carried out')
        c.publish(SET, '', True)
        c.publish(tset, '', True)

        # dect-stubd restarts: offline, then back without what it does not know
        stubd.close()
        check(c.wait(TOP + 'status', lambda p: p == 'offline'), 'dect-stubd gone: offline')
        c.publish(SET, 'ON')
        time.sleep(0.5)
        stubd = Stubd(sock)
        stubd.accept(['ule device=1 id=0011 kind=contact', 'ule device=2 id=0012 kind=plug'], 10)
        check(c.wait(TOP + '0011/state', lambda p: json.loads(p)['open'] is None), 'the door is unknown')
        check(c.wait(TOP + 'status', lambda p: p == 'online'), 'dect-stubd back: online')
        check(c.last[TOP + '0012/availability'][1] == 'offline', 'the plug is offline until heard')
        check(stubd.line(1.5) is None, 'a command from before is not carried out')

        # a clean end, then one without a good-bye: the last will
        box.send_signal(signal.SIGTERM)
        check(c.wait(TOP + 'status', lambda p: p == 'offline', 5), 'a clean end: offline')
        check(box.wait(5) == 0, 'it ends on SIGTERM')
        check(status({'connected': False, 'base': False}, 1), 'the status after the end')
        box = start_box()
        stubd.accept([CONTACT % 0], 10)
        check(c.wait(TOP + 'status', lambda p: p == 'online'), 'started again')
        kids = subprocess.run(['ps', '-ax', '-o', 'pid,ppid'], capture_output=True, text=True).stdout.split('\n')[1:]
        for k in [int(x.split()[0]) for x in kids if x.strip() and int(x.split()[1]) == box.pid]:
            os.kill(k, signal.SIGKILL)
        check(c.wait(TOP + 'status', lambda p: p == 'offline', 5), 'a crash: the last will')
        check(box.wait(5) != 0, 'the parent ends with the child, for procd to restart')
        box = None
        c.close()
    finally:
        if box and box.poll() is None:
            box.kill()
        if b:
            b.terminate()
        if failed:
            print(log())
        shutil.rmtree(d, ignore_errors=True)
    print('tests/test_mqtt_broker.py: %d checks, %d failed%s'
          % (checks, failed, '' if tool else ' (no mosquitto_passwd: login not tested)'))
    sys.exit(1 if failed else 0)


main()
