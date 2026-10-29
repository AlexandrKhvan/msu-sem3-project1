"""Linux integration tests; run with python3 tests/test_cli.py [binary]."""
import os
import pty
import select
import subprocess
import sys
import time

binary = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/mysh")
cases = [
    (["--dump-ast", "-c", "a && b & c"], None, 0, "BACKGROUND", ""),
    (["--dump-tokens", "-c", "a &\\\n& b"], None, 0, "TOKEN_AND_IF('&&')", ""),
    (["--dump-ast"], b"(a\nb)\n", 0, "SUBSHELL", ""),
    (["--dump-ast", "-c", "a ; b |"], None, 2, "", "syntax error"),
    (["--dump-ast", "-c", 'echo "'], None, 2, "", "unexpected EOF"),
    (["--dump-ast", "-c", "()"], None, 2, "", "syntax error"),
    (["--dump-ast", "-c", "a >\nb"], None, 2, "", "syntax error"),
    (["--dump-ast", "-c", ""], None, 0, "", ""),
    (["--dump-tokens", "--dump-ast"], None, 1, "", "cannot specify both"),
    (["-c"], None, 1, "", "requires"),
    (["-c", "a", "-c", "b"], None, 1, "", "requires"),
    (["--bad"], None, 1, "", "unrecognized"),
    (["--help"], None, 0, "", "Usage:"),
    (["--dump-tokens"], b"abc\0def", 1, "", "reading stdin"),
    ([], b"a |\n", 2, "", "syntax error"),
    ([], b"# comment\n\n", 0, "", ""),
    ([], b"a\n", 1, "", "execution is not implemented"),
]
for args, data, status, stdout, stderr in cases:
    p = subprocess.run([binary, *args], input=data, capture_output=True, timeout=10)
    assert p.returncode == status, (args, p.returncode, p.stderr)
    assert stdout in p.stdout.decode(), (args, p.stdout)
    assert stderr in p.stderr.decode(), (args, p.stderr)
    if status == 2:
        assert not p.stdout, (args, p.stdout)

# Large containers and deeply nested syntax exercise ownership during cleanup.
for source in ["echo " + "x " * 1000, " | ".join(["a"] * 500),
               " ; ".join(["a"] * 500), "(" * 100 + "a" + ")" * 100,
               "echo " + ">out " * 100]:
    p = subprocess.run([binary, "--dump-ast", "-c", source], capture_output=True, timeout=10)
    assert p.returncode == 0, p.stderr

master, slave = pty.openpty()
p = subprocess.Popen([binary], stdin=slave, stdout=slave, stderr=slave, close_fds=True)
os.close(slave)

def receive(marker):
    result = b""
    deadline = time.monotonic() + 10
    while marker not in result:
        assert time.monotonic() < deadline, result
        if select.select([master], [], [], 0.1)[0]:
            result += os.read(master, 4096)
    return result

try:
    receive(b"mysh$ ")
    os.write(master, b"a ; ;\n")
    assert b"syntax error" in receive(b"mysh$ ")
    os.write(master, b"echo 'hello\n")
    receive(b"> ")
    os.write(master, b"world'\n")
    assert b"execution is not implemented" in receive(b"mysh$ ")
    os.write(master, b"a |\n")
    receive(b"> ")
    os.write(master, b"b\n")
    assert b"execution is not implemented" in receive(b"mysh$ ")
    os.write(master, b"echo foo\\\n")
    receive(b"> ")
    os.write(master, b"bar\n")
    receive(b"mysh$ ")
    os.write(master, b"\x04")
    assert p.wait(timeout=10) == 1
finally:
    if p.poll() is None:
        p.kill()
        p.wait()
    os.close(master)
print(f"CLI: {len(cases)} cases, 5 stress cases and interactive PTY session passed")
