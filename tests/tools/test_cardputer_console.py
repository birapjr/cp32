"""Exercise the POSIX USB capture tool with a pseudo-terminal as the Cardputer."""
from contextlib import contextmanager, ExitStack
import os
from pathlib import Path
import select
import signal
import subprocess
import sys
import tempfile
import termios
import tty
import unittest


TOOL = Path(__file__).resolve().parents[2] / "tools/cardputer_console.py"


def read_exact(fd, length):
    data = b""
    while len(data) < length:
        if not select.select([fd], [], [], 5)[0]:
            raise AssertionError(f"timed out after receiving {data!r}")
        chunk = os.read(fd, length - len(data))
        if not chunk:
            raise AssertionError(f"unexpected EOF after {data!r}")
        data += chunk
    return data


@contextmanager
def console(command, stdin=subprocess.PIPE):
    proc = subprocess.Popen(command, stdin=stdin, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    with proc:
        try:
            yield proc
        finally:
            if proc.poll() is None:
                proc.kill()


class ConsoleTest(unittest.TestCase):
    def setUp(self):
        self.resources = ExitStack()
        self.addCleanup(self.resources.close)
        self.directory = Path(self.resources.enter_context(tempfile.TemporaryDirectory()))
        self.master, self.slave = self.pty()
        self.device = os.ttyname(self.slave)

    def pty(self):
        master, slave = os.openpty()
        self.resources.callback(os.close, master)
        self.resources.callback(os.close, slave)
        return master, slave

    def test_wait_capture_and_piped_commands(self):
        # Queue output before the tool opens the port, as happens at cold boot.
        tty.setraw(self.slave, termios.TCSANOW)
        attrs = termios.tcgetattr(self.slave)
        attrs[2] |= termios.HUPCL
        termios.tcsetattr(self.slave, termios.TCSANOW, attrs)
        boot = b"ESP-ROM\r\n\x00\x80"
        os.write(self.master, boot)
        link = self.directory / "board"
        log = self.directory / "capture"
        # Force short writes and one EAGAIN for a writable nonblocking port.
        wrapper = """
import os, runpy, sys
original_write = os.write
def short_write(fd, data):
    if not getattr(short_write, 'retried', False):
        short_write.retried = True
        raise BlockingIOError()
    return original_write(fd, data[:3])
os.write = short_write
sys.argv = sys.argv[1:]
runpy.run_path(sys.argv[0], run_name="__main__")
"""
        command = [sys.executable, "-c", wrapper, str(TOOL), "--wait",
                   "--port", str(link), "--log", str(log)]
        with console(command) as proc:
            waiting = f"Waiting for {link}\n".encode()
            self.assertEqual(read_exact(proc.stderr.fileno(), len(waiting)), waiting)
            link.symlink_to(self.device)
            self.assertEqual(read_exact(proc.stdout.fileno(), len(boot)), boot)
            self.assertFalse(termios.tcgetattr(self.slave)[2] & termios.HUPCL)
            commands = b"ps\nhello --line\nabc\x08d\n"
            proc.stdin.write(commands)
            proc.stdin.close()
            self.assertEqual(read_exact(self.master, len(commands)), commands)
            reply = b"abd\r\nHello exit=0\r\n"
            os.write(self.master, reply)
            self.assertEqual(read_exact(proc.stdout.fileno(), len(reply)), reply)
            proc.send_signal(signal.SIGINT)
            self.assertEqual(proc.wait(timeout=5), 130)
        self.assertEqual(log.read_bytes(), boot + reply)

    def test_interactive_eof(self):
        keyboard, input_tty = self.pty()
        with console([sys.executable, str(TOOL), "--port", self.device], stdin=input_tty) as proc:
            status = f"Listening on {self.device}\n".encode()
            self.assertEqual(read_exact(proc.stderr.fileno(), len(status)), status)
            os.write(keyboard, b"\x04")
            self.assertEqual(proc.wait(timeout=5), 0)

    def test_follow_reopens_a_reenumerated_device(self):
        new_master, new_slave = self.pty()
        link = self.directory / "board"
        log = self.directory / "resets"
        first_master, first_slave = os.openpty()
        with os.fdopen(first_master, "rb", buffering=0) as first, os.fdopen(first_slave, "rb") as slave:
            old_path = os.ttyname(slave.fileno())
            new_path = os.ttyname(new_slave)
            link.symlink_to(old_path)
            command = [sys.executable, str(TOOL), "--follow", "--port", str(link), "--log", str(log)]
            with console(command) as proc:
                def status(message):
                    line = (message + "\n").encode()
                    self.assertEqual(read_exact(proc.stderr.fileno(), len(line)), line)
                status(f"Waiting for {link}")
                status(f"Listening on {old_path}")
                os.write(first.fileno(), b"first boot\r\n")
                self.assertEqual(read_exact(proc.stdout.fileno(), 12), b"first boot\r\n")
                link.unlink()
                first.close()
                status(f"Disconnected; waiting for {link}")
                link.symlink_to(new_path)
                status(f"Listening on {new_path}")
                os.write(new_master, b"next boot\r\n")
                self.assertEqual(read_exact(proc.stdout.fileno(), 11), b"next boot\r\n")
                proc.stdin.write(b"ps\n")
                proc.stdin.flush()
                self.assertEqual(read_exact(new_master, 3), b"ps\n")
                proc.send_signal(signal.SIGINT)
                self.assertEqual(proc.wait(timeout=5), 130)
        self.assertEqual(log.read_bytes(), b"first boot\r\nnext boot\r\n")

    def test_existing_log_is_preserved(self):
        log = self.directory / "previous"
        log.write_bytes(b"earlier boot")
        proc = subprocess.run([sys.executable, str(TOOL), "--log", str(log),
                               "--wait", "--port", str(self.directory / "missing")],
                              capture_output=True, timeout=5)
        self.assertNotEqual(proc.returncode, 0)
        self.assertEqual(log.read_bytes(), b"earlier boot")


if __name__ == "__main__":
    unittest.main()
