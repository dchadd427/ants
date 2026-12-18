from pathlib import Path
import subprocess, sys

ps = [
    subprocess.Popen(
        [
            sys.executable,
            str(Path(__file__).with_name("audit.py")),
            *sys.argv[1:],
            str(i),
        ]
    )
    for i in range(6)
]
assert not sum(abs(p.wait()) for p in ps)
