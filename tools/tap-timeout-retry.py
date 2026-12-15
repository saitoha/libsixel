#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Give a macOS CI test one more attempt after its deadline expires."""

import fcntl
import os
import signal
import subprocess
import sys
import time


def pipe_holders(fd):
    # Every attempt inherits a private pipe endpoint. Darwin's lsof reports
    # the same identity even after an exec of a system binary or reparenting.
    # Match the pipe, rather than just the descriptor number, across parallel
    # tests. The supervisor keeps its own copy until cleanup is complete.
    fields = subprocess.check_output(
        ['/usr/sbin/lsof', '-wnP', '-a', '-u', str(os.getuid()), '-d', str(fd),
         '-F0ptn'], timeout=2,
    ).replace(b'\0\n', b'\0').split(b'\0')
    handles = {}
    pid = None
    kind = None
    for field in fields:
        if field.startswith(b'p') and field[1:].isdigit():
            pid = int(field[1:])
            kind = None
        elif pid is not None and field.startswith(b'n->') and kind == b'tPIPE':
            handles[pid] = field
        elif field.startswith(b't'):
            kind = field
    own_pipe = handles.pop(os.getpid(), None)
    if own_pipe is None:
        raise RuntimeError('could not identify the test attempt pipe')
    return {pid for pid, pipe in handles.items() if pipe == own_pipe}


def live_processes(root, fd):
    members = pipe_holders(fd)
    members.add(root)
    snapshot = subprocess.check_output(
        ['/bin/ps', '-ax', '-o', 'pid=,ppid=,pgid=,stat='], timeout=2,
    )
    rows = {}
    for line in snapshot.splitlines():
        fields = line.split()
        if len(fields) != 4 or not all(part.isdigit() for part in fields[:3]):
            continue
        pid, parent, group = map(int, fields[:3])
        rows[pid] = (parent, fields[3])
        if group == root:
            members.add(pid)

    while True:
        descendants = {pid for pid, (parent, _) in rows.items()
                       if parent in members} - members
        if not descendants:
            break
        members.update(descendants)
    return {pid: rows[pid][1] for pid in members
            if pid in rows and not rows[pid][1].startswith(b'Z')}


def send_signal(pid, sig):
    try:
        os.kill(pid, sig)
    except ProcessLookupError:
        pass


def stop_attempt(process, fd):
    # Keep the root waitable until the final scan so its PID cannot be reused.
    # Freeze the tree before killing any parents, or a setsid() child could be
    # reparented before the next scan. A second scan checks forks concurrent
    # with the first round of signals.
    deadline = time.monotonic() + 4
    stopped = set()
    live = {}
    try:
        while True:
            live = live_processes(process.pid, fd)
            if all(state.startswith(b'T') for state in live.values()):
                break
            if time.monotonic() >= deadline:
                break
            for pid, state in live.items():
                if not state.startswith(b'T'):
                    send_signal(pid, signal.SIGSTOP)
                    stopped.add(pid)
            time.sleep(0.02)
    finally:
        # The original group remains ours while the root is still waitable.
        # Kill it even if inspecting the process table failed.
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        for pid in live.keys() | stopped:
            send_signal(pid, signal.SIGKILL)

    deadline = time.monotonic() + 4
    while True:
        live = live_processes(process.pid, fd)
        if not live:
            break
        if time.monotonic() >= deadline:
            raise RuntimeError('test descendants still alive after SIGKILL')
        for pid in live:
            send_signal(pid, signal.SIGKILL)
        time.sleep(0.02)
    return process.communicate(timeout=2)[0]


def run_attempt(command, budget, retry):
    env = os.environ.copy()
    if 'MESON_BUILD_ROOT' in env and not env.get('MESON_TEST_RUN_ID'):
        # Binding setup locks are shared by all tests in the Meson invocation.
        env['MESON_TEST_RUN_ID'] = str(os.getppid())
    if retry and env.get('ARTIFACT_LOCAL_DIR'):
        env['ARTIFACT_LOCAL_DIR'] = os.path.join(
            env['ARTIFACT_LOCAL_DIR'], 'retry')
    reader, writer = os.pipe()
    try:
        # Keep the marker away from descriptors tests use for redirections.
        fd = fcntl.fcntl(writer, fcntl.F_DUPFD_CLOEXEC, 32)
        os.close(writer)
        writer = fd
        process = subprocess.Popen(command, start_new_session=True,
                                   pass_fds=(fd,), stdout=subprocess.PIPE,
                                   env=env)
        try:
            output, _ = process.communicate(timeout=budget)
        except subprocess.TimeoutExpired:
            output = stop_attempt(process, fd)
            return 124, output, True
        except KeyboardInterrupt:
            stop_attempt(process, fd)
            raise
    finally:
        os.close(reader)
        os.close(writer)
    status = process.returncode
    return (status if status >= 0 else 128 - status), output, False


def interrupt(_signum, _frame):
    raise KeyboardInterrupt


def main(name, budget, command):
    signal.signal(signal.SIGTERM, interrupt)
    signal.signal(signal.SIGHUP, interrupt)
    start = time.monotonic()
    for attempt in (1, 2):
        status, output, timed_out = run_attempt(command, budget, attempt == 2)
        if not timed_out:
            sys.stdout.buffer.write(output)
            break
        print(f'# Timeout after {budget:g}s (attempt {attempt}/2)',
              file=sys.stderr, flush=True)
        # A partial TAP plan from a timed-out attempt is diagnostic only.
        sys.stderr.buffer.write(output)
        sys.stderr.buffer.flush()
        if attempt == 1:
            print('# Retrying after timeout', file=sys.stderr, flush=True)
        else:
            print('1..1\nnot ok 1 - test timed out twice')
    if name:
        elapsed = (time.monotonic() - start) * 1000
        print(f'\n# child-time: 1 {elapsed:.9f} ms {status} '
              f'{int(timed_out)} {name}', file=sys.stderr)
    return status


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1], float(sys.argv[2]), sys.argv[3:]))
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        print(f'TAP timeout supervisor: {error}', file=sys.stderr)
        sys.exit(125)
