#!/usr/bin/env python3
import os
import pty
import re
import select
import stat
import subprocess
import sys
import tempfile
import time

binary = os.path.abspath(sys.argv[1])
checks = 0

def run_cmd(cmd, cwd=None, env=None):
    return subprocess.run(
        [binary, "-c", cmd],
        capture_output=True,
        text=True,
        cwd=cwd,
        env=env,
        timeout=10,
    )

def check(cond, msg=""):
    global checks
    assert cond, msg
    checks += 1

with tempfile.TemporaryDirectory() as tmp:
    reg = os.path.join(tmp, "regular.txt")
    exe = os.path.join(tmp, "exec.sh")
    sub = os.path.join(tmp, "subdir")
    missing = os.path.join(tmp, "nope")
    with open(reg, "w") as f:
        f.write("hello\n")
    with open(exe, "w") as f:
        f.write("#!/bin/sh\n")
    os.chmod(exe, stat.S_IRUSR | stat.S_IWUSR | stat.S_IXUSR)
    os.mkdir(sub)

    test_cases = [
        (f"test -e {reg}", 0),
        (f"test -e {missing}", 1),
        (f"test -f {reg}", 0),
        (f"test -f {sub}", 1),
        (f"test -d {sub}", 0),
        (f"test -d {reg}", 1),
        (f"test -r {reg}", 0),
        (f"test -w {reg}", 0),
        (f"test -x {exe}", 0),
        (f"test -x {reg}", 1),
        ("test -z ''", 0),
        ("test -z a", 1),
        ("test -n a", 0),
        ("test -n ''", 1),
        ("test foo = foo", 0),
        ("test foo = bar", 1),
        ("test foo != bar", 0),
        ("test foo != foo", 1),
        ("test nonempty", 0),
        ("test ''", 1),
        ("test", 1),
        ("test !", 0),
        ("test ! = !", 0),
        ("test ! != x", 0),
        ("test 5 -eq 5", 0),
        ("test 5 -eq 6", 1),
        ("test -3 -ne 3", 0),
        ("test 4 -ne 4", 1),
        ("test -10 -lt -2", 0),
        ("test 5 -lt 5", 1),
        ("test 5 -le 5", 0),
        ("test 6 -le 5", 1),
        ("test 9 -gt 2", 0),
        ("test 2 -gt 9", 1),
        ("test 7 -ge 7", 0),
        ("test 6 -ge 7", 1),
        ("test ! -z a", 0),
        ("test ! 1 -eq 1", 1),
        ("test ! ! 1 -eq 1", 0),
        (f"test ! -e {missing}", 0),
        ("test 1 -eq notanint", 2),
        ("test notanint -lt 2", 2),
        ("test -q foo", 2),
        ("test a b c", 2),
        ("test a b c d", 2),
    ]
    for cmd, expected in test_cases:
        p = run_cmd(cmd)
        check(p.returncode == expected, f"{cmd}: expected {expected}, got {p.returncode} ({p.stderr})")

    neg_cases = [
        ("! true", 1, ""),
        ("! false", 0, ""),
        ("! true | false", 0, ""),
        ("! false | true", 1, ""),
        ("! false && echo ok", 0, "ok\n"),
        ("! true || echo fallback", 0, "fallback\n"),
        ("echo !", 0, "!\n"),
    ]
    for cmd, rc, out in neg_cases:
        p = run_cmd(cmd)
        check(p.returncode == rc and p.stdout == out, f"{cmd}: rc={p.returncode}, out={p.stdout!r}, err={p.stderr!r}")

    out_file = os.path.join(tmp, "group_out.txt")
    p = run_cmd(f"{{ echo one; echo two; }} > {out_file} && echo after")
    check(p.returncode == 0 and p.stdout == "after\n", (p.returncode, p.stdout, p.stderr))
    with open(out_file) as f:
        check(f.read() == "one\ntwo\n", "group redirection content mismatch")

    p = run_cmd(f"{{ cd {sub}; }}; pwd", cwd=tmp)
    check(p.returncode == 0 and p.stdout.strip() == os.path.realpath(sub), (p.returncode, p.stdout))

    p = run_cmd(f"{{ cd {sub}; pwd; }} | cat; pwd", cwd=tmp)
    lines = p.stdout.strip().splitlines()
    check(p.returncode == 0 and len(lines) == 2, (p.returncode, lines))
    check(lines[0] == os.path.realpath(sub) and lines[1] == os.path.realpath(tmp), lines)

    p = run_cmd("{ echo a; echo b; echo c; } | wc -l")
    check(p.returncode == 0 and p.stdout.strip() == "3", (p.returncode, p.stdout))

    p = run_cmd("{\necho line1\necho line2\n}")
    check(p.returncode == 0 and p.stdout == "line1\nline2\n", (p.returncode, p.stdout))

    p = run_cmd("{ echo bg_one; echo bg_two; } & wait")
    check(p.returncode == 0 and p.stdout == "bg_one\nbg_two\n", (p.returncode, p.stdout))

    for bad in ["{ echo a }", "{ }", "{ ; }", "}", "!"]:
        p = run_cmd(bad)
        check(p.returncode == 2 and "syntax error" in p.stderr, (bad, p.returncode, p.stderr))

time_re = re.compile(r"real\t\d+m\d+\.\d{3}s\nuser\t\d+m\d+\.\d{3}s\nsys\t\d+m\d+\.\d{3}s\n")

p = run_cmd("time true")
check(p.returncode == 0 and time_re.search(p.stderr), (p.returncode, p.stderr))

p = run_cmd("time false")
check(p.returncode == 1 and time_re.search(p.stderr), (p.returncode, p.stderr))

p = run_cmd("time ! false")
check(p.returncode == 0 and time_re.search(p.stderr), (p.returncode, p.stderr))

p = run_cmd("time sleep 0.1 | cat")
check(p.returncode == 0 and time_re.search(p.stderr), (p.returncode, p.stderr))
m = re.search(r"real\t(\d+)m(\d+\.\d{3})s", p.stderr)
check(m is not None and (int(m.group(1)) * 60 + float(m.group(2))) >= 0.08, p.stderr)

p = run_cmd("time { echo t1; echo t2; }")
check(p.returncode == 0 and p.stdout == "t1\nt2\n" and time_re.search(p.stderr), (p.returncode, p.stdout, p.stderr))

p = run_cmd("echo time")
check(p.returncode == 0 and p.stdout == "time\n" and p.stderr == "", (p.returncode, p.stdout, p.stderr))

for flag in ["-n", "-t", "-v"]:
    p = run_cmd(f"ulimit {flag}")
    out = p.stdout.strip()
    check(p.returncode == 0 and (out == "unlimited" or out.isdigit()), (flag, p.returncode, out, p.stderr))

p = run_cmd("(ulimit -n 64; ulimit -n)")
check(p.returncode == 0 and p.stdout.strip() == "64", (p.returncode, p.stdout, p.stderr))

p = run_cmd("(ulimit -t 2; ulimit -t)")
check(p.returncode == 0 and p.stdout.strip() == "2", (p.returncode, p.stdout, p.stderr))

p = run_cmd("(ulimit -v 1048576; ulimit -v)")
check(p.returncode == 0 and p.stdout.strip() == "1048576", (p.returncode, p.stdout, p.stderr))

if os.geteuid() != 0:
    p = run_cmd("(ulimit -n 64; ulimit -n 128)")
    check(p.returncode == 1 and "ulimit:" in p.stderr, (p.returncode, p.stderr))

for bad in ["ulimit", "ulimit -z", "ulimit -n abc", "ulimit -n 64 128", "ulimit -n -5"]:
    p = run_cmd(bad)
    check(p.returncode == 1, (bad, p.returncode, p.stderr))

def spawn_pty(cwd, home):
    master, slave = pty.openpty()
    env = dict(os.environ)
    env["HOME"] = home
    env["PATH"] = "/usr/bin:/bin"
    env["TERM"] = "xterm-256color"
    proc = subprocess.Popen(
        [binary],
        stdin=slave,
        stdout=slave,
        stderr=slave,
        cwd=cwd,
        env=env,
        close_fds=True,
    )
    os.close(slave)
    return proc, master

def recv_until(master, marker, timeout=10.0):
    buf = b""
    deadline = time.monotonic() + timeout
    while marker not in buf:
        assert time.monotonic() < deadline, f"Timeout waiting for {marker!r}; got {buf!r}"
        if select.select([master], [], [], 0.05)[0]:
            buf += os.read(master, 4096)
    return buf

def send_and_wait(master, data, marker, timeout=10.0):
    os.write(master, data)
    return recv_until(master, marker, timeout)

def recv_after_marker(master, output_marker, next_prompt, timeout=10.0):
    buf = recv_until(master, output_marker, timeout)
    tail = buf.split(output_marker, 1)[1]
    if next_prompt not in tail:
        buf += recv_until(master, next_prompt, timeout)
    return buf

def drain(master, wait=0.15):
    buf = b""
    deadline = time.monotonic() + wait
    while time.monotonic() < deadline:
        if select.select([master], [], [], 0.03)[0]:
            buf += os.read(master, 4096)
    return buf

with tempfile.TemporaryDirectory() as home:
    prompt = f"{os.path.realpath(home)}$ ".encode()

    p, master = spawn_pty(home, home)
    try:
        recv_until(master, prompt)
        out = send_and_wait(master, b"echo alpha_cmd\n", prompt)
        check(b"\r\nalpha_cmd\r\n" in out, out)
        out = send_and_wait(master, b"echo beta_cmd\n", prompt)
        check(b"\r\nbeta_cmd\r\n" in out, out)
        out = send_and_wait(master, b"echo multi1 |\n", b"> ")
        out = send_and_wait(master, b"cat\n", prompt)
        check(b"\r\nmulti1\r\n" in out, out)

        os.write(master, b"echo dr")
        drain(master, 0.08)
        os.write(master, b"\x1b[A")
        drain(master, 0.08)
        os.write(master, b"\x1b[B")
        drain(master, 0.08)
        out = send_and_wait(master, b"aft\n", prompt)
        check(b"\r\ndraft\r\n" in out, out)

        os.write(master, b"echo Xworld\x01\x1b[C\x1b[C\x1b[C\x1b[C\x1b[C\x1b[3~hello_\x05\n")
        out = recv_until(master, prompt)
        check(b"\r\nhello_world\r\n" in out, out)

        os.write(master, b"echo keep drop\x17kept\n")
        out = recv_until(master, prompt)
        check(b"\r\nkeep kept\r\n" in out, out)

        os.write(master, b"garbage\x15echo after_u\n")
        out = recv_until(master, prompt)
        check(b"\r\nafter_u\r\n" in out, out)

        os.write(master, b"echo head_tail\x1b[D\x1b[D\x1b[D\x1b[D\x1b[D\x0b\n")
        out = recv_until(master, prompt)
        check(b"\r\nhead\r\n" in out, out)

        os.write(master, b"ho ok\x1b[Hec\x1b[F!\n")
        out = recv_until(master, prompt)
        check(b"\r\nok!\r\n" in out, out)

        os.write(master, b"echo clr\x0c")
        cleared = drain(master, 0.15)
        check(b"\x1b[2J\x1b[H" in cleared and prompt in cleared, cleared)
        out = send_and_wait(master, b"\n", prompt)
        check(b"\r\nclr\r\n" in out, out)

        os.write(master, b"\x12alpha")
        srch = drain(master, 0.12)
        check(b"(reverse-i-search)'alpha': echo alpha_cmd" in srch, srch)
        os.write(master, b"\n")
        out = recv_after_marker(master, b"\r\nalpha_cmd\r\n", prompt)
        check(b"\r\nalpha_cmd\r\n" in out, out)

        os.write(master, b"\x12beta")
        drain(master, 0.12)
        os.write(master, b"\x1b")
        drain(master, 0.12)
        out = send_and_wait(master, b"_ed\n", prompt)
        check(b"\r\nbeta_cmd_ed\r\n" in out, out)

        os.write(master, b"echo orig")
        drain(master, 0.08)
        os.write(master, b"\x12alpha")
        drain(master, 0.12)
        os.write(master, b"\x03")
        drain(master, 0.12)
        out = send_and_wait(master, b"_kept\n", prompt)
        check(b"\r\norig_kept\r\n" in out, out)

        os.write(master, b"\x12_cmd")
        srch1 = drain(master, 0.12)
        check(b"echo beta_cmd_ed" in srch1, srch1)
        os.write(master, b"\x12")
        srch2 = drain(master, 0.12)
        check(b"echo alpha_cmd" in srch2, srch2)
        os.write(master, b"\n")
        out = recv_after_marker(master, b"\r\nalpha_cmd\r\n", prompt)
        check(b"\r\nalpha_cmd\r\n" in out, out)

        os.write(master, b"\x04")
        check(p.wait(timeout=10) == 0, "session 1 exit status")
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
        os.close(master)

    hist_file = os.path.join(home, ".mysh_history")
    check(os.path.exists(hist_file), ".mysh_history missing")
    with open(hist_file) as f:
        hist_lines = f.read().splitlines()
    check("echo alpha_cmd" in hist_lines and "echo beta_cmd" in hist_lines, hist_lines)
    check("echo multi1 |" in hist_lines and "cat" in hist_lines, hist_lines)

    p, master = spawn_pty(home, home)
    try:
        recv_until(master, prompt)
        out = send_and_wait(master, b"history\n", prompt)
        check(b"1  echo alpha_cmd" in out and b"2  echo beta_cmd" in out, out)
        os.write(master, b"\x04")
        check(p.wait(timeout=10) == 0, "session 2 exit status")
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
        os.close(master)

with tempfile.TemporaryDirectory() as workdir:
    with open(os.path.join(workdir, "unique_note.txt"), "w") as f:
        f.write("UNIQUE_BODY\n")
    with open(os.path.join(workdir, "ambig_one.txt"), "w") as f:
        f.write("1\n")
    with open(os.path.join(workdir, "ambig_two.txt"), "w") as f:
        f.write("2\n")
    os.mkdir(os.path.join(workdir, "sub_folder"))
    prompt = f"{os.path.realpath(workdir)}$ ".encode()
    sub_prompt = f"{os.path.realpath(os.path.join(workdir, 'sub_folder'))}$ ".encode()

    p, master = spawn_pty(workdir, workdir)
    try:
        recv_until(master, prompt)

        os.write(master, b"uma\t")
        comp = drain(master, 0.15)
        check(b"umask " in comp, comp)
        out = send_and_wait(master, b"\n", prompt)
        check(re.search(rb"\r\n0[0-7]{3}\r\n", out) is not None, out)

        os.write(master, b"cat uniq\t")
        comp = drain(master, 0.15)
        check(b"unique_note.txt " in comp, comp)
        out = send_and_wait(master, b"\n", prompt)
        check(b"\r\nUNIQUE_BODY\r\n" in out, out)

        os.write(master, b"echo amb\t")
        comp1 = drain(master, 0.15)
        check(b"echo ambig_" in comp1, comp1)
        os.write(master, b"\t")
        comp2 = drain(master, 0.15)
        check(b"ambig_one.txt" in comp2 and b"ambig_two.txt" in comp2, comp2)
        out = send_and_wait(master, b"one.txt\n", prompt)
        check(b"\r\nambig_one.txt\r\n" in out, out)

        os.write(master, b"echo x | his\t")
        comp = drain(master, 0.15)
        check(b"echo x | history " in comp, comp)
        os.write(master, b"\x03")
        recv_until(master, prompt)

        os.write(master, b"cd sub_\t")
        comp = drain(master, 0.15)
        check(b"cd sub_folder/" in comp and b"cd sub_folder/ " not in comp, comp)
        out = send_and_wait(master, b"\n", sub_prompt)
        check(sub_prompt in out, out)

        os.write(master, b"\x04")
        check(p.wait(timeout=10) == 0, "tab session exit status")
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
        os.close(master)

print(f"Addons CLI & PTY: {checks} checks passed")
