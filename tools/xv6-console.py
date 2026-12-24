"""Boot an already built test tree and validate the actual xv6 shell output."""
import os
import re
import select
import signal
import subprocess
import sys
import time

def until_prompt():
    deadline = time.monotonic()+100
    output = bytearray()
    while time.monotonic() < deadline:
        if not select.select([guest.stdout], [], [], 1)[0]:
            continue
        block = os.read(guest.stdout.fileno(),4096)
        if not block:
            break
        output.extend(block)
        sys.stdout.buffer.write(block)
        sys.stdout.flush()
        if b"panic:" in output or b"FAIL:" in output:
            raise RuntimeError("xv6 reported a failure")
        if output.endswith(b"$ "):
            return output.decode(errors="replace")
    raise RuntimeError("No xv6 prompt. Check the build and QEMU output.")

guest = subprocess.Popen(["make","-s","CPUS=1","qemu"],stdin=subprocess.PIPE,
    stdout=subprocess.PIPE,stderr=subprocess.STDOUT,start_new_session=True)
try:
    until_prompt()
    for test in sys.argv[1:]:
        guest.stdin.write((test+"\n").encode())
        guest.stdin.flush()
        output=until_prompt()
        if "ALL "+test.upper()+" CHECKS PASSED" not in output:
            raise RuntimeError(test+" did not finish")
        if test=="tracetest":
            pair=re.search(r"TRACE_EXPECT parent=(\d+) child=(\d+)",output)
            seen=re.findall(r"TRACE pid=(\d+) syscall=getpid number=11 return=(\d+)",output)
            if not pair or seen != [(x,x) for x in (pair[1],pair[2],pair[1])]:
                raise RuntimeError("Unexpected trace when enabling, inheriting or disabling")
finally:
    if guest.poll() is None:
        try:
            guest.stdin.write(b"\x01x")
            guest.stdin.flush()
            guest.wait(timeout=4)
        except (BrokenPipeError,subprocess.TimeoutExpired):
            if guest.poll() is None:
                os.killpg(guest.pid,signal.SIGTERM)
                guest.wait(timeout=5)
