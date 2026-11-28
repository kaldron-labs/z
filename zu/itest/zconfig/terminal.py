"""Run an installer or configuration prompt in a foreground pseudo-terminal."""
import errno
import fcntl
import os
import pty
import select
import signal
import struct
import termios
import time


def terminal_run(root, env, command, steps):
    read_gate, write_gate = os.pipe()
    pid, fd = pty.fork()
    if not pid:
        os.close(write_gate)
        os.read(read_gate, 1)
        os.close(read_gate)
        os.chdir(root)
        os.execve(command[0], command, env)
    os.close(read_gate)
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 32, 100, 0, 0))
    original = termios.tcgetattr(fd)
    os.write(write_gate, b"x")
    os.close(write_gate)
    data = bytearray()

    def read_available():
        if select.select([fd], [], [], 0.1)[0]:
            try:
                data.extend(os.read(fd, 8192))
            except OSError as error:
                if error.errno != errno.EIO:
                    raise

    def wait_for(marker):
        deadline = time.monotonic() + 10
        while marker not in data and time.monotonic() < deadline:
            read_available()
        assert marker in data, data

    try:
        for marker, action in steps:
            wait_for(marker)
            if isinstance(action, int):
                os.kill(pid, action)
            elif action == "resize":
                fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 32, 110, 0, 0))
            else:
                os.write(fd, action)
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            read_available()
            exited, status = os.waitpid(pid, os.WNOHANG)
            if exited:
                pid = 0
                assert termios.tcgetattr(fd) == original, data
                return os.waitstatus_to_exitcode(status), bytes(data)
        raise AssertionError(data)
    finally:
        if pid:
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            os.waitpid(pid, 0)
        os.close(fd)
