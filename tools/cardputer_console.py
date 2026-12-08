#!/usr/bin/env python3
"""Capture Cardputer USB output and send input without toggling modem lines."""
import argparse
from contextlib import nullcontext
import errno
import os
import select
import sys
import termios
import time
import tty


DISCONNECT_ERRORS = (errno.ENXIO, errno.ENODEV, errno.EIO)


def open_port(path, wait):
    while True:
        try:
            return os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        except OSError as error:
            if not wait or error.errno not in (errno.ENOENT, errno.ENXIO, errno.ENODEV):
                raise
            time.sleep(0.05)


def run_console(port, log):
    # TCSAFLUSH discards boot bytes already queued by the macOS CDC driver.
    # Keep modem lines untouched and prevent a hangup when closing the port.
    tty.setraw(port, termios.TCSANOW)
    attrs = termios.tcgetattr(port)
    attrs[2] &= ~termios.HUPCL
    attrs[4:6] = [termios.B115200, termios.B115200]
    termios.tcsetattr(port, termios.TCSANOW, attrs)

    print(f"Listening on {os.ttyname(port)}", file=sys.stderr, flush=True)
    stdin = sys.stdin.fileno()
    pending = b""
    while True:
        readers = [port]
        if stdin is not None and not pending:
            readers.append(stdin)
        readable, writable, _ = select.select(readers, [port] if pending else [], [])
        if port in readable:
            try:
                data = os.read(port, 8192)
            except BlockingIOError:
                data = None
            except OSError as error:
                if error.errno not in DISCONNECT_ERRORS:
                    raise
                data = b""
            if data == b"":
                if pending:
                    raise OSError("USB disconnected with unsent console input")
                return True
            if data is not None:
                if log is not None:
                    log.write(data)
                    log.flush()
                sys.stdout.buffer.write(data)
                sys.stdout.buffer.flush()
        if port in writable:
            try:
                sent = os.write(port, pending)
            except BlockingIOError:
                pass
            else:
                if not sent:
                    raise OSError("USB accepted no console input")
                pending = pending[sent:]
        if stdin in readable:
            pending = os.read(stdin, 4096)
            if not pending:
                if os.isatty(stdin):
                    return False
                # Piped commands may take minutes to finish on the device.
                stdin = None


def main():
    parser = argparse.ArgumentParser(description=__doc__, epilog=(
        "Send commands with a single LF or CR. Ctrl+C or interactive EOF closes "
        "the console. After piped input ends, capture continues until disconnect or Ctrl+C."))
    parser.add_argument("--port", default="/dev/cu.usbmodem2101", help="USB serial device")
    parser.add_argument("--log", metavar="FILE", help="capture exact device bytes in a new file")
    parser.add_argument("--wait", action="store_true", help="wait for the device to appear")
    parser.add_argument("--follow", action="store_true",
                        help="wait and keep capturing across USB disconnects and resets")
    args = parser.parse_args()
    try:
        with (open(args.log, "xb") if args.log else nullcontext()) as log:
            wait = args.wait or args.follow
            if wait:
                print(f"Waiting for {args.port}", file=sys.stderr, flush=True)
            while True:
                port = open_port(args.port, wait)
                try:
                    disconnected = run_console(port, log)
                except termios.error as error:
                    # A device can disappear between open and tcsetattr.
                    if not args.follow or error.args[0] not in DISCONNECT_ERRORS:
                        raise
                    disconnected = True
                finally:
                    os.close(port)
                if not (args.follow and disconnected):
                    break
                print(f"Disconnected; waiting for {args.port}", file=sys.stderr, flush=True)
                time.sleep(0.1)
    except KeyboardInterrupt:
        return 130
    except (OSError, termios.error) as error:
        print(f"cardputer_console: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
