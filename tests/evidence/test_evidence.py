"""Offline regression tests for the Stage 1 evidence recorder."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[2] / 'tools' / 'evidence' / 'evidence.py'


class RecorderTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.repo = self.root / 'repo'
        self.repo.mkdir()
        subprocess.run(['git', 'init', '-q', str(self.repo)], check=True)
        subprocess.run(['git', '-C', str(self.repo), 'config', 'user.email', 'test@example.invalid'], check=True)
        subprocess.run(['git', '-C', str(self.repo), 'config', 'user.name', 'Evidence Test'], check=True)
        (self.repo / 'source.txt').write_text('source', encoding='utf-8')
        subprocess.run(['git', '-C', str(self.repo), 'add', 'source.txt'], check=True)
        subprocess.run(['git', '-C', str(self.repo), 'commit', '-qm', 'fixture'], check=True)
        self.session = self.root / 'evidence'
        result = self.call('init', '--repo', str(self.repo), '--session', str(self.session),
                           '--target', 'android', '--arch', 'arm64-v8a', '--config', 'Debug',
                           '--compiler', 'fixture', '--qt', 'fixture', '--sdk', 'fixture',
                           '--dependencies', 'fixture')
        self.assertEqual(result.returncode, 0, result.stderr)

    def call(self, *args):
        return subprocess.run([sys.executable, str(TOOL), *args], text=True, capture_output=True)

    def data(self):
        return json.loads((self.session / 'evidence.json').read_text(encoding='utf-8'))

    def run_command(self, code, *options):
        return self.call('run', '--session', str(self.session), '--level', 'unit', '--label', 'fixture',
                         *options, '--', sys.executable, '-c', code)

    def test_revision_and_manual_skipped_are_explicit(self):
        result = self.call('record', '--session', str(self.session), '--level', 'physical-device',
                           '--label', 'tablet', '--status', 'skipped', '--notes', 'no hardware')
        self.assertEqual(result.returncode, 0)
        data = self.data()
        self.assertTrue(data['source']['clean'])
        self.assertEqual(len(data['source']['commit']), 40)
        self.assertEqual(data['entries'][0]['status'], 'skipped')
        self.assertEqual(data['target']['platform'], 'android')

    def test_success_failure_and_missing_executable(self):
        self.assertEqual(self.run_command('print("hello")').returncode, 0)
        self.assertEqual(self.run_command('raise SystemExit(7)').returncode, 1)
        r = self.call('run', '--session', str(self.session), '--level', 'compile', '--label',
                      'missing', '--', 'komapaint-nonexistent-executable')
        self.assertEqual(r.returncode, 1)
        statuses = [e['status'] for e in self.data()['entries']]
        self.assertEqual(statuses, ['passed', 'failed', 'failed'])
        self.assertIn('individual cases not established', self.data()['entries'][0]['coverage'])

    def test_junit_cases_and_stale_file(self):
        report = self.root / 'test.xml'
        xml = '<testsuite><testcase name="works"/><testcase name="missing"><skipped/></testcase></testsuite>'
        code = 'from pathlib import Path; Path(%r).write_text(%r)' % (str(report), xml)
        self.assertEqual(self.run_command(code, '--junit', str(report)).returncode, 0)
        cases = self.data()['entries'][0]['test_cases']
        self.assertEqual([x['status'] for x in cases], ['passed', 'skipped'])
        self.assertEqual(self.run_command('pass', '--junit', str(report)).returncode, 2)

    def test_empty_or_failed_junit_fails_command_evidence(self):
        report = self.root / 'empty.xml'
        code = 'from pathlib import Path; Path(%r).write_text("<testsuite/>")' % str(report)
        self.assertEqual(self.run_command(code, '--junit', str(report)).returncode, 1)
        self.assertIn('no test cases', self.data()['entries'][0]['junit_error'])
        report2 = self.root / 'failed.xml'
        code = 'from pathlib import Path; Path(%r).write_text(%r)' % (str(report2), '<testsuite><testcase name="x"><failure/></testcase></testsuite>')
        self.assertEqual(self.run_command(code, '--junit', str(report2)).returncode, 1)
        self.assertEqual(self.data()['entries'][1]['test_cases'][0]['status'], 'failed')

    def test_changed_source_blocks_record(self):
        (self.repo / 'source.txt').write_text('changed', encoding='utf-8')
        result = self.call('record', '--session', str(self.session), '--level', 'physical-device',
                           '--label', 'changed', '--status', 'passed', '--notes', 'x')
        self.assertEqual(result.returncode, 2)
        self.assertEqual(self.data()['entries'], [])

    def test_command_changing_source_cannot_pass(self):
        code = 'from pathlib import Path; Path("source.txt").write_text("changed")'
        self.assertEqual(self.run_command(code).returncode, 1)
        self.assertIn('source_error', self.data()['entries'][0])

    def test_timeout_is_failed_and_recorded(self):
        result = self.run_command('import time; time.sleep(5)', '--timeout', '1')
        self.assertEqual(result.returncode, 1)
        self.assertEqual(self.data()['entries'][0]['status'], 'failed')
        self.assertIsNone(self.data()['entries'][0]['exit_code'])

    def test_untracked_source_change_is_detected(self):
        (self.repo / 'new.txt').write_text('untracked', encoding='utf-8')
        result = self.call('record', '--session', str(self.session), '--level', 'source-inspection',
                           '--label', 'changed', '--status', 'passed', '--notes', 'x')
        self.assertEqual(result.returncode, 2)

    def test_malformed_and_all_skipped_are_not_passes(self):
        malformed = self.root / 'malformed.xml'
        code = 'from pathlib import Path; Path(%r).write_text(%r)' % (str(malformed), '<broken')
        self.assertEqual(self.run_command(code, '--junit', str(malformed)).returncode, 1)
        skipped = self.root / 'skipped.xml'
        code = 'from pathlib import Path; Path(%r).write_text(%r)' % (str(skipped), '<testsuite><testcase name="x"><skipped/></testcase></testsuite>')
        self.assertEqual(self.run_command(code, '--junit', str(skipped)).returncode, 1)
        self.assertEqual(self.data()['entries'][1]['test_cases'][0]['status'], 'skipped')

    def test_artifact_hash_and_missing_file(self):
        artifact = self.root / 'app.zip'
        artifact.write_bytes(b'fixture')
        result = self.call('artifact', '--session', str(self.session), '--label', 'package', '--file', str(artifact))
        self.assertEqual(result.returncode, 0)
        self.assertEqual(len(self.data()['artifacts'][0]['sha256']), 64)
        self.assertEqual(self.call('artifact', '--session', str(self.session), '--label', 'x', '--file', str(self.root / 'missing')).returncode, 2)

    def test_session_inside_source_rejected(self):
        result = self.call('init', '--repo', str(self.repo), '--session', str(self.repo / 'evidence'),
                           '--target', 'windows', '--arch', 'x64', '--config', 'Release', '--compiler',
                           'x', '--qt', 'x', '--sdk', 'x', '--dependencies', 'x')
        self.assertEqual(result.returncode, 2)


if __name__ == '__main__':
    unittest.main()
