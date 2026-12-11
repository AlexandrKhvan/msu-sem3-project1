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
    ([], b"/bin/false\n", 1, "", ""),
    (["--dump-ast", "-c", "echo $HOME"], None, 2, "", "substitutions"),
    (["--dump-ast", "-c", "echo *.c"], None, 2, "", "filename patterns"),
    (["--dump-ast", "-c", "cat 2>out"], None, 2, "", "file descriptors"),
    (["--dump-ast", "-c", "cat <<EOF"], None, 2, "", "unsupported operator"),
    (["--dump-ast", "-c", "echo ok ; export A=1"], None, 2, "", "unsupported shell builtin"),
    (["--dump-ast", "-c", "echo ok && A='1'"], None, 2, "", "assignments"),
    (["--dump-ast", "-c", 'echo "$HOME"'], None, 0, "$HOME", ""),
    (["--dump-ast", "-c", r"echo \*"], None, 0, "*", ""),
    (["--dump-ast", "-c", "echo '2'>out"], None, 0, "out", ""),
    (["--dump-ast", "-c", "echo if export A=1"], None, 0, "export", ""),
    ([], b"/bin/false\n\n# comment\n", 1, "", ""),
    ([], b"/bin/false\n\n# comment", 1, "", ""),
]
for args, data, status, stdout, stderr in cases:
    p = subprocess.run([binary, *args], input=data, capture_output=True, timeout=10)
    assert p.returncode == status, (args, p.returncode, p.stderr)
    assert stdout in p.stdout.decode(), (args, p.stdout)
    assert stderr in p.stderr.decode(), (args, p.stderr)
    if status == 2:
        assert not p.stdout, (args, p.stdout)

scripts = [
    (b"/bin/false\necho after\n", 0, b"after\n", False),
    (b"echo before\nA=1\necho after\n", 2, b"before\n", True),
    (b"A=1\necho after\n", 2, b"", True),
    (b"echo before ; export A=1\necho after\n", 2, b"", True),
    (b"/bin/false\n\n# comment\n", 1, b"", False),
]
for source, status, output, syntax in scripts:
    p = subprocess.run([binary], input=source, capture_output=True, timeout=10)
    assert p.returncode == status, (source, p.returncode, p.stderr)
    assert (b"syntax error" in p.stderr) == syntax, (source, p.stderr)
    assert p.stdout == output, (source, p.stdout)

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

prompt = f"{os.getcwd()}$ ".encode()

try:
    receive(prompt)
    os.write(master, b"a ; ;\n")
    assert b"syntax error" in receive(prompt)
    os.write(master, b"echo 'hello\n")
    receive(b"> ")
    os.write(master, b"world'\n")
    assert b"hello\r\nworld\r\n" in receive(prompt)
    os.write(master, b"echo from-pipe |\n")
    receive(b"> ")
    os.write(master, b"cat\n")
    assert b"\r\nfrom-pipe\r\n" in receive(prompt)
    os.write(master, b"echo foo\\\n")
    receive(b"> ")
    os.write(master, b"bar\n")
    receive(prompt)
    os.write(master, b"\x04")
    assert p.wait(timeout=10) == 0
finally:
    if p.poll() is None:
        p.kill()
        p.wait()
    os.close(master)

master, slave = pty.openpty()
p = subprocess.Popen([binary], stdin=slave, stdout=slave, stderr=slave, close_fds=True)
os.close(slave)
try:
    receive(prompt)
    os.write(master, b"echo $HOME\n")
    assert b"syntax error" in receive(prompt)
    os.write(master, b"echo valid\n")
    assert b"\r\nvalid\r\n" in receive(prompt)
    os.write(master, b"export A=1\n")
    assert b"syntax error" in receive(prompt)
    os.write(master, b"\n")
    receive(prompt)
    os.write(master, b"# comment\n")
    receive(prompt)
    os.write(master, b"\x04")
    assert p.wait(timeout=10) == 2
finally:
    if p.poll() is None:
        p.kill()
        p.wait()
    os.close(master)
print(f"CLI: {len(cases)} cases, {len(scripts)} script checks, "
      "5 stress cases and 2 interactive PTY sessions passed")
