"""Exercise the settings controls without recording audio or sending keys."""
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import Mock, patch

with patch.dict(sys.modules, Quartz=Mock(), AppKit=Mock(), catap=Mock()):
    import fishing


class SettingsTests(unittest.TestCase):
    def setUp(self):
        folder = self.enterContext(TemporaryDirectory())
        self.path = Path(folder) / 'app' / 'settings.json'
        self.enterContext(patch.object(fishing, 'SETTINGS_PATH', self.path))
        self.ui = fishing.FishingApp()
        self.addCleanup(lambda: self.ui.close())

    def reopen(self):
        self.ui.close()
        self.ui = fishing.FishingApp()

    def test_save_and_restore_defaults(self):
        self.assertEqual(self.ui.read_inputs(), ('0', 0.089))
        self.ui.key_var.set(' F ')
        self.ui.threshold_var.set('0.12')
        self.ui.save_button.invoke()
        self.reopen()
        self.assertEqual(self.ui.key_var.get(), 'f')
        self.assertEqual(self.ui.threshold_var.get(), '0.12')

        self.ui.reset_button.invoke()
        self.assertEqual(self.ui.key_var.get(), '0')
        self.assertEqual(self.ui.threshold_var.get(), '0.089')
        self.assertEqual(fishing.load_settings(), ('f', 0.12))
        self.ui.save_button.invoke()
        self.reopen()
        self.assertEqual(self.ui.read_inputs(), ('0', 0.089))
        self.assertEqual(fishing.parse_settings('空格', '0'), ('space', 0))
        self.assertEqual(fishing.parse_settings('9', '1'), ('9', 1))

    def test_invalid_edits_keep_both_saved_values(self):
        self.ui.save_button.invoke()
        saved = self.path.read_bytes()
        for key, threshold in [('ab', '0.2'), ('', '0.2'), ('a', ''), ('a', 'nan'),
                               ('a', '-0.1'), ('a', '1.1'), ('a', 'oops')]:
            with self.subTest(key=key, threshold=threshold):
                self.ui.key_var.set(key)
                self.ui.threshold_var.set(threshold)
                self.ui.save_button.invoke()
                self.assertIn('保存失败', self.ui.settings_note.get())
                self.assertEqual(self.path.read_bytes(), saved)
                self.assertEqual(self.ui.settings, ('0', 0.089))

    def test_write_failure_preserves_previous_file(self):
        self.ui.save_button.invoke()
        self.ui.key_var.set('x')
        self.ui.threshold_var.set('0.3')
        with patch.object(Path, 'replace', side_effect=PermissionError('read only')):
            self.ui.save_button.invoke()
        self.assertIn('保存失败', self.ui.settings_note.get())
        self.assertEqual(self.ui.settings, ('0', 0.089))
        self.assertEqual(fishing.load_settings(), ('0', 0.089))

    def test_save_while_listening(self):
        thresholds = []
        keys = []

        def listen(stop_event, threshold):
            thresholds.append(threshold)
            if len(thresholds) == 1:
                self.ui.key_var.set('x')
                self.ui.threshold_var.set('0.25')
                self.ui.save_button.invoke()
                return False
            return None

        with (
            patch.object(fishing, 'START_DELAY', 0),
            patch.object(fishing, 'find_target_pid', return_value=123),
            patch.object(fishing, 'listen', listen),
            patch.object(fishing, 'press_key_to_pid', lambda pid, key: keys.append(key)),
        ):
            self.ui.run_script()
            self.ui.root.update()
        self.assertEqual(keys, ['0', 'x'])
        self.assertEqual(thresholds, [0.089, 0.25])

    def test_corrupt_file_falls_back_without_overwriting(self):
        self.path.parent.mkdir()
        self.path.write_text('{', encoding='utf-8')
        self.reopen()
        self.assertEqual(self.ui.read_inputs(), ('0', 0.089))
        self.assertEqual(self.path.read_text(encoding='utf-8'), '{')
