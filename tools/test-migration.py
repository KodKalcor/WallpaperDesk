"""Race Windows command-line clients against an isolated schema 7 upgrade."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[1]


def command(ctl, folder, *args):
    env = dict(os.environ, WALLPAPERDESK_TEST_DIR=str(folder), WALLPAPERDESK_TEST_OUTPUTS="2")
    result = subprocess.run([ctl, *args], env=env, capture_output=True, timeout=20,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if result.returncode:
        raise RuntimeError(f"{folder.name}: {args} failed: {result.stderr[:300]!r}")
    return json.loads(result.stdout)


def verify(path, version):
    with closing(sqlite3.connect(path.as_uri() + "?mode=ro", uri=True)) as db:
        if (db.execute("PRAGMA user_version").fetchone() != (version,)
                or db.execute("PRAGMA quick_check").fetchall() != [("ok",)]
                or db.execute("PRAGMA foreign_key_check").fetchone()
                or db.execute("SELECT volume FROM settings").fetchone() != (61,)
                or db.execute("SELECT count(*) FROM playlist").fetchone() != (1,)):
            raise RuntimeError(f"Incomplete schema or missing data in {path}")


def run(ctl, repeats):
    (ROOT / "out").mkdir(exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="race-", dir=ROOT / "out"))
    print(f"Test data {root}")
    command(ctl, root, "playlist", "create", "Смена дня", "loop")
    template = root / "library.db"
    with closing(sqlite3.connect(template)) as db:
        db.executescript("PRAGMA journal_mode=DELETE; ALTER TABLE settings DROP COLUMN fade_ms;"
                         "ALTER TABLE settings DROP COLUMN update_mode;"
                         "ALTER TABLE settings DROP COLUMN sync_hidden;"
                         "UPDATE settings SET volume=61; PRAGMA user_version=7;")
    verify(template, 7)
    with ThreadPoolExecutor(max_workers=8) as pool:
        for index in range(repeats):
            folder = root / str(index)
            folder.mkdir()
            shutil.copyfile(template, folder / "library.db")
            barrier = threading.Barrier(8)

            def client(_):
                barrier.wait(timeout=10)
                rows = command(ctl, folder, "playlist", "list")
                if len(rows) != 1 or rows[0]["name"] != "Смена дня":
                    raise RuntimeError(f"Unexpected playlist data {rows}")

            list(pool.map(client, range(8)))
            copies = list((folder / "backup").iterdir())
            if len(copies) != 1:
                raise RuntimeError(f"Expected one snapshot, got {copies}")
            verify(copies[0], 7)
            verify(folder / "library.db", 9)
    print(f"{repeats * 8} clients, {repeats} simultaneous upgrades, one valid snapshot each")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "out" / "x64")
    parser.add_argument("--rounds", type=int, default=5)
    options = parser.parse_args()
    if options.rounds < 1:
        parser.error("--rounds must be positive")
    run((options.build / "wdctl.exe").resolve(strict=True), options.rounds)
