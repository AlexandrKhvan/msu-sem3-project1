import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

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


def executable(path, content, mode=0o755):
    path.write_text(content)
    path.chmod(mode)
    return shlex.quote(str(path))


check("echo", output="\n")
check('echo a "" b', output="a  b\n")
check('echo a"b c"d', output="ab cd\n")
check("echo -n hello world", output="hello world")
check("echo -n")
check(r"echo 'a\nb'", output="a\\nb\n")
check('echo "$HOME" "*"', output="$HOME *\n")
check("echo -word", output="-word\n")
for option in ["-e", "-E", "-nn", "-ne", "-n -e", "-n -n"]:
    check(f"echo {option} hello", 1, error="unsupported option")
result = subprocess.run([binary, "-c", "help"], text=True, capture_output=True, timeout=10)
assert result.returncode == 0 and not result.stderr
for name in ["cd", "pwd", "echo", "help", "exit"]:
    assert name in result.stdout
checks += 1
check("help extra", 1, error="arguments are not supported")
check("pwd -P", 1, error="arguments and options")
check("pwd extra", 1, error="arguments and options")
check("cd -", 1, error="not supported")
check("cd / /", 1, error="too many arguments")

check("/bin/true")
check("/bin/false", 1)
check("true")
check("false", 1)
check("mysh_command_that_does_not_exist_1639", 127, error="mysh_command_that_does_not_exist_1639:")
check("''", 127, error="mysh:")
args = ["", "a b", "a'b", "a\nb", "*", "$HOME", "\\"]
check(python_command("import json,sys; print(json.dumps(sys.argv[1:]))", *args),
      output=json.dumps(args) + "\n")
environment = dict(os.environ, MYSH_STAGE1_TEST="inherited value")
check(python_command("import os; print(os.environ['MYSH_STAGE1_TEST'])"),
      output="inherited value\n", env=environment)
check(python_command("import os,signal; os.kill(os.getpid(), signal.SIGTERM)"), 143)
for status in [0, 1, 2, 37, 126, 127, 255]:
    check(python_command(f"import sys; sys.exit({status})"), status)
check(python_command("import sys; sys.exit(2)") + "\necho after\n",
      output="after\n", script=True)
check("missing_mysh_command_1639\necho after\n", output="after\n",
      error="missing_mysh_command_1639:", script=True)

for argument, status in [("0", 0), ("42", 42), ("256", 0), ("258", 2),
                         ("-1", 255), ("-257", 255), ("+7", 7),
                         ("' +258 '", 2), ("9223372036854775807", 255),
                         ("-9223372036854775808", 0)]:
    check(f"exit {argument}\necho unreachable\n", status, script=True)
for argument in ["abc", "''", "' '", "1x", "9999999999999999999999"]:
    check(f"exit {argument}\necho unreachable\n", 2, error="numeric argument required", script=True)
check("exit abc extra\necho unreachable\n", 2, error="numeric argument required", script=True)
check("exit 3 4\necho survived\n", output="survived\n", error="too many arguments", script=True)
check("/bin/false\n\n# keep status\nexit\n", 1, script=True)
check("exit")
for name in ["jobs", "fg", "bg", "kill", "wait"]:
    check(name, 1, error="job control is not implemented")

with tempfile.TemporaryDirectory(prefix="mysh-stage1-") as directory:
    root = Path(directory)
    target = root / "directory with spaces"
    target.mkdir()
    check("pwd", output=str(root) + "\n", cwd=root)
    check(f"cd {shlex.quote(str(target))}\npwd\n", output=str(target) + "\n", script=True, cwd=root)
    check("cd\npwd\n", output=str(target) + "\n", script=True,
          cwd=root, env=dict(os.environ, HOME=str(target)))
    no_home = {key: value for key, value in os.environ.items() if key != "HOME"}
    check("cd", 1, error="HOME not set", env=no_home)
    check("cd", 1, error="cd:", env=dict(os.environ, HOME=""))
    check(f"cd {shlex.quote(str(root / 'missing'))}\npwd\n", output=str(root) + "\n",
          error="cd:", script=True, cwd=root)
    plain = root / "plain"
    plain.write_text("not a directory")
    check(f"cd {shlex.quote(str(plain))}", 1, error="cd:")
    long_path = root
    for i in range(5):
        long_path /= f"{i}-" + "x" * 60
        long_path.mkdir()
    check("pwd", output=str(long_path) + "\n", cwd=long_path)

    first, second = root / "first", root / "second"
    first.mkdir()
    second.mkdir()
    executable(first / "probe", "#!/bin/sh\nexit 91\n", 0o644)
    executable(second / "probe", "#!/bin/sh\nexit 17\n")
    check("probe", 17, env=dict(os.environ, PATH=f"{first}:{second}"))
    check("probe", 126, error="probe:", env=dict(os.environ, PATH=str(first)))
    (first / "directory").mkdir()
    check("directory", 126, error="directory:", env=dict(os.environ, PATH=str(first)))
    check(shlex.quote(str(first / "directory")), 126, error="mysh:")
    check(shlex.quote(str(root / "absent")), 127, error="mysh:")
    check(shlex.quote(str(plain / "absent")), 127, error="mysh:")
    check(executable(root / "local_probe", "#!/bin/sh\nexit 19\n"), 19)
    for path in ["", ":", f"{first}:", f":{first}", "."]:
        check("local_probe", 19, cwd=root, env=dict(os.environ, PATH=path))
    check("./local_probe", 19, cwd=root, env=dict(os.environ, PATH="/nonexistent"))
    no_path = {key: value for key, value in os.environ.items() if key != "PATH"}
    check("true", env=no_path)
    check("echo works", output="works\n", env=dict(os.environ, PATH=""))
    marker = root / "must-not-exist"
    invalid = executable(root / "invalid", f"touch {shlex.quote(str(marker))}\n")
    check(invalid, 126, error="mysh:")
    assert not marker.exists(), "ENOEXEC was incorrectly passed to another shell"
    check(executable(root / "bad-interpreter", "#!/missing/mysh-interpreter\n"), 126, error="mysh:")
    check("invalid", 126, error="mysh:", env=dict(os.environ, PATH=str(root)))

    for source in ["echo side > out", "echo side >> out", "echo side < missing",
                   "echo side | cat", "echo side ; echo other", "echo side && echo other",
                   "echo side || echo other", "echo side &", "(echo side)",
                   "cd / ; echo side", "exit > out"]:
        check(source, 1, error="simple commands only", cwd=root)
    assert not (root / "out").exists()
    check("echo side ; export A=1", 2, error="syntax error", cwd=root)
    check("echo side ; echo $HOME", 2, error="syntax error", cwd=root)

    reader = python_command(
        "import os; b=b''\nwhile not b.endswith(b'\\n'):\n"
        " c=os.read(0,1)\n if not c: break\n b+=c\nos.write(1,b)")
    check(reader + "\nchild data\necho after\n", output="child data\nafter\n", script=True)

    p = subprocess.Popen([binary, "-c", python_command("import os; print(os.getppid())")],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    out, err = p.communicate(timeout=10)
    assert p.returncode == 0 and out == f"{p.pid}\n" and not err
    checks += 1

    gone = root / "deleted-cwd"
    gone.mkdir()
    p = subprocess.Popen([binary], cwd=gone, stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    gone.rmdir()
    out, err = p.communicate("pwd\n", timeout=10)
    assert p.returncode == 1 and not out and "pwd:" in err, (out, err)
    checks += 1

for command in ["echo hello", "pwd", "help"]:
    with open("/dev/full", "wb") as full:
        result = subprocess.run([binary, "-c", command], stdout=full,
                                stderr=subprocess.PIPE, timeout=10)
    assert result.returncode == 1 and b"mysh:" in result.stderr, result
    checks += 1

for source in ["echo hello", 'echo a "" b', "echo -n hello", r"echo 'a\nb'",
               "/bin/true", "/bin/false", "exit 258", "exit -1", "exit abc"]:
    actual = subprocess.run([binary, "-c", source], capture_output=True, timeout=10)
    reference = subprocess.run(["bash", "--noprofile", "--norc", "-c", source],
                               capture_output=True, timeout=10)
    assert (actual.returncode, actual.stdout) == (reference.returncode, reference.stdout), source
    checks += 1

print(f"Executor CLI: {checks} checks passed")
