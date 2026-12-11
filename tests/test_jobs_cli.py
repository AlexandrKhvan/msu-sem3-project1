import fcntl
import os
from pathlib import Path
import pty
import re
import select
import shlex
import signal
import subprocess
import sys
import tempfile
import termios
import time

binary = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/mysh")
checks = 0

def check(source, status=0, output="", error=None, *, script=False, **kwargs):
    global checks
    args = [binary] if script else [binary, "-c", source]
    result = subprocess.run(args, input=source if script else None,
                            text=True, capture_output=True, timeout=10, **kwargs)
    assert result.returncode == status, (source, result.returncode, result.stderr)
    assert result.stdout == output, (source, result.stdout, output)
    if error is None:
        assert not result.stderr, (source, result.stderr)
    else:
        assert error in result.stderr, (source, result.stderr)
    checks += 1
    return result

def python_command(code, *args):
    return shlex.join([sys.executable, "-c", code, *args])

check("fg", 1, error="no job control")
check("bg", 1, error="no job control")
check("fg %1", 1, error="no job control")
check("bg %1", 1, error="no job control")
check("jobs", 0, output="")
check("jobs -l", 1, error="not supported")
check("wait", 0, output="")
check("wait 999999", 127, error="not a child")
check("wait %9", 127, error="no such job")
check("wait %sleep", 1, error="unsupported job specification")
check("wait badarg", 1, error="not a pid")
check("kill", 1, error="usage:")
check("kill -BADSIG 1", 1, error="invalid signal")
check("kill -s BADSIG 1", 1, error="invalid signal")
check("kill -s", 1, error="-s requires")
check("kill %9", 1, error="no such job")
check("disown", 1, error="no such job")
check("disown %9", 1, error="no such job")
check("disown %1 %2", 1, error="too many arguments")

res = subprocess.run([binary, "-c", "help"], text=True, capture_output=True, timeout=10)
assert res.returncode == 0 and not res.stderr
for name in ["cd", "pwd", "echo", "help", "exit", "exec", "umask", "jobs", "fg", "bg", "kill", "wait", "disown"]:
    assert name in res.stdout, name
checks += 1

check("umask 0027 ; umask", output="0027\n")
check("umask 022 ; umask", output="0022\n")
check("umask 888", 1, error="invalid octal")
check("umask 1000", 1, error="out of range")
check("umask abc", 1, error="invalid octal")
check("umask 0022 0022", 1, error="too many arguments")

start = time.monotonic()
check("sleep 0.25 & echo immediate ; wait", output="immediate\n")
elapsed = time.monotonic() - start
assert elapsed >= 0.2, elapsed
checks += 1

check("false & wait %1", 1)
check("/bin/sh -c 'exit 42' & wait %1", 42)
check("/bin/sh -c 'exit 7' & sleep 0.2 ; wait %1", 7)
check("/bin/sh -c 'exit 11' & /bin/sh -c 'exit 22' & wait", 0)
check("sleep 0.1 | /bin/sh -c 'exit 23' & wait %1", 23)

check("sleep 10 & kill %1 ; wait %1", 128 + signal.SIGTERM)
check("sleep 10 & kill -TERM %1 ; wait %1", 128 + signal.SIGTERM)
check("sleep 10 & kill -s SIGKILL %1 ; wait %1", 128 + signal.SIGKILL)
check("sleep 10 & kill -9 %+ ; wait %1", 128 + signal.SIGKILL)
check("sleep 10 & sleep 10 & kill -TERM %- ; kill -KILL %+ ; wait %1", 128 + signal.SIGTERM)
check("sleep 10 | sleep 10 & kill -9 %1 ; wait %1", 128 + signal.SIGKILL)

check("cat & wait\necho from-script\n", output="from-script\n", script=True)

with tempfile.TemporaryDirectory(prefix="mysh-v1-") as directory:
    root = Path(directory)

    check("cat <> created", output="", cwd=root)
    assert (root / "created").exists()
    (root / "rw.txt").write_text("hello")
    rw_py = python_command(
        "import os; data = os.read(0, 10); os.write(0, b'-world'); print(data.decode())")
    check(rw_py + " <> rw.txt", output="hello\n", cwd=root)
    assert (root / "rw.txt").read_text() == "hello-world"

    both_cmd = python_command("import sys; sys.stdout.write('OUT1\\n'); sys.stdout.flush(); sys.stderr.write('ERR1\\n')")
    check(both_cmd + " &> both.log", cwd=root)
    txt = (root / "both.log").read_text()
    assert "OUT1\n" in txt and "ERR1\n" in txt, txt
    both_cmd2 = python_command("import sys; sys.stdout.write('OUT2\\n'); sys.stdout.flush(); sys.stderr.write('ERR2\\n')")
    check(both_cmd2 + " &>> both.log", cwd=root)
    txt2 = (root / "both.log").read_text()
    assert "OUT1\n" in txt2 and "ERR1\n" in txt2 and "OUT2\n" in txt2 and "ERR2\n" in txt2, txt2
    check("cd /nonexistent_mysh_dir_999 &> b_err ; echo ok", output="ok\n", cwd=root)
    assert "cd:" in (root / "b_err").read_text()
    check("echo second &>> b_err", cwd=root)
    assert "second\n" in (root / "b_err").read_text()

    check(both_cmd + " |& wc -l", output="2\n", cwd=root)
    check(both_cmd + " > only_f |& cat", output="", cwd=root)
    f_txt = (root / "only_f").read_text()
    assert "OUT1\n" in f_txt and "ERR1\n" in f_txt, f_txt

    check("umask 0027 ; echo x > masked ; " + python_command("import os; m = os.umask(0); os.umask(m); print(f'{m:04o}')"),
          output="0027\n", cwd=root)
    assert ((root / "masked").stat().st_mode & 0o777) == 0o640

    p = subprocess.Popen([binary, "-c", "exec " + python_command("import os; print(os.getpid())")],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    out, err = p.communicate(timeout=10)
    assert p.returncode == 0 and out == f"{p.pid}\n" and not err, (out, err, p.pid)
    checks += 1

    check("exec > exec_out ; echo line1 ; echo line2", output="", cwd=root)
    assert (root / "exec_out").read_text() == "line1\nline2\n"
    check("exec &> exec_both ; echo e1 ; cd /missing_exec_dir_999 ; echo e2", output="", cwd=root)
    eb = (root / "exec_both").read_text()
    assert "e1\n" in eb and "cd:" in eb and "e2\n" in eb, eb

    check("exec mysh_no_such_prog_999 ; echo unreachable", 127, error="mysh_no_such_prog_999:")
    check("exec " + shlex.quote(str(root)) + " ; echo unreachable", 126, error="mysh:")
    check("exec > /nonexistent_dir_999/file ; echo unreachable", 1, error="nonexistent_dir_999")

    check("true && echo chain-ok > out & wait ; cat out", output="chain-ok\n", cwd=root)
    (root / "out").unlink()
    check("false && echo chain-no > out & wait %1", 1, cwd=root)
    assert not (root / "out").exists()
    check("false || echo fallback-ok > out & wait ; cat out", output="fallback-ok\n", cwd=root)
    check("(cd /tmp ; pwd) > sub & wait ; cat sub ; pwd",
          output=f"/tmp\n{root}\n", cwd=root)
    check("cd /tmp & wait ; pwd", output=f"{root}\n", cwd=root)

    check("/bin/true & disown ; jobs ; sleep 0.15", output="", cwd=root)

    p = subprocess.run([binary, "-c", "sleep 1 | sleep 1 & jobs ; kill -9 %1 ; wait"],
                       text=True, capture_output=True, timeout=10, cwd=root)
    assert p.returncode == 0, p.stderr
    lines = [ln for ln in p.stdout.splitlines() if ln.strip()]
    assert len(lines) == 1 and "[1]+" in lines[0] and "Running" in lines[0] and "sleep 1 | sleep 1 &" in lines[0], lines
    checks += 1

    zombie_script = (
        "/bin/true &\n"
        "/bin/true & disown\n"
        "sleep 0.2\n"
        "echo check\n"
        + python_command(
            "import os\n"
            "ppid = os.getppid()\n"
            "zombies = []\n"
            "for entry in os.listdir('/proc'):\n"
            "    if not entry.isdigit(): continue\n"
            "    try:\n"
            "        st = open(f'/proc/{entry}/stat').read()\n"
            "        rp = st.rfind(')')\n"
            "        fields = st[rp+2:].split()\n"
            "        if fields[0] == 'Z' and int(fields[1]) == ppid:\n"
            "            zombies.append(entry)\n"
            "    except OSError:\n"
            "        pass\n"
            "assert not zombies, f'Zombies found: {zombies}'\n"
        ) + "\n"
    )
    check(zombie_script, output="check\n", script=True, cwd=root)

class PtySession:
    def __init__(self, cwd=None):
        self.master, slave = pty.openpty()

        def setup_ctty():
            os.setsid()
            fcntl.ioctl(slave, termios.TIOCSCTTY, 0)

        self.proc = subprocess.Popen(
            [binary],
            stdin=slave,
            stdout=slave,
            stderr=slave,
            cwd=cwd,
            close_fds=True,
            preexec_fn=setup_ctty,
        )
        os.close(slave)

    def send(self, data: bytes):
        os.write(self.master, data)

    def receive_until(self, marker: bytes, timeout: float = 8.0) -> bytes:
        buf = b""
        deadline = time.monotonic() + timeout
        while marker not in buf:
            assert time.monotonic() < deadline, f"Timeout waiting for {marker!r}, got: {buf!r}"
            r, _, _ = select.select([self.master], [], [], 0.1)
            if r:
                try:
                    chunk = os.read(self.master, 4096)
                except OSError:
                    break
                if not chunk:
                    break
                buf += chunk
        return buf

    def wait(self, timeout: float = 8.0) -> int:
        return self.proc.wait(timeout=timeout)

    def close(self):
        if self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()
        os.close(self.master)

cwd_prompt = f"{os.getcwd()}$ ".encode()

s = PtySession()
try:
    s.receive_until(cwd_prompt)

    s.send(b"echo hllox\x7f\x1b[D\x1b[D\x1b[De\x1b[C\x04\x1c\r")
    out = s.receive_until(cwd_prompt)
    assert b"\r\nhello\r\n" in out, out

    s.send(b"cd /tmp\r")
    s.receive_until(b"/tmp$ ")

    s.send(b"exec mysh_missing_interactive_999\r")
    out = s.receive_until(b"/tmp$ ")
    assert b"mysh_missing_interactive_999" in out, out

    s.send(b"sleep 0.25 &\r")
    out = s.receive_until(b"/tmp$ ")
    assert re.search(rb"\[1\] \d+", out), out

    time.sleep(0.4)
    s.send(b"\r")
    out = s.receive_until(b"/tmp$ ")
    assert b"[1]+" in out and b"Done" in out and b"sleep 0.25" in out, out

    s.send(b"sleep 0.1 &\r")
    out = s.receive_until(b"/tmp$ ")
    assert re.search(rb"\[1\] \d+", out), out
    time.sleep(0.25)
    s.send(b"\r")
    out = s.receive_until(b"/tmp$ ")
    assert b"[1]+" in out and b"Done" in out, out

    s.send(b"sleep 10 ; echo MUST_NOT_RUN\r")
    time.sleep(0.25)
    s.send(b"\x03")
    out = s.receive_until(b"/tmp$ ")
    assert b"\r\nMUST_NOT_RUN\r\n" not in out, out

    s.send(b"sleep 10\r")
    time.sleep(0.25)
    s.send(b"\x1c")
    s.receive_until(b"/tmp$ ")

    s.send(b"\x03")
    s.receive_until(b"/tmp$ ")
    s.send(b"exit\r")
    assert s.wait() == 128 + signal.SIGINT
    checks += 8
finally:
    s.close()

s = PtySession()
try:
    s.receive_until(cwd_prompt)

    s.send(b"sleep 20 &\r")
    out = s.receive_until(cwd_prompt)
    assert re.search(rb"\[1\] \d+", out), out

    s.send(b"sleep 21\r")
    time.sleep(0.25)
    s.send(b"\x1a")
    out = s.receive_until(cwd_prompt)
    assert b"[2]+" in out and b"Stopped" in out and b"sleep 21" in out, out

    s.send(b"jobs\r")
    out = s.receive_until(cwd_prompt)
    assert b"[1]-  Running" in out and b"sleep 20 &" in out, out
    assert b"[2]+  Stopped" in out and b"sleep 21" in out, out

    s.send(b"bg %2\r")
    out = s.receive_until(cwd_prompt)
    assert b"[2]+ sleep 21 &" in out, out

    s.send(b"jobs\r")
    out = s.receive_until(cwd_prompt)
    assert b"[2]+  Running" in out and b"sleep 21 &" in out, out

    s.send(b"fg %2\r")
    time.sleep(0.2)
    s.send(b"\x03")
    out = s.receive_until(cwd_prompt)
    assert b"sleep 21" in out, out

    s.send(b"kill -9 %1\r")
    s.receive_until(cwd_prompt)
    time.sleep(0.2)
    s.send(b"\r")
    out = s.receive_until(cwd_prompt)
    assert b"[1]+" in out and b"Done" in out, out

    s.send(b"sleep 25 | sleep 25\r")
    time.sleep(0.3)
    s.send(b"\x1a")
    out = s.receive_until(cwd_prompt)
    assert b"[1]+" in out and b"Stopped" in out and b"sleep 25 | sleep 25" in out, out

    s.send(b"exit\r")
    out = s.receive_until(cwd_prompt)
    assert b"stopped jobs" in out.lower(), out

    s.send(b"echo alive\r")
    out = s.receive_until(cwd_prompt)
    assert b"\r\nalive\r\n" in out, out

    s.send(b"exit\r")
    out = s.receive_until(cwd_prompt)
    assert b"stopped jobs" in out.lower(), out
    s.send(b"exit 5\r")
    assert s.wait() == 5
    checks += 10
finally:
    s.close()

with tempfile.TemporaryDirectory(prefix="mysh-hup-") as directory:
    root = Path(directory)
    root_prompt = f"{root}$ ".encode()
    s = PtySession(cwd=root)
    try:
        s.receive_until(root_prompt)
        s.send(b"sleep 0.15 && echo interactive-chain &\r")
        out = s.receive_until(root_prompt)
        assert re.search(rb"\[1\] \d+", out), out
        s.send(b"wait %1\r")
        out = s.receive_until(root_prompt)
        assert b"interactive-chain" in out, out

        s.send(b"/bin/sh -c 'sleep 0.1; exit 33' &\r")
        out = s.receive_until(root_prompt)
        m = re.search(rb"\[1\] (\d+)", out)
        assert m, out
        s.send(b"wait " + m.group(1) + b"\r")
        s.receive_until(root_prompt)

        s.send(b"echo 'unclosed\r")
        s.receive_until(b"> ")
        s.send(b"\x03")
        s.receive_until(root_prompt)
        s.send(b"echo recovered\r")
        out = s.receive_until(root_prompt)
        assert b"\r\nrecovered\r\n" in out, out

        s.send(b"cat &\r")
        s.receive_until(root_prompt)
        time.sleep(0.25)
        s.send(b"jobs\r")
        out = s.receive_until(root_prompt)
        assert b"[1]+  Stopped" in out and b"cat" in out, out
        s.send(b"kill -9 %1\r")
        s.receive_until(root_prompt)
        time.sleep(0.15)
        s.send(b"\r")
        s.receive_until(root_prompt)

        hup_py = (
            "import signal, sys, time\n"
            "flag = sys.argv[1]\n"
            "def h(s, f): open(flag, 'w').write('HUP'); sys.exit(0)\n"
            "signal.signal(signal.SIGHUP, h)\n"
            "time.sleep(2.5)\n"
            "open(flag, 'w').write('NOHUP')\n"
        )
        cmd_tracked = python_command(hup_py, "tracked.flag").encode() + b" &\r"
        cmd_disowned = python_command(hup_py, "disowned.flag").encode() + b" &\r"
        s.send(cmd_tracked)
        s.receive_until(root_prompt)
        s.send(cmd_disowned)
        s.receive_until(root_prompt)
        s.send(b"disown %2\r")
        s.receive_until(root_prompt)
        time.sleep(0.25)
        s.send(b"exit\r")
        assert s.wait() == 0

        deadline = time.monotonic() + 3.0
        while not (root / "tracked.flag").exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        assert (root / "tracked.flag").read_text() == "HUP"
        assert not (root / "disowned.flag").exists()
        deadline = time.monotonic() + 4.0
        while not (root / "disowned.flag").exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        assert (root / "disowned.flag").read_text() == "NOHUP"
        checks += 7
    finally:
        s.close()

print(f"Jobs & Signals CLI: {checks} checks passed")
