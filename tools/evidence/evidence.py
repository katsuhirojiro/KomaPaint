#!/usr/bin/env python3
"""Offline build evidence recorder; records observations, never certifies a build."""
import argparse
import datetime as dt
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import xml.etree.ElementTree as ET

LEVELS = ('source-inspection', 'compile', 'unit', 'integration', 'packaging',
          'emulator', 'physical-device', 'artist-workflow', 'benchmark', 'release')
STATES = ('passed', 'failed', 'skipped', 'not-run')


def timestamp():
    return dt.datetime.now(dt.timezone.utc).isoformat()


def command_output(args, cwd):
    try:
        p = subprocess.run(args, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, errors='replace', timeout=15, check=False)
        return {'command': args, 'exit_code': p.returncode, 'output': p.stdout.strip()}
    except (OSError, subprocess.TimeoutExpired) as exc:
        return {'command': args, 'exit_code': None, 'output': str(exc)}


def git(repo, *args):
    p = subprocess.run(['git', '-C', str(repo), *args], stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, check=True)
    return p.stdout


def file_hash(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def source_state(repo):
    head = git(repo, 'rev-parse', 'HEAD').decode().strip()
    branch = git(repo, 'symbolic-ref', '--quiet', '--short', 'HEAD').decode().strip()
    status = git(repo, 'status', '--porcelain=v1', '-z', '--untracked-files=all')
    # Hash changes, including untracked file content. This is not a replacement
    # for a clean checkout or proof that a pre-existing build directory matches.
    digest = hashlib.sha256(status)
    digest.update(git(repo, 'diff', '--binary', 'HEAD', '--'))
    names = git(repo, 'ls-files', '--others', '--exclude-standard', '-z')
    for name in sorted(n for n in names.split(b'\0') if n):
        p = repo / os.fsdecode(name)
        digest.update(name + b'\0')
        if p.is_symlink():
            digest.update(os.fsencode(os.readlink(p)))
        elif p.is_file():
            digest.update(file_hash(p).encode())
        else:
            digest.update(b'<not-regular>')
    return {'commit': head, 'branch': branch, 'clean': not bool(status),
            'status_porcelain_z': status.decode('utf-8', errors='backslashreplace'),
            'snapshot_sha256': digest.hexdigest()}


def read_session(path):
    return json.loads((path / 'evidence.json').read_text(encoding='utf-8'))


def write_session(path, data):
    tmp = path / 'evidence.json.tmp'
    tmp.write_text(json.dumps(data, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    os.replace(tmp, path / 'evidence.json')


def verify_source(data):
    current = source_state(Path(data['repository']))
    if current != data['source']:
        raise ValueError('Source revision or working tree changed; start a new evidence session.')


def junit_cases(path):
    root = ET.parse(path).getroot()
    if root.tag not in ('testsuite', 'testsuites'):
        raise ValueError('Not a JUnit testsuite or testsuites document')
    cases = []
    for case in root.iter('testcase'):
        if case.find('failure') is not None or case.find('error') is not None:
            result = 'failed'
        elif case.find('skipped') is not None:
            result = 'skipped'
        else:
            result = 'passed'
        cases.append({'name': case.get('name', ''), 'classname': case.get('classname', ''),
                      'status': result})
    if not cases:
        raise ValueError('JUnit report has no test cases; an empty suite is not a pass')
    return cases


def init(args):
    repo = Path(args.repo).resolve()
    session = Path(args.session).resolve()
    if session == repo or repo in session.parents:
        raise ValueError('Put the evidence directory outside the source checkout.')
    state = source_state(repo)
    session.mkdir(parents=True, exist_ok=False)
    data = {'schema_version': 1, 'created_utc': timestamp(), 'repository': str(repo),
            'source': state, 'target': {'platform': args.target, 'architecture': args.arch,
            'configuration': args.config}, 'declared_environment': {'compiler': args.compiler,
            'qt': args.qt, 'sdk': args.sdk, 'dependencies': args.dependencies},
            'host': {'platform': platform.platform(), 'architecture': platform.machine(),
                     'python': platform.python_version()},
            'tools': [command_output([tool, '--version'], repo) for tool in ('cmake', 'ctest', 'git')],
            'entries': [], 'artifacts': [],
            'caveat': 'User-declared environment and artifact provenance are not independently attested. A clean, freshly configured build is required for release evidence.'}
    write_session(session, data)
    print('Created', session / 'evidence.json')
    if not state['clean']:
        print('WARNING: working tree is dirty; evidence is not a clean commit build.')


def run(args):
    session = Path(args.session).resolve()
    data = read_session(session)
    verify_source(data)
    cmd = args.command
    if cmd and cmd[0] == '--':
        cmd = cmd[1:]
    if not cmd:
        raise ValueError('A command after -- is required')
    cwd = Path(args.cwd).resolve() if args.cwd else Path(data['repository'])
    junit = Path(args.junit).resolve() if args.junit else None
    if junit and junit.exists():
        raise ValueError('JUnit destination already exists; select a new path to prevent stale results.')
    number = len(data['entries']) + 1
    log = session / ('%03d-%s.log' % (number, args.level))
    started = timestamp()
    try:
        with log.open('xb') as f:
            try:
                result = subprocess.run(cmd, cwd=cwd, stdout=f, stderr=subprocess.STDOUT,
                                        timeout=args.timeout, check=False)
                code = result.returncode
                error = None
            except (OSError, subprocess.TimeoutExpired) as exc:
                code = None
                error = str(exc)
                f.write(('\nRecorder error: ' + error + '\n').encode('utf-8', 'replace'))
    except FileExistsError:
        raise ValueError('Log already exists; refusing to overwrite it.')
    entry = {'level': args.level, 'label': args.label, 'method': 'command',
             'command': cmd, 'cwd': str(cwd), 'started_utc': started, 'finished_utc': timestamp(),
             'exit_code': code, 'status': 'passed' if code == 0 else 'failed',
             'log': log.name, 'log_sha256': file_hash(log), 'notes': args.notes}
    if error:
        entry['error'] = error
    if junit:
        try:
            cases = junit_cases(junit)
            # Preserve exact report; copy bytes only after successfully parsing.
            report = session / ('%03d-junit.xml' % number)
            report.write_bytes(junit.read_bytes())
            entry['test_cases'] = cases
            entry['junit'] = report.name
            entry['junit_sha256'] = file_hash(report)
            if any(c['status'] == 'failed' for c in cases) or not any(c['status'] == 'passed' for c in cases):
                entry['status'] = 'failed'
        except (OSError, ValueError, ET.ParseError) as exc:
            entry['status'] = 'failed'
            entry['junit_error'] = str(exc)
    elif args.level in ('unit', 'integration'):
        entry['coverage'] = 'No JUnit provided; command result only, individual cases not established.'
    try:
        verify_source(data)
    except ValueError as exc:
        entry['status'] = 'failed'
        entry['source_error'] = str(exc)
    data['entries'].append(entry)
    write_session(session, data)
    print('%s: %s (%s)' % (args.label, entry['status'], log))
    return 0 if entry['status'] == 'passed' else 1


def record(args):
    session = Path(args.session).resolve()
    data = read_session(session)
    verify_source(data)
    data['entries'].append({'level': args.level, 'label': args.label, 'method': 'manual',
                            'status': args.status, 'notes': args.notes, 'recorded_utc': timestamp(),
                            'evidence_reference': args.reference,
                            'caveat': 'Manual observation is user-reported, not verified by this tool.'})
    write_session(session, data)
    print('Recorded', args.status, args.label)


def artifact(args):
    session = Path(args.session).resolve()
    data = read_session(session)
    verify_source(data)
    path = Path(args.file).resolve()
    if not path.is_file():
        raise ValueError('Artifact must be a regular file (archive bundles first).')
    data['artifacts'].append({'label': args.label, 'path': str(path), 'size': path.stat().st_size,
                              'sha256': file_hash(path), 'recorded_utc': timestamp(),
                              'caveat': 'Hash identifies bytes; it does not prove how or from which source they were built.'})
    write_session(session, data)
    print('Recorded SHA-256 for', path)


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest='action', required=True)
    a = sub.add_parser('init')
    a.add_argument('--repo', default='.')
    a.add_argument('--session', required=True)
    a.add_argument('--target', required=True, choices=['windows', 'macos', 'android'])
    for flag in ('arch', 'config', 'compiler', 'qt', 'sdk', 'dependencies'):
        a.add_argument('--' + flag, required=True, help='Actual value, or explicitly unknown/not applicable')
    a.set_defaults(func=init)
    a = sub.add_parser('run')
    a.add_argument('--session', required=True)
    a.add_argument('--level', choices=LEVELS, required=True)
    a.add_argument('--label', required=True)
    a.add_argument('--notes', default='')
    a.add_argument('--cwd')
    a.add_argument('--timeout', type=int, default=3600)
    a.add_argument('--junit', help='New JUnit output path generated by this command')
    a.add_argument('command', nargs=argparse.REMAINDER)
    a.set_defaults(func=run)
    a = sub.add_parser('record')
    a.add_argument('--session', required=True)
    a.add_argument('--level', choices=LEVELS, required=True)
    a.add_argument('--label', required=True)
    a.add_argument('--status', choices=STATES, required=True)
    a.add_argument('--notes', required=True)
    a.add_argument('--reference', default='none')
    a.set_defaults(func=record)
    a = sub.add_parser('artifact')
    a.add_argument('--session', required=True)
    a.add_argument('--label', required=True)
    a.add_argument('--file', required=True)
    a.set_defaults(func=artifact)
    return p


def main():
    args = parser().parse_args()
    try:
        result = args.func(args)
        return result or 0
    except (ValueError, OSError, subprocess.CalledProcessError, json.JSONDecodeError) as exc:
        print('Evidence error:', exc, file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
