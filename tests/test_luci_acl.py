#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The rpcd ACL of the LuCI app: what a LuCI session may run and write as root. Nothing may be open-ended, and
the files LuCI hands over (credentials, uploads) go through a root-only directory, not /tmp."""
import fnmatch
import json
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
APP = os.path.join(ROOT, 'openwrt', 'applications', 'luci-app-opendectcell')
FILES = os.path.join(ROOT, 'openwrt', 'net', 'opendectcell', 'files')
failed = 0


def check(cond, what):
    global failed
    if not cond:
        failed += 1
        print('FAIL:', what)


def read(path):
    with open(path, encoding='utf-8') as f:
        return f.read()


acl = json.loads(read(os.path.join(APP, 'root/usr/share/rpcd/acl.d/luci-app-opendectcell.json')))['luci-app-opendectcell']
execs = []
writes = []
for part in ('read', 'write'):
    for path, perms in acl.get(part, {}).get('file', {}).items():
        if 'exec' in perms:
            execs.append(path)
        if 'write' in perms:
            writes.append(path)

# 1. no command takes arguments of any kind: every wildcard is behind a fixed verb and an exact slot or path
OPEN = re.compile(r'^\S+( \S+)? \*$')
for e in execs:
    check(not OPEN.match(e), 'open-ended exec: %s' % e)
    check(not re.search(r'\.\.|;|&|\|', e), 'odd characters in exec: %s' % e)

# 2. nothing is written in /tmp: hand-overs use the root-only directory
for w in writes:
    check(not w.startswith('/tmp/') or w.startswith('/tmp/run/opendectcell-ui/'), 'write to /tmp: %s' % w)
    check(w.startswith(('/var/run/opendectcell-ui/', '/tmp/run/opendectcell-ui/', '/etc/opendectcell-sub.')) or w == '/etc/opendectcell-mqtt.password', 'write outside the hand-over directory: %s' % w)

# 2b. rpcd matches a file ACL against the path it resolves, and /var/run is /tmp/run on the box: a file under the
# hand-over directory must be listed under both names, or the browser is told "Permission denied" (found on the 7412,
# 2026-11-03: the exact hand-over paths of the SEC-05 hardening named only /var/run). Reads and writes alike.
for part in ('read', 'write'):
    files = acl.get(part, {}).get('file', {})
    for path, perms in files.items():
        if path.startswith('/var/run/opendectcell-ui/') and not any(p in ('exec',) for p in perms):
            twin = '/tmp/run/' + path[len('/var/run/'):]
            check(twin in files and files[twin] == perms, 'no /tmp/run twin with the same rights for %s' % path)
        if path.startswith('/tmp/run/opendectcell-ui/'):
            check('/var/run/' + path[len('/tmp/run/'):] in files, 'a /tmp/run entry without its /var/run name: %s' % path)

# 3. the paths the page uses are the ones the ACL, the init script, firmware.sh and carddav.uc agree on
js = read(os.path.join(APP, 'htdocs/luci-static/resources/view/opendectcell/settings.js'))
check("var UI_DIR = '/var/run/opendectcell-ui/';" in js, 'settings.js hands over somewhere else')
check('/tmp/opendectcell' not in js, 'settings.js still names a /tmp hand-over file')
for name in ('opendectcell-carddav-discover.json', 'opendectcell-enroll.', 'opendectcell-fw-upload.'):
    check(name in js, 'settings.js lacks %s' % name)
init = read(os.path.join(FILES, 'opendectcell.init'))
check('UI_DIR=/var/run/opendectcell-ui' in init and 'chmod 700 "$UI_DIR"' in init, 'the init script does not make the directory root-only')
check('@/var/run/opendectcell-ui/opendectcell-enroll.*)' in init, 'the init script removes another enrolment file')
check('"/etc/init.d/opendectcell ui_dir"' in json.dumps(acl).replace('\\"', '"') or '/etc/init.d/opendectcell ui_dir' in execs, 'ui_dir is not allowed')
check('UPLOAD=${OPENDECTCELL_UPLOAD_DIR:-/var/run/opendectcell-ui}' in read(os.path.join(FILES, 'firmware.sh')), 'firmware.sh reads uploads from another directory')
check("'/var/run/opendectcell-ui/opendectcell-carddav-discover.json'" in read(os.path.join(FILES, 'carddav.uc')), 'carddav.uc takes another file')
check('/var/run/opendectcell-ui/opendectcell-carddav-discover.json' in ' '.join(execs), 'the ACL does not name the discover file')

# 3b. a target for a radiator controller: a device number and a temperature, nothing behind them
STUBD = '/usr/sbin/dect-stubd --ctl '
may = lambda cmd: any(fnmatch.fnmatchcase(STUBD + cmd, e) for e in execs)
for t in range(80, 285, 5):
    check(may('ule-target id=0010 temp=%d' % t), 'the page may not set %d' % t)
for mode in ('off', 'heat'):
    check(may('ule-target id=0010 mode=' + mode), 'the page may not set the mode ' + mode)
check(may('ule-standby-clear id=0012'), 'the page may not delete a standby rule')
check(may('ule-led id=0012 state=on') and may('ule-led id=0012 state=off'), 'the page may not set the LEDs')
for bad in ('ule-led id=0012 state=*', 'ule-led id=* state=on', 'ule-led id=0012', 'ule-led id=0012 state=on page=0', 'ule-switch id=0012 state=on',
            'ule-standby-clear id=*', 'ule-standby-clear id=0012 page=0', 'ule-standby-clear', 'ule-target id=0010 mode=on', 'ule-target id=0010 mode=off temp=200', 'ule-target id=* mode=off',
            'ule-target id=0010 temp=21', 'ule-target id=0010 temp=200 page=1', 'ule-target id=0010 temp=203', 'ule-target id=0010',
            'ule-switch id=0012 state=on', 'ule-start id=0010 step=2'):
    check(not may(bad), 'the page may run: %s' % bad)

# 4. the MQTT broker's password: written, never read, and nothing else that holds it may be read
PW = '/etc/opendectcell-mqtt.password'
check(acl['write']['file'].get(PW) == ['write'] and acl['read']['file'].get(PW) == ['list'], 'the password file: write and stat only')
for part in ('read', 'write'):
    for path, perms in acl[part]['file'].items():
        if 'read' in perms:
            check(not fnmatch.fnmatch(PW, path), 'the password can be read through %s' % path)
            check(not any(fnmatch.fnmatch(d + '/opendectcell-mqtt/conf', path) for d in ('/var/run', '/tmp/run')), 'dect-mqtt\'s settings can be read through %s' % path)
minit = read(os.path.join(FILES, 'opendectcell-mqtt.init'))
ule = read(os.path.join(APP, 'htdocs/luci-static/resources/opendectcell/ule.js'))
check('PASSWD=%s\n' % PW in minit and "var MQTT_PASSWD = '%s';" % PW in ule, 'the page and the init script name another password file')
check('RUN=/var/run/opendectcell-mqtt\n' in minit and "'/var/run/opendectcell-mqtt/status'" in ule, 'the page reads another status file')
check('fs.read(MQTT_PASSWD' not in ule, 'the page reads the password')
check('/etc/opendectcell-mqtt.password' in read(os.path.join(FILES, '..', 'Makefile')), 'the package does not keep the password file')

if failed:
    sys.exit(1)
print('test_luci_acl.py: ok')
