"""Exercise the particle replay checks without game data."""
import contextlib
import io
import unittest

from vnv_gameplay import VPP_SHADERS, verify_particle_load_and_trace


class ParticleTraceTest(unittest.TestCase):
    events = (
        'shaders loaded=5 failed=0',
        'stages passes=22',
        'lock tex=1 in=440 out=484',
        'pack points mode=1 count=11 stride=44',
        'setup pass=83 stage=2 depth=1',
        'update pass=83 soft=1 swap=2 scale=0.2500 rev=0',
    )

    def check(self, events, strict=True):
        log = ''.join(f'[fme] vpp: {event}\n' for event in events)
        with contextlib.redirect_stdout(io.StringIO()):
            verify_particle_load_and_trace(log, VPP_SHADERS, True, False, True, strict)

    def test_complete_and_untraced(self):
        self.check(self.events)
        self.check([], strict=False)
        with self.assertRaises(SystemExit):
            self.check([])

    def test_each_event_required(self):
        for skip in self.events:
            with self.subTest(skip=skip), self.assertRaises(SystemExit):
                self.check([event for event in self.events if event != skip])

    def test_wrong_or_unbound_draw(self):
        for old, new in [('stage=2', 'stage=0'), ('depth=1', 'depth=0'),
                         ('swap=2', 'swap=-1'), ('rev=0', 'rev=1'),
                         ('in=440', 'in=441'), ('stride=44', 'stride=40'),
                         ('setup pass=83', 'setup pass=82')]:
            with self.subTest(change=new), self.assertRaises(SystemExit):
                self.check([event.replace(old, new) for event in self.events])


if __name__ == '__main__':
    unittest.main()
