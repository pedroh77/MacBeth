"""Portable offline checks for the Caravan settlement/string-growth replay verifier."""
import contextlib
import io
import tempfile
import unittest
from pathlib import Path

from vnv_gameplay import (CARAVAN_BEFORE_SAVE, CARAVAN_SETTLED_SAVE, caravan,
                          parse_fme_strings, verify_caravan)


def make_log(before=1000, after=1050, cvb=(1083, 18, 14, 1),
             cvs=(0, 0, 32, 1), cvr=(0, 0, 32, 1), *, settle=True,
             write_after=True, load=True, read_after=True, read_count=None,
             load_before_write=False):
    saved = '/tmp/disposable/Saves'
    lines = [
        f'[fme] console: CVB mode={cvb[0]} caps={cvb[1]} ringo={cvb[2]} deck={cvb[3]}',
        f'[fme] co-save written: {saved}/{CARAVAN_BEFORE_SAVE}.fme '
        f'({before} strings, 10 arrays, 0 auxiliary variables)',
    ]
    if settle:
        lines += [
            '[fme] console: CVS mode=%d caps=%d ringo=%d deck=%d' % cvs,
        ]
    if write_after:
        after_line = (
            f'[fme] co-save written: {saved}/{CARAVAN_SETTLED_SAVE}.fme '
            f'({after} strings, 10 arrays, 0 auxiliary variables)')
        load_line = f'[fme] autorun: load {CARAVAN_SETTLED_SAVE} -> ran'
        lines += ([load_line, after_line] if load_before_write else [after_line, load_line])
    elif load:
        lines.append(f'[fme] autorun: load {CARAVAN_SETTLED_SAVE} -> ran')
    if read_after:
        lines.append(
            f'[fme] co-save read: {saved}/{CARAVAN_SETTLED_SAVE}.fme '
            f'({after if read_count is None else read_count} strings, 10 arrays, 0 auxiliary variables)')
    lines.append('[fme] console: CVR mode=%d caps=%d ringo=%d deck=%d' % cvr)
    return '\n'.join(lines) + '\n'


def save_text(count, aggression):
    lines = ['FME-COSAVE 1', 'M 0 FalloutNV.esm', 'M 36 Vanilla UI Plus.esp']
    for i in range(1, count + 1):
        text = 'Aggression' if i <= aggression else f'value{i}'
        lines.append(f'S {i} {36 if i <= aggression else 0} {text}')
    lines.append('END')
    return '\n'.join(lines) + '\n'


class CaravanVerifierTest(unittest.TestCase):
    def verify(self, log, *args, **kwargs):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            verify_caravan(log, *args, **kwargs)
        return out.getvalue()

    def test_valid_settlement_and_reload(self):
        out = self.verify(make_log())
        self.assertIn('caps 18->0', out)
        self.assertIn('Ringo 14->32', out)
        self.assertIn('growth 50', out)
        partial = self.verify(make_log(cvb=(1083, 13, 14, 1),
                                       cvs=(0, 5, 22, 1),
                                       cvr=(0, 5, 22, 1)))
        self.assertIn('caps 13->5', partial)
        self.assertIn('Ringo 14->22', partial)
        out = self.verify(make_log(), save_text(1000, 10), save_text(1050, 12))
        self.assertIn('growth 50', out)

    def test_board_reached_but_never_settled(self):
        with self.assertRaises(SystemExit) as caught:
            self.verify(make_log(settle=False, write_after=False, read_after=False))
        self.assertIn('Missing Caravan probe CVS', str(caught.exception))
        # Even a log that reaches the Caravan menu and saves cannot pass without settlement.
        with self.assertRaises(SystemExit):
            self.verify(make_log(settle=False))

    def test_board_must_be_mode_1083_and_transfer_exact(self):
        with self.assertRaises(SystemExit):
            self.verify(make_log(cvb=(1016, 18, 14, 1)))
        with self.assertRaises(SystemExit):
            self.verify(make_log(cvs=(0, 0, 30, 1)))
        with self.assertRaises(SystemExit):
            self.verify(make_log(cvb=(1083, 0, 14, 1)))
        # Zero transfer (caps unchanged) is not a settlement.
        with self.assertRaises(SystemExit):
            self.verify(make_log(cvs=(0, 18, 14, 1), cvr=(0, 18, 14, 1)))
        # Ringo must gain exactly the caps the player lost, including partial antes.
        with self.assertRaises(SystemExit):
            self.verify(make_log(cvb=(1083, 13, 14, 1),
                                 cvs=(0, 5, 23, 1), cvr=(0, 5, 23, 1)))
        with self.assertRaises(SystemExit):
            self.verify(make_log(cvs=(0, 0, 31, 1)))

    def test_stale_or_incomplete_reload(self):
        cases = [
            ('no load', make_log(load=False, read_after=False)),
            ('load before write', make_log(load_before_write=True)),
            ('no co-save read', make_log(read_after=False)),
            ('wrong reload count', make_log(read_count=1049)),
            ('stale caps after reload', make_log(cvr=(0, 18, 14, 1))),
            ('reload not in gameplay', make_log(cvr=(1083, 0, 32, 1))),
        ]
        for label, log in cases:
            with self.subTest(label), self.assertRaises(SystemExit):
                self.verify(log)
        # A reload marker present but before the load is not accepted as a completed reload.
        stale = make_log(load=False, read_after=False)
        stale = stale.replace('[fme] console: CVS', '[fme] console: CVR mode=0 caps=0 ringo=32 deck=1\n[fme] console: CVS')
        with self.assertRaises(SystemExit):
            self.verify(stale)

    def test_string_growth_and_aggression_regressions(self):
        with self.assertRaises(SystemExit) as caught:
            self.verify(make_log(before=34397, after=113693))
        self.assertIn('exceeds 4096', str(caught.exception))
        # File counts must match the log.
        with self.assertRaises(SystemExit):
            self.verify(make_log(), save_text(999, 10), save_text(1050, 12))
        # Aggression records may not grow like the old Vanilla UI Plus leak.
        with self.assertRaises(SystemExit):
            self.verify(make_log(), save_text(1000, 10), save_text(1050, 100))
        # Running growth stays accepted and the parser counts both S records and Aggression.
        self.assertIn('growth 50', self.verify(
            make_log(before=1000, after=1050), save_text(1000, 10), save_text(1050, 70)))

    def test_bad_order_and_runtime_failure(self):
        # Pre-dialogue and on-board baselines are both valid; baseline must precede CVS.
        log = make_log()
        lines = log.splitlines()
        lines[0], lines[1] = lines[1], lines[0]
        self.assertIn('growth 50', self.verify('\n'.join(lines) + '\n'))
        base = make_log()
        before_line = (
            f'[fme] co-save written: /tmp/disposable/Saves/{CARAVAN_BEFORE_SAVE}.fme '
            f'(1000 strings, 10 arrays, 0 auxiliary variables)\n')
        after_cvs = base.replace(before_line, '').replace(
            '[fme] console: CVS mode=0 caps=0 ringo=32 deck=1\n',
            '[fme] console: CVS mode=0 caps=0 ringo=32 deck=1\n' + before_line)
        with self.assertRaises(SystemExit):
            self.verify(after_cvs)
        with self.assertRaises(SystemExit):
            self.verify(make_log(load_before_write=True))
        with self.assertRaises(SystemExit):
            self.verify(make_log() + '[trap] boom\n')
        self.assertEqual(parse_fme_strings(save_text(12, 3))[:2], (12, 3))

    def test_prepare_writes_replay_and_scripts(self):
        with tempfile.TemporaryDirectory(prefix='vnv-caravan-test-') as temp:
            directory = Path(temp)
            lines, inputs = caravan(directory)
            script = directory / 'caravan'
            script.write_text('\n'.join(lines) + '\n')
            input_file = directory / 'caravan-inputs'
            input_file.write_text(inputs)
            text = script.read_text()
            for token in ('load GPStart', 'coc GSGasStationInterior',
                          'caravan-notenemy.gek', 'caravan-rules.gek', 'caravan-play.gek',
                          f'save {CARAVAN_BEFORE_SAVE}', f'save {CARAVAN_SETTLED_SAVE}',
                          f'load {CARAVAN_SETTLED_SAVE}'):
                self.assertIn(token, text)
            for probe, marker in (('caravan-before.gek', 'CVB'),
                                  ('caravan-settled.gek', 'CVS'),
                                  ('caravan-reload.gek', 'CVR')):
                self.assertIn(marker, (directory / probe).read_text())
            self.assertIn('quit', inputs)
            frames = [int(line.split()[0]) for line in inputs.splitlines()]
            self.assertEqual(frames, sorted(frames))
            self.assertGreaterEqual(frames[0], 2000)
            for name in ('caravan-talk.gek', 'caravan-notenemy.gek', 'caravan-rules.gek',
                         'caravan-play.gek', 'caravan-before.gek', 'caravan-settled.gek',
                         'caravan-reload.gek'):
                self.assertTrue((directory / name).is_file(), name)


if __name__ == '__main__':
    unittest.main()
