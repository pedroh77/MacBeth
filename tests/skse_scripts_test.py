"""Verify the pinned 60-script SKSE Classic 1.7.3 Papyrus manifest and installer."""
from __future__ import annotations

import contextlib
import hashlib
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import skse_scripts

try:
    from native_test_toolchain import COMPILER, PLATFORM_FLAGS, ROOT
except ImportError:  # direct execution from another working directory
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from native_test_toolchain import COMPILER, PLATFORM_FLAGS, ROOT


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def make_archive(path: Path, entries: dict[str, bytes], symlinks: dict[str, str] | None = None) -> Path:
    with tarfile.open(path, 'w') as tf:
        for name, content in entries.items():
            info = tarfile.TarInfo(f'skse_1_07_03/Data/scripts/{name}')
            info.size = len(content)
            info.mode = 0o644
            tf.addfile(info, io.BytesIO(content))
        for name, target in (symlinks or {}).items():
            info = tarfile.TarInfo(f'skse_1_07_03/Data/scripts/{name}')
            info.type = tarfile.SYMTYPE
            info.linkname = target
            tf.addfile(info)
    return path


def write_scripts(root: Path, files: dict[str, bytes]) -> Path:
    scripts = root / 'scripts'
    scripts.mkdir(parents=True, exist_ok=True)
    for name, content in files.items():
        path = scripts / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)
    return scripts


def mock_curl_archive(archive: Path):
    real_run = subprocess.run

    def run(args, **kwargs):
        if args[0] == 'curl':
            Path(args[args.index('-o') + 1]).write_bytes(archive.read_bytes())
            return subprocess.CompletedProcess(args, 0)
        return real_run(args, **kwargs)

    return mock.patch.object(skse_scripts.subprocess, 'run', side_effect=run)


class SKSEScriptsTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    def tearDown(self):
        self._tmp.cleanup()

    def test_manifest_shape_and_required_subset(self):
        self.assertEqual(len(skse_scripts.MANIFEST), 60)
        self.assertEqual(list(skse_scripts.MANIFEST), sorted(skse_scripts.MANIFEST))
        self.assertTrue(all(name.endswith('.pex') for name in skse_scripts.MANIFEST))
        self.assertTrue(all(len(digest) == 64 for digest in skse_scripts.MANIFEST.values()))
        stems = {name[:-4] for name in skse_scripts.MANIFEST}
        self.assertTrue(skse_scripts.REQUIRED <= stems)
        self.assertNotIn('actorbase', skse_scripts.REQUIRED)

    def test_eleven_empty_file_reproducer_triggers_repair(self):
        root = self.tmp / 'empty-repro'
        empty_names = sorted(s + '.pex' for s in skse_scripts.REQUIRED)
        self.assertEqual(len(empty_names), 11)
        scripts = write_scripts(root, {name: b'' for name in empty_names})
        issues = skse_scripts.verify_scripts(root)
        for name in empty_names:
            self.assertIn(f'{name}: empty file', issues)
        self.assertFalse(skse_scripts.is_valid(root))
        with mock.patch.object(skse_scripts.subprocess, 'run',
                               side_effect=RuntimeError('download attempted')) as run:
            with self.assertRaisesRegex(RuntimeError, 'download attempted'):
                skse_scripts.prepare(root)
        self.assertTrue(run.called)
        self.assertTrue((scripts / empty_names[0]).is_file())

    def test_valid_offline_reuse_skips_subprocess(self):
        manifest = {
            'actor.pex': sha(b'actor-bytes'),
            'form.pex': sha(b'form-bytes'),
            'skse.pex': sha(b'skse-bytes'),
        }
        root = self.tmp / 'offline'
        write_scripts(root, {
            'actor.pex': b'actor-bytes',
            'form.pex': b'form-bytes',
            'skse.pex': b'skse-bytes',
        })
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts.subprocess, 'run',
                                  side_effect=AssertionError('offline reuse called subprocess')):
            self.assertEqual(skse_scripts.verify_scripts(root), [])
            self.assertTrue(skse_scripts.is_valid(root))
            self.assertIsNone(skse_scripts.prepare(root))

    def test_missing_file_outside_old_required_triggers_repair(self):
        manifest = {
            'actor.pex': sha(b'actor'),
            'actorbase.pex': sha(b'actorbase'),
            'zz.pex': sha(b'zz'),
        }
        root = self.tmp / 'missing'
        write_scripts(root, {'actor.pex': b'actor', 'zz.pex': b'zz'})
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts.subprocess, 'run',
                                  side_effect=RuntimeError('repair attempted')) as run:
            issues = skse_scripts.verify_scripts(root)
            self.assertEqual(issues, ['actorbase.pex: missing or not a regular file'])
            self.assertFalse(skse_scripts.is_valid(root))
            with self.assertRaisesRegex(RuntimeError, 'repair attempted'):
                skse_scripts.prepare(root)
        self.assertTrue(run.called)

    def test_corrupt_nonempty_file_detected_and_rejected(self):
        manifest = {
            'good.pex': sha(b'good-bytes'),
            'bad.pex': sha(b'expected-bytes'),
        }
        root = self.tmp / 'corrupt'
        write_scripts(root, {'good.pex': b'good-bytes', 'bad.pex': b'wrong-bytes'})
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest):
            self.assertEqual(skse_scripts.verify_scripts(root),
                             ['bad.pex: checksum mismatch'])
            self.assertFalse(skse_scripts.is_valid(root))

            archive = make_archive(self.tmp / 'corrupt.tar',
                                   {'good.pex': b'good-bytes', 'bad.pex': b'wrong-bytes'})
            with mock.patch.object(skse_scripts, 'SHA', sha(archive.read_bytes())):
                with contextlib.redirect_stdout(io.StringIO()):
                    with self.assertRaisesRegex(ValueError, 'incomplete or invalid'):
                        skse_scripts.prepare(self.tmp / 'new-root', archive)
            self.assertFalse((self.tmp / 'new-root/scripts').exists())

    def test_symlinks_detected_and_refused(self):
        # Symlinked .pex is reported by the verifier.
        real_file = self.tmp / 'outside.pex'
        real_file.write_bytes(b'outside')
        root = self.tmp / 'symlink-file'
        scripts = root / 'scripts'
        scripts.mkdir(parents=True)
        (scripts / 'actor.pex').symlink_to(real_file)
        issues = skse_scripts.verify_scripts(root)
        self.assertIn('actor.pex: symlink is not allowed', issues)

        # Symlinked root directory refused by prepare.
        real_root = self.tmp / 'real-root'
        (real_root / 'scripts').mkdir(parents=True)
        root_link = self.tmp / 'root-link'
        root_link.symlink_to(real_root, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, 'Refusing symlink in SKSE scripts path'):
            skse_scripts.prepare(root_link)

        # Symlinked scripts directory refused by prepare.
        real_scripts = self.tmp / 'real-scripts'
        real_scripts.mkdir()
        scripts_parent = self.tmp / 'scripts-link-root'
        scripts_parent.mkdir()
        (scripts_parent / 'scripts').symlink_to(real_scripts, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, 'Refusing symlink in SKSE scripts path'):
            skse_scripts.prepare(scripts_parent)

        # A symlinked .pex inside an archive is rejected during installation.
        symlink_archive = make_archive(self.tmp / 'symlink.tar', {},
                                       {'actor.pex': 'target.pex'})
        manifest = {'actor.pex': sha(b'actor-bytes')}
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', sha(symlink_archive.read_bytes())):
            with contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaisesRegex(ValueError, 'incomplete or invalid'):
                    skse_scripts.prepare(self.tmp / 'symlink-install', symlink_archive)
        self.assertFalse((self.tmp / 'symlink-install/scripts').exists())

    def test_wrong_archive_checksum_preserves_existing_scripts(self):
        manifest = {'a.pex': sha(b'aaa'), 'b.pex': sha(b'bbb')}
        root = self.tmp / 'kept'
        write_scripts(root, {'a.pex': b'aaa', 'b.pex': b'bbb'})
        archive = self.tmp / 'wrong.7z'
        archive.write_bytes(b'not the official archive')
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', '0' * 64):
            with self.assertRaisesRegex(ValueError, 'archive checksum mismatch'):
                skse_scripts.prepare(root, archive)
            self.assertTrue(skse_scripts.is_valid(root))
        self.assertEqual((root / 'scripts/a.pex').read_bytes(), b'aaa')
        self.assertEqual((root / 'scripts/b.pex').read_bytes(), b'bbb')

    def test_interrupted_extraction_preserves_existing_scripts(self):
        manifest = {'a.pex': sha(b'aaa'), 'b.pex': sha(b'bbb')}
        root = self.tmp / 'tar-fail'
        write_scripts(root, {'a.pex': b'aaa', 'b.pex': b'bbb'})
        archive = self.tmp / 'broken.tar'
        archive.write_bytes(b'this is not a tar archive')
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', sha(archive.read_bytes())):
            with contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(subprocess.CalledProcessError):
                    skse_scripts.prepare(root, archive)
            self.assertEqual(skse_scripts.verify_scripts(root), [])
        self.assertEqual((root / 'scripts/a.pex').read_bytes(), b'aaa')
        self.assertEqual((root / 'scripts/b.pex').read_bytes(), b'bbb')

    def test_interrupted_swap_rolls_back_existing_scripts(self):
        manifest = {'a.pex': sha(b'new-a'), 'b.pex': sha(b'new-b')}
        root = self.tmp / 'swap-fail'
        write_scripts(root, {'a.pex': b'old-a', 'b.pex': b'old-b'})
        archive = make_archive(self.tmp / 'good.tar',
                               {'a.pex': b'new-a', 'b.pex': b'new-b'})
        real_replace = os.replace

        def flaky_replace(src, dst):
            if Path(src).name == 'scripts_new':
                raise OSError('injected swap failure')
            return real_replace(src, dst)

        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', sha(archive.read_bytes())), \
                mock.patch.object(skse_scripts.os, 'replace', side_effect=flaky_replace):
            with contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaisesRegex(OSError, 'injected swap failure'):
                    skse_scripts.prepare(root, archive)
        self.assertEqual((root / 'scripts/a.pex').read_bytes(), b'old-a')
        self.assertEqual((root / 'scripts/b.pex').read_bytes(), b'old-b')
        self.assertEqual(list(root.glob('scripts.bak.*')), [])

    def test_install_preserves_unrelated_regular_files(self):
        manifest = {'a.pex': sha(b'aaa'), 'b.pex': sha(b'bbb')}
        root = self.tmp / 'preserve'
        write_scripts(root, {
            'custom_unrelated.txt': b'keep me',
            '.skse_tmp_junk': b'keep temp-like',
        })
        archive = make_archive(self.tmp / 'install.tar',
                               {'a.pex': b'aaa', 'b.pex': b'bbb'})
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', sha(archive.read_bytes())):
            with contextlib.redirect_stdout(io.StringIO()) as out:
                skse_scripts.prepare(root, archive)
            self.assertEqual(skse_scripts.verify_scripts(root), [])
        self.assertIn('Installed 2 verified SKSE Classic scripts', out.getvalue())
        self.assertEqual((root / 'scripts/a.pex').read_bytes(), b'aaa')
        self.assertEqual((root / 'scripts/b.pex').read_bytes(), b'bbb')
        self.assertEqual((root / 'scripts/custom_unrelated.txt').read_bytes(), b'keep me')
        self.assertTrue((root / 'scripts/.skse_tmp_junk').is_file())
        self.assertEqual((root / 'scripts/.skse_tmp_junk').read_bytes(), b'keep temp-like')

    def test_repair_preserves_nested_tree_hidden_empty_and_repeated(self):
        manifest = {'actor.pex': sha(b'actor'), 'form.pex': sha(b'form')}
        archive = make_archive(self.tmp / 'nested-default.tar', {
            'actor.pex': b'actor',
            'form.pex': b'form',
        })
        root = self.tmp / 'nested-default'
        scripts = write_scripts(root, {'actor.pex': b'', 'form.pex': b'form'})
        unrelated_files = {
            'readme.txt': b'read this',
            'Source/Example.psc': b'source example',
            'Source/Sub/Deep/Note.psc': b'deep note',
            '.hidden/config.ini': b'hidden config',
            '.skse_tmp_like': b'temp-like user file',
        }
        for name, content in unrelated_files.items():
            path = scripts / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
        (scripts / 'EmptyDir').mkdir()

        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', sha(archive.read_bytes())), \
                mock_curl_archive(archive), \
                contextlib.redirect_stdout(io.StringIO()):
            skse_scripts.prepare(root)
            self.assertTrue(skse_scripts.is_valid(root))
            for name, content in unrelated_files.items():
                self.assertTrue((scripts / name).is_file(), name)
                self.assertEqual((scripts / name).read_bytes(), content)
            self.assertTrue((scripts / 'EmptyDir').is_dir())
            self.assertEqual(list((scripts / 'EmptyDir').iterdir()), [])

            (scripts / 'form.pex').write_bytes(b'bad nonempty bytes')
            skse_scripts.prepare(root)
            self.assertTrue(skse_scripts.is_valid(root))
            for name, content in unrelated_files.items():
                self.assertTrue((scripts / name).is_file(), name)
                self.assertEqual((scripts / name).read_bytes(), content)
            self.assertTrue((scripts / 'EmptyDir').is_dir())
            self.assertEqual(list((scripts / 'EmptyDir').iterdir()), [])

    def test_explicit_archive_repair_on_valid_tree_preserves_nested_files(self):
        manifest = {'actor.pex': sha(b'actor'), 'form.pex': sha(b'form')}
        archive = make_archive(self.tmp / 'nested-explicit.tar', {
            'actor.pex': b'actor',
            'form.pex': b'form',
        })
        root = self.tmp / 'nested-explicit'
        scripts = write_scripts(root, {
            'actor.pex': b'actor',
            'form.pex': b'form',
            'Source/Example.psc': b'example source',
        })
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', sha(archive.read_bytes())), \
                contextlib.redirect_stdout(io.StringIO()):
            skse_scripts.prepare(root, archive)
            self.assertTrue(skse_scripts.is_valid(root))
            self.assertTrue((scripts / 'Source/Example.psc').is_file())
            self.assertEqual((scripts / 'Source/Example.psc').read_bytes(), b'example source')

    def test_hard_links_not_modified_in_place(self):
        manifest = {'actor.pex': sha(b'actor repaired'), 'form.pex': sha(b'form')}
        archive = make_archive(self.tmp / 'hard-links.tar', {
            'actor.pex': b'actor repaired',
            'form.pex': b'form',
        })
        root = self.tmp / 'hard-links'
        scripts = write_scripts(root, {
            'actor.pex': b'corrupt actor',
            'form.pex': b'form',
            'Source/Example.psc': b'user source',
        })
        external_actor = self.tmp / 'external-actor.pex'
        external_source = self.tmp / 'external-source.psc'
        os.link(scripts / 'actor.pex', external_actor)
        os.link(scripts / 'Source/Example.psc', external_source)
        source_inode = external_source.stat().st_ino

        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', sha(archive.read_bytes())), \
                contextlib.redirect_stdout(io.StringIO()):
            skse_scripts.prepare(root, archive)

        self.assertEqual((scripts / 'actor.pex').read_bytes(), b'actor repaired')
        self.assertEqual(external_actor.read_bytes(), b'corrupt actor')
        self.assertTrue((scripts / 'Source/Example.psc').is_file())
        self.assertEqual((scripts / 'Source/Example.psc').read_bytes(), b'user source')
        self.assertEqual(external_source.read_bytes(), b'user source')
        self.assertEqual(external_source.stat().st_ino, source_inode)
        self.assertNotEqual((scripts / 'Source/Example.psc').stat().st_ino, source_inode)

    def test_unsafe_collisions_and_nested_symlinks_refused_preserving_tree(self):
        manifest = {'a.pex': sha(b'aaa'), 'b.pex': sha(b'bbb')}
        archive = make_archive(self.tmp / 'unsafe.tar', {
            'a.pex': b'aaa',
            'b.pex': b'bbb',
        })
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', sha(archive.read_bytes())), \
                contextlib.redirect_stdout(io.StringIO()):
            with self.subTest(collision='managed name is a directory'):
                root = self.tmp / 'unsafe-directory'
                scripts = root / 'scripts'
                (scripts / 'a.pex').mkdir(parents=True)
                marker = scripts / 'a.pex/keep.txt'
                marker.write_bytes(b'keep directory')
                with self.assertRaises(ValueError):
                    skse_scripts.prepare(root, archive)
                self.assertEqual(marker.read_bytes(), b'keep directory')
                self.assertTrue((scripts / 'a.pex').is_dir())

            with self.subTest(collision='nested symlink'):
                root = self.tmp / 'unsafe-symlink'
                scripts = write_scripts(root, {'a.pex': b'aaa', 'b.pex': b'bbb'})
                outside = self.tmp / 'outside-user-file.psc'
                outside.write_bytes(b'outside content')
                link = scripts / 'Source/link.psc'
                link.parent.mkdir()
                link.symlink_to(outside)
                with self.assertRaises(ValueError):
                    skse_scripts.prepare(root, archive)
                self.assertTrue(link.is_symlink())
                self.assertEqual(outside.read_bytes(), b'outside content')

            with self.subTest(collision='scripts path is a regular file'):
                root = self.tmp / 'unsafe-scripts-file'
                root.mkdir()
                scripts_file = root / 'scripts'
                scripts_file.write_bytes(b'not a directory')
                with self.assertRaises(ValueError):
                    skse_scripts.prepare(root, archive)
                self.assertEqual(scripts_file.read_bytes(), b'not a directory')

    def test_preexisting_pid_backup_preserved_and_rollback_on_copy_and_post_swap_failure(self):
        manifest = {'actor.pex': sha(b'actor new'), 'form.pex': sha(b'form')}
        archive = make_archive(self.tmp / 'rollback.tar', {
            'actor.pex': b'actor new',
            'form.pex': b'form',
        })
        with mock.patch.object(skse_scripts, 'MANIFEST', manifest), \
                mock.patch.object(skse_scripts, 'SHA', sha(archive.read_bytes())), \
                contextlib.redirect_stdout(io.StringIO()):
            with self.subTest(failure='pre-existing backup'):
                backup_root = self.tmp / 'backup-preserved'
                backup_scripts = write_scripts(backup_root, {
                    'actor.pex': b'actor old',
                    'form.pex': b'form',
                    'Source/Example.psc': b'preserve this source',
                })
                backup = backup_root / f'scripts.bak.{os.getpid()}'
                backup.mkdir()
                backup_file = backup / 'important.txt'
                backup_file.write_bytes(b'pre-existing backup')
                skse_scripts.prepare(backup_root, archive)
                self.assertTrue(backup.is_dir())
                self.assertTrue(backup_file.is_file())
                self.assertEqual(backup_file.read_bytes(), b'pre-existing backup')
                self.assertTrue((backup_scripts / 'Source/Example.psc').is_file())
                self.assertEqual((backup_scripts / 'Source/Example.psc').read_bytes(),
                                 b'preserve this source')

            real_copyfile = shutil.copyfile
            for failure in ('copy', 'swap', 'post-swap verification'):
                with self.subTest(failure=failure):
                    root = self.tmp / f'rollback-{failure.replace(" ", "-")}'
                    scripts = write_scripts(root, {
                        'actor.pex': b'actor old',
                        'form.pex': b'form',
                        'Source/Example.psc': b'preserve this source',
                    })
                    if failure == 'copy':
                        def fail_stage_copy(src, dst, *args, **kwargs):
                            if Path(dst).parent.name == 'scripts_new':
                                raise OSError('injected staging copy failure')
                            return real_copyfile(src, dst, *args, **kwargs)

                        with mock.patch.object(skse_scripts.shutil, 'copyfile',
                                               side_effect=fail_stage_copy):
                            with self.assertRaisesRegex(OSError, 'staging copy failure'):
                                skse_scripts.prepare(root, archive)
                    elif failure == 'swap':
                        real_replace = os.replace

                        def fail_swap(src, dst):
                            if Path(src).name == 'scripts_new':
                                raise OSError('injected swap failure')
                            return real_replace(src, dst)

                        with mock.patch.object(skse_scripts.os, 'replace',
                                               side_effect=fail_swap):
                            with self.assertRaisesRegex(OSError, 'injected swap failure'):
                                skse_scripts.prepare(root, archive)
                    else:
                        real_verify = skse_scripts._verify_scripts_dir

                        def fail_post_swap(path):
                            if Path(path) == root / 'scripts':
                                return ['injected post-swap verification failure']
                            return real_verify(path)

                        with mock.patch.object(skse_scripts, '_verify_scripts_dir',
                                               side_effect=fail_post_swap):
                            with self.assertRaisesRegex(ValueError, 'post-swap verification'):
                                skse_scripts.prepare(root, archive)

                    self.assertTrue((scripts / 'Source/Example.psc').is_file())
                    self.assertEqual((scripts / 'Source/Example.psc').read_bytes(),
                                     b'preserve this source')
                    self.assertTrue((scripts / 'actor.pex').is_file())
                    self.assertEqual((scripts / 'actor.pex').read_bytes(), b'actor old')

    def test_header_manifest_matches_python_manifest(self):
        header = (ROOT / 'macos/skse_script_manifest.h').read_text()
        self.assertIn('kSKSEScriptManifest[60]', header)
        entries = re.findall(r'\{\s*"([^"]+)"\s*,\s*"([0-9a-f]{64})"\s*\}', header)
        self.assertEqual(len(entries), 60)
        self.assertEqual([name for name, _ in entries], sorted(skse_scripts.MANIFEST))
        self.assertEqual(dict(entries), skse_scripts.MANIFEST)

    def test_native_header_validation_failures_and_synthetic_success(self):
        # Real header: every invalid directory must be rejected with a reason.
        c_fail = self.tmp / 'validate_fail.c'
        c_fail.write_text(
            '#include "skse_script_manifest.h"\n'
            '#include <stdio.h>\n'
            'int main(int argc, char **argv) {\n'
            '  char err[256];\n'
            '  if (argc < 2) return 99;\n'
            '  for (int i = 1; i < argc; i++) {\n'
            '    err[0] = 0;\n'
            '    int ok = skse_validate_scripts_dir(argv[i], err, sizeof(err));\n'
            '    if (ok || !err[0]) {\n'
            '      fprintf(stderr, "path %s unexpectedly ok=%d err=%s\\n", argv[i], ok, err);\n'
            '      return i;\n'
            '    }\n'
            '  }\n'
            '  return 0;\n'
            '}\n'
        )
        binary = self.tmp / 'validate_fail'
        subprocess.run([*COMPILER, *PLATFORM_FLAGS, '-std=gnu11', '-I',
                        str(ROOT / 'macos'), str(c_fail), '-o', str(binary)], check=True)

        missing = self.tmp / 'missing-root'
        empty = self.tmp / 'empty-root'
        (empty / 'scripts').mkdir(parents=True)
        symlink_root_target = self.tmp / 'symlink-root-target'
        (symlink_root_target / 'scripts').mkdir(parents=True)
        symlink_root = self.tmp / 'symlink-root'
        symlink_root.symlink_to(symlink_root_target, target_is_directory=True)
        symlink_scripts_root = self.tmp / 'symlink-scripts-root'
        symlink_scripts_root.mkdir()
        real_scripts = self.tmp / 'real-scripts-dir'
        real_scripts.mkdir()
        (symlink_scripts_root / 'scripts').symlink_to(real_scripts, target_is_directory=True)

        outside = self.tmp / 'outside.bin'
        outside.write_bytes(b'not empty')
        symlink_file_root = self.tmp / 'symlink-file-root'
        (symlink_file_root / 'scripts').mkdir(parents=True)
        (symlink_file_root / 'scripts/activemagiceffect.pex').symlink_to(outside)
        empty_file_root = self.tmp / 'empty-file-root'
        (empty_file_root / 'scripts').mkdir(parents=True)
        (empty_file_root / 'scripts/activemagiceffect.pex').write_bytes(b'')
        corrupt_file_root = self.tmp / 'corrupt-file-root'
        (corrupt_file_root / 'scripts').mkdir(parents=True)
        (corrupt_file_root / 'scripts/activemagiceffect.pex').write_bytes(b'wrong')

        paths = [missing, empty, symlink_root, symlink_scripts_root,
                 symlink_file_root, empty_file_root, corrupt_file_root]
        subprocess.run([str(binary), *map(str, paths)], check=True)

        # Synthetic 2-entry manifest against the same header validation logic.
        header = (ROOT / 'macos/skse_script_manifest.h').read_text()
        marker = 'kSKSEScriptManifest[60] = {'
        self.assertIn(marker, header)
        prefix, rest = header.split(marker, 1)
        body_end = rest.index('\n};')
        entry_lines = '\n'.join([
            f'    {{ "one.pex", "{sha(b"one-bytes")}" }},',
            f'    {{ "two.pex", "{sha(b"two-bytes")}" }},',
        ])
        synthetic_header = (prefix + 'kSKSEScriptManifest[2] = {\n' +
                            entry_lines + rest[body_end:])
        include_dir = self.tmp / 'synthetic-include'
        include_dir.mkdir()
        (include_dir / 'skse_script_manifest.h').write_text(synthetic_header)

        valid_root = self.tmp / 'synthetic-valid'
        write_scripts(valid_root, {'one.pex': b'one-bytes', 'two.pex': b'two-bytes'})
        corrupt_root = self.tmp / 'synthetic-corrupt'
        write_scripts(corrupt_root, {'one.pex': b'one-bytes', 'two.pex': b'tampered'})

        c_ok = self.tmp / 'validate_ok.c'
        c_ok.write_text(
            '#include "skse_script_manifest.h"\n'
            '#include <stdio.h>\n'
            'int main(int argc, char **argv) {\n'
            '  char err[256];\n'
            '  if (argc != 3) return 99;\n'
            '  if (!skse_validate_scripts_dir(argv[1], err, sizeof(err))) {\n'
            '    fprintf(stderr, "expected valid: %s\\n", err); return 1;\n'
            '  }\n'
            '  if (skse_validate_scripts_dir(argv[2], err, sizeof(err))) {\n'
            '    fprintf(stderr, "expected corrupt rejection\\n"); return 2;\n'
            '  }\n'
            '  return 0;\n'
            '}\n'
        )
        ok_binary = self.tmp / 'validate_ok'
        subprocess.run([*COMPILER, *PLATFORM_FLAGS, '-std=gnu11', '-I', str(include_dir),
                        str(c_ok), '-o', str(ok_binary)], check=True)
        subprocess.run([str(ok_binary), str(valid_root), str(corrupt_root)], check=True)


if __name__ == '__main__':
    unittest.main()
