#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""opendectcell-mqtt's init script: what it writes for dect-mqtt, with stand-ins for the UCI and procd
helpers. And opendectcell.init: when it passes ulesend."""
import os
import re
import subprocess
import sys
import tempfile

FILES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'openwrt', 'net', 'opendectcell', 'files')
failed = 0


def check(cond, what):
    global failed
    if not cond:
        failed += 1
        print('FAIL:', what)


def read(name):
    with open(os.path.join(FILES, name), encoding='utf-8') as f:
        return f.read()


STUBS = r'''
config_load() { :; }
config_get() { eval "$1=\"\${CFG_$2_$3-\$4}\""; }
config_get_bool() { eval "$1=\"\${CFG_$2_$3-\$4}\""; }
config_foreach() { local d; for d in $DEVS; do "$1" "$d"; done; }
hexdump() { printf 0badcafe; }
logger() { :; }
uci() { echo "uci $*" >&2; }
procd_open_instance() { :; }
procd_close_instance() { echo started; }
procd_set_param() { echo "procd $*"; }
'''
mqtt = read('opendectcell-mqtt.init')


def run(**env):
    with tempfile.TemporaryDirectory() as d:
        src = mqtt.replace('/var/run/opendectcell-mqtt', d + '/run').replace('/etc/opendectcell-mqtt.password', d + '/pw')
        stored = env.pop('stored', None)
        if stored is not None:
            with open(d + '/pw', 'w', encoding='utf-8') as f:
                f.write(stored)
        e = dict(os.environ, **{('CFG_' + k if k != 'DEVS' else k): v for k, v in env.items()})
        r = subprocess.run(['sh', '-c', STUBS + src + '\nstart_service'], capture_output=True, text=True, env=e)
        conf = d + '/run/conf'
        r.pw = None
        if os.path.exists(d + '/pw'):
            with open(d + '/pw', encoding='utf-8') as f:
                r.pw = (f.read(), os.stat(d + '/pw').st_mode & 0o777)
        if not os.path.exists(conf):
            return None, 0, r
        with open(conf, encoding='utf-8') as f:
            return f.read(), os.stat(conf).st_mode & 0o777, r


conf, _, r = run(mqtt_host='b')
check(conf is None and 'started' not in r.stdout, 'off unless enabled')
conf, _, r = run(mqtt_enabled='1')
check(conf is None and 'host is missing' in r.stderr and 'started' not in r.stdout, 'no host: not started')

conf, mode, r = run(mqtt_enabled='1', mqtt_host='broker.example', mqtt_port='8883', mqtt_username='box',
                    mqtt_password='a "b\' $x \\ #', mqtt_tls='1', mqtt_ca_file='/etc/ca.pem', mqtt_base='00ff',
                    DEVS='d1 d2 d3', d1_id='0011', d1_name='Example door', d1_class='door',
                    d2_id='00AB', d2_switch='0', d2_class='a"b', d3_id='12')
check(conf == 'host broker.example\nport 8883\nbase 00ff\nuser box\npassword a "b\' $x \\ #\ntls 1\nca_file /etc/ca.pem\nheating_from 5\n'
      'device 0011\nname Example door\nclass door\ndevice 00ab\nreadonly 1\n', 'the settings: %r' % conf)
check(mode == 0o600, 'mode %o' % mode)
check('started' in r.stdout, 'started: ' + r.stdout)
check('a "b' not in r.stdout + r.stderr, 'the password is in a command line or the log')

check(r.pw == ('a "b\' $x \\ #\n', 0o600), 'the password moved to its file: %r' % (r.pw,))
check('uci -q delete opendectcell-mqtt.mqtt.password' in r.stderr, 'and out of the configuration')

conf, _, r = run(mqtt_password='pw')
check(conf is None and r.pw == ('pw\n', 0o600), 'it moves while MQTT is off, too')
conf, _, r = run(mqtt_enabled='1', mqtt_host='b', mqtt_username='u', stored='from the page')
check(conf and '\npassword from the page\n' in conf, 'the one in the file is used: %r' % conf)
check('from the page' not in r.stdout + r.stderr and 'delete' not in r.stderr, 'and stays there, unsaid')
conf, _, r = run(mqtt_enabled='1', mqtt_host='b', stored='x\ntls 0')
check(conf is None and 'started' not in r.stdout, 'a line break in the file adds no setting')

conf, _, r = run(mqtt_enabled='1', mqtt_host='b')
check(conf == 'host b\nport 1883\nbase 0badcafe\ntls 0\nheating_from 5\n', 'defaults: %r' % conf)
check('opendectcell-mqtt.mqtt.base=0badcafe' in r.stderr, 'the made-up base is stored')
conf, _, r = run(mqtt_enabled='1', mqtt_host='b', mqtt_password='x\ntls 0')
check(conf is None and 'started' not in r.stdout, 'a line break adds no setting')


# from which valve position on it heats: a wrong value is said once and does not stop the service
for v in ('1', '4', '5', '10', '99', '100'):
    conf, _, r = run(mqtt_enabled='1', mqtt_host='b', mqtt_heating_from=v)
    check(conf and '\nheating_from %s\n' % v in conf and 'heating_from' not in r.stderr, 'heating_from %s: %r' % (v, conf))
for v in ('0', '101', '1000', '-5', '5.5', '05', '5%', 'x', ' ', '*', '5\ntls 1'):
    conf, _, r = run(mqtt_enabled='1', mqtt_host='b', mqtt_heating_from=v)
    check(conf == 'host b\nport 1883\nbase 0badcafe\ntls 0\nheating_from 5\n' and 'started' in r.stdout, 'heating_from %r: %r' % (v, conf))
    check(r.stderr.count('heating_from') == 1, 'heating_from %r is said once: %r' % (v, r.stderr))

# the base's side: only with ule=1 in the board profile, and only when switched on
m = re.search(r'^\tif \[ "\$\{ule:-0\}" = 1 \]; then\n.*?^\tfi\n', read('opendectcell.init'), re.M | re.S)
check(m is not None, 'opendectcell.init has its ULE part')


def options(**env):
    e = dict(os.environ, **env)
    code = STUBS + 'options="x=1${O:+,$O}"\nf() {\n' + (m.group(0) if m else ':') + '}\nf\necho "$options"'
    return subprocess.run(['sh', '-c', code], capture_output=True, text=True, env=e).stdout.strip()


check(options(CFG_ule_enabled='1') == 'x=1', 'a board without ULE gets nothing')
check(options(ule='1') == 'x=1,ule', 'off: listen only, as before')
check(options(ule='1', O='ule') == 'x=1,ule', 'ule is not passed twice')
check(options(ule='1', CFG_ule_enabled='1') == 'x=1,ulesend,ulequiet', 'on')
check(options(ule='1', CFG_ule_enabled='1', CFG_ule_verbose='1') == 'x=1,ulesend', 'on, verbose')

if failed:
    print(failed, 'failed')
    sys.exit(1)
print('tests/test_mqtt_init.py: ok')
