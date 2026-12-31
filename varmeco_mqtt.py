#!/usr/bin/env python3
"""Exportiert die Telemetrie der Heizungssteuerung per MQTT (nur lesend, mit Home-Assistant-Discovery).

Einstellungen ueber Umgebungsvariablen: MQTT_HOST, MQTT_PORT, MQTT_USER, MQTT_PASSWORD, MQTT_INTERVAL.
"""
import json
import os
import re
import sys
import time

import paho.mqtt.client as mqtt

STATUS_FILE = '/run/varmeco_status.json'
BASE = 'varmeco'
AVAIL = BASE + '/availability'
STATE = BASE + '/state'
MAX_AGE_S = 60
DEVICE = {'identifiers': ['varmeco_014'], 'name': 'Heizung', 'manufacturer': 'Varmeco', 'model': 'System 014-2'}

# Einzelwerte: (Name, JSON-Pfad, Einheit)
VALUES = [
    ('FWE Solltemperatur', 'fws.soll', '°C'),
    ('FWE Durchfluss', 'fws.flow', 'L/min'),
    ('Heizkreis 1 Vorlauf Soll', 'hg1.soll', '°C'),
    ('Heizkreis 2 Vorlauf Soll', 'hg2.soll', '°C'),
    ('WQ1 Sperrzeit', 'wq.lock_s', 's'),
    ('Party Restzeit', 'party.rest_s', 's'),
]


# Umbenannte Fuehler behalten ihre bisherige ID, damit Home Assistant keine neuen Entitaeten anlegt
FRUEHERE_NAMEN = {'Puffer Kopf': 'Puffer oben', 'Puffer Kuppel': 'Puffer unten'}


def slug(name):
    return re.sub(r'[^a-z0-9]+', '_', name.lower()).strip('_')


def read_status():
    """Liefert den aktuellen Status oder None, wenn er fehlt, defekt oder veraltet ist."""
    try:
        with open(STATUS_FILE, encoding='utf-8') as f:
            data = json.load(f)
        return data if abs(time.time() - data['ts']) < MAX_AGE_S else None
    except (OSError, ValueError, KeyError, TypeError):
        return None


def discovery(data):
    """Erzeugt (Topic, Konfiguration) fuer alle Home-Assistant-Entitaeten."""
    def entity(component, name, template, extra=None, valid=None):
        uid = 'varmeco_' + slug(FRUEHERE_NAMEN.get(name, name))
        cfg = {'name': name, 'unique_id': uid, 'device': DEVICE, 'state_topic': STATE,
               'value_template': template, 'availability_mode': 'all',
               'availability': [{'topic': AVAIL}]}
        if valid:
            cfg['availability'].append({'topic': STATE, 'value_template': valid})
        cfg.update(extra or {})
        return 'homeassistant/%s/%s/config' % (component, uid), cfg

    for i, t in enumerate(data['temperatures']):
        yield entity('sensor', t['name'], '{{ value_json.temperatures[%d].value }}' % i,
                     {'unit_of_measurement': '°C', 'device_class': 'temperature', 'state_class': 'measurement'},
                     "{{ 'online' if value_json.temperatures[%d].valid else 'offline' }}" % i)
    for i, o in enumerate(data['outputs']):
        if o['kind'] == 'pump':
            yield entity('sensor', o['name'], '{{ value_json.outputs[%d].value }}' % i,
                         {'unit_of_measurement': '%', 'state_class': 'measurement'})
        else:
            yield entity('binary_sensor', o['name'],
                         "{{ 'ON' if value_json.outputs[%d].value > 0 else 'OFF' }}" % i)
    yield entity('binary_sensor', 'Party-Modus', "{{ 'ON' if value_json.party.on else 'OFF' }}")
    for name, path, unit in VALUES:
        yield entity('sensor', name, '{{ value_json.%s }}' % path, {'unit_of_measurement': unit})


def main():
    host = os.environ.get('MQTT_HOST', 'localhost')
    port = int(os.environ.get('MQTT_PORT', '1883'))
    interval = max(1.0, float(os.environ.get('MQTT_INTERVAL', '10')))

    # paho-mqtt 2.x verlangt die Angabe der Callback-Version, 1.x kennt sie nicht
    if hasattr(mqtt, 'CallbackAPIVersion'):
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id='varmeco')
    else:
        client = mqtt.Client(client_id='varmeco')
    if os.environ.get('MQTT_USER'):
        client.username_pw_set(os.environ['MQTT_USER'], os.environ.get('MQTT_PASSWORD'))
    client.will_set(AVAIL, 'offline', retain=True)

    announce = [True]  # nach jedem (Neu-)Verbinden die Discovery erneut senden

    def on_connect(*args):
        announce[0] = True

    client.on_connect = on_connect
    client.connect_async(host, port)
    client.loop_start()
    print('MQTT-Export an %s:%d' % (host, port), file=sys.stderr)

    try:
        while True:
            if client.is_connected():
                data = read_status()
                if data:
                    if announce[0]:
                        for topic, cfg in discovery(data):
                            client.publish(topic, json.dumps(cfg), retain=True)
                        announce[0] = False
                    client.publish(STATE, json.dumps(data), retain=True)
                client.publish(AVAIL, 'online' if data else 'offline', retain=True)
            time.sleep(interval)
    finally:
        client.publish(AVAIL, 'offline', retain=True)
        client.disconnect()
        client.loop_stop()


if __name__ == '__main__':
    main()
