"""Launcher input.ini generation tests."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

from paths import ROOT


SPEC = importlib.util.spec_from_file_location(
    'uncharted_launcher', ROOT / 'launcher' / 'uncharted_launcher.py')
LAUNCHER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(LAUNCHER)


class InputConfigTests(unittest.TestCase):
    def test_controller_vibration_defaults_on_and_can_be_disabled(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'input.ini'
            original = LAUNCHER.input_ini_path
            LAUNCHER.input_ini_path = lambda: path
            try:
                LAUNCHER.write_input_ini({})
                text = path.read_text(encoding='utf-8')
                self.assertIn('pad_vibration=1\n', text)
                self.assertIn('pad_vibration_strength=100\n', text)

                LAUNCHER.write_input_ini({'pad_vibration': False, 'pad_vibration_strength': '45'})
                text = path.read_text(encoding='utf-8')
                self.assertIn('pad_vibration=0\n', text)
                self.assertIn('pad_vibration_strength=45\n', text)
            finally:
                LAUNCHER.input_ini_path = original

    def test_vibration_strength_is_clamped(self):
        self.assertEqual(LAUNCHER.vibration_strength({'pad_vibration_strength': '-5'}), 0)
        self.assertEqual(LAUNCHER.vibration_strength({'pad_vibration_strength': '250'}), 100)
        self.assertEqual(LAUNCHER.vibration_strength({'pad_vibration_strength': 'invalid'}), 100)

    def test_controller_probe_response(self):
        info = LAUNCHER.parse_controller_probe(
            'connected=1\nname=DualSense Wireless Controller\nrumble=1\ntested=1\n')
        self.assertEqual(info, {'connected': True, 'name': 'DualSense Wireless Controller',
                                'rumble': True, 'tested': True})

    def written_keys(self, settings):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'input.ini'
            original = LAUNCHER.input_ini_path
            LAUNCHER.input_ini_path = lambda: path
            try:
                LAUNCHER.write_input_ini(settings)
                return dict(line[4:].split('=', 1) for line in path.read_text(encoding='utf-8').splitlines()
                            if line.startswith('key.'))
            finally:
                LAUNCHER.input_ini_path = original

    def test_wheel_keys(self):
        # issue #93: the left stick goes round while one of these is held
        for settings in ({}, {'key_bindings': None}, {'key_bindings': {'cross': 'Space|B'}}):
            keys = self.written_keys(settings)
            self.assertEqual((keys['ls_ccw'], keys['ls_cw']), ('Z', 'X'))
        self.assertEqual(self.written_keys({'key_bindings': {'ls_ccw': 'N', 'ls_cw': ''}})['ls_ccw'], 'N')
        self.assertEqual(self.written_keys({'key_bindings': {'ls_ccw': 'N', 'ls_cw': ''}})['ls_cw'], '')

    def test_wheel_keys_leave_a_key_the_player_uses(self):
        keys = self.written_keys({'key_bindings': {'circle': 'C|Z', 'l3': 'X'}})
        self.assertEqual((keys['circle'], keys['l3']), ('C|Z', 'X'))
        self.assertEqual((keys['ls_ccw'], keys['ls_cw']), ('', ''))
        # chosen for the wheel after that: kept
        self.assertEqual(self.written_keys({'key_bindings': {'circle': 'C|Z', 'ls_ccw': 'Z'}})['ls_ccw'], 'Z')

    def test_game_and_launcher_have_the_same_actions(self):
        source = (ROOT / 'src' / 'runtime_pad.c').read_text(encoding='utf-8')
        table = source[source.index('static const Action actions[ACTIONS]={'):]
        table = table[:table.index('};')]
        import re
        found = {name: (keys, pad) for name, keys, pad in
                 re.findall(r'\{"(\w+)",\w+,"([^"]*)",(?:"(\w+)"|NULL)\}', table)}
        self.assertEqual({name: keys for name, (keys, _pad) in found.items()}, LAUNCHER.DEFAULT_KEYS)
        self.assertEqual({name: pad for name, (_keys, pad) in found.items() if pad}, LAUNCHER.DEFAULT_PAD)


if __name__ == '__main__':
    unittest.main()
