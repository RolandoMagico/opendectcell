// SPDX-License-Identifier: GPL-2.0-or-later
'use strict';
'require baseclass';
'require form';
'require fs';
'require ui';
'require uci';
'require rpc';
'require poll';
'require dom';

/*
 * Network > DECT, tab "Smart home": the base's ULE devices (FRITZ!Smart
 * sockets, contacts and radiator controllers) and, with the package opendectcell-mqtt, their way
 * to Home Assistant (docs/home-assistant.md §12). settings.js shows it on
 * boards with ule=1 in their profile.
 *
 * The broker's password is written, never read: it has a file of its own that
 * the ACL lets this page write and stat only.
 *
 * Status > DECT (monitor.js) lists the devices with renderStatus().
 *
 * What comes from a device, the broker or the configuration goes to E() in an
 * array: as text. A plain string would be taken for markup.
 */
var MQTT_BIN = '/usr/sbin/dect-mqtt';
var MQTT_INIT = '/etc/init.d/opendectcell-mqtt';
var MQTT_STATUS = '/var/run/opendectcell-mqtt/status';
var MQTT_PASSWD = '/etc/opendectcell-mqtt.password';
var CONF = 'opendectcell-mqtt';
var REFRESH_S = 3;

var CLASSES = [
	[ 'door', _('Door') ],
	[ 'window', _('Window') ],
	[ 'garage_door', _('Garage door') ],
	[ 'opening', _('Something else') ]
];

var callServices = rpc.declare({
	object: 'service',
	method: 'list',
	params: [ 'name' ],
	expect: { '': {} }
});

/* { running, status }: dect-mqtt's status file counts only while it runs. */
function readMqtt() {
	return Promise.all([
		L.resolveDefault(callServices(CONF), {}),
		L.resolveDefault(fs.read(MQTT_STATUS), '')
	]).then(function(r) {
		var inst = ((r[0] || {})[CONF] || {}).instances || {}, st = null;

		try { st = JSON.parse(r[1]); } catch (e) {}
		return {
			running: Object.keys(inst).some(function(k) { return inst[k].running; }),
			status: st
		};
	});
}

function passwordSet() {
	return L.resolveDefault(fs.stat(MQTT_PASSWD), null).then(function(s) {
		return !!(s && s.size > 0);
	});
}

/* The device's own section in the MQTT configuration, by its number. */
function section(id) {
	return uci.sections(CONF, 'device').filter(function(s) {
		return String(s.id || '').toLowerCase() == id;
	})[0];
}

function kindName(d) {
	return d.kind == 'plug' ? _('Socket') : d.kind == 'contact' ? _('Contact') :
		d.kind == 'thermostat' ? _('Radiator controller') : _('Not known yet');
}

function deviceName(d, mqtt) {
	var s = mqtt ? section(d.id) : null;

	return (s && s.name) || '%s %s'.format(kindName(d), d.id);
}

/* dect-stubd counts in 0.1 °C; off and on have no temperature. */
function celsius(v) {
	return '%.1f °C'.format(v / 10);
}

/* Of a radiator controller: 0 is closed. Left out while it is not known. */
function valveText(d) {
	return d.valve == null ? null : d.valve ? _('valve %d %% open').format(d.valve) : _('valve closed');
}

/* The state of its valve drive: docs/ule-stub-mails.md §22 */
function faultText(d) {
	if (d.kind != 'thermostat' || !d.fault)
		return null;
	switch (d.fault) {
	case 1:
		return _('Fault: it cannot adapt to the valve.');
	case 2:
		return _('Fault: the travel of the valve is too short.');
	case 3:
		return _('Fault: the valve does not move.');
	case 4:
		return _('It prepares for mounting.');
	case 5:
		return _('It is ready to be mounted on the valve.');
	case 6:
		return _('It adapts to the valve.');
	}
	return _('The valve drive reports state %d.').format(d.fault);
}

function stateText(d) {
	if (d.kind == 'plug')
		return d['switch'] == 'on' ? _('on') : d['switch'] == 'off' ? _('off') : _('not known yet');
	if (d.kind == 'contact')
		return d.open === 1 ? _('open') : d.open === 0 ? _('closed') : _('not known yet');
	if (d.kind == 'thermostat')
		return [ d.target == 'off' ? _('off') : d.target == 'on' ? _('always on') :
			d.target != null ? _('set to %s').format(celsius(d.target)) : _('not known yet'),
			valveText(d) ].filter(function(t) { return t; }).join(', ');
	return '-';
}

/* dect-stubd's units: docs/ule-stub-mails.md §21 */
function readings(d) {
	var out = [];

	if (d.power != null) {
		out.push('%.2f W'.format(d.power / 100));
		out.push('%.1f V'.format(d.voltage / 1000));
		out.push('%.3f A'.format(d.current / 10000));
		out.push('%.3f kWh'.format(d.energy / 1000));
	}
	if (d.temp != null)
		out.push(celsius(d.temp));
	if (d.battery != null)
		out.push(_('battery %d %%').format(d.battery));
	if (d.low === 1)
		out.push(_('battery low'));
	if (d.lock === 1)
		out.push(_('keys locked'));
	return out.join(', ') || '-';
}

function span(s) {
	return s % 3600 == 0 ? _('%d h').format(s / 3600) :
		s % 60 == 0 ? _('%d min').format(s / 60) : _('%d s').format(s);
}

/* The socket holds one, active or not: what can be deleted. */
function standbyEntry(d) {
	var r = d.kind == 'plug' ? d.standby : null;

	return !!r && !!(r.active || r.power || r.seconds);
}

/* What became of its deletion (docs/ule-layer.md, ule-standby-clear). */
function clearText(d) {
	switch (d.kind == 'plug' ? d.standby_clear : null) {
	case 'waiting':
		return _('Its rule is being deleted…');
	case 'done':
		return standbyEntry(d) ? null : _('The rule was deleted.');
	case 'failed':
		return standbyEntry(d) ? _('The rule was not deleted: the socket still holds one.') : null;
	case 'unanswered':
		return _('The socket does not say whether the rule is deleted. It is asked again.');
	case 'expired':
		return _('The rule was not deleted: the socket was not reached.');
	case 'replaced':
		return _('The rule was not deleted: the socket was switched meanwhile.');
	}
	return null;
}

/* The LEDs at a socket's keys, as it reported them, not as they were ordered. */
function ledText(d) {
	return d.kind != 'plug' ? null : d.led == 'on' ? _('LED on') : d.led == 'off' ? _('LED off') :
		_('LED: not known yet');
}

/* What became of the last command for them (docs/ule-layer.md, ule-led). */
function ledOrderText(d) {
	switch (d.kind == 'plug' ? d.led_order : null) {
	case 'waiting':
		return _('Its LED is being switched…');
	case 'failed':
		return _('The LED was not switched: the socket did not take it.');
	case 'unanswered':
		return _('The socket does not say whether its LED is switched. It is asked again.');
	case 'expired':
		return _('The LED was not switched: the socket was not reached.');
	}
	return null;
}

/*
 * A socket's own standby rule: it switches off by itself, with no command from
 * here. all: say also that there is none, or that it has not answered yet.
 */
function standbyText(d, all) {
	var r = d.standby;

	if (d.kind != 'plug')
		return null;
	if (r && r.active)
		return _('switches itself off after %s below %s W').format(span(r.seconds),
			String(r.power / 100));
	if (!all)
		return null;
	if (standbyEntry(d))
		return _('holds an incomplete rule for switching itself off: %s W, %d s').format(
			String(r.power / 100), r.seconds);
	return r ? _('does not switch itself off') : _('switching itself off: not known yet');
}

/*
 * A radiator controller sleeps about 16 minutes: a new target is not its target
 * yet. dect-stubd says what became of it (docs/home-assistant.md §13).
 */
function targetText(d) {
	if (d.kind != 'thermostat')
		return null;
	if (d.wanted == 'off')
		return d.order == 'delivered' ?
			_('Switching off was delivered, waits for the radiator controller to report it') :
			_('Switching off waits for the radiator controller, for %d min now').format(
				Math.floor((d.wanted_ms_ago || 0) / 60000));
	if (d.wanted != null)
		return d.order == 'delivered' ?
			_('%s was delivered, waits for the radiator controller to report it').format(celsius(d.wanted)) :
			_('%s waits for the radiator controller, for %d min now').format(celsius(d.wanted),
				Math.floor((d.wanted_ms_ago || 0) / 60000));
	switch (d.order) {
	case 'failed':
		return _('The radiator controller did not take the last target.');
	case 'expired':
		return _('The last target was given up: the radiator controller did not fetch it.');
	case 'replaced':
		return _('Its wheel was turned after the last target was set here.');
	}
	return null;
}

function stateCell(d, all) {
	var list = [ standbyText(d, all), all ? clearText(d) : null,
		all ? ledText(d) : null, all ? ledOrderText(d) : null, targetText(d), faultText(d),
		d.needs_start ? _('Gives no values yet: it needs a message from the base that could switch off locked keys, so it is not sent by itself. See the manual.') : null ];

	return E('td', { 'class': 'td' }, [ stateText(d) ].concat(list.filter(function(t) {
		return t;
	}).map(function(t) {
		return E('div', { 'class': 'cbi-value-description' }, [ t ]);
	})));
}

function buttons(list) {
	return E('div', { 'class': 'right', 'style': 'margin-top:1em' }, list);
}

function cancelButton() {
	return E('button', { 'class': 'btn', 'click': ui.hideModal }, _('Cancel'));
}

function warn(text) {
	ui.addNotification(null, E('p', {}, [ text ]), 'warning');
}

/* Saved but not applied, as the pop-ups of the Handsets tab do it. */
function stage() {
	return uci.save().then(function() { return ui.changes.init(); });
}

return baseclass.extend({
	/* The devices' names, for Status > DECT; read again with its settings. */
	loadNames: function() {
		return Promise.resolve(uci.unload(CONF)).then(function() {
			return uci.load(CONF);
		}).catch(function() {});
	},

	/*
	 * Status > DECT: the devices, nothing to press. '' where the ULE service
	 * does not run: other boxes see no change.
	 */
	renderStatus: function(st, ago) {
		var list = st && st.radio === 'up' && st.ule ? st.ule.devices || [] : null;

		if (!list)
			return '';
		return E('div', { 'class': 'cbi-section' }, [
			E('h3', {}, _('Smart home devices')),
			list.length ? E('table', { 'class': 'table' }, [
				E('tr', { 'class': 'tr table-titles' }, [
					E('th', { 'class': 'th' }, _('Device')),
					E('th', { 'class': 'th' }, _('State')),
					E('th', { 'class': 'th' }, _('Readings')),
					E('th', { 'class': 'th' }, _('Last report'))
				])
			].concat(list.map(function(d) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td' }, [ deviceName(d, true) ]),
					stateCell(d, false),
					E('td', { 'class': 'td' }, [ readings(d) ]),
					E('td', { 'class': 'td' }, [ ago(d.seen_ms_ago) ])
				]);
			}))) : E('em', {}, _('No devices yet.')),
			E('p', { 'class': 'cbi-value-description' },
				_('Names, registration and Home Assistant: Network > DECT, Smart home.'))
		]);
	},

	/* null without the MQTT package */
	load: function() {
		return L.resolveDefault(fs.stat(MQTT_BIN), null).then(function(bin) {
			if (!bin)
				return null;
			return Promise.all([
				uci.load(CONF), passwordSet(), readMqtt()
			]).then(function(r) {
				return { password: r[1], live: r[2] };
			});
		});
	},

	/* After an apply: procd acts on new settings only of services it knows. */
	startIfStopped: function(mqtt) {
		if (!mqtt)
			return;
		return L.resolveDefault(callServices(CONF), {}).then(function(res) {
			if (!res || !res[CONF])
				return fs.exec(MQTT_INIT, [ 'start' ]);
		});
	},

	/*
	 * The tab's options in section s of map m. st: state.json, mqtt: what
	 * load() gave, env: settings.js's { ctl, report, ago, readState }.
	 */
	addTab: function(m, s, st, mqtt, env) {
		var devBox = E('div', {}), mqttBox = E('span', {}), pwBox = E('span', {});
		var devices = null, o;

		/* ---- the devices ---- */

		function removeDialog(d) {
			ui.showModal([ _('Remove %s?').format(deviceName(d, mqtt)) ], [
				E('p', {}, _('The base deletes this device\'s key for good. To use the device again it has to be registered anew.')),
				mqtt ? E('p', {}, _('It also disappears from Home Assistant.')) : '',
				buttons([ cancelButton(), ' ', E('button', {
					'class': 'btn cbi-button-negative',
					'click': function() {
						ui.hideModal();
						/* by its number: its place in the list can change */
						return env.ctl('ule-forget id=' + d.id).then(function(r) {
							var sec = mqtt ? section(d.id) : null;

							env.report(r, _('The device is removed.'));
							if (!r.ok)
								return;
							refresh();
							/* its number can come back with another device */
							if (sec) {
								uci.remove(CONF, sec['.name']);
								return stage();
							}
						});
					}
				}, _('Remove')) ])
			]);
		}

		function editDialog(d) {
			var sec = section(d.id) || {}, cls = null;
			var name = E('input', { 'class': 'cbi-input-text', 'type': 'text', 'maxlength': 40,
				'placeholder': '%s %s'.format(kindName(d), d.id) });

			name.value = sec.name || '';
			if (d.kind == 'contact') {
				cls = E('select', { 'class': 'cbi-input-select' }, CLASSES.map(function(c) {
					return E('option', { 'value': c[0] }, c[1]);
				}));
				cls.value = sec['class'] || 'opening';
			}
			ui.showModal([ _('Device %s').format(d.id) ], [
				E('p', {}, _('How Home Assistant shows the device. A name changed there later stays.')),
				E('p', {}, [ E('label', {}, [ _('Name'), ' ', name ]) ]),
				cls ? E('p', {}, [ E('label', {}, [ _('It is on a'), ' ', cls ]) ]) : '',
				buttons([ cancelButton(), ' ', E('button', {
					'class': 'btn cbi-button-positive',
					'click': function() {
						/* one line in the settings file */
						var v = name.value.replace(/[\x00-\x1f\x7f]/g, ' ').trim();
						var sid = sec['.name'];

						/* dect-mqtt's limit, in octets */
						if (unescape(encodeURIComponent(v)).length > 63) {
							name.classList.add('cbi-input-invalid');
							return;
						}
						if (!sid) {
							sid = uci.add(CONF, 'device');
							uci.set(CONF, sid, 'id', d.id);
						}
						if (v)
							uci.set(CONF, sid, 'name', v);
						else
							uci.unset(CONF, sid, 'name');
						if (cls)
							uci.set(CONF, sid, 'class', cls.value);
						ui.hideModal();
						return stage().then(drawDevices);
					}
				}, _('Save')) ])
			]);
		}

		/* Not for a socket that is only to be shown (docs/home-assistant.md). */
		function canClear(d) {
			return standbyEntry(d) && d.standby_clear != 'waiting' &&
				((mqtt ? section(d.id) : null) || {})['switch'] != '0';
		}

		function clearDialog(d) {
			var r = d.standby;

			ui.showModal([ _('Delete the rule of %s?').format(deviceName(d, mqtt)) ], [
				E('p', {}, _('The socket holds this rule for switching itself off: power %s W, time %d s.').format(
					String(r.power / 100), r.seconds)),
				E('p', {}, _('It is deleted in the socket. It cannot be set again from here.')),
				buttons([ cancelButton(), ' ', E('button', {
					'class': 'btn cbi-button-negative',
					'click': function() {
						ui.hideModal();
						return env.ctl('ule-standby-clear id=' + d.id).then(function(r) {
							if (r.reason == 'waiting')
								warn(_('The socket is still busy with something else. Try again in a moment.'));
							else
								env.report(r, _('The rule is being deleted. The result is shown at the socket within a minute.'));
							return refresh();
						});
					}
				}, _('Delete')) ])
			]);
		}

		/* No question: it can be undone, and the load stays as it is. */
		function ledButton(d, state, title) {
			if (d.kind != 'plug' || d.led == state)
				return '';
			return E('button', { 'class': 'btn cbi-button cbi-button-action', 'click': function(ev) {
				ev.preventDefault();
				return env.ctl('ule-led id=%s state=%s'.format(d.id, state)).then(function(r) {
					/* the state column says the rest */
					if (!r.ok)
						env.report(r, '');
					return refresh();
				});
			} }, title);
		}

		/* What seldom changes, to keep the list short. Only shown. */
		function detailsDialog(d) {
			var rows = [
				[ _('Economy temperature'), d.economy == null ? null : celsius(d.economy) ],
				[ _('Comfort temperature'), d.comfort == null ? null : celsius(d.comfort) ],
				[ _('Open window, sensitivity'), d.window ],
				[ _('Open window, duration'), d.window_min == null ? null : _('%d min').format(d.window_min) ],
				[ _('Firmware'), d.firmware ]
			];

			ui.showModal([ deviceName(d, mqtt) ], [
				E('table', { 'class': 'table' }, rows.map(function(r) {
					return E('tr', { 'class': 'tr' }, [
						E('td', { 'class': 'td left' }, [ r[0] ]),
						E('td', { 'class': 'td left' }, [ r[1] == null ? _('not known yet') : String(r[1]) ])
					]);
				})),
				E('p', { 'class': 'cbi-value-description' }, _('As the device reported it last. It cannot be changed here.')),
				buttons([ E('button', { 'class': 'btn', 'click': ui.hideModal }, _('Close')) ])
			]);
		}

		function targetDialog(d) {
			var now = d.wanted != null ? d.wanted : d.target, sel, t;

			sel = E('select', { 'class': 'cbi-input-select' }, [ E('option', { 'value': 'off' }, [ _('off') ]) ]);
			/* dect-stubd knows the target from before */
			if (now == 'off')
				sel.appendChild(E('option', { 'value': 'heat' }, [ _('on again, as before') ]));
			for (t = 80; t <= 280; t += 5)
				sel.appendChild(E('option', { 'value': String(t) }, [ celsius(t) ]));
			sel.value = now == 'off' ? 'heat' : String(typeof(now) == 'number' && now >= 80 && now <= 280 ? now : 200);
			ui.showModal([ _('Target for %s').format(deviceName(d, mqtt)) ], [
				E('p', {}, _('The device sleeps and fetches the target at its next report, usually within 16 minutes. If its wheel is turned after this, that counts.')),
				E('p', {}, [ E('label', {}, [ _('Target'), ' ', sel ]) ]),
				buttons([ cancelButton(), ' ', E('button', {
					'class': 'btn cbi-button-positive',
					'click': function() {
						ui.hideModal();
						return env.ctl(isNaN(sel.value) ? 'ule-target id=%s mode=%s'.format(d.id, sel.value) :
							'ule-target id=%s temp=%d'.format(d.id, +sel.value)).then(function(r) {
							if (r.reason == 'no-target' || r.reason == 'not-known')
								warn(_('The target from before is not known. Set a temperature.'));
							else
								env.report(r, _('The target waits for the radiator controller.'));
							return refresh();
						});
					}
				}, _('Set')) ])
			]);
		}

		function drawDevices() {
			var rows;

			if (!devices) {
				dom.content(devBox, E('em', {}, _('The service for these devices is not running.')));
				return;
			}
			if (!devices.length) {
				dom.content(devBox, E('em', {}, _('No devices yet.')));
				return;
			}
			rows = devices.map(function(d) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td' }, [ E('strong', {}, [ deviceName(d, mqtt) ]), E('br'),
						E('small', {}, [ '%s, %s'.format(kindName(d), d.id) ].concat(d.kind == 'thermostat' ? [ E('br'),
							E('a', { 'href': '#', 'click': function(ev) { ev.preventDefault(); detailsDialog(d); } }, _('Details')) ] : [])) ]),
					stateCell(d, true),
					E('td', { 'class': 'td' }, [ readings(d) ]),
					E('td', { 'class': 'td' }, [ env.ago(d.seen_ms_ago) ]),
					E('td', { 'class': 'td right' }, [
						d.kind == 'thermostat' ? E('button', { 'class': 'btn cbi-button cbi-button-action',
							'click': function(ev) { ev.preventDefault(); targetDialog(d); } }, _('Set…')) : '', ' ',
						ledButton(d, 'on', _('LED on')), ' ', ledButton(d, 'off', _('LED off')), ' ',
						canClear(d) ? E('button', { 'class': 'btn cbi-button cbi-button-negative',
							'click': function(ev) { ev.preventDefault(); clearDialog(d); } }, _('Delete rule…')) : '', ' ',
						mqtt ? E('button', { 'class': 'btn cbi-button cbi-button-edit',
							'click': function(ev) { ev.preventDefault(); editDialog(d); } }, _('Edit')) : '', ' ',
						E('button', { 'class': 'btn cbi-button cbi-button-negative',
							'click': function(ev) { ev.preventDefault(); removeDialog(d); } }, _('Remove'))
					])
				]);
			});
			dom.content(devBox, E('table', { 'class': 'table cbi-section-table' }, [
				E('tr', { 'class': 'tr table-titles' }, [
					E('th', { 'class': 'th' }, _('Device')),
					E('th', { 'class': 'th' }, _('State')),
					E('th', { 'class': 'th' }, _('Readings')),
					E('th', { 'class': 'th' }, _('Last report')),
					E('th', { 'class': 'th' }, '')
				])
			].concat(rows)));
		}

		function takeState(state) {
			devices = state && state.radio === 'up' && state.ule ? state.ule.devices || [] : null;
			drawDevices();
		}

		/* ---- the broker ---- */

		function drawMqtt() {
			var live = mqtt.live, j = live.status, text;

			if (!live.running)
				text = uci.get(CONF, 'mqtt', 'enabled') == '1' ?
					_('Not running. The system log says why.') : _('Off');
			else if (!j)
				text = _('Starting…');
			else if (!j.connected)
				text = j.error ? _('Not connected: %s').format(j.error) : _('Connecting…');
			else if (!j.base)
				text = _('Connected, but the service for the devices is not running.');
			else
				text = j.since ? _('Connected since %s').format(new Date(j.since * 1000).toLocaleString()) : _('Connected');
			dom.content(mqttBox, [ text ]);
		}

		function storePassword(v, done) {
			return fs.write(MQTT_PASSWD, v, 384 /* 0600 */).then(function() {
				/* it is in no configuration, so nothing else tells the service */
				return fs.exec(MQTT_INIT, [ 'reload' ]);
			}).then(function(r) {
				if (r.code)
					throw new Error((r.stderr || String(r.code)).trim());
				ui.addNotification(null, E('p', {}, done), 'info');
			}).catch(function(e) {
				warn(_('Not done: %s').format(e.message || String(e)));
			}).then(passwordSet).then(function(set) {
				mqtt.password = set;
				drawPassword();
			});
		}

		function passwordDialog() {
			var input = E('input', { 'class': 'cbi-input-text', 'type': 'password', 'autocomplete': 'new-password' });

			ui.showModal(_('Password for the broker'), [
				E('p', {}, _('Of the user this box has on the MQTT broker. It counts at once. The page cannot show it again.')),
				E('p', {}, [ input ]),
				buttons([ cancelButton(), ' ', E('button', {
					'class': 'btn cbi-button-positive',
					'click': function() {
						var v = input.value;

						if (!v || (/[\x00-\x1f\x7f]/).test(v) || unescape(encodeURIComponent(v)).length > 255) {
							input.classList.add('cbi-input-invalid');
							return;
						}
						ui.hideModal();
						return storePassword(v + '\n', _('The password is stored.'));
					}
				}, _('Save')) ])
			]);
			input.focus();
		}

		function passwordRemoveDialog() {
			ui.showModal(_('Remove the password?'), [
				E('p', {}, _('The box then logs in without one. Most brokers refuse that.')),
				buttons([ cancelButton(), ' ', E('button', {
					'class': 'btn cbi-button-negative',
					'click': function() {
						ui.hideModal();
						return storePassword('', _('The password is removed.'));
					}
				}, _('Remove')) ])
			]);
		}

		function drawPassword() {
			dom.content(pwBox, [
				mqtt.password ? _('set') : _('not set'), ' ',
				E('button', { 'class': 'btn cbi-button cbi-button-action',
					'click': function(ev) { ev.preventDefault(); passwordDialog(); } },
					mqtt.password ? _('Change…') : _('Set…')), ' ',
				mqtt.password ? E('button', { 'class': 'btn cbi-button cbi-button-negative',
					'click': function(ev) { ev.preventDefault(); passwordRemoveDialog(); } }, _('Remove')) : ''
			]);
		}

		function refresh() {
			return Promise.all([ env.readState(), mqtt ? readMqtt() : null ]).then(function(r) {
				takeState(r[0]);
				if (mqtt) {
					mqtt.live = r[1];
					drawMqtt();
				}
			});
		}

		/* An option of section sid in another configuration or section. */
		function other(conf, sid, name, cls, title, descr) {
			var opt = s.taboption('smarthome', cls, '_%s_%s'.format(sid, name), title, descr);

			opt.cfgvalue = function() { return uci.get(conf, sid, name); };
			opt.write = function(id, v) { uci.set(conf, sid, name, v); };
			opt.remove = function() { uci.unset(conf, sid, name); };
			return opt;
		}

		/* ---- the tab ---- */

		o = other('opendectcell', 'ule', 'enabled', form.Flag, _('Use smart home devices'),
			_('FRITZ!Smart sockets, door or window contacts and radiator controllers (DECT-ULE). Needs the DECT base (General); the box then transmits all the time.'));
		o.rmempty = false;
		o.onchange = function(ev, sid, v) {
			var self = this, base = m.lookupOption('enabled', 'main')[0];

			if (v != '1')
				return;
			ui.showModal(_('Switch on the DECT base for good?'), [
				E('p', {}, _('The box then transmits all the time, also after a restart, as every DECT base does. "Enable the DECT base" is ticked with it.')),
				buttons([
					E('button', { 'class': 'btn', 'click': function() {
						self.getUIElement(sid).setValue('0');
						ui.hideModal();
					} }, _('Cancel')), ' ',
					E('button', { 'class': 'btn cbi-button-positive', 'click': function() {
						base.getUIElement('main').setValue('1');
						ui.hideModal();
					} }, _('Yes, with Save & Apply'))
				])
			]);
		};

		o = s.taboption('smarthome', form.DummyValue, '_ule_devices', _('Devices'));
		o.cfgvalue = function() { return devBox; };

		o = s.taboption('smarthome', form.Button, '_ule_register', _('New device'),
			_('Opens the registration for the registration window (Handsets). Then start the registration at the device; it asks for no PIN.'));
		o.inputtitle = _('Register a device');
		o.inputstyle = 'action';
		o.onclick = function() {
			if (!devices) {
				warn(_('The service for these devices is not running.'));
				return;
			}
			return env.ctl('register-window').then(function(r) {
				env.report(r, _('Registration is open for %s s. Start it at the device now.')
					.format(uci.get('opendectcell', 'main', 'regwindow') || '120'));
			});
		};

		takeState(st);
		if (mqtt) {
			o = other(CONF, 'mqtt', 'enabled', form.Flag, _('Show them in Home Assistant'),
				_('Over an MQTT broker in your network, which Home Assistant uses too. The devices appear there by themselves.'));
			o.rmempty = false;

			o = s.taboption('smarthome', form.DummyValue, '_mqtt_state', _('Connection'));
			o.cfgvalue = function() { return mqttBox; };

			o = other(CONF, 'mqtt', 'host', form.Value, _('Broker'),
				_('Its address, or its name if this box can resolve it. With TLS the name in its certificate.'));
			o.datatype = 'host';
			o.rmempty = false;
			o.depends('_mqtt_enabled', '1');
			o.retain = true;

			o = other(CONF, 'mqtt', 'port', form.Value, _('Port'), _('Usually 1883, with TLS 8883.'));
			o.datatype = 'port';
			o.placeholder = '1883';
			o.depends('_mqtt_enabled', '1');
			o.retain = true;

			o = other(CONF, 'mqtt', 'username', form.Value, _('User name'),
				_('A user of its own on the broker, not Home Assistant\'s. Empty: a broker without a login.'));
			o.depends('_mqtt_enabled', '1');
			o.retain = true;

			o = s.taboption('smarthome', form.DummyValue, '_mqtt_password', _('Password'));
			o.cfgvalue = function() { return pwBox; };
			o.depends('_mqtt_enabled', '1');

			o = other(CONF, 'mqtt', 'tls', form.Flag, _('Encrypt (TLS)'),
				_('Off, the password and all values cross the network in clear: only for a network you trust.'));
			o.depends('_mqtt_enabled', '1');
			o.retain = true;

			o = other(CONF, 'mqtt', 'ca_file', form.Value, _('CA certificate'),
				_('Only for a broker with its own certificate authority: a PEM file on this box, readable for all users. Empty: the usual public CAs (package ca-bundle).'));
			o.depends({ '_mqtt_enabled': '1', '_mqtt_tls': '1' });
			o.retain = true;

			o = other(CONF, 'mqtt', 'heating_from', form.Value, _('Heating from valve position'),
				_('In percent, 1 to 100, for all radiator controllers. From this valve position on Home Assistant shows them as heating, below it as idle. Empty: 5.'));
			o.placeholder = '5';
			o.validate = function(sid, v) {
				/* as the init script takes it */
				return !v || /^([1-9][0-9]?|100)$/.test(v) || _('A whole number from 1 to 100');
			};
			o.depends('_mqtt_enabled', '1');
			o.retain = true;

			drawMqtt();
			drawPassword();
		}
		poll.add(refresh, REFRESH_S);
	}
});
