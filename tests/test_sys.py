"""Check routing without running any real session or network actions."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class SysRouting(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.bin = self.root / '.local/bin'
        self.bin.mkdir(parents=True)
        shutil.copy2(ROOT / 'sys', self.bin / 'sys')
        shutil.copytree(ROOT / 'lib', self.bin / 'lib')
        self.env = dict(os.environ, HOME=str(self.root), XDG_RUNTIME_DIR=str(self.root),
                        XDG_CACHE_HOME=str(self.root / "cache"),
                        PATH=f'{self.bin}:/usr/bin:/bin')
        for name in ('systemctl', 'hyprshutdown', 'busctl', 'idle-menu',
                     'power-menu', 'lock-menu', 'lock-session.sh', 'vpn',
                     'vpnwatch', 'wifi-doctor', 'audio-doctor', 'bluetooth-doctor',
                     'network-doctor.sh', 'custom-doctor', 'wpctl', 'pactl', 'nmcli',
                     'bluetoothctl', 'brightnessctl', 'hyprctl', 'nordvpn',
                     'upower', 'yay', 'sudo', 'pacman', 'timedatectl', 'systemd-run', 'slurp', 'screenfreeze', 'grim', 'satty', 'layout-menu', 'screenshot-menu', 'screenrecord-menu', 'sys-settings'):
            script = self.bin / name
            script.write_text('#!/usr/bin/env python3\nimport json, os, sys\n'
                              'print(json.dumps([os.path.basename(sys.argv[0]), *sys.argv[1:]]))\n'
                              'sys.exit(int(os.environ.get("MOCK_EXIT", "0")))\n')
            script.chmod(0o755)

    def run_sys(self, *args):
        return subprocess.run([str(self.bin / 'sys'), *args], env=self.env,
                              capture_output=True, text=True)

    def assert_route(self, args, expected):
        result = self.run_sys(*args)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout), expected)

    def test_short_and_grouped(self):
        actions = {
            'lock': ('lock', ['lock-session.sh']),
            'suspend': ('lock', ['systemctl', 'suspend']),
            'hibernate': ('lock', ['systemctl', 'hibernate']),
            'logout': ('lock', ['hyprshutdown']),
            'reboot': ('lock', ['hyprshutdown', '--top-label', 'Rebooting...', '--post-cmd', 'systemctl reboot']),
            'shutdown': ('lock', ['hyprshutdown', '--top-label', 'Shutting down...', '--post-cmd', 'systemctl poweroff']),
            'keepawake': ('idle', ['systemctl', '--user', 'start', 'sys-idle-inhibit.service']),
            'allowidle': ('idle', ['systemctl', '--user', 'stop', 'sys-idle-inhibit.service']),
        }
        for profile in ('performance', 'balanced', 'powersaver', 'power-saver'):
            actions[profile] = ('power', ['busctl', 'set-property',
                'net.hadess.PowerProfiles', '/net/hadess/PowerProfiles',
                'net.hadess.PowerProfiles', 'ActiveProfile', 's',
                'power-saver' if profile == 'powersaver' else profile])
        for action, (group, expected) in actions.items():
            with self.subTest(action=action):
                self.assert_route([action], expected)
                self.assert_route([group, action], expected)
        for group in ('lock', 'power', 'idle', 'layout', 'screenshot'):
            self.assert_route([group, 'menu'], [group + '-menu'])
        for group in ('power', 'idle', 'layout', 'screenshot'):
            self.assert_route([group], [group + '-menu'])

    def test_settings_launcher(self):
        self.assert_route(['settings'], ['sys-settings'])
        self.assert_route(['settings', '--dump'], ['sys-settings', '--dump'])

    def test_vpn_and_doctors(self):
        for state in ('on', 'off'):
            self.assert_route(['vpn', state], ['vpn', state])
            self.assert_route(['vpn', 'watch', state], ['vpnwatch', state])
        for topic in ('wifi', 'audio', 'bluetooth', 'network', 'custom'):
            helper = topic + ('-doctor.sh' if topic == 'network' else '-doctor')
            self.assert_route(['doctor', topic, 'argument with spaces', '--flag'],
                              [helper, 'argument with spaces', '--flag'])

    def test_absolute_volume(self):
        for value in ('0', '80', '100', '80%', '100%'):
            for args in [('volume', value), ('audio', 'volume', value), ('audio:volume', value)]:
                self.assert_route(args, ['wpctl', 'set-volume', '-l', '1',
                                        '@DEFAULT_AUDIO_SINK@', value.rstrip('%') + '%'])
        for value in ('-1', '101', '1000', 'loud', '80%+', '80%-', '', '80.5'):
            result = self.run_sys('volume', value)
            self.assertEqual(result.returncode, 2)
            self.assertEqual(result.stdout, '')
        self.env['MOCK_EXIT'] = '42'
        self.assertEqual(self.run_sys('volume', '80').returncode, 42)

    def test_explicit_aliases(self):
        routes = {
            ('vol', '80'): ['wpctl', 'set-volume', '-l', '1', '@DEFAULT_AUDIO_SINK@', '80%'],
            ('aud', 'out', 'auto'): ['wpctl', 'clear-default', '0'],
            ('aud', 'in', 'auto'): ['wpctl', 'clear-default', '1'],
            ('aud', 'vol', '80'): ['wpctl', 'set-volume', '-l', '1', '@DEFAULT_AUDIO_SINK@', '80%'],
            ('audio', 'out', 'speaker with spaces'): ['pactl', 'set-default-sink', 'speaker with spaces'],
            ('audio', 'in', 'mic'): ['pactl', 'set-default-source', 'mic'],
            ('bright', '50'): ['brightnessctl', '--class=backlight', 'set', '50%'],
            ('bright', '50%'): ['brightnessctl', '--class=backlight', 'set', '50%'],
            ('bright', 'down'): ['brightnessctl', '--class=backlight', 'set', '5%-'],
            ('rec', 'stop'): ['systemctl', '--user', 'stop', 'sys-record.service'],
            ('shot', 'menu'): ['screenshot-menu'],
        }
        for args, expected in routes.items():
            with self.subTest(args=args):
                self.assert_route(args, expected)
                self.assert_route([args[0] + ':' + args[1], *args[2:]], expected)
        self.assert_route(['shot'], ['screenshot-menu'])
        self.assert_route(['rec'], ['screenrecord-menu'])
        self.env['MOCK_EXIT'] = '42'
        self.assertEqual(self.run_sys('vol', '80').returncode, 42)

    def test_new_routes(self):
        routes = {
            ('audio', 'mute'): ['wpctl', 'set-mute', '@DEFAULT_AUDIO_SOURCE@', '1'],
            ('audio', 'unmute'): ['wpctl', 'set-mute', '@DEFAULT_AUDIO_SOURCE@', '0'],
            ('audio', 'deafen'): ['wpctl', 'set-mute', '@DEFAULT_AUDIO_SINK@', '1'],
            ('audio', 'undeafen'): ['wpctl', 'set-mute', '@DEFAULT_AUDIO_SINK@', '0'],
            ('audio', 'status'): ['wpctl', 'status'],
            ('audio', 'output', 'speaker name'): ['pactl', 'set-default-sink', 'speaker name'],
            ('audio', 'input', 'mic'): ['pactl', 'set-default-source', 'mic'],
            ('audio', 'output', 'auto'): ['wpctl', 'clear-default', '0'],
            ('audio', 'input', 'auto'): ['wpctl', 'clear-default', '1'],
            ('net', 'connect', 'Cafe: Wi-Fi'): ['nmcli', '--ask', 'device', 'wifi', 'connect', 'Cafe: Wi-Fi'],
            ('net', 'wifi', 'off'): ['nmcli', 'radio', 'wifi', 'off'],
            ('net', 'scan'): ['nmcli', 'device', 'wifi', 'list', '--rescan', 'yes'],
            ('bluetooth', 'on'): ['bluetoothctl', 'power', 'on'],
            ('bluetooth', 'connect', 'AA:BB:CC:DD:EE:FF'): ['bluetoothctl', 'connect', 'AA:BB:CC:DD:EE:FF'],
            ('brightness', 'set', '50%'): ['brightnessctl', '--class=backlight', 'set', '50%'],
            ('brightness', 'down'): ['brightnessctl', '--class=backlight', 'set', '5%-'],
            ('brightness', 'keyboard', 'set', '50%'): ['brightnessctl', '--device=*::kbd_backlight', 'set', '50%'],
            ('brightness', 'keyboard', 'up'): ['brightnessctl', '--device=*::kbd_backlight', 'set', '+10%'],
            ('brightness', 'keyboard', 'down'): ['brightnessctl', '--device=*::kbd_backlight', 'set', '10%-'],
            ('brightness', 'keyboard', 'status'): ['brightnessctl', '-m', '--device=*::kbd_backlight', 'info'],
            ('nightlight', 'on'): ['hyprctl', 'hyprsunset', 'temperature', '4000'],
            ('nightlight', 'off'): ['hyprctl', 'hyprsunset', 'identity'],
            ('record', 'stop'): ['systemctl', '--user', 'stop', 'sys-record.service'],
        }
        for args, expected in routes.items():
            with self.subTest(args=args):
                self.assert_route(args, expected)
                self.assert_route([args[0] + ':' + args[1], *args[2:]], expected)
        self.assert_route(['record'], ['screenrecord-menu'])
        self.env['MOCK_EXIT'] = '42'
        for args in routes:
            self.assertEqual(self.run_sys(*args).returncode, 42, args)

    def hypr_mock(self, data):
        (self.bin / 'hyprctl').write_text(
            '#!/usr/bin/env python3\nimport json, sys\n'
            f'print(json.dumps({data!r}) if sys.argv[1] != "eval" else json.dumps(sys.argv[1:]))\n')

    def test_layout_and_display(self):
        self.hypr_mock({'id': -99, 'name': 'work', 'tiledLayout': 'scrolling'})
        self.assertEqual(self.run_sys('layout', 'status').stdout, 'scrolling\n')
        result = self.run_sys('layout', 'master')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('workspace = "work", layout = "master"', json.loads(result.stdout)[1])
        self.hypr_mock([{'name': 'eDP-1'}, {'name': 'DP-1'}])
        for mode in ('internal', 'external', 'extend', 'mirror'):
            result = self.run_sys('display', mode)
            self.assertEqual(result.returncode, 0, result.stderr)
            code = json.loads(result.stdout)[1]
            self.assertIn('disabled = false', code)
            if mode in ('internal', 'external'):
                self.assertLess(code.index('disabled = false'), code.index('disabled = true'))
            if mode == 'mirror':
                self.assertIn("mirror = 'eDP-1'", code)
        self.hypr_mock([{'name': 'eDP-1'}])
        for mode in ('external', 'mirror'):
            result = self.run_sys('display', mode)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(result.stdout, '')
        self.hypr_mock([{'name': "bad'; code"}])
        self.assertNotEqual(self.run_sys('display', 'extend').returncode, 0)

    def test_disconnect_uses_ssid_not_profile_name(self):
        (self.bin / 'nmcli').write_text(
            '#!/usr/bin/env python3\nimport json, sys\n'
            'args = sys.argv[1:]\n'
            'if args == ["-g", "UUID", "connection", "show", "--active"]: print("uuid-wifi\\nuuid-wired")\n'
            'elif "connection.type" in args: print("802-11-wireless" if args[-1] == "uuid-wifi" else "802-3-ethernet")\n'
            'elif "802-11-wireless.ssid" in args: print("Cafe: Wi-Fi")\n'
            'else: print(json.dumps(["nmcli", *args]))\n')
        self.assert_route(['net', 'disconnect', 'Cafe: Wi-Fi'], ['nmcli', 'connection', 'down', 'uuid', 'uuid-wifi'])
        result = self.run_sys('net', 'disconnect', 'other')
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, '')

    def test_record_start_and_cancel(self):
        self.set_output('systemctl', 'inactive')
        self.set_output('slurp', '10,20 640x480')
        result = self.run_sys('record', 'start', 'audio')
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.splitlines()
        command = json.loads(lines[0])
        self.assertIn('--property=KillSignal=SIGINT', command)
        self.assertIn('-a', command)
        self.assertIn('10,20 640x480', command)
        self.assertTrue(Path(lines[1]).is_file())
        self.set_output('slurp', '', 1)
        result = self.run_sys('record', 'start')
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, '')
        self.set_output('systemctl', 'active')
        self.assertNotEqual(self.run_sys('record', 'start').returncode, 0)

    def test_battery_readout(self):
        self.set_output('upower', '  present: yes\n  percentage: 73.5%')
        for args in [('bat',), ('battery',)]:
            result = self.run_sys(*args)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout, '73.5%\n')
        self.set_output('upower', 'present: no\npercentage: 0%')
        self.assertNotEqual(self.run_sys('bat').returncode, 0)
        self.set_output('upower', 'present: yes\npercentage: unknown')
        self.assertNotEqual(self.run_sys('bat').returncode, 0)
        self.set_output('upower', '', 42)
        self.assertEqual(self.run_sys('bat').returncode, 42)

    def test_battery_info(self):
        base = '/org/freedesktop/UPower/devices/'
        def fixture(details):
            (self.bin / 'upower').write_text(
                '#!/usr/bin/env python3\nimport sys\n'
                f'details = {details!r}\n'
                'if sys.argv[1:] == ["-e"]: print("\\n".join(details))\n'
                'else: print(details[sys.argv[2]])\n')
        fixture({base + 'battery_BAT0': 'power supply: yes\npresent: yes\nenergy-full: 45 Wh\nenergy-full-design: 60 Wh\ncharge-cycles: 165',
                 base + 'battery_BAT1': 'power supply: yes\npresent: yes\ncapacity: 80.25%',
                 base + 'battery_mouse': 'power supply: no\npresent: yes\ncapacity: 99%'})
        result = self.run_sys('bat', 'info')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('Health: 75.0% of design capacity', result.stdout)
        self.assertIn('Health: 80.2% of design capacity', result.stdout)
        self.assertIn('charge-cycles: 165', result.stdout)
        self.assertNotIn('battery_mouse', result.stdout)
        fixture({base + 'battery_BAT0': 'power supply: yes\npresent: yes\nenergy-full-design: 0 Wh'})
        self.assertIn('Health: unknown', self.run_sys('battery', 'info').stdout)
        fixture({})
        self.assertNotEqual(self.run_sys('bat', 'info').returncode, 0)

    def test_timezone(self):
        for args in [('timezone',), ('tz',), ('tz', 'status')]:
            self.assert_route(args, ['timedatectl', 'show', '--property=Timezone', '--value'])
        self.assert_route(['tz', 'list'], ['timedatectl', '--no-pager', 'list-timezones'])
        self.set_output('timedatectl', 'Europe/Zurich\nAmerica/New_York\nUTC')
        for args in [('timezone', 'Europe/Zurich'), ('tz', 'America/New_York'),
                     ('tz', 'set', 'UTC'), ('tz:set', 'Europe/Zurich')]:
            self.assert_route(args, ['sudo', 'timedatectl', 'set-timezone', args[-1]])
        for zone in ('Europe/Unknown', '--help', 'Zurich', 'UTC\nEurope/Zurich'):
            result = self.run_sys('tz', zone)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(result.stdout, '')
        self.env['MOCK_EXIT'] = '42'
        self.assertEqual(self.run_sys('tz', 'UTC').returncode, 42)
        self.set_output('timedatectl', '', 42)
        result = self.run_sys('tz', 'UTC')
        self.assertEqual(result.returncode, 42)
        self.assertEqual(result.stdout, '')

    def test_update_authentication_and_answers(self):
        result = self.run_sys('update')
        self.assertEqual(result.returncode, 0, result.stderr)
        calls = [json.loads(line) for line in result.stdout.splitlines()]
        self.assertEqual(calls, [
            ['sudo', '-v'],
            ['yay', '-Syu', '--devel', '--noconfirm', '--sudo', 'sudo', '--sudoloop',
             '--answerclean', 'None', '--answerdiff', 'None', '--answeredit', 'None',
             '--answerupgrade', 'None', '--noremovemake', '--norebuild']])
        self.env['MOCK_EXIT'] = '42'
        result = self.run_sys('update')
        self.assertEqual(result.returncode, 42)
        self.assertEqual(json.loads(result.stdout), ['sudo', '-v'])
        self.set_output('sudo', '', 0)
        result = self.run_sys('update')
        self.assertEqual(result.returncode, 42)
        self.assertIn('yay', result.stdout)

    def test_update_package_rebuild(self):
        result = self.run_sys('update', 'example-git')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual([json.loads(line) for line in result.stdout.splitlines()], [
            ['sudo', '-v'],
            ['yay', '-S', 'example-git', '--rebuildtree', '--answerclean', 'All',
             '--sudoloop', '--noconfirm', '--sudo', 'sudo', '--answerdiff', 'None',
             '--answeredit', 'None', '--answerupgrade', 'None', '--noremovemake']])
        result = self.run_sys('update', 'example')
        self.assertEqual(json.loads(result.stdout.splitlines()[1])[2], 'example')
        self.env['MOCK_EXIT'] = '42'
        result = self.run_sys('update', 'example-git')
        self.assertEqual(result.returncode, 42)
        self.assertEqual(json.loads(result.stdout), ['sudo', '-v'])
        self.set_output('sudo', '', 0)
        self.assertEqual(self.run_sys('update', 'example-git').returncode, 42)

    def test_network_status_table(self):
        self.set_output('nmcli', """GENERAL.DEVICE:wlan0
GENERAL.TYPE:wifi
GENERAL.STATE:100 (connected)
GENERAL.CONNECTION:Cafe: Wi-Fi
IP4.ADDRESS[1]:192.0.2.1/24
IP4.ADDRESS[2]:192.0.2.2/24
IP6.ADDRESS[1]:fe80::1/64

GENERAL.DEVICE:eth0
GENERAL.TYPE:ethernet
GENERAL.STATE:30 (disconnected)
GENERAL.CONNECTION:--""")
        result = self.run_sys('net', 'status')
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.splitlines()
        self.assertEqual(len(lines), 3)
        self.assertEqual(lines[0].split(), ['DEVICE', 'TYPE', 'STATE', 'CONNECTION', 'IPv4', 'IPv6'])
        self.assertIn('Cafe: Wi-Fi', lines[1])
        self.assertIn('192.0.2.1/24, 192.0.2.2/24', lines[1])
        self.assertIn('fe80::1/64', lines[1])
        self.assertNotIn('GENERAL.', result.stdout)
        self.assertNotIn('\t', result.stdout)
        self.assertRegex(lines[2], r'eth0 +ethernet +disconnected +-- +- +-$')
        self.set_output('nmcli', '', 42)
        result = self.run_sys('net', 'status')
        self.assertEqual(result.returncode, 42)
        self.assertEqual(result.stdout, '')

    def test_overview_partial_failure(self):
        self.set_output('busctl', 's "balanced"')
        self.set_output('systemctl', 'inactive')
        self.assertEqual(self.run_sys('status').returncode, 0)
        self.set_output('nordvpn', 'backend unavailable', 1)
        result = self.run_sys('status')
        self.assertEqual(result.returncode, 1)
        self.assertIn('Power: balanced', result.stdout)
        self.assertIn('VPN: unavailable', result.stdout)

    def test_screenshot_cancellation_and_capture_failure(self):
        self.set_output('screenfreeze', '')
        self.set_output('slurp', '', 1)
        result = self.run_sys('screenshot', 'region')
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn('grim', result.stdout)
        self.assertNotIn('satty', result.stdout)
        self.set_output('slurp', '10,20 640x480')
        self.set_output('grim', '', 42)
        result = self.run_sys('screenshot', 'region')
        self.assertEqual(result.returncode, 42, result.stderr)
        self.assertNotIn('satty', result.stdout)
        self.hypr_mock([])
        result = self.run_sys('screenshot', 'window', '0x123')
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn('satty', result.stdout)

    def test_bluetooth_actions_exit_on_completion(self):
        (self.bin / 'bluetoothctl').write_text(
            '#!/usr/bin/env python3\nimport os, sys, time\n'
            '# Model BlueZ: its --timeout keeps running after success.\n'
            'if "--timeout" in sys.argv: time.sleep(10)\n'
            'print("Operation completed")\n'
            'sys.exit(int(os.environ.get("MOCK_EXIT", "0")))\n')
        for action in ('connect', 'disconnect'):
            for status in (0, 42):
                self.env['MOCK_EXIT'] = str(status)
                result = subprocess.run(
                    [str(self.bin / 'sys'), 'bt', action, 'AA:BB:CC:DD:EE:FF'],
                    env=self.env, capture_output=True, text=True, timeout=2)
                self.assertEqual(result.returncode, status, result.stderr)
                self.assertIn('Operation completed', result.stdout)

    def test_bluetooth_numbered_devices(self):
        (self.bin / 'bluetoothctl').write_text(
            '#!/usr/bin/env python3\nimport json, sys\n'
            'if sys.argv[1:] == ["devices"]: print("Device AA:BB:CC:DD:EE:01 My Headphones\\nDevice AA:BB:CC:DD:EE:02 Desk Speaker")\n'
            'elif sys.argv[1:] == ["--timeout", "10", "scan", "on"]: pass\n'
            'else: print(json.dumps(["bluetoothctl", *sys.argv[1:]]))\n')
        result = self.run_sys('bt', 'connect', '1')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('sys bt scan', result.stderr)
        for action in ('scan', 'list'):
            result = self.run_sys('bt', action)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('1\tAA:BB:CC:DD:EE:01\tMy Headphones', result.stdout)
            self.assertIn('2\tAA:BB:CC:DD:EE:02\tDesk Speaker', result.stdout)
            self.assert_route(['bt', 'connect', '2'], ['bluetoothctl', 'connect', 'AA:BB:CC:DD:EE:02'])
            self.assert_route(['bt:disconnect', '1'], ['bluetoothctl', 'disconnect', 'AA:BB:CC:DD:EE:01'])
        self.assertNotEqual(self.run_sys('bt', 'connect', '99').returncode, 0)
        self.set_output('bluetoothctl', '', 42)
        self.assertEqual(self.run_sys('bt', 'scan').returncode, 42)
        self.assertNotEqual(self.run_sys('bt', 'connect', '1').returncode, 0)
        self.set_output('bluetoothctl', '')
        result = self.run_sys('bt', 'list')
        self.assertEqual(result.returncode, 0)
        self.assertIn('No known Bluetooth devices', result.stderr)

    def profile_mock(self, cards, status=0):
        (self.bin / 'pactl').write_text(
            '#!/usr/bin/env python3\nimport json, sys\n'
            f'cards = {cards!r}\n'
            'if sys.argv[1:] == ["--format=json", "list", "cards"]: print(json.dumps(cards))\n'
            'else:\n'
            ' print(json.dumps(["pactl", *sys.argv[1:]]))\n'
            f' sys.exit({status})\n')

    def test_bluetooth_audio_profiles(self):
        card = {'name': 'bluez_card.AA_BB_CC_DD_EE_01',
                'active_profile': 'a2dp-sink-sbc', 'profiles': {
                    'a2dp-sink-sbc': {'available': True, 'priority': 10, 'description': 'SBC'},
                    'a2dp-sink': {'available': True, 'priority': 20, 'description': 'AAC'},
                    'a2dp-sink-unavailable': {'available': False, 'priority': 999, 'description': 'Unavailable'},
                    'headset-head-unit': {'available': True, 'priority': 5, 'description': 'Hands free'},
                    'headset-head-unit-cvsd': {'available': True, 'priority': 1, 'description': 'CVSD'}}}
        cache = self.root / 'cache/sys'
        cache.mkdir(parents=True)
        (cache / 'bluetooth-devices.tsv').write_text('1\tAA:BB:CC:DD:EE:01\tHeadphones\n')
        self.profile_mock([card])
        result = self.run_sys('bt', 'profiles', '1')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertRegex(result.stdout, r'a2dp-sink-sbc +yes +yes +SBC')
        self.assertNotIn('\t', result.stdout)
        self.assertRegex(result.stdout, r'a2dp-sink-unavailable +no +no')
        for requested, selected in [('listening', 'a2dp-sink'), ('handsfree', 'headset-head-unit'),
                                     ('a2dp-sink-sbc', 'a2dp-sink-sbc')]:
            for args in [('bt', 'profile', '1', requested),
                         ('bluetooth:profile', 'aa:bb:cc:dd:ee:01', requested)]:
                self.assert_route(args, ['pactl', 'set-card-profile', card['name'], selected])
        for requested in ('a2dp-sink-unavailable', 'unknown'):
            result = self.run_sys('bt', 'profile', '1', requested)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(result.stdout, '')
        self.profile_mock([card], 42)
        self.assertEqual(self.run_sys('bt', 'profile', '1', 'listening').returncode, 42)
        card['profiles'] = {}
        self.profile_mock([card])
        self.assertNotEqual(self.run_sys('bt', 'profile', '1', 'handsfree').returncode, 0)
        self.profile_mock([])
        result = self.run_sys('bt', 'profiles', '1')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('connect it first', result.stderr)
        self.set_output('pactl', '', 42)
        self.assertEqual(self.run_sys('bt', 'profiles', '1').returncode, 42)

    def test_audio_device_lists(self):
        (self.bin / 'pactl').write_text(
            '#!/usr/bin/env python3\nimport json, sys\n'
            'assert sys.argv[1:4] == ["--format=json", "list", sys.argv[3]]\n'
            'assert len(sys.argv) == 4\n'
            'assert sys.argv[3] in ("sinks", "sources")\n'
            'print(json.dumps([{"index": 7, "name": sys.argv[3] + ".device", "description": "Device with spaces"}]))\n')
        for direction, backend in [('output', 'sinks'), ('input', 'sources')]:
            for args in [('audio', direction, 'list'), ('audio:' + direction, 'list')]:
                result = self.run_sys(*args)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stdout, 'ID\tNAME\tDESCRIPTION\n7\t' + backend + '.device\tDevice with spaces\n')
        self.set_output('pactl', '[]')
        self.assertEqual(self.run_sys('audio', 'output', 'list').stdout, 'ID\tNAME\tDESCRIPTION\n')
        self.set_output('pactl', '', 42)
        result = self.run_sys('audio', 'input', 'list')
        self.assertEqual(result.returncode, 42)
        self.assertEqual(result.stdout, '')

    def test_audio_selector_includes_auto_without_devices(self):
        self.set_output('pactl', '[]')
        result = self.run_sys('audio', 'output')
        self.assertEqual(result.returncode, 1)
        self.assertIn('Automatic (WirePlumber device priorities)', result.stdout)
        self.set_output('pactl', 'unavailable', 42)
        self.assert_route(['audio', 'output', 'auto'], ['wpctl', 'clear-default', '0'])

    def test_completion(self):
        self.set_output('nmcli', 'Cafe: Wi-Fi')
        self.set_output('pacman', 'example-git')
        self.set_output('timedatectl', 'Europe/Zurich\nUTC')
        self.set_output('pactl', '[]')
        cases = [
            ('sys audio ""', 3, 'deafen:Mute speakers'),
            ('sys audio: ""', 2, 'deafen:Mute speakers'),
            ('sys net connect ""', 4, 'Cafe: Wi-Fi'),
            ('sys net:connect ""', 3, 'Cafe: Wi-Fi'),
            ('sys record start ""', 4, 'audio'),
            ('sys layout ""', 3, 'monocle'),
            ('sys audio output ""', 4, 'auto'),
            ('sys volume ""', 3, '80'),
            ('sys update ""', 3, 'example-git'),
            ('sys ""', 2, 'update:Upgrade packages'),
            ('sys ""', 2, 'settings:Open the terminal settings UI'),
            ('sys settings ""', 3, '--dump'),
            ('sys brightness keyboard ""', 4, 'set'),
            ('sys brightness keyboard set ""', 5, '80'),
            ('sys audio volume ""', 4, '80'),
            ('sys audio:volume ""', 3, '80'),
            ('sys audio:output ""', 3, 'list'),
            ('sys vol ""', 3, '80'),
            ('sys bt ""', 3, 'scan'),
            ('sys tz ""', 3, 'Europe/Zurich'),
            ('sys bat ""', 3, 'info:Full battery details'),
            ('sys battery ""', 3, 'info:Full battery details'),
            ('sys timezone set ""', 4, 'UTC'),
            ('sys tz:set ""', 3, 'UTC'),
            ('sys bt profile 1 ""', 5, 'handsfree'),
            ('sys bt:profile 1 ""', 4, 'listening'),
            ('sys aud out ""', 4, 'auto'),
            ('sys aud:in ""', 3, 'list'),
            ('sys aud vol ""', 4, '80'),
            ('sys bright ""', 3, '50'),
            ('sys rec start ""', 4, 'audio'),
            ('sys shot ""', 3, 'region'),
        ]
        for words, current, expected in cases:
            script = ('_describe() { print -rl -- "${sys_commands[@]}"; }; '
                      'compset() { :; }; compadd() { print -rl -- "$@"; }; '
                      f'words=({words}); CURRENT={current}; source "$1"')
            result = subprocess.run(['zsh', '-fc', script, 'test', str(ROOT / 'completions/_sys')],
                                    env=self.env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn(expected, result.stdout)

    def test_invalid_commands_do_nothing(self):
        for args in (['bat', 'bad'], ['battery', 'info', 'extra'], ['tz', 'set'], ['tz', 'list', 'extra'], ['tz', 'UTC', 'extra'],
                     ['update', 'one', 'two'], ['update', '--help'], ['update', ''],
                     ['update', 'bad name'], ['update', 'pkg;command'], ['reboot', 'extra'], ['lock', 'reboot', 'extra'],
                     ['power', 'reboot'], ['vpn'], ['vpn', 'watch'],
                     ['vpn', 'watch', 'bad'], ['doctor'], ['doctor', '../bad'],
                     ['bt', 'profiles'], ['bt', 'profile', '1'], ['bt', 'profile', '1', ''],
                     ['bt', 'profiles', '1', 'extra'],
                     ['vol'], ['vol', '80', 'extra'], ['bright', '101'], ['bright', '50', 'extra'],
                     ['aud', 'out', 'auto', 'extra'], ['blu', 'scan'], ['au', 'status'],
                     ['volume'], ['volume', '80', 'extra'], ['audio', 'volume'],
                     ['volup'], ['voldn'], ['audio', 'volup'], ['audio', 'voldn'],
                     ['audio', 'mute', 'extra'], ['audio', 'sink', 'auto'],
                     ['audio', 'source', 'auto'], ['audio', 'output', 'list', 'extra'], ['net', 'connect'], ['net', 'connect', ''],
                     ['brightness', 'set', '101'], ['bluetooth', 'connect', 'bad'],
                     ['layout', 'bad'], ['record', 'start', 'bad'], ['status', 'extra'],
                     ['screenshot', 'region', 'bad'], ['unknown']):
            with self.subTest(args=args):
                result = self.run_sys(*args)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, '')

    def test_exit_status_and_missing_helper(self):
        self.env['MOCK_EXIT'] = '42'
        self.assertEqual(self.run_sys('suspend').returncode, 42)
        result = self.run_sys('doctor', 'missing-sys-test')
        self.assertEqual(result.returncode, 127)
        self.assertIn('missing-sys-test-doctor', result.stderr)

    def set_output(self, command, output, status=0):
        (self.bin / command).write_text(
            '#!/usr/bin/env python3\n'
            f'print({output!r})\nraise SystemExit({status})\n')

    def test_power_status(self):
        for profile in ('performance', 'balanced', 'power-saver'):
            self.set_output('busctl', f's "{profile}"')
            result = self.run_sys('power', 'status')
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout, profile + '\n')
        self.set_output('busctl', 'malformed')
        result = self.run_sys('power', 'status')
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, '')
        self.set_output('busctl', '', 42)
        self.assertEqual(self.run_sys('power', 'status').returncode, 42)

    def test_idle_status_and_failures(self):
        for state, expected in (('active', 'keepawake'), ('inactive', 'allowidle'),
                                ('failed', 'allowidle')):
            self.set_output('systemctl', state)
            result = self.run_sys('idle', 'status')
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout, expected + '\n')
        self.set_output('systemctl', 'activating')
        result = self.run_sys('idle', 'status')
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, '')
        self.set_output('systemctl', '', 42)
        for args in [('idle', 'status'), ('keepawake',), ('allowidle',)]:
            self.assertEqual(self.run_sys(*args).returncode, 42)

    def test_stale_pid_does_not_target_unrelated_process(self):
        pid_file = self.root / 'qt-idle-inhibit.pid'
        for pid in (str(os.getpid()), '0', '-1', 'invalid'):
            pid_file.write_text(pid + '\n')
            self.set_output('systemctl', 'inactive')
            self.assertEqual(self.run_sys('idle', 'status').stdout, 'allowidle\n')
            self.set_output('systemctl', '')
            self.assertEqual(self.run_sys('allowidle').returncode, 0)
            self.assertTrue(pid_file.exists())


if __name__ == '__main__':
    unittest.main()
